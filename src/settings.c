/*
 * Persistent storage in the last 4 KB of flash (1 KB erase pages, per the vendor FLM;
 * on the Cortex-M4 chip at the top of its 256 KB instead, see store_addr()):
 *   0x0801F000  error log (errlog.c), 0x0801F400 controller profile (ionlink)
 *   0x0801F800  settings page  - rewritten only when a setting changes
 *   0x0801FC00  odometer journal - 128 append-only entries {odo, ~odo};
 *               the page is erased only when full (~128 saves per erase).
 */
#include "settings.h"
#include "mm32f103.h"
#include <string.h>
#include <stddef.h>

#define SET_ADDR   store_addr(STORE_SETTINGS)
#define ODO_ADDR   store_addr(STORE_ODO)
#define ODO_SLOTS  128u
#define SET_MAGIC  0x4C43443CUL  /* bump when defaults/layout change */
#define OLD_MAGIC  0x4C43443BUL  /* previous layout, converted on load */

typedef struct {                 /* settings as saved by the previous firmware */
    uint32_t magic;
    uint16_t wheel_circ_mm;
    uint8_t  max_speed, wheel_code, p1, p2, p3, p4, p5, c1, c2, c4, c5, c12, c13, c14;
    uint8_t  cells, assist, brightness, units, proto, pas_levels, level_pct[9], auto_off_min;
    uint8_t  batt_ah, night_pct, lang;
    uint32_t vbat_cal, odo_m, crc;
} settings_old_t;

settings_t g_set;

uint32_t store_addr(unsigned block) {
    return chip_is_at32() ? 0x0803E000UL + block * 0x800u : 0x0801F000UL + block * 0x400u;
}

static const settings_t defaults = {
    .magic = SET_MAGIC, .wheel_circ_mm = 2075, .max_speed = 25, .wheel_code = 0x18,
    .p1 = 46, .p2 = 1, .p3 = 1, .p4 = 0, .p5 = 12,
    .c1 = 2, .c2 = 0, .c4 = 0, .c5 = 10, .c12 = 4, .c13 = 0, .c14 = 1,
    .cells = 13, .assist = 1, .brightness = 100, .units = 0,
    .proto = 0, .pas_levels = 5, .level_pct = {40, 55, 70, 85, 95}, .auto_off_min = 0,   /* 0 = stays on (development) */
    .walk_kmh_x10 = 60, .night_pct = 40, .lang = 0, .batt_ah_x10 = 140,
    .ts_gain = 27,       /* ~27 mNm per 12-bit count: a typical 0.75..3.3 V sensor over ~90 Nm, calibrate */
    .vbat_cal = 103550,  /* 50.6 V -> 2001 counts on PA5 */
    .odo_m = 0,
};

