/*
 * ion_desc.c - settings layout tables (IONRISE_PROTOCOL.md section 8) and value conversion.
 * EBiCS Lishui: 1 current unit = 38 mA (CAL_I), 1 tick = 1/8190 s (TIM3).
 */
#include "ion_desc.h"
#include <stdio.h>
#include <string.h>

#define R DF_REBOOT
#define B DF_BASIC
#define CUR(n, o, mx, f, role) {n, o, DT_I32, 0, 38, 100, 1, "A", 0, mx, 5, f, role}      /* units -> A */
#define MA(n, o, mx, f, role)  {n, o, DT_I32, 0, 1, 100, 1, "A", 0, mx, 5, f, role}       /* mA -> A */
#define MV(n, o, mn, mx)       {n, o, DT_I32, 0, 1, 100, 1, "V", mn, mx, 1, 0, 0}        /* mV -> V */
#define BAR(n, o)              {n, o, DT_I32, 0, 1, 1000, 1, "V", 0, 1000, 1, 0, 0}      /* mV*10 -> V */
#define NUM(n, o, mn, mx, st, f) {n, o, DT_I32, 0, 1, 1, 0, "", mn, mx, st, f, 0}
#define TICKMS(n, o, mn, mx)   {n, o, DT_I32, 0, 122, 1000, 0, "ms", mn, mx, 10, 0, 0}
#define FLAG(n, b, f)          {n, 8, DT_FLAG32, b, 1, 1, 0, "", 0, 1, 1, f, 0}
#define FLAGR(n, b, f, role)   {n, 8, DT_FLAG32, b, 1, 1, 0, "", 0, 1, 1, f, role}

