/*
 * errlog.c - fault log in its own 1 KB flash page (0x0801F000, reserved in mm32f103rb.ld).
 * 128 append-only entries {code, 0xA5, seq, odo_m}; the page is erased only when full.
 */
#include "errlog.h"
#include "settings.h"
#include <string.h>

#define LOG_ADDR   store_addr(STORE_ERRLOG)
#define LOG_SLOTS  128u

typedef struct { uint8_t code, mark; uint16_t seq; uint32_t odo_m; } entry_t;

static entry_t cache[ERRLOG_SHOW];
static uint8_t n_cache;
static unsigned next_slot;
static uint16_t next_seq;

static const volatile entry_t *slot(unsigned i) { return (const volatile entry_t *)(LOG_ADDR + i * sizeof(entry_t)); }

void errlog_init(void) {
    n_cache = 0; next_slot = 0; next_seq = 0;
    for (unsigned i = 0; i < LOG_SLOTS; i++) {
        if (slot(i)->mark != 0xA5) { if (slot(i)->code == 0xFF) break; continue; }
        next_slot = i + 1;
        next_seq = (uint16_t)(slot(i)->seq + 1);
    }
    /* newest first into the cache */
    for (int i = (int)next_slot - 1; i >= 0 && n_cache < ERRLOG_SHOW; i--) {
        if (slot((unsigned)i)->mark != 0xA5) continue;
        cache[n_cache].code = slot((unsigned)i)->code;
        cache[n_cache].odo_m = slot((unsigned)i)->odo_m;
        n_cache++;
    }
}

void errlog_add(uint8_t code, uint32_t odo_m) {
    entry_t e = {code, 0xA5, next_seq++, odo_m};
    if (next_slot >= LOG_SLOTS) {               /* full: keep the newest ones in a fresh page */
        entry_t keep[ERRLOG_SHOW];
        uint8_t n = n_cache;
        for (uint8_t i = 0; i < n; i++) { keep[i] = cache[n - 1 - i]; keep[i].mark = 0xA5; keep[i].seq = (uint16_t)i; }
        settings_store_page(LOG_ADDR, keep, n * sizeof(entry_t));
        next_slot = n;
    }
    settings_program(LOG_ADDR + next_slot * sizeof(entry_t), &e, sizeof e);
    next_slot++;
    memmove(&cache[1], &cache[0], (ERRLOG_SHOW - 1) * sizeof(entry_t));
    cache[0] = e;
    if (n_cache < ERRLOG_SHOW) n_cache++;
}

uint8_t errlog_count(void) { return n_cache; }

void errlog_get(uint8_t i, uint8_t *code, uint32_t *odo_m) {
    if (i >= n_cache) { *code = 0; *odo_m = 0; return; }
    *code = cache[i].code; *odo_m = cache[i].odo_m;
}

void errlog_clear(void) {
    settings_store_page(LOG_ADDR, 0, 0);       /* erase only */
    n_cache = 0; next_slot = 0; next_seq = 0;
}
