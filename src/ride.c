/*
 * ride.c - trip statistics, battery state of charge and range.
 *
 * State of charge:
 *   - start value from the resting voltage at power on, through a Li-ion (NMC) open-circuit
 *     voltage curve per cell (much better than a straight line between empty and full);
 *   - then coulomb counting with the controller's battery current (IONRISE), or with
 *     power / voltage when only the power is known (KT protocol);
 *   - while the battery rests (|I| < 0.3 A for 60 s) the value is pulled slowly back to the
 *     voltage curve, which removes counting drift.
 * Range = remaining energy / consumption. Shown as "--" (-1) until the first acceleration is
 * over, the speed has settled for 5 s and 300 m have been ridden since.
 */
#include "ride.h"
#include "settings.h"
#include <string.h>

static ride_t r;
static uint64_t uWh_trip;        /* energy on the trip, micro-Wh (signed in an unsigned box) */
static int64_t  nAs_used;        /* charge since power on, in mA*ms */
static uint32_t dist_mm_frac, moving_ms, boot_ms_acc, rest_ms;
static uint8_t  soc_start;       /* % at power on (adjusted while resting) */
static uint8_t  phase;           /* range: 0 waiting for acceleration, 1 settling, 2 measuring, 3 valid */
static uint16_t settle_ref;      /* speed reference while settling */
static uint32_t settle_ms, measure_start_m;
static int32_t  vfilt;           /* filtered voltage, mV */

/* NMC open-circuit voltage curve, mV per cell -> % */
static const uint16_t ocv_mv[] = {3000, 3300, 3450, 3550, 3620, 3680, 3730, 3790, 3860, 3940, 4030, 4150};
static const uint8_t  ocv_pct[] = {0,    5,    10,   20,   30,   40,   50,   60,   70,   80,   90,   100};

uint8_t ride_ocv_soc(uint32_t mv, uint8_t cells) {
    if (!cells) return 0;
    uint32_t c = mv / cells;
    if (c <= ocv_mv[0]) return 0;
    for (unsigned i = 1; i < sizeof ocv_mv / sizeof ocv_mv[0]; i++)
        if (c < ocv_mv[i])
            return (uint8_t)(ocv_pct[i - 1] + (c - ocv_mv[i - 1]) * (uint32_t)(ocv_pct[i] - ocv_pct[i - 1]) /
                             (uint32_t)(ocv_mv[i] - ocv_mv[i - 1]));
    return 100;
}

static uint32_t capacity_mah(void) { return (uint32_t)(g_set.batt_ah ? g_set.batt_ah : 14) * 1000u; }
static uint32_t nominal_mv(void)   { return (uint32_t)g_set.cells * 3600u; }

void ride_init(void) {
    memset(&r, 0, sizeof r);
    uWh_trip = 0; nAs_used = 0; dist_mm_frac = moving_ms = boot_ms_acc = rest_ms = 0;
    soc_start = 0; phase = 0; vfilt = 0;
    r.range_km = -1;
}

void ride_reset_trip(void) {
    r.dist_m = 0; r.moving_s = 0; r.max_x10 = 0; r.avg_x10 = 0; r.wh_x10 = 0; r.whkm_x10 = 0;
    r.vmin_mv = 0;
    uWh_trip = 0; dist_mm_frac = 0; moving_ms = 0;
    phase = 0; r.range_km = -1;
}

