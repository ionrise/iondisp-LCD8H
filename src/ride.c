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
static uint32_t pedal_ms;        /* time pedalling on the trip */
static uint64_t cad_acc, rider_acc;   /* rpm*ms, W*ms while pedalling */
static int32_t  rider_filt;      /* W x16, ~1 s smoothing for the peak */
static uint8_t  cur_level, cur_walk;
static uint64_t lvl_uwh;         /* energy and distance on the current level since the last sample */
static uint32_t lvl_mm;
#define HIST_N 120
static uint16_t hist[HIST_N], hist_ver, hist_per = 5;   /* points, version, seconds per point */
static uint8_t  hist_n;
static uint32_t hist_ms;
static uint64_t hist_acc;

static void hist_reset(void) { hist_n = 0; hist_per = 5; hist_ms = 0; hist_acc = 0; hist_ver++; }

static void hist_add(uint32_t dt, uint16_t spd) {
    if (!r.dist_m && !spd) return;                      /* nothing before the first metre */
    hist_acc += (uint64_t)spd * dt; hist_ms += dt;
    if (hist_ms < (uint32_t)hist_per * 1000u) return;
    if (hist_n == HIST_N) {                             /* full: merge pairs, half the resolution */
        for (int i = 0; i < HIST_N / 2; i++) hist[i] = (uint16_t)((hist[2 * i] + hist[2 * i + 1]) / 2);
        hist_n = HIST_N / 2;
        if (hist_per < 30000) hist_per = (uint16_t)(hist_per * 2);
    }
    hist[hist_n++] = (uint16_t)(hist_acc / hist_ms);
    hist_acc = 0; hist_ms = 0; hist_ver++;
}

uint8_t ride_hist(const uint16_t **pts) { *pts = hist; return hist_n; }
uint16_t ride_hist_ver(void) { return hist_ver; }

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

static uint32_t capacity_mah(void) { return (uint32_t)(g_set.batt_ah_x10 ? g_set.batt_ah_x10 : 140) * 100u; }
static uint32_t nominal_mv(void)   { return (uint32_t)g_set.cells * 3600u; }

void ride_init(void) {
    memset(&r, 0, sizeof r);
    uWh_trip = 0; nAs_used = 0; dist_mm_frac = moving_ms = boot_ms_acc = rest_ms = 0;
    soc_start = 0; phase = 0; vfilt = 0;
    r.range_km = -1;
    hist_reset();
}

void ride_soc_restart(void) { r.soc_valid = 0; nAs_used = 0; rest_ms = 0; }

void ride_reset_trip(void) {
    r.dist_m = 0; r.moving_s = 0; r.max_x10 = 0; r.avg_x10 = 0; r.wh_x10 = 0; r.whkm_x10 = 0;
    r.vmin_mv = 0;
    r.cad_avg = r.cad_max = 0; r.rider_avg_w = r.rider_max_w = 0;
    pedal_ms = 0; cad_acc = rider_acc = 0; rider_filt = 0; r.rider_wh_x10 = 0;
    hist_reset();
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
    hist_add(dt, spd);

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

    /* consumption per assist level: a sample every 500 m ridden on one level (not walking) */
    if (cur_level && !cur_walk && spd >= 50) {
        lvl_uwh = (uint64_t)((int64_t)lvl_uwh + uwh);
        lvl_mm += mm;
        if (lvl_mm >= 500000u) {
            int64_t e = (int64_t)lvl_uwh;
            if (e > 0) {
                uint32_t smp = (uint32_t)(e / 100 / (lvl_mm / 1000u));        /* Wh/km x10 */
                if (smp > 0 && smp < 2000) {
                    uint16_t *w = &g_set.lvl_whkm_x10[cur_level - 1];
                    *w = (uint16_t)(*w ? (*w * 3u + smp) / 4u : smp);
                }
            }
            lvl_uwh = 0; lvl_mm = 0;
        }
    }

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

void ride_set_level(uint8_t level, uint8_t walk) {
    if (level != cur_level || walk != cur_walk) { lvl_uwh = 0; lvl_mm = 0; }
    cur_level = level > 9 ? 9 : level; cur_walk = walk;
}

void ride_rider(uint32_t dt, uint8_t cad, int32_t w) {
    if (cad == 255) return;
    r.has_cadence = 1;
    if (w >= 0) r.has_rider = 1;
    if (!cad) { rider_filt -= rider_filt >> 3; return; }
    pedal_ms += dt;
    cad_acc += (uint64_t)cad * dt;
    if (cad > r.cad_max) r.cad_max = cad;
    r.cad_avg = (uint8_t)(cad_acc / pedal_ms);
    if (w >= 0) {
        rider_acc += (uint64_t)w * dt;
        r.rider_avg_w = (uint16_t)(rider_acc / pedal_ms);
        r.rider_wh_x10 = (uint32_t)(rider_acc / 360000u);   /* W*ms -> Wh x10 */
        rider_filt += ((w << 4) - rider_filt) >> 3;            /* ~0.8 s at 100 ms steps */
        if (rider_filt >> 4 > r.rider_max_w) r.rider_max_w = (uint16_t)(rider_filt >> 4);
    }
}

uint32_t ride_rem_wh_x10(void) {
    if (!r.soc_valid) return 0;
    return (uint32_t)((uint64_t)capacity_mah() * nominal_mv() / 100000u * r.soc / 100u);
}

int16_t ride_range_level(uint8_t level) {
    if (!level || level > 9) return -1;
    uint16_t w = g_set.lvl_whkm_x10[level - 1];
    uint32_t e = ride_rem_wh_x10();
    if (!w || !e) return -1;
    uint32_t km = e / w;
    return (int16_t)(km > 9999 ? 9999 : km);
}