static const ion_desc_t ebics_v1[] = {
    /* The Lishui derives the trip threshold and ramp step at boot. */
    {"PHASE CUR", 12, DT_I32, 0, 38, 100, 1, "A", 5, 500, 5, B | R, ROLE_PHASE_CURRENT},
    NUM("CURRENT KP", 188, 0, 32767, 1, R),
    NUM("CURRENT KI", 192, 0, 32767, 1, R),
    {"FW ERPM", 196, DT_U32, 0, 1, 1, 0, "rpm", 0, 30000, 100, R, 0},
    {"BATT CUR", 16, DT_I32, 0, 1, 100, 1, "A", 5, 600, 5, B, ROLE_BATT_CURRENT},
    CUR("REGEN CUR",   20, 300, 0, 0),
    MA ("REGEN MAX",   24, 300, B, ROLE_REGEN_CURRENT),
    MV ("CUTOFF",      28, 180, 900),
    MV ("FULL VOLT",   32, 200, 1000),
    MV ("VOLT RAMP",   36, 1, 50),
    BAR("BAR 1",       40), BAR("BAR 2", 44), BAR("BAR 3", 48), BAR("BAR 4", 52), BAR("BAR 5", 56),
    {"SPEED LIM",   60, DT_I32, 0, 1, 1, 0, "km/h", 5, 100, 1, B, ROLE_SPEED_LIMIT},   /* Lishui validator: 1..100 */
    {"WHEEL",       64, DT_I32, 0, 1, 1, 0, "mm", 500, 3000, 5, B, ROLE_WHEEL_MM},
    NUM("GEAR RATIO",  68, 1, 500, 1, R),
    NUM("PAS PULSES",  72, 1, 64, 1, R),
    NUM("SPD MAGNETS", 76, 1, 32, 1, R),
    CUR("WALK CUR",    80, 200, B, ROLE_WALK_CURRENT),
    NUM("TS COEF",     84, 0, 100000, 500, 0),
    TICKMS("PAS TIMEOUT", 88, 50, 2000),
    TICKMS("RAMP END",    92, 20, 1000),
    NUM("THR OFFSET",  96, 0, 4095, 10, 0),
    NUM("THR MAX",     100, 0, 4095, 10, 0),
    {"MTEMP DERATE", 104, DT_I32, 0, 1, 1, 0, "C", 40, 150, 1, 0, 0},
    {"MTEMP MAX",   108, DT_I32, 0, 1, 1, 0, "C", 45, 160, 1, 0, 0},
    NUM("FRAC HIGH",   112, 0, 100, 1, 0),
    NUM("FRAC LOW",    116, 0, 100, 1, 0),
    NUM("REVERSE",     120, -1, 1, 2, R),
    NUM("SPD/T ADC",   124, 5, 6, 1, R),
    NUM("SPD/T THR",   128, 0, 4095, 10, 0),
    {"NTC PULLUP",  132, DT_I32, 0, 1, 1, 0, "ohm", 0, 100000, 100, R, 0},
    NUM("OBS L",       136, -2147483647, 2147483647, 1, R),
    NUM("OBS R",       140, -2147483647, 2147483647, 1, R),
    NUM("OBS FLUX",    144, -2147483647, 2147483647, 1, R),
    NUM("OBS GAMMA",   148, 0, 31, 1, R),
    {"OBS ANGLE",   152, DT_I32, 0, 1800, 2147483647, 1, "°", -1800, 1800, 5, 0, 0},
    {"CUR RAMP",    156, DT_I32, 0, 1, 1, 0, "ms", 0, 10000, 50, R, 0},
    CUR("FW CUR",      160, 120, R, 0),
    MA ("FW BATT",     164, 100, R, 0),
    {"FW RAMP",     168, DT_I32, 0, 1, 1, 0, "ms", 500, 10000, 50, R, 0},
    {"FW VOLT",     172, DT_I32, 0, 1, 1, 0, "%", 50, 98, 1, R, 0},
    {"MELODY",      176, DT_I32, 0, 1, 1, 0, "%", 0, 100, 5, R, 0},
    {"ASSIST 1",    180, DT_U8, 0, 1, 1, 0, "%", 0, 100, 1, 0, 0},
    {"ASSIST 2",    181, DT_U8, 0, 1, 1, 0, "%", 0, 100, 1, 0, 0},
    {"ASSIST 3",    182, DT_U8, 0, 1, 1, 0, "%", 0, 100, 1, 0, 0},
    {"ASSIST 4",    183, DT_U8, 0, 1, 1, 0, "%", 0, 100, 1, 0, 0},
    {"ASSIST 5",    184, DT_U8, 0, 1, 1, 0, "%", 0, 100, 1, 0, 0},
    /* offset 200, mA. Max phase current (trip). 0 = unset. Editor range 5.0 .. 110.0 A. */
    {"PHASE TRIP",  200, DT_I32, 0, 1, 100, 1, "A", 50, 1100, 5, B | DF_UNSET0, ROLE_ABS_CURRENT},
    FLAGR("THROTTLE",   0, B, ROLE_THROTTLE),
    FLAGR("LEGAL MODE", 1, B, ROLE_LEGAL),
    FLAG("TORQUE SENS", 2, R),
    FLAG("TORQUE AD1",  3, R),
    FLAG("DIR DETECT",  4, 0),
    FLAG("ADC BRAKE",   5, R),
    FLAG("SPEED EXT",   6, R),
    FLAG("SPEED WIRE",  7, R),
    FLAG("TEMP WIRE",   8, R),
};

