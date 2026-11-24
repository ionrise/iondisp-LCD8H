/*
 * ui.c - screens (480x320 landscape), anti-aliased Roboto text, Czech / English.
 *   SCR_MAIN : battery, voltage, light, error | speed | assist | power | trip, range, odo, consumption
 *   SCR_TRIP : trip statistics, battery state
 *   SCR_LIVE : power graph (60 s) and live motor / battery values
 * Short POWER press switches the screen (main.c).
 */
#include "ui.h"
#include "lcd.h"
#include "font.h"
#include "lang.h"
#include "board.h"
#include "settings.h"
#include "ride.h"
#include "logo_data.h"
#include <stdio.h>
#include <string.h>

#define C_BG     C_BLACK
#define C_LABEL  RGB565(150, 150, 150)
#define C_LINE   RGB565(40, 40, 40)

static uint8_t screen;
static char cache[24][28];                 /* last text per field, redraw only on change */
static int16_t pwr_hist[60];
static uint8_t pwr_pos, graph_dirty;

static void field(int id, int x, int y, int w, const char *s, const font_t *f, uint16_t fg, uint8_t align) {
    if (!strcmp(cache[id], s)) return;
    strncpy(cache[id], s, sizeof cache[id] - 1);
    font_draw_box(x, y, w, s, f, fg, C_BG, align);
}

/* number x10 with the language's decimal separator */
static void dec1(char *o, int n, int32_t v) {
    int32_t a = v < 0 ? -v : v;
    snprintf(o, n, "%s%ld%c%ld", v < 0 ? "-" : "", (long)(a / 10), g_set.lang ? '.' : ',', (long)(a % 10));
}

static int mph(void) { return g_set.units == 1; }
static int32_t dist_unit(uint32_t m) { return mph() ? (int32_t)((uint64_t)m * 621 / 1000) : (int32_t)m; }  /* m or "milli-miles" */

/* =============== boot logo =============== */
void ui_boot_logo(void) {
    lcd_clear(C_BG);
    lcd_rle_mono((LCD_WIDTH - LOGO_W) / 2, (LCD_HEIGHT - LOGO_H) / 2 - 12, LOGO_W, LOGO_H,
                 logo_rle, LOGO_RLE_LEN, C_WHITE, C_BG);
    font_draw_box(0, LCD_HEIGHT - 40, LCD_WIDTH, "iondisp", &font_s, C_LABEL, C_BG, 2);
}

void ui_message(const char *msg) {
    lcd_clear(C_BG);
    font_draw_box(0, 118, LCD_WIDTH, msg, &font_l, C_WHITE, C_BG, 2);
}

void ui_next_screen(void) { screen = (uint8_t)((screen + 1) % SCR_COUNT); ui_full_redraw(); }

void ui_power_sample(int16_t w) {
    pwr_hist[pwr_pos] = w;
    pwr_pos = (uint8_t)((pwr_pos + 1) % 60);
    graph_dirty = 1;
}

void ui_full_redraw(void) {
    lcd_clear(C_BG);
    memset(cache, 0, sizeof cache);
    graph_dirty = 1;
    if (screen == SCR_MAIN) {
        lcd_fill_rect(8, 9, 60, 28, C_WHITE);              /* battery outline */
        lcd_fill_rect(11, 12, 54, 22, C_BG);
        lcd_fill_rect(68, 17, 5, 12, C_WHITE);
        lcd_fill_rect(0, 46, LCD_WIDTH, 2, C_LINE);
        lcd_fill_rect(318, 54, 2, 176, C_LINE);
        lcd_fill_rect(0, 236, LCD_WIDTH, 2, C_LINE);
    } else {
        const char *t = tr(screen == SCR_TRIP ? S_SCR_TRIP : S_SCR_LIVE);
        font_draw_box(0, 6, LCD_WIDTH, t, &font_m, C_CYAN, C_BG, 2);
        lcd_fill_rect(0, 42, LCD_WIDTH, 2, C_LINE);
    }
}

