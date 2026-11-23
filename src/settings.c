/* Settings stored in the last 2 KB of flash (0x0801F800), reserved in the linker script. */
#include "settings.h"
#include "mm32f103.h"
#include <string.h>
#include <stddef.h>

#define SET_ADDR  0x0801F800UL
#define SET_MAGIC 0x4C434439UL  /* bump when defaults/layout change */

settings_t g_set;

static const settings_t defaults = {
    .magic = SET_MAGIC, .wheel_circ_mm = 2075, .max_speed = 25, .wheel_code = 0x18,
    .p1 = 46, .p2 = 1, .p3 = 1, .p4 = 0, .p5 = 12,
    .c1 = 2, .c2 = 0, .c4 = 0, .c5 = 10, .c12 = 4, .c13 = 0, .c14 = 1,
    .cells = 13, .assist = 1, .vbat_cal = 103550,  /* 50.6 V -> 2001 counts on PA5 */ .odo_m = 0,
};

static uint32_t calc_crc(const settings_t *s) {
    const uint8_t *p = (const uint8_t *)s;
    uint32_t h = 2166136261u;                     /* FNV-1a */
    for (unsigned i = 0; i < offsetof(settings_t, crc); i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

void settings_load(void) {
    memcpy(&g_set, (const void *)SET_ADDR, sizeof g_set);
    if (g_set.magic != SET_MAGIC || g_set.crc != calc_crc(&g_set)) g_set = defaults;
}

static void flash_wait(void) { while (FLASH->SR & FLASH_SR_BSY) {} FLASH->SR = FLASH_SR_EOP; }

void settings_save(void) {
    g_set.crc = calc_crc(&g_set);
    if (memcmp(&g_set, (const void *)SET_ADDR, sizeof g_set) == 0) return;

    irq_disable();
    FLASH->KEYR = FLASH_KEY1;
    FLASH->KEYR = FLASH_KEY2;
    /* erase both 1 KB halves (harmless if the page is actually 2 KB) */
    for (uint32_t a = SET_ADDR; a < SET_ADDR + 2048u; a += 1024u) {
        FLASH->CR = FLASH_CR_PER;
        FLASH->AR = a;
        FLASH->CR = FLASH_CR_PER | FLASH_CR_STRT;
        flash_wait();
    }
    FLASH->CR = FLASH_CR_PG;
    const uint16_t *src = (const uint16_t *)&g_set;
    volatile uint16_t *dst = (volatile uint16_t *)SET_ADDR;
    for (unsigned i = 0; i < (sizeof g_set + 1) / 2; i++) { dst[i] = src[i]; flash_wait(); }
    FLASH->CR = FLASH_CR_LOCK;
    irq_enable();
}