#define KT(n, o, u, mn, mx, f, role) {n, o, DT_U8, 0, 1, 1, 0, u, mn, mx, 1, (uint8_t)((f) | R), role}
#define KTF(n, b) {n, 8, DT_FLAG8, b, 1, 1, 0, "", 0, 1, 1, R, 0}
static const ion_desc_t kt_v1[] = {
    KT("CELLS",       4, "",    7, 20, 0, 0),
    KT("MOTOR CUR",   5, "A",   1, 40, B, ROLE_BATT_CURRENT),
    KT("REGEN CUR",   6, "A",   0, 20, B, ROLE_REGEN_CURRENT),
    KT("THROTTLE T",  7, "",    1, 2, 0, 0),
    KT("PAS MAGNETS", 9, "",    1, 64, 0, 0),
    KT("PAS CADENCE", 10, "rpm", 10, 150, 0, 0),
    KT("ASSIST 1",    11, "%",  0, 100, 0, 0),
    KT("ASSIST 2",    12, "%",  0, 100, 0, 0),
    KT("ASSIST 3",    13, "%",  0, 100, 0, 0),
    KT("ASSIST 4",    14, "%",  0, 100, 0, 0),
    KT("ASSIST 5",    15, "%",  0, 100, 0, 0),
    KT("HALL OFFSET", 16, "",   0, 255, 0, 0),
    KT("FOC ANGLE",   17, "",   0, 255, 0, 0),
    KT("SINE ERPS",   18, "",   0, 255, 0, 0),
    KT("SPEED LIM",   19, "km/h", 5, 255, B, ROLE_SPEED_LIMIT),   /* 255 = no limit */
    KT("WHEEL CODE",  20, "",   0, 31, 0, 0),
    KT("CTRL TYPE",   21, "",   1, 2, 0, 0),
    {"PHASE FACT",  22, DT_U8, 0, 1, 1, 1, "x", 10, 40, 1, R, 0},
    KT("PROTOCOL",    23, "",   0, 255, 0, 0),
    {"POWER RAMP",  24, DT_U8, 0, 1, 1, 1, "s", 0, 100, 1, R, 0},
    {"FOC DELAY",   25, DT_I8, 0, 4, 1, 0, "us", -512, 508, 4, R, 0},
    KT("MOTOR CHAR",  26, "",   0, 255, 0, 0),
    KT("FW ANGLE",    27, "°", 0, 60, 0, 0),
    KT("FW BATT",     28, "A",  0, 40, 0, 0),
    KT("FW PHASE",    29, "A",  0, 40, 0, 0),
    KT("FW RAMP",     30, "°/s", 0, 255, 0, 0),
    KTF("DIRECT DRV", 0), KTF("PAS LEFT", 1), KTF("OVERVOLT PR", 2), KTF("NO PH LIMIT", 3),
    KTF("NO HALL LRN", 4), KTF("FW THR ONLY", 5), KTF("NO MELODY", 6), KTF("NO FOC COR", 7),
};

static const ion_layout_t layouts[] = {
    {1, 1, 256, ebics_v1, sizeof ebics_v1 / sizeof ebics_v1[0]},
    {2, 1, 32,  kt_v1,    sizeof kt_v1 / sizeof kt_v1[0]},
};

const ion_layout_t *ion_layout_find(uint8_t id, uint8_t ver) {
    for (unsigned i = 0; i < sizeof layouts / sizeof layouts[0]; i++)
        if (layouts[i].layout_id == id && layouts[i].layout_ver == ver) return &layouts[i];
    return 0;
}

uint16_t ion_phase_raw_max = ION_PHASE_RAW_OLD;

static int32_t raw_get(const ion_desc_t *d, const uint8_t *b) {
    const uint8_t *p = b + d->off;
    switch (d->type) {
    case DT_I32: case DT_U32: case DT_FLAG32:
        return (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24));
    case DT_U16: return (int32_t)(p[0] | (p[1] << 8));
    case DT_I8:  return (int8_t)p[0];
    default:     return p[0];
    }
}

static void raw_put(const ion_desc_t *d, uint8_t *b, int32_t v) {
    uint8_t *p = b + d->off;
    switch (d->type) {
    case DT_I32: case DT_U32: case DT_FLAG32:
        p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); break;
    case DT_U16: p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); break;
    default: p[0] = (uint8_t)v;
    }
}

int32_t ion_abs_get_ma(const uint8_t *block) {
    const uint8_t *p = block + ION_ABS_OFF;
    return (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24));
}

void ion_abs_put_ma(uint8_t *block, int32_t ma) {
    uint8_t *p = block + ION_ABS_OFF;
    p[0] = (uint8_t)ma; p[1] = (uint8_t)(ma >> 8); p[2] = (uint8_t)(ma >> 16); p[3] = (uint8_t)(ma >> 24);
}