/* ---------- main screen ---------- */
static uint8_t last_batt_fill = 255;
static void draw_main(const ui_data_t *d) {
    char s[32], v[16];

    uint8_t fill = (uint8_t)(50 * d->batt_pct / 100);
    if (fill != last_batt_fill || !cache[0][0]) {
        last_batt_fill = fill;
        uint16_t c = d->batt_pct > 50 ? C_GREEN : d->batt_pct > 20 ? C_YELLOW : C_RED;
        lcd_fill_rect(13, 14, fill, 18, c);
        lcd_fill_rect(13 + fill, 14, 50 - fill, 18, C_BG);
    }
    snprintf(s, sizeof s, "%u %%", d->batt_pct);
    field(0, 80, 7, 80, s, &font_m, C_WHITE, 0);
    dec1(v, sizeof v, (int32_t)(d->vbat_mv / 100)); snprintf(s, sizeof s, "%s V", v);
    field(1, 160, 7, 120, s, &font_m, C_LABEL, 0);
    if (strcmp(cache[2], d->light ? "L" : "-")) {          /* headlight symbol */
        strcpy(cache[2], d->light ? "L" : "-");
        lcd_fill_rect(292, 12, 34, 22, d->light ? C_YELLOW : C_BG);
        if (d->light) { lcd_fill_rect(298, 16, 10, 14, C_BG); lcd_fill_rect(310, 18, 12, 2, C_BG);
                        lcd_fill_rect(310, 22, 12, 2, C_BG); lcd_fill_rect(310, 26, 12, 2, C_BG); }
    }
    if (d->err_code) snprintf(s, sizeof s, "E%02X", d->err_code); else s[0] = 0;
    field(3, 360, 7, 112, s, &font_m, C_RED, 1);

    /* speed */
    int32_t spd = mph() ? (int32_t)d->speed_x10 * 621 / 1000 : d->speed_x10;
    if (spd > 9999) spd = 9999;
    dec1(s, sizeof s, spd);
    field(4, 6, 56, 300, s, &font_xl, C_WHITE, 1);
    field(5, 200, 144, 106, tr(mph() ? S_MPH : S_KMH), &font_m, C_LABEL, 1);

    /* assist */
    field(6, 322, 56, 154, d->walk ? tr(S_WALK) : tr(S_ASSIST), &font_s, C_LABEL, 2);
    if (d->walk) strcpy(s, "-"); else snprintf(s, sizeof s, "%u", d->assist);
    field(7, 322, 80, 154, s, &font_xl, C_CYAN, 2);
    snprintf(s, sizeof s, "%u/%u", d->walk ? 0 : d->assist, g_set.pas_levels);
    if (strcmp(cache[8], s)) {
        strcpy(cache[8], s);
        int n = g_set.pas_levels, bw = (140 - (n - 1) * 4) / n;
        lcd_fill_rect(326, 176, 148, 44, C_BG);
        for (int i = 0; i < n; i++) {
            int bh = 10 + 30 * (i + 1) / n;
            lcd_fill_rect(328 + i * (bw + 4), 218 - bh, bw, bh, (!d->walk && i < d->assist) ? C_CYAN : C_LINE);
        }
    }

    /* power */
    snprintf(s, sizeof s, "%d W", d->power_w);
    field(9, 12, 180, 300, s, &font_l, C_ORANGE, 0);

    /* bottom: trip + range, or the active fault */
    const ride_t *r = ride_get();
    if (d->err_code && d->err_text) {
        snprintf(s, sizeof s, "E%02X %s", d->err_code, tr_name(d->err_text));
        field(10, 10, 244, 460, s, &font_m, C_RED, 0);
        cache[11][0] = 0;
    } else {
        dec1(v, sizeof v, dist_unit(d->trip_m) / 100);
        snprintf(s, sizeof s, "%s %s %s", tr(S_TRIP), v, tr(mph() ? S_MI : S_KM));
        field(10, 10, 244, 230, s, &font_m, C_WHITE, 0);
        if (r->range_km < 0) snprintf(s, sizeof s, "%s --", tr(S_RANGE));
        else snprintf(s, sizeof s, "%s %ld %s", tr(S_RANGE), (long)(mph() ? r->range_km * 621 / 1000 : r->range_km),
                      tr(mph() ? S_MI : S_KM));
        field(11, 240, 244, 232, s, &font_m, C_GREEN, 1);
    }
    snprintf(s, sizeof s, "%s %lu %s", tr(S_ODO), (unsigned long)(dist_unit(d->odo_m) / 1000), tr(mph() ? S_MI : S_KM));
    field(12, 10, 286, 240, s, &font_s, C_LABEL, 0);
    if (r->whkm_x10) { dec1(v, sizeof v, r->whkm_x10); snprintf(s, sizeof s, "%s Wh/km", v); } else strcpy(s, "-- Wh/km");
    field(13, 250, 286, 222, s, &font_s, C_LABEL, 1);
}

/* ---------- trip screen ---------- */
static void row(int i, int id_label, const char *val, uint16_t c) {
    int y = 52 + i * 33;
    field(2 * i, 16, y, 250, tr(id_label), &font_m, C_LABEL, 0);
    field(2 * i + 1, 260, y, 204, val, &font_m, c, 1);
}