static uint32_t fnv(const void *v, unsigned n) {
    const uint8_t *p = (const uint8_t *)v;
    uint32_t h = 2166136261u;                     /* FNV-1a */
    for (unsigned i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}
static uint32_t calc_crc(const settings_t *s) { return fnv(s, offsetof(settings_t, crc)); }

/* settings saved by the previous firmware -> current layout; returns 1 if it was valid */
static int convert_old(uint32_t addr) {
    settings_old_t o;
    memcpy(&o, (const void *)addr, sizeof o);
    if (o.magic != OLD_MAGIC || o.crc != fnv(&o, offsetof(settings_old_t, crc))) return 0;
    g_set = defaults;
    g_set.wheel_circ_mm = o.wheel_circ_mm; g_set.max_speed = o.max_speed; g_set.wheel_code = o.wheel_code;
    g_set.p1 = o.p1; g_set.p2 = o.p2; g_set.p3 = o.p3; g_set.p4 = o.p4; g_set.p5 = o.p5;
    g_set.c1 = o.c1; g_set.c2 = o.c2; g_set.c4 = o.c4; g_set.c5 = o.c5;
    g_set.c12 = o.c12; g_set.c13 = o.c13; g_set.c14 = o.c14;
    g_set.cells = o.cells; g_set.assist = o.assist; g_set.brightness = o.brightness; g_set.units = o.units;
    g_set.proto = o.proto; g_set.pas_levels = o.pas_levels; memcpy(g_set.level_pct, o.level_pct, 9);
    g_set.auto_off_min = o.auto_off_min; g_set.night_pct = o.night_pct; g_set.lang = o.lang;
    g_set.batt_ah_x10 = (uint16_t)((o.batt_ah ? o.batt_ah : 14) * 10u);
    g_set.vbat_cal = o.vbat_cal; g_set.odo_m = o.odo_m;
    return 1;
}

/* ---- flash primitives (interrupts off while the flash is busy) ---- */
static void flash_wait(void) { while (FLASH->SR & FLASH_SR_BSY) {} FLASH->SR = FLASH_SR_EOP | 0x14u; }
static void flash_unlock(void) { irq_disable(); FLASH->KEYR = FLASH_KEY1; FLASH->KEYR = FLASH_KEY2; }
static void flash_lock(void) { FLASH->CR = FLASH_CR_LOCK; irq_enable(); }
static void page_erase(uint32_t a) {
    FLASH->CR = FLASH_CR_PER; FLASH->AR = a; FLASH->CR = FLASH_CR_PER | FLASH_CR_STRT; flash_wait();
}
static void program(uint32_t a, const void *src, unsigned bytes) {
    const uint16_t *s = (const uint16_t *)src;
    volatile uint16_t *d = (volatile uint16_t *)a;
    FLASH->CR = FLASH_CR_PG;
    for (unsigned i = 0; i < (bytes + 1) / 2; i++) { d[i] = s[i]; flash_wait(); }
    FLASH->CR = 0;
}

/* ---- odometer journal ---- */
static const volatile uint32_t *slot(unsigned i) { return (const volatile uint32_t *)(ODO_ADDR + i * 8u); }

static int journal_last(uint32_t *odo) {          /* returns index of last valid entry or -1 */
    int last = -1;
    for (unsigned i = 0; i < ODO_SLOTS; i++) {
        uint32_t v = slot(i)[0], c = slot(i)[1];
        if (v == 0xFFFFFFFFu && c == 0xFFFFFFFFu) break;
        if (v == ~c) { last = (int)i; *odo = v; }
    }
    return last;
}

static void journal_write(uint32_t odo) {
    uint32_t cur;
    int last = journal_last(&cur);
    if (last >= 0 && cur == odo) return;
    unsigned next = (unsigned)(last + 1);
    while (next < ODO_SLOTS && slot(next)[0] != 0xFFFFFFFFu) next++;   /* skip torn entries */
    uint32_t e[2] = { odo, ~odo };
    flash_unlock();
    if (next >= ODO_SLOTS) { page_erase(ODO_ADDR); next = 0; }
    program(ODO_ADDR + next * 8u, e, sizeof e);
    flash_lock();
}

/* PAS level defaults (KingMeter KM5S manual, Appendix 3; 4/6/8 levels interpolated) */
static const uint8_t level_table[7][9] = {
    {47, 72, 92}, {42, 60, 78, 94}, {40, 55, 70, 85, 95}, {37, 50, 63, 76, 88, 96},
    {35, 46, 57, 68, 79, 90, 97}, {30, 40, 50, 60, 70, 80, 90, 97}, {25, 34, 43, 52, 61, 70, 79, 88, 96},
};
void settings_default_levels(void) {
    uint8_t n = g_set.pas_levels;
    if (n < 3 || n > 9) n = g_set.pas_levels = 5;
    memcpy(g_set.level_pct, level_table[n - 3], 9);
}

void settings_reset_display(void) {
    uint32_t odo = g_set.odo_m;
    g_set = defaults;
    g_set.odo_m = odo;
}

void settings_program(uint32_t addr, const void *data, unsigned len) {
    flash_unlock();
    program(addr, data, len);
    flash_lock();
}

void settings_store_page(uint32_t addr, const void *data, unsigned len) {
    flash_unlock();
    page_erase(addr);
    program(addr, data, len);
    flash_lock();
}

void settings_load(void) {
    memcpy(&g_set, (const void *)SET_ADDR, sizeof g_set);
    if (g_set.magic != SET_MAGIC || g_set.crc != calc_crc(&g_set)) {
        if (!convert_old(SET_ADDR) && !(chip_is_at32() && convert_old(0x0801F800UL)))   /* older firmware */
            g_set = defaults;
    }
    if (g_set.walk_kmh_x10 < 5 || g_set.walk_kmh_x10 > 60) g_set.walk_kmh_x10 = 60;
    if (g_set.batt_ah_x10 < 10) g_set.batt_ah_x10 = 140;
    if (g_set.proto > PROTO_BAFANG) g_set.proto = PROTO_AUTO;
    uint32_t j;
    if (journal_last(&j) >= 0 && j > g_set.odo_m) g_set.odo_m = j;
}

void settings_save(void) {
    journal_write(g_set.odo_m);

    /* rewrite the settings page only if something other than the odometer changed */
    settings_t f, cmp = g_set;
    memcpy(&f, (const void *)SET_ADDR, sizeof f);
    cmp.odo_m = f.odo_m;
    cmp.crc = calc_crc(&cmp);
    if (memcmp(&cmp, &f, sizeof f) == 0) return;

    g_set.crc = calc_crc(&g_set);
    flash_unlock();
    page_erase(SET_ADDR);
    program(SET_ADDR, &g_set, sizeof g_set);
    flash_lock();
}
