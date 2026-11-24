/*
 * Persistent storage in the last 2 KB of flash (1 KB erase pages, per the vendor FLM):
 *   0x0801F000  error log (errlog.c), 0x0801F400 controller profile (ionlink)
 *   0x0801F800  settings page  - rewritten only when a setting changes
 *   0x0801FC00  odometer journal - 128 append-only entries {odo, ~odo};
 *               the page is erased only when full (~128 saves per erase).
 */
#include "settings.h"
#include "mm32f103.h"
#include <string.h>
#include <stddef.h>

#define SET_ADDR   0x0801F800UL
#define ODO_ADDR   0x0801FC00UL
#define ODO_SLOTS  128u
#define SET_MAGIC  0x4C43443BUL  /* bump when defaults/layout change */

settings_t g_set;

static const settings_t defaults = {
    .magic = SET_MAGIC, .wheel_circ_mm = 2075, .max_speed = 25, .wheel_code = 0x18,
    .p1 = 46, .p2 = 1, .p3 = 1, .p4 = 0, .p5 = 12,
    .c1 = 2, .c2 = 0, .c4 = 0, .c5 = 10, .c12 = 4, .c13 = 0, .c14 = 1,
    .cells = 13, .assist = 1, .brightness = 100, .units = 0,
    .proto = 0, .pas_levels = 5, .level_pct = {40, 55, 70, 85, 95}, .auto_off_min = 0,   /* 0 = stays on (development) */
    .batt_ah = 14, .night_pct = 40, .lang = 0,
    .vbat_cal = 103550,  /* 50.6 V -> 2001 counts on PA5 */
    .odo_m = 0,
};

static uint32_t calc_crc(const settings_t *s) {
    const uint8_t *p = (const uint8_t *)s;
    uint32_t h = 2166136261u;                     /* FNV-1a */
    for (unsigned i = 0; i < offsetof(settings_t, crc); i++) h = (h ^ p[i]) * 16777619u;
    return h;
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
    if (g_set.magic != SET_MAGIC || g_set.crc != calc_crc(&g_set)) g_set = defaults;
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
