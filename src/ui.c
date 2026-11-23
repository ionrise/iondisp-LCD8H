#include "ui.h"
#include "lcd.h"
#include "board.h"
#include "buttons.h"
#include "settings.h"
#include "vbat.h"
#include <stdio.h>
#include <string.h>

/* ---------------- main screen ---------------- */
enum { F_BATT, F_ERR, F_SPEED, F_SPEED_DEC, F_ASSIST, F_POWER, F_BOTTOM, F_KEYS, F_COUNT };
static char last[F_COUNT][32];
static uint8_t bottom_field;   /* 0 trip, 1 odo, 2 motor temp, 3 voltage */

static void field(int f, int x, int y, int scale, uint16_t fg, const char *s) {
    if (strcmp(last[f], s) == 0) return;
    /* pad with spaces to erase a longer previous value */
    char buf[32]; size_t n = strlen(s), m = strlen(last[f]);
    snprintf(buf, sizeof buf, "%s%*s", s, (int)(m > n ? m - n : 0), "");
    lcd_text(x, y, buf, scale, fg, C_BLACK);
    strncpy(last[f], s, sizeof last[f] - 1);
}

void ui_main_full_redraw(void) {
    lcd_clear(C_BLACK);
    memset(last, 0, sizeof last);
    lcd_text(215, 80, "KM/H", 3, C_GREY, C_BLACK);
    lcd_fill_rect(318, 48, 2, 200, C_GREY);
    lcd_text(332, 60, "ASSIST", 3, C_GREY, C_BLACK);
    lcd_fill_rect(0, 255, LCD_WIDTH, 2, C_GREY);
}

void ui_main_next_field(void) { bottom_field = (bottom_field + 1) % 4; last[F_BOTTOM][0] = 0; }

void ui_main_update(const ui_data_t *d) {
    char s[32];
    snprintf(s, sizeof s, "%3u%% %c", d->batt_pct, d->light ? 'L' : ' ');
    field(F_BATT, 6, 6, 4, d->batt_pct > 20 ? C_GREEN : C_RED, s);

    if (d->error) snprintf(s, sizeof s, "E%02u", d->error); else s[0] = 0;
    field(F_ERR, 400, 6, 4, C_RED, s);

    snprintf(s, sizeof s, "%2u", d->speed_x10 / 10);
    field(F_SPEED, 10, 60, 16, C_WHITE, s);           /* 192 x 128 px */
    snprintf(s, sizeof s, ".%u", d->speed_x10 % 10);
    field(F_SPEED_DEC, 205, 124, 8, C_WHITE, s);

    if (d->walk) strcpy(s, "W"); else snprintf(s, sizeof s, "%u", d->assist);
    field(F_ASSIST, 360, 100, 10, C_CYAN, s);

    snprintf(s, sizeof s, "%4uW", d->power_w);
    field(F_POWER, 10, 205, 5, C_YELLOW, s);

    switch (bottom_field) {
    case 0: snprintf(s, sizeof s, "TRIP %4lu.%lu", d->trip_m / 1000, (d->trip_m / 100) % 10); break;
    case 1: snprintf(s, sizeof s, "ODO %6lu", d->odo_m / 1000); break;
    case 2: snprintf(s, sizeof s, "MOTOR %3dC", d->motor_temp_c); break;
    default: snprintf(s, sizeof s, "BAT %2lu.%luV", d->vbat_mv / 1000, (d->vbat_mv / 100) % 10); break;
    }
    field(F_BOTTOM, 8, 268, 4, C_WHITE, s);

    /* raw button pins (1 = released, 0 = pressed) for mapping the keypad */
    uint32_t c = GPIOC->IDR, a = GPIOA->IDR;
    snprintf(s, sizeof s, "KEYS PWR%lu C1%lu C2%lu C0%lu C6%lu C7%lu", (a >> 6) & 1, (c >> 1) & 1, (c >> 2) & 1, c & 1, (c >> 6) & 1, (c >> 7) & 1);
    field(F_KEYS, 8, 308, 1, C_GREY, s);
}