int32_t ion_desc_get(const ion_desc_t *d, const uint8_t *block) {
    int32_t raw = raw_get(d, block);
    if (d->type == DT_FLAG32 || d->type == DT_FLAG8) return (raw >> d->bit) & 1;
    int64_t num = (int64_t)raw * d->mul;
    return (int32_t)((num + (num < 0 ? -d->div / 2 : d->div / 2)) / d->div);
}

void ion_desc_set(const ion_desc_t *d, uint8_t *block, int32_t shown) {
    if ((d->flags & DF_UNSET0) && shown <= 0) {
        raw_put(d, block, 0);
        return;
    }
    if (shown < d->min) shown = d->min;
    if (shown > d->max) shown = d->max;
    if (d->type == DT_FLAG32 || d->type == DT_FLAG8) {
        int32_t raw = raw_get(d, block);
        raw = shown ? (raw | (1L << d->bit)) : (raw & ~(1L << d->bit));
        raw_put(d, block, raw);
        return;
    }
    int64_t num = (int64_t)shown * d->div;           /* round to nearest raw value */
    int64_t raw = (num >= 0 ? num + d->mul / 2 : num - d->mul / 2) / d->mul;
    /* 37.0 A is 973.68 counts. The 37 A controller rounds down. */
    if (d->role == ROLE_PHASE_CURRENT && d->mul == 38 && raw > ion_phase_raw_max) raw = ion_phase_raw_max;
    if (d->off==160 && raw>315) raw=315;
    if (raw > INT32_MAX) raw = INT32_MAX;
    if (raw < INT32_MIN) raw = INT32_MIN;
    raw_put(d, block, (int32_t)raw);
}

void ion_desc_format(const ion_desc_t *d, int32_t v, char *out, int n) {
    if (d->type == DT_FLAG32 || d->type == DT_FLAG8) { snprintf(out, n, "%s", v ? "ON" : "OFF"); return; }
    if ((d->flags & DF_UNSET0) && v == 0) { snprintf(out, n, "UNSET"); return; }
    if (d->dec == 1) {
        uint32_t a = v < 0 ? 0u - (uint32_t)v : (uint32_t)v;
        snprintf(out, n, "%s%ld.%ld %s", v < 0 ? "-" : "", (long)(a / 10), (long)(a % 10), d->unit);
    } else {
        snprintf(out, n, "%ld %s", (long)v, d->unit);
    }
}

uint32_t ion_crc32(const uint8_t *p, uint32_t n) {   /* IEEE 802.3, as zlib.crc32 */
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = (c >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(c & 1));
    }
    return ~c;
}

void ion_layout_seal(const ion_layout_t *L, uint8_t *b) {
    if (L->layout_id == 1) {
        /* TEMP WIRE (flag bit 8) needs an NTC pullup: the controller refuses the whole block with 0 Ω
         * (settings_plausible). The menu lets the flag go ON before the pullup is set: the setup app's 3000 Ω */
        if ((b[9] & 1) && (int32_t)((uint32_t)b[132] | (uint32_t)b[133] << 8 | (uint32_t)b[134] << 16 | (uint32_t)b[135] << 24) < 1) {
            b[132] = 3000 & 0xFF; b[133] = 3000 >> 8; b[134] = 0; b[135] = 0;
        }
        /* CRC-32 covers bytes 0..251, including the phase trip at 200. Do not touch 200..203 here. */
        uint32_t c = ion_crc32(b, 252);
        b[252] = (uint8_t)c; b[253] = (uint8_t)(c >> 8); b[254] = (uint8_t)(c >> 16); b[255] = (uint8_t)(c >> 24);
    } else if (L->layout_id == 2) {
        uint8_t s = 0;
        for (int i = 0; i < 31; i++) s = (uint8_t)(s + b[i]);
        b[31] = (uint8_t)~s;
    }
}
