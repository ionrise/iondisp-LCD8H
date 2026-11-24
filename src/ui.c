#include "ui.h"
#include "lcd.h"
#include "board.h"
#include "buttons.h"
#include "settings.h"
#include "logo_data.h"
#include <stdio.h>
#include <string.h>

/* =============== helpers =============== */
enum { F_PCT, F_VOLT, F_LIGHT, F_ERR, F_UNIT, F_POWER, F_BOTTOM, F_COUNT };
static char last[F_COUNT][32];
static uint8_t bottom_field;   /* 0 trip, 1 odo, 2 motor temp, 3 voltage */

static void field(int f, int x, int y, int scale, uint16_t fg, const char *s) {
    if (strcmp(last[f], s) == 0) return;
    char buf[32]; size_t n = strlen(s), m = strlen(last[f]);
    snprintf(buf, sizeof buf, "%s%*s", s, (int)(m > n ? m - n : 0), "");  /* erase leftovers */
    lcd_text(x, y, buf, scale, fg, C_BLACK);
    strncpy(last[f], s, sizeof last[f] - 1);
}

/* 7-segment digit built from rectangles; digit < 0 = blank (all segments dim) */
static const uint8_t seg_mask[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};
static void seg_digit(int x, int y, int w, int h, int t, int digit, uint16_t on, uint16_t off) {
    uint8_t m = digit < 0 ? 0 : seg_mask[digit % 10];
    int hh = h / 2, v = hh - t - t / 2;               /* vertical segment length */
    struct { int x, y, w, h; } s[7] = {
        {x + t, y, w - 2 * t, t},                   /* a */
        {x + w - t, y + t, t, v},                   /* b */
        {x + w - t, y + hh + t / 2, t, v},          /* c */
        {x + t, y + h - t, w - 2 * t, t},           /* d */
        {x, y + hh + t / 2, t, v},                  /* e */
        {x, y + t, t, v},                           /* f */
        {x + t, y + hh - t / 2, w - 2 * t, t},      /* g */
    };
    for (int i = 0; i < 7; i++) lcd_fill_rect(s[i].x, s[i].y, s[i].w, s[i].h, (m >> i) & 1 ? on : off);
}

/* =============== boot logo =============== */
void ui_boot_logo(void) {
    lcd_clear(C_BLACK);
    lcd_rle_mono((LCD_WIDTH - LOGO_W) / 2, (LCD_HEIGHT - LOGO_H) / 2 - 10, LOGO_W, LOGO_H,
                 logo_rle, LOGO_RLE_LEN, C_WHITE, C_BLACK);
    lcd_text((LCD_WIDTH - 7 * 12) / 2, LCD_HEIGHT - 40, "IONDISP", 2, C_GREY, C_BLACK);
}

/* =============== main screen ===============
 * 480x320 landscape:
 *  top    : battery icon + %, voltage, light, error
 *  left   : 7-segment speed, unit, power
 *  right  : assist level + bars
 *  bottom : trip / odo / motor temp / voltage (POWER click cycles) */
static int last_spd = -1, last_assist = -1, last_batt = -1;

void ui_main_full_redraw(void) {
    lcd_clear(C_BLACK);
    memset(last, 0, sizeof last);
    last_spd = last_assist = last_batt = -1;
    lcd_fill_rect(8, 8, 64, 30, C_WHITE);            /* battery outline */
    lcd_fill_rect(11, 11, 58, 24, C_BLACK);
    lcd_fill_rect(72, 16, 5, 14, C_WHITE);           /* battery nub */
    lcd_fill_rect(0, 48, LCD_WIDTH, 2, C_DIM);
    lcd_fill_rect(318, 56, 2, 192, C_DIM);
    lcd_text(332, 60, "ASSIST", 3, C_GREY, C_BLACK);
    lcd_fill_rect(0, 256, LCD_WIDTH, 2, C_DIM);
    lcd_fill_rect(226, 194, 12, 12, C_WHITE);        /* decimal point */
}

void ui_main_next_field(void) { bottom_field = (bottom_field + 1) % 4; last[F_BOTTOM][0] = 0; }