void ui_message(const char *msg) {
    lcd_clear(C_BLACK);
    lcd_text(150, 130, msg, 6, C_WHITE, C_BLACK);
}

/* ---------------- settings menu ----------------
 * POWER click: next item, UP/DOWN: change, POWER long: save and exit. */
typedef struct { const char *name; void *ptr; uint8_t size; uint32_t min, max, step; } item_t;
static const item_t items[] = {
    {"WHEEL MM", &g_set.wheel_circ_mm, 2, 1000, 2400, 5},
    {"MAX KMH",  &g_set.max_speed,     1, 10, 60, 1},
    {"WHEEL CD", &g_set.wheel_code,    1, 0, 31, 1},
    {"CELLS",    &g_set.cells,         1, 7, 20, 1},
    {"VBAT CAL", &g_set.vbat_cal,      4, 10000, 150000, 100},
    {"P1",  &g_set.p1, 1, 0, 255, 1}, {"P2",  &g_set.p2, 1, 0, 7, 1},
    {"P3",  &g_set.p3, 1, 0, 1, 1},   {"P4",  &g_set.p4, 1, 0, 1, 1},
    {"P5",  &g_set.p5, 1, 0, 40, 1},
    {"C1",  &g_set.c1, 1, 0, 7, 1},   {"C2",  &g_set.c2, 1, 0, 7, 1},
    {"C4",  &g_set.c4, 1, 0, 4, 1},   {"C5",  &g_set.c5, 1, 0, 10, 1},
    {"C12", &g_set.c12, 1, 0, 7, 1},  {"C13", &g_set.c13, 1, 0, 5, 1},
    {"C14", &g_set.c14, 1, 1, 3, 1},
};
#define N_ITEMS (sizeof items / sizeof items[0])
static unsigned sel;

static uint32_t get(const item_t *it) {
    return it->size == 1 ? *(uint8_t *)it->ptr : it->size == 2 ? *(uint16_t *)it->ptr : *(uint32_t *)it->ptr;
}
static void put(const item_t *it, uint32_t v) {
    if (it->size == 1) *(uint8_t *)it->ptr = (uint8_t)v;
    else if (it->size == 2) *(uint16_t *)it->ptr = (uint16_t)v;
    else *(uint32_t *)it->ptr = v;
}

static void menu_draw(void) {
    char s[24];
    for (unsigned i = 0; i < 10; i++) {
        unsigned idx = (sel / 10) * 10 + i;
        if (idx < N_ITEMS) snprintf(s, sizeof s, "%-8s %6lu ", items[idx].name, get(&items[idx]));
        else snprintf(s, sizeof s, "%-16s", "");
        lcd_text(6, 50 + (int)i * 26, s, 3, idx == sel ? C_YELLOW : C_WHITE, C_BLACK);
    }
    snprintf(s, sizeof s, "VBAT %lu MV   ", vbat_mv());
    lcd_text(6, 8, s, 3, C_CYAN, C_BLACK);
}

void ui_menu_enter(void) { sel = 0; lcd_clear(C_BLACK); menu_draw(); }

int ui_menu_handle(void) {
    const item_t *it = &items[sel];
    uint8_t ep = buttons_event(BTN_POWER), eu = buttons_event(BTN_UP), ed = buttons_event(BTN_DOWN);
    if (ep == EV_LONG) { settings_save(); return 0; }
    if (ep == EV_CLICK) { sel = (sel + 1) % N_ITEMS; if (sel % 10 == 0) lcd_clear(C_BLACK); }
    uint32_t v = get(it);
    if (eu) v = v + it->step > it->max ? it->min : v + it->step;
    if (ed) v = v < it->min + it->step ? it->max : v - it->step;
    put(it, v);
    menu_draw();
    return 1;
}