void ride_update(uint32_t dt, uint16_t spd, uint32_t mv, int32_t ma, int32_t pw) {
    boot_ms_acc += dt;

    /* ---- distance, time, speeds ---- */
    uint32_t mm = (uint32_t)spd * dt / 36u;               /* km/h x10 * ms / 36 = mm */
    dist_mm_frac += mm;
    r.dist_m += dist_mm_frac / 1000u; dist_mm_frac %= 1000u;
    if (spd > 0) { moving_ms += dt; r.moving_s = moving_ms / 1000u; }
    if (spd > r.max_x10) r.max_x10 = spd;
    if (moving_ms > 2000) r.avg_x10 = (uint16_t)((uint64_t)r.dist_m * 36000u / moving_ms);

    if (!mv) return;
    vfilt = vfilt ? vfilt + (((int32_t)mv - vfilt) >> 3) : (int32_t)mv;

    /* ---- current: measured, or derived from power ---- */
    int32_t cur = ma;
    if (cur == RIDE_NO_CURRENT) cur = (int32_t)((int64_t)pw * 1000000 / (int32_t)mv);   /* mA */
    if (spd > 0 && cur > 1000 && (r.vmin_mv == 0 || mv < r.vmin_mv)) r.vmin_mv = mv;

    /* ---- state of charge ---- */
    if (!r.soc_valid) {
        /* resting voltage at power on: after 1 s, before the motor pulls current */
        if (boot_ms_acc >= 1000 && (cur < 1000 && cur > -1000)) {
            r.vstart_mv = (uint32_t)vfilt;
            soc_start = ride_ocv_soc((uint32_t)vfilt, g_set.cells);
            r.soc_valid = 1;
        } else {
            r.soc = ride_ocv_soc(mv, g_set.cells);
        }
    }
    if (r.soc_valid) {
        nAs_used += (int64_t)cur * (int32_t)dt;
        r.mah_used = nAs_used > 0 ? (uint32_t)(nAs_used / 3600000) : 0;
        int32_t s = (int32_t)soc_start - (int32_t)(nAs_used / 36000 / (int64_t)capacity_mah());   /* % */
        r.soc = (uint8_t)(s < 0 ? 0 : s > 100 ? 100 : s);
        /* resting: pull towards the voltage curve (1 % per 10 s) */
        if (cur < 300 && cur > -300) rest_ms += dt; else rest_ms = 0;
        if (rest_ms > 60000) {
            uint8_t o = ride_ocv_soc((uint32_t)vfilt, g_set.cells);
            static uint32_t step_ms;
            step_ms += dt;
            if (step_ms >= 10000) {
                step_ms = 0;
                if (o > r.soc && soc_start < 100) soc_start++;
                else if (o < r.soc && soc_start > 0) soc_start--;
            }
        }
    }

    /* ---- trip energy and consumption ---- */
    int64_t uwh = (int64_t)mv * cur / 1000 * (int32_t)dt / 3600;          /* mV*mA/1000 = mW; *ms/3600 = uWh */
    uWh_trip = (uint64_t)((int64_t)uWh_trip + uwh);
    r.wh_x10 = (int32_t)((int64_t)uWh_trip / 100000);

    /* range phases: wait for acceleration, wait until the speed is steady, then measure 300 m */
    switch (phase) {
    case 0:
        if (spd >= 100) { phase = 1; settle_ref = spd; settle_ms = 0; }
        break;
    case 1:
        if (spd + 15 < settle_ref || spd > settle_ref + 15) { settle_ref = spd; settle_ms = 0; }
        else settle_ms += dt;
        if (spd < 50) phase = 0;
        if (settle_ms >= 5000) { phase = 2; measure_start_m = r.dist_m; }
        break;
    case 2:
        if (r.dist_m - measure_start_m >= 300) phase = 3;
        break;
    default:
        break;
    }
    if (r.dist_m >= 100 && (int64_t)uWh_trip > 0)
        r.whkm_x10 = (uint16_t)((int64_t)uWh_trip / 100 / (int64_t)r.dist_m);   /* uWh/m /100 = Wh/km x10 */
    if (phase == 3 && r.soc_valid && r.whkm_x10) {
        /* mAh * mV = uWh; / 1e5 = Wh x10; * soc / 100 */
        uint32_t rem_wh_x10 = (uint32_t)((uint64_t)capacity_mah() * nominal_mv() / 100000u * r.soc / 100u);
        r.range_km = (int16_t)(rem_wh_x10 / r.whkm_x10);
    } else {
        r.range_km = -1;
    }
}

const ride_t *ride_get(void) { return &r; }