void ui_main_update(const ui_data_t *d) {
    char s[32];
    int mph = g_set.units == 1;

    /* battery icon fill */
    if (d->batt_pct != last_batt) {
        last_batt = d->batt_pct;
        int w = 54 * d->batt_pct / 100;
        uint16_t c = d->batt_pct > 50 ? C_GREEN : d->batt_pct > 20 ? C_YELLOW : C_RED;
        lcd_fill_rect(13, 13, w, 20, c);
        lcd_fill_rect(13 + w, 13, 54 - w, 20, C_BLACK);
    }
    snprintf(s, sizeof s, "%u%%", d->batt_pct);
    field(F_PCT, 88, 12, 3, C_WHITE, s);
    snprintf(s, sizeof s, "%lu.%luV", d->vbat_mv / 1000, (d->vbat_mv / 100) % 10);
    field(F_VOLT, 170, 12, 3, C_GREY, s);
    field(F_LIGHT, 300, 12, 3, C_YELLOW, d->light ? "LIGHT" : "");
    if (d->err_code) snprintf(s, sizeof s, "E%02X", d->err_code); else s[0] = 0;
    field(F_ERR, 408, 10, 4, C_RED, s);

    /* speed: three big digits + tenths, 0.0 .. 999.9 */
    int spd = mph ? (int)((long)d->speed_x10 * 621 / 1000) : d->speed_x10;
    if (spd > 9999) spd = 9999;
    if (spd != last_spd) {
        int h = spd / 1000, t = (spd / 100) % 10, o = (spd / 10) % 10, f = spd % 10;
        int lh = last_spd / 1000, lt = (last_spd / 100) % 10, lo = (last_spd / 10) % 10;
        int first = last_spd < 0;
        if (first || h != lh) seg_digit(10, 62, 64, 144, 14, h ? h : -1, C_WHITE, C_DIM);
        if (first || t != lt || h != lh) seg_digit(82, 62, 64, 144, 14, (h || t) ? t : -1, C_WHITE, C_DIM);
        if (first || o != lo) seg_digit(154, 62, 64, 144, 14, o, C_WHITE, C_DIM);
        seg_digit(244, 122, 46, 84, 10, f, C_WHITE, C_DIM);
        last_spd = spd;
    }
    field(F_UNIT, 236, 70, 3, C_GREY, mph ? "MPH " : "KM/H");

    snprintf(s, sizeof s, "%5d W", d->power_w);
    field(F_POWER, 16, 218, 4, C_ORANGE, s);

    /* assist: big number + 5 bars */
    int a = d->walk ? 6 : d->assist;
    if (a != last_assist) {
        last_assist = a;
        char as[2] = { d->walk ? 'W' : (char)('0' + d->assist), 0 };
        lcd_text(360, 96, as, 10, C_CYAN, C_BLACK);
        for (int i = 0; i < 5; i++) {
            int bh = 10 + i * 8;
            lcd_fill_rect(334 + i * 28, 236 - bh, 20, bh, (!d->walk && i < d->assist) ? C_CYAN : C_DIM);
        }
    }

    /* bottom info line */
    uint32_t trip = mph ? d->trip_m * 621 / 1000 : d->trip_m;
    uint32_t odo  = mph ? d->odo_m * 621 / 1000 : d->odo_m;
    const char *du = mph ? "MI" : "KM";
    if (d->err_code && d->err_text) {             /* an active fault replaces the info line */
        snprintf(s, sizeof s, "E%02X %s", d->err_code, d->err_text);
        field(F_BOTTOM, 16, 272, 4, C_RED, s);
        return;
    }
    switch (bottom_field) {
    case 0: snprintf(s, sizeof s, "TRIP %lu.%lu %s", trip / 1000, (trip / 100) % 10, du); break;
    case 1: snprintf(s, sizeof s, "ODO %lu %s", odo / 1000, du); break;
    case 2: snprintf(s, sizeof s, "MOTOR %dC", d->motor_temp_c); break;
    default: snprintf(s, sizeof s, "BAT %lu.%02luV", d->vbat_mv / 1000, (d->vbat_mv / 10) % 100); break;
    }
    field(F_BOTTOM, 16, 272, 4, C_WHITE, s);
}

void ui_message(const char *msg) {
    lcd_clear(C_BLACK);
    lcd_text((LCD_WIDTH - (int)strlen(msg) * 36) / 2, 130, msg, 6, C_WHITE, C_BLACK);
}