static void draw_trip(const ui_data_t *d) {
    const ride_t *r = ride_get();
    char s[32], v[16];
    const char *du = tr(mph() ? S_MI : S_KM), *su = tr(mph() ? S_MPH : S_KMH);
    dec1(v, sizeof v, dist_unit(r->dist_m) / 100); snprintf(s, sizeof s, "%s %s", v, du); row(0, S_DISTANCE, s, C_WHITE);
    snprintf(s, sizeof s, "%lu:%02lu:%02lu", (unsigned long)(r->moving_s / 3600), (unsigned long)(r->moving_s / 60 % 60),
             (unsigned long)(r->moving_s % 60));                                               row(1, S_RIDE_TIME, s, C_WHITE);
    dec1(v, sizeof v, mph() ? r->avg_x10 * 621 / 1000 : r->avg_x10); snprintf(s, sizeof s, "%s %s", v, su); row(2, S_AVG, s, C_WHITE);
    dec1(v, sizeof v, mph() ? r->max_x10 * 621 / 1000 : r->max_x10); snprintf(s, sizeof s, "%s %s", v, su); row(3, S_MAX, s, C_WHITE);
    dec1(v, sizeof v, r->wh_x10); snprintf(s, sizeof s, "%s Wh", v);                              row(4, S_ENERGY, s, C_ORANGE);
    if (r->whkm_x10) { dec1(v, sizeof v, r->whkm_x10); snprintf(s, sizeof s, "%s Wh/km", v); } else strcpy(s, "--");
    row(5, S_CONSUMPTION, s, C_ORANGE);
    if (r->range_km < 0) strcpy(s, "--");
    else snprintf(s, sizeof s, "%ld %s", (long)(mph() ? r->range_km * 621 / 1000 : r->range_km), du);
    row(6, S_RANGE, s, C_GREEN);
    dec1(v, sizeof v, (int32_t)(r->mah_used / 100)); snprintf(s, sizeof s, "%u %%  %s Ah", d->batt_pct, v);
    row(7, S_BATTERY, s, d->batt_pct > 20 ? C_GREEN : C_RED);
}

/* ---------- live screen ---------- */
static void pair(int i, int id_label, const char *val, uint16_t c) {
    int x = (i & 1) ? 248 : 10, y = 172 + (i / 2) * 37;
    field(2 * i, x, y + 6, 118, tr(id_label), &font_s, C_LABEL, 0);
    field(2 * i + 1, x + 118, y, 104, val, &font_m, c, 1);
}

static void draw_graph(void) {
    if (!graph_dirty) return;
    graph_dirty = 0;
    int peak = 500;
    for (int i = 0; i < 60; i++) if (pwr_hist[i] > peak) peak = pwr_hist[i];
    const int gx = 16, gy = 50, gw = 448, gh = 88;
    for (int i = 0; i < 60; i++) {
        int v = pwr_hist[(pwr_pos + i) % 60];
        int h = v > 0 ? v * gh / peak : 0;
        int x = gx + i * gw / 60, w = gw / 60 - 1;
        lcd_fill_rect(x, gy, w, gh - h, C_BG);
        if (h) lcd_fill_rect(x, gy + gh - h, w, h, C_ORANGE);
    }
    char s[24];
    snprintf(s, sizeof s, "%s  max %d W", tr(S_POWER_60S), peak);
    field(22, gx, gy + gh + 4, gw, s, &font_s, C_LABEL, 0);
}

static void draw_live(const ui_data_t *d) {
    char s[24], v[16];
    draw_graph();
    dec1(v, sizeof v, (int32_t)(d->vbat_mv / 100)); snprintf(s, sizeof s, "%s V", v); pair(0, S_VOLTAGE, s, C_WHITE);
    if (d->batt_dA == INT16_MIN) strcpy(s, "--"); else { dec1(v, sizeof v, d->batt_dA); snprintf(s, sizeof s, "%s A", v); }
    pair(1, S_CURRENT, s, C_WHITE);
    if (d->phase_dA == INT16_MIN) strcpy(s, "--"); else { dec1(v, sizeof v, d->phase_dA); snprintf(s, sizeof s, "%s A", v); }
    pair(2, S_PHASE, s, C_WHITE);
    if (d->cadence == 255) strcpy(s, "--"); else snprintf(s, sizeof s, "%u rpm", d->cadence);
    pair(3, S_CADENCE, s, C_WHITE);
    if (d->motor_temp_c == -128) strcpy(s, "--"); else snprintf(s, sizeof s, "%d °C", d->motor_temp_c);
    pair(4, S_MOTOR_TEMP, s, d->motor_temp_c > 100 ? C_RED : C_WHITE);
    if (d->ctrl_temp_c == -128) strcpy(s, "--"); else snprintf(s, sizeof s, "%d °C", d->ctrl_temp_c);
    pair(5, S_CTRL_TEMP, s, d->ctrl_temp_c > 70 ? C_RED : C_WHITE);
    snprintf(s, sizeof s, "%u %%", (unsigned)(d->assist_used * 100u / 255u));
    pair(6, S_ASSIST_USED, s, C_CYAN);
    snprintf(s, sizeof s, "%lu %s", (unsigned long)(dist_unit(d->odo_m) / 1000), tr(mph() ? S_MI : S_KM));
    pair(7, S_ODO, s, C_LABEL);
}

void ui_update(const ui_data_t *d) {
    if (screen == SCR_MAIN) draw_main(d);
    else if (screen == SCR_TRIP) draw_trip(d);
    else draw_live(d);
}
