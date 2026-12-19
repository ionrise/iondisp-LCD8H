/*
 * ui.c - screens (480x320 landscape), anti-aliased Roboto text and icons, Czech / English.
 *   SCR_MAIN : power / regen arc around the speed, rider power (inner arc), battery, assist,
 *              trip, range, consumption (the active fault replaces the bottom line, once, in red)
 *   SCR_POWER: rider power, assist ratio, rider peak; you vs motor over the last 60 s; cadence
 *   SCR_RIDE : riding time, total distance, speed over the trip; average / max speed, energy
 *   SCR_BATT : charge ring with the energy left, range per assist level, voltages, charge used
 *   SCR_MOTOR: ring gauges of the controller's live values (only those it reports; skipped if none)
 * ui_bye() is the ride summary at switch-off. No value is shown on two screens.
 * Values the controller does not report are not shown at all (no "--"). Short POWER press
 * switches the screen (main.c). Every value is redrawn only when its text changes.
 */
#include "ui.h"
#include "lcd.h"
#include "font.h"
#include "ring.h"
#include "lang.h"
#include "board.h"
#include "settings.h"
#include "ride.h"
#include "logo_data.h"
#include <stdio.h>
#include <string.h>

#define C_BG       C_BLACK
#define C_LABEL    RGB565(150, 150, 150)
#define C_TRACK    RGB565(34, 34, 34)
#define C_DIM2     RGB565(55, 55, 55)
#define C_RIDER    RGB565(235, 235, 235)
#define C_RTRACK   RGB565(24, 24, 24)
#define C_HINT     RGB565(110, 110, 110)

#define NF 40
static uint8_t screen;
static char cache[NF][28];               /* last text per field, redraw only on change */
static int16_t pwr_hist[60], rid_hist[60];
static uint8_t pwr_pos, graph_dirty;
static uint8_t layout_key;               /* which optional rows / tiles the screen was built with */
static ui_data_t ld;                     /* last data: the static parts of a screen are built from it */

static int changed(int id, const char *key) {
    if (!strcmp(cache[id], key)) return 0;
    size_t n = strlen(key);
    if (n >= sizeof cache[id]) n = sizeof cache[id] - 1;
    memcpy(cache[id], key, n);
    cache[id][n] = 0;
    return 1;
}

/* number x10 / x100 with the language's decimal separator */
static void dec1(char *o, int n, int32_t v) {
    int32_t a = v < 0 ? -v : v;
    snprintf(o, n, "%s%ld%c%ld", v < 0 ? "-" : "", (long)(a / 10), g_set.lang ? '.' : ',', (long)(a % 10));
}
static void dec2(char *o, int n, int32_t v) {
    snprintf(o, n, "%ld%c%02ld", (long)(v / 100), g_set.lang ? '.' : ',', (long)(v % 100));
}
static int mph(void) { return g_set.units == 1; }
static int32_t spd_unit(int32_t x10) { return mph() ? x10 * 621 / 1000 : x10; }
static int32_t dist_unit(uint32_t m) { return mph() ? (int32_t)((uint64_t)m * 621 / 1000) : (int32_t)m; }
static const char *u_spd(void) { return tr(mph() ? S_MPH : S_KMH); }
static const char *u_dist(void) { return tr(mph() ? S_MI : S_KM); }
static void thousands(char *o, int n, uint32_t v) {          /* 1846 -> "1 846" */
    if (v >= 1000) snprintf(o, n, "%lu %03lu", (unsigned long)(v / 1000), (unsigned long)(v % 1000));
    else snprintf(o, n, "%lu", (unsigned long)v);
}

/* ---------------- drawing helpers ---------------- */
int ui_text(int x, int base, const char *s, const void *fp, uint16_t fg) {
    const font_t *f = fp;
    return font_draw(x, base - f->ascent, s, f, fg, C_BG);
}

void ui_rrect(int x, int y, int w, int h, int r, uint16_t c) {
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    for (int i = 0; i < r; i++) {
        int dy = r - i;                                  /* distance of row centre from the arc centre */
        int in = r - (int)isqrt32((uint32_t)(r * r * 4 - (2 * dy - 1) * (2 * dy - 1))) / 2;
        lcd_fill_rect(x + in, y + i, w - 2 * in, 1, c);
        lcd_fill_rect(x + in, y + h - 1 - i, w - 2 * in, 1, c);
    }
    lcd_fill_rect(x, y + r, w, h - 2 * r, c);
}

void ui_vu(int x0, int w, int top, int bottom, int base, uint8_t align, const char *val, const char *unit,
           const void *fvp, const void *fup, uint16_t cv, uint16_t cu, int gap) {
    const font_t *fv = fvp, *fu = fup;
    int wv = font_width(val, fv), wu = (unit && *unit) ? font_width(unit, fu) : 0;
    int g = wu ? gap : 0, tot = wv + g + wu;
    if (tot > w) tot = w;
    int x = align == 0 ? x0 : align == 1 ? x0 + w - tot : x0 + (w - tot) / 2, h = bottom - top;
    if (x > x0) lcd_fill_rect(x0, top, x - x0, h, C_BG);
    int t = base - fv->ascent, b = t + fv->height;
    if (t > top) lcd_fill_rect(x, top, wv, t - top, C_BG);
    if (b < bottom) lcd_fill_rect(x, b, wv, bottom - b, C_BG);
    x = font_draw(x, t, val, fv, cv, C_BG);
    if (wu) {
        if (g) lcd_fill_rect(x, top, g, h, C_BG);
        x += g;
        t = base - fu->ascent; b = t + fu->height;
        if (t > top) lcd_fill_rect(x, top, wu, t - top, C_BG);
        if (b < bottom) lcd_fill_rect(x, b, wu, bottom - b, C_BG);
        x = font_draw(x, t, unit, fu, cu, C_BG);
    }
    if (x < x0 + w) lcd_fill_rect(x, top, x0 + w - x, h, C_BG);
}

/* value (font_v) + unit (font_s) on one baseline, box from the fonts */
static void vu(int id, int x0, int w, int base, uint8_t align, const char *val, const char *unit, uint16_t cv, uint16_t cu) {
    char key[28];
    snprintf(key, sizeof key, "%s|%s|%04x", val, unit, cv);
    if (!changed(id, key)) return;
    ui_vu(x0, w, base - font_v.ascent, base - font_s.ascent + font_s.height, base, align, val, unit,
          &font_v, &font_s, cv, cu, 4);
}

static void clear_field(int id, int x, int y, int w, int h) {
    if (!changed(id, "")) return;
    lcd_fill_rect(x, y, w, h, C_BG);
}

static void dots(void) {
    for (int i = 0; i < SCR_COUNT; i++) {
        int cx = 240 - (SCR_COUNT - 1) * 7 + i * 14;
        lcd_fill_rect(cx - 3, 6, 7, 7, C_BG);
        int id = i == screen ? IC_DOT_ON : IC_DOT;
        icon_draw(cx - icon_w(id) / 2, 9 - icon_h(id) / 2, id, i == screen ? C_WHITE : C_DIM2, C_BG);
    }
}

/* =============== boot logo, messages =============== */
void ui_boot_logo(void) {
    lcd_clear(C_BG);
    lcd_rle_mono((LCD_WIDTH - LOGO_W) / 2, (LCD_HEIGHT - LOGO_H) / 2 - 12, LOGO_W, LOGO_H,
                 logo_rle, LOGO_RLE_LEN, C_WHITE, C_BG);
    font_draw_box(0, LCD_HEIGHT - 40, LCD_WIDTH, "iondisp", &font_s, C_LABEL, C_BG, 2);
}

void ui_message(const char *msg) {
    lcd_clear(C_BG);
    font_draw_box(0, 144, LCD_WIDTH, msg, &font_m, C_WHITE, C_BG, 2);
}

int ui_screen_for_sim(void) { return screen; }
static uint8_t mo_list(const ui_data_t *d, uint8_t *out);
void ui_next_screen(void) {
    uint8_t t[8];
    screen = (uint8_t)((screen + 1) % SCR_COUNT);
    if (screen == SCR_MOTOR && !mo_list(&ld, t)) screen = SCR_MAIN;   /* nothing to show */
    ui_full_redraw();
}

void ui_power_sample(int16_t w, int16_t rw) {
    pwr_hist[pwr_pos] = w;
    rid_hist[pwr_pos] = rw;
    pwr_pos = (uint8_t)((pwr_pos + 1) % 60);
    graph_dirty = 1;
}

/* =============== main screen =============== */
static const ring_t RM = {240, 162, 134, 118, 150, 240, 120, 1};   /* motor power / regen */
static const ring_t RR = {240, 162, 112, 108, 150, 240, 120, 1};   /* rider power */
typedef struct { int lit; uint8_t regen; } arc_ctx_t;
static int arc_lit, rid_lit;
static uint8_t arc_regen, rid_shown;

static uint16_t col_motor(int k, const void *c) {
    const arc_ctx_t *a = c;
    if (k >= a->lit) return C_TRACK;
    return a->regen ? C_GREEN : k < 90 ? C_ORANGE : C_RED;
}
static uint16_t col_rider(int k, const void *c) { return k < ((const arc_ctx_t *)c)->lit ? C_RIDER : C_RTRACK; }

static void main_static(void) {
    arc_ctx_t a = {0, 0};
    ring_draw(&RM, 0, RM.nseg, col_motor, &a);
    arc_lit = 0; arc_regen = 0; rid_lit = 0; rid_shown = 0;
    font_draw_box(190, 238 - font_s.ascent, 100, u_spd(), &font_s, C_LABEL, C_BG, 2);
}

static void draw_arcs(const ui_data_t *d) {
    int regen = d->power_w < 0;
    int32_t p = regen ? -d->power_w : d->power_w;
    int32_t full = regen ? d->regen_full_w : d->power_full_w;
    if (full < 100) full = 100;
    int n = (int)(p * RM.nseg / full);
    if (n > RM.nseg) n = RM.nseg;
    if (p > 0 && n == 0) n = 1;
    arc_ctx_t a = {n, (uint8_t)regen};
    if (regen != arc_regen) {
        int hi = n > arc_lit ? n : arc_lit;
        ring_draw(&RM, 0, hi, col_motor, &a);
        arc_regen = (uint8_t)regen;
    } else if (n != arc_lit) {
        ring_draw(&RM, n < arc_lit ? n : arc_lit, n > arc_lit ? n : arc_lit, col_motor, &a);
    }
    arc_lit = n;

    /* rider power: inner arc on the same scale, only with a torque sensor */
    if (d->rider_w >= 0) {
        int full_m = d->power_full_w < 100 ? 100 : d->power_full_w;
        int m = d->rider_w * RR.nseg / full_m;
        if (m > RR.nseg) m = RR.nseg;
        arc_ctx_t r = {m, 0};
        if (!rid_shown) { ring_draw(&RR, 0, RR.nseg, col_rider, &r); rid_shown = 1; }
        else if (m != rid_lit) ring_draw(&RR, m < rid_lit ? m : rid_lit, m > rid_lit ? m : rid_lit, col_rider, &r);
        rid_lit = m;
    }
}

static void draw_main(const ui_data_t *d) {
    char s[24], v[16];
    draw_arcs(d);

    /* power value inside the arc, in the arc's colour */
    int regen = d->power_w < 0;
    snprintf(s, sizeof s, "%s%d", regen ? "-" : "", regen ? -d->power_w : d->power_w);
    vu(0, 180, 120, 98, 2, s, "W", regen ? C_GREEN : C_ORANGE, regen ? C_GREEN : C_ORANGE);

    /* speed: below 100 with the tenths in a smaller size, 100..655 whole */
    int32_t spd = spd_unit(d->speed_x10);
    if (spd > 6553) spd = 6553;
    char key[16];
    snprintf(key, sizeof key, "%ld", (long)spd);
    if (changed(1, key)) {
        if (spd < 1000) {
            snprintf(s, sizeof s, "%ld", (long)(spd / 10));
            snprintf(v, sizeof v, "%c%ld", g_set.lang ? '.' : ',', (long)(spd % 10));
            ui_vu(150, 180, 126, 220, 210, 2, s, v, &font_sp2, &font_dec, C_WHITE, C_WHITE, 0);
        } else {
            snprintf(s, sizeof s, "%ld", (long)(spd / 10));
            ui_vu(150, 180, 126, 220, 206, 2, s, "", &font_sp3, &font_sp3, C_WHITE, C_WHITE, 0);
        }
    }

    /* battery: big percent at the top left, where the arc leaves room for "100%";
     * yellow from 20 %, red from 10 % */
    uint8_t pct = d->batt_pct > 100 ? 100 : d->batt_pct;
    uint16_t bc = pct > 20 ? C_WHITE : pct > 10 ? C_YELLOW : C_RED;
    snprintf(s, sizeof s, "%u", pct);
    snprintf(key, sizeof key, "%u%04x", pct, bc);
    if (changed(2, key))
        ui_vu(4, 132, 20, 72, 68, 0, s, "%", &font_a, &font_s, bc, C_LABEL, 2);

    /* assist: number (or walk icon) and a ladder of levels */
    snprintf(key, sizeof key, "%u%u", d->walk, d->assist);
    if (changed(4, key)) {
        lcd_fill_rect(388, 56, 88, 60, C_BG);
        if (d->walk) icon_draw(407, 62, IC_WALK, C_CYAN, C_BG);
        else { snprintf(s, sizeof s, "%u", d->assist); font_draw_box(388, 110 - font_a.ascent, 84, s, &font_a, C_CYAN, C_BG, 2); }
        int n = g_set.pas_levels, gap = n > 6 ? 3 : 6, bh = (84 - (n - 1) * gap) / n;
        for (int i = 0; i < n; i++) {
            int w = 30 + (n > 1 ? 36 * i / (n - 1) : 0), y = 224 - (i + 1) * bh - i * gap;
            lcd_fill_rect(386, y, 452 - w - 386, bh, C_BG);
            ui_rrect(452 - w, y, w, bh, 3, (!d->walk && i < d->assist) ? C_CYAN : C_TRACK);
        }
    }
    if (changed(5, d->light ? "L" : "-")) {
        if (d->light) icon_draw(428, 4, IC_LOWBEAM, C_GREEN, C_BG);
        else lcd_fill_rect(428, 4, 44, 28, C_BG);
    }

    /* bottom: trip, range, consumption - or the active fault */
    const ride_t *r = ride_get();
    if (d->err_code && d->err_text) {
        snprintf(s, sizeof s, "E%02X", d->err_code);
        char e[48];
        snprintf(e, sizeof e, "%s  %s", s, tr_name(d->err_text));
        if (changed(6, e)) {
            lcd_fill_rect(0, 262, LCD_WIDTH, 58, C_BG);
            icon_draw(18, 271, IC_WARN, C_RED, C_BG);
            font_draw(58, 300 - font_m.ascent, e, &font_m, C_RED, C_BG);
            for (int i = 7; i < 13; i++) cache[i][0] = 0;
        }
        return;
    }
    if (changed(6, "")) lcd_fill_rect(0, 262, LCD_WIDTH, 58, C_BG);
    if (changed(7, "i")) icon_draw(14, 272, IC_ROUTE, C_LABEL, C_BG);
    dec1(v, sizeof v, dist_unit(d->trip_m) / 100);
    vu(8, 48, 124, 298, 0, v, u_dist(), C_WHITE, C_LABEL);
    if (r->range_km >= 0) {
        if (changed(9, "i")) icon_draw(176, 272, IC_ROAD, C_GREEN, C_BG);
        snprintf(v, sizeof v, "%ld", (long)(mph() ? r->range_km * 621 / 1000 : r->range_km));
        vu(10, 210, 104, 298, 0, v, u_dist(), C_WHITE, C_LABEL);
    } else {
        clear_field(9, 176, 268, 136, 40); cache[10][0] = 0;
    }
    if (r->whkm_x10) {
        if (changed(11, "i")) icon_draw(318, 272, IC_BOLT, C_ORANGE, C_BG);
        dec1(v, sizeof v, mph() ? r->whkm_x10 * 1609 / 1000 : r->whkm_x10);
        vu(12, 346, 132, 298, 0, v, mph() ? "Wh/mi" : "Wh/km", C_WHITE, C_LABEL);
    } else {
        clear_field(11, 318, 268, 160, 40); cache[12][0] = 0;
    }
}

/* =============== pieces shared by the extra screens =============== */
#define C_RGREY  RGB565(200, 200, 200)        /* rider's share in the power chart */
#define C_RFILL  RGB565(18, 56, 74)           /* area under the speed line */
#define ROW_LBL  266                          /* bottom row: label and value baselines */
#define ROW_VAL  300

static uint8_t ca[440], cb[440], cc[440];     /* per column values of the charts */

/* small label: align 0 left, 1 right (x = right edge), 2 centred */
static void lbl(int x, int base, const char *s, uint8_t align, uint16_t c) {
    int w = font_width(s, &font_xs);
    font_draw(align == 0 ? x : align == 1 ? x - w : x - w / 2, base - font_xs.ascent, s, &font_xs, c, C_BG);
}

/* value + unit in any two fonts, redrawn only when the text changes */
static void bigv(int id, int x0, int w, int base, uint8_t align, const char *val, const char *unit,
                 const font_t *fv, const font_t *fu, uint16_t cv, uint16_t cu) {
    char key[28];
    snprintf(key, sizeof key, "%s|%s|%04x", val, unit, cv);
    if (!changed(id, key)) return;
    int b1 = base - fv->ascent + fv->height, b2 = base - fu->ascent + fu->height;
    ui_vu(x0, w, base - fv->ascent, b1 > b2 ? b1 : b2, base, align, val, unit, fv, fu, cv, cu, 4);
}

/* bottom row of up to 4 values, columns of equal width */
typedef struct { int label; char val[14]; const char *unit; uint16_t c; } cell_t;
static void row_labels(const cell_t *v, int n) {
    for (int i = 0; i < n; i++) lbl(LCD_WIDTH * (2 * i + 1) / (2 * n), ROW_LBL, tr(v[i].label), 2, C_LABEL);
}
static void row_values(int id0, const cell_t *v, int n) {
    int cw = LCD_WIDTH / n;
    for (int i = 0; i < n; i++) vu(id0 + i, i * cw + 2, cw - 4, ROW_VAL, 2, v[i].val, v[i].unit, v[i].c, C_LABEL);
}

static void hms(char *o, int n, uint32_t s) {
    snprintf(o, n, "%lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
}

/* =============== power: you vs motor =============== */
static int has_rider(const ui_data_t *d) { return d->rider_w >= 0; }
static int has_cad(const ui_data_t *d) { return d->cadence != 255; }
static int pw_top(const ui_data_t *d) { return has_rider(d) ? 108 : 34; }
static int pw_bot(const ui_data_t *d) { return has_cad(d) ? 222 : 280; }
static uint8_t pw_key(const ui_data_t *d) { return (uint8_t)(0x80 | has_rider(d) | has_cad(d) << 1); }

static int pw_row(const ui_data_t *d, cell_t *v) {
    const ride_t *r = ride_get();
    int n = 0;
    if (!has_cad(d)) return 0;
    v[n].label = S_L_CAD;     snprintf(v[n].val, 14, "%u", d->cadence);   v[n].unit = "rpm"; v[n++].c = C_CYAN;
    v[n].label = S_L_CAD_AVG; snprintf(v[n].val, 14, "%u", r->cad_avg);   v[n].unit = "rpm"; v[n++].c = C_WHITE;
    v[n].label = S_L_CAD_MAX; snprintf(v[n].val, 14, "%u", r->cad_max);   v[n].unit = "rpm"; v[n++].c = C_WHITE;
    if (has_rider(d)) { v[n].label = S_L_YOU_AVG; snprintf(v[n].val, 14, "%u", r->rider_avg_w); v[n].unit = "W"; v[n++].c = C_RIDER; }
    return n;
}

static void power_static(void) {
    const ui_data_t *d = &ld;
    cell_t v[4];
    if (has_rider(d)) {
        lbl(20, 34, tr(S_L_YOU), 0, C_LABEL);
        lbl(460, 34, tr(S_L_PEAK), 1, C_LABEL);
    }
    lbl(20, pw_bot(d) + 18, "-60 s", 0, C_HINT);
    lbl(460, pw_bot(d) + 18, tr(S_L_NOW), 1, C_HINT);
    row_labels(v, pw_row(d, v));
    layout_key = pw_key(d);
    graph_dirty = 1;
}

/* stacked area of the last 60 s: rider (grey) at the bottom, motor (orange) on top, regen (green) below zero */
static void draw_pchart(int top, int bot) {
    const int gx = 20, gw = 440, gh = bot - top;
    int peak = 200, neg = 0;
    for (int i = 0; i < 60; i++) {
        int m = pwr_hist[i] > 0 ? pwr_hist[i] : 0, rr = rid_hist[i] > 0 ? rid_hist[i] : 0;
        if (m + rr > peak) peak = m + rr;
        if (pwr_hist[i] < -neg) neg = -pwr_hist[i];
    }
    int zero = neg ? gh * 78 / 100 : gh, up = zero - 1, down = gh - zero - 2;
    for (int c = 0; c < gw; c++) {
        int fx = c * 59 * 256 / (gw - 1), i0 = fx >> 8, fr = fx & 255, i1 = i0 < 59 ? i0 + 1 : 59;
        int k0 = (pwr_pos + i0) % 60, k1 = (pwr_pos + i1) % 60;
        int m = (pwr_hist[k0] * (256 - fr) + pwr_hist[k1] * fr) / 256;
        int r0 = rid_hist[k0] > 0 ? rid_hist[k0] : 0, r1 = rid_hist[k1] > 0 ? rid_hist[k1] : 0;
        int rr = (r0 * (256 - fr) + r1 * fr) / 256, mp = m > 0 ? m : 0;
        int ry = zero - rr * up / peak, my = ry - mp * up / peak;
        ca[c] = (uint8_t)(my < 0 ? 0 : my);
        cb[c] = (uint8_t)ry;
        int g = m < 0 && neg ? -m * down / neg : 0;
        cc[c] = (uint8_t)(g > down ? down : g);
    }
    lcd_stream_begin(gx, top, gw, gh);
    for (int y = 0; y < gh; y++)
        for (int c = 0; c < gw; c++) {
            uint16_t px = C_BG;
            if (y < zero) { if (y >= cb[c]) px = C_RGREY; else if (y >= ca[c]) px = C_ORANGE; }
            else if (y >= zero + 2 && y < zero + 2 + cc[c]) px = C_GREEN;
            lcd_stream_pixel(px);
        }
    lcd_stream_end();
}

static void draw_power(const ui_data_t *d) {
    const ride_t *r = ride_get();
    char s[16];
    cell_t v[4];
    if (pw_key(d) != layout_key) ui_full_redraw();
    if (has_rider(d)) {
        snprintf(s, sizeof s, "%d", d->rider_w);
        bigv(1, 20, 150, 92, 0, s, "W", &font_a, &font_m, C_RIDER, C_LABEL);
        if (d->rider_w >= 20 && d->power_w > 0) {
            int x10 = d->power_w * 10 / d->rider_w;
            if (x10 > 999) x10 = 999;
            snprintf(s, sizeof s, "×%d%c%d", x10 / 10, g_set.lang ? '.' : ',', x10 % 10);
        } else s[0] = 0;
        bigv(2, 170, 140, 70, 2, s, "", &font_m, &font_m, C_CYAN, C_CYAN);
        if (s[0] && changed(4, "r")) lbl(240, 90, tr(S_L_RATIO), 2, C_HINT);
        if (!s[0] && changed(4, "")) lcd_fill_rect(170, 78, 140, 16, C_BG);
        snprintf(s, sizeof s, "%u", r->rider_max_w);
        bigv(3, 310, 150, 80, 1, s, "W", &font_v, &font_s, C_WHITE, C_LABEL);
    }
    if (graph_dirty) { graph_dirty = 0; draw_pchart(pw_top(d), pw_bot(d)); }
    row_values(10, v, pw_row(d, v));
}

/* =============== ride: speed over the trip =============== */
static uint8_t rd_key(void) { return (uint8_t)(0x80 | ride_get()->has_rider); }

static int rd_row(const ui_data_t *d, cell_t *v) {
    const ride_t *r = ride_get();
    int n = 0;
    (void)d;
    v[n].label = S_L_AVG; dec1(v[n].val, 14, spd_unit(r->avg_x10)); v[n].unit = u_spd(); v[n++].c = C_WHITE;
    v[n].label = S_L_MAX; dec1(v[n].val, 14, spd_unit(r->max_x10)); v[n].unit = u_spd(); v[n++].c = C_WHITE;
    v[n].label = S_L_ENERGY; snprintf(v[n].val, 14, "%ld", (long)(r->wh_x10 / 10)); v[n].unit = "Wh"; v[n++].c = C_ORANGE;
    if (r->has_rider) { v[n].label = S_L_YOU; snprintf(v[n].val, 14, "%lu", (unsigned long)(r->rider_wh_x10 / 10)); v[n].unit = "Wh"; v[n++].c = C_RIDER; }
    return n;
}

static void ride_static(void) {
    cell_t v[4];
    lbl(20, 30, tr(S_L_RIDETIME), 0, C_LABEL);
    lbl(460, 30, tr(S_L_TOTAL), 1, C_LABEL);
    row_labels(v, rd_row(&ld, v));
    layout_key = rd_key();
}

static void draw_rchart(int top, int bot, uint16_t avg) {
    const int gx = 20, gw = 440, gh = bot - top;
    const uint16_t *h;
    int n = ride_hist(&h);
    if (n < 2) { lcd_fill_rect(gx, top, gw, gh, C_BG); return; }
    int mx = avg;
    for (int i = 0; i < n; i++) if (h[i] > mx) mx = h[i];
    mx = mx * 11 / 10;
    if (mx < 100) mx = 100;
    for (int c = 0; c < gw; c++) {
        int fx = c * (n - 1) * 256 / (gw - 1), i0 = fx >> 8, fr = fx & 255, i1 = i0 < n - 1 ? i0 + 1 : n - 1;
        int val = (h[i0] * (256 - fr) + h[i1] * fr) / 256;
        ca[c] = (uint8_t)(gh - 2 - val * (gh - 3) / mx);
    }
    for (int c = 0; c < gw; c++) {
        int lo = ca[c], hi = ca[c];
        if (c) { if (ca[c - 1] < lo) lo = ca[c - 1]; if (ca[c - 1] > hi) hi = ca[c - 1]; }
        cb[c] = (uint8_t)lo; cc[c] = (uint8_t)(hi + 1);
    }
    int ya = gh - 2 - avg * (gh - 3) / mx;
    lcd_stream_begin(gx, top, gw, gh);
    for (int y = 0; y < gh; y++)
        for (int c = 0; c < gw; c++) {
            uint16_t px = C_BG;
            if (y >= cb[c] && y <= cc[c]) px = C_CYAN;
            else if (y == ya && ((c / 6) & 1) == 0) px = C_WHITE;
            else if (y > ca[c]) px = C_RFILL;
            lcd_stream_pixel(px);
        }
    lcd_stream_end();
}

static void draw_ride(const ui_data_t *d) {
    const ride_t *r = ride_get();
    char s[24];
    cell_t v[4];
    if (rd_key() != layout_key) ui_full_redraw();
    hms(s, sizeof s, r->moving_s);
    bigv(1, 20, 290, 90, 0, s, "", &font_a, &font_s, C_WHITE, C_LABEL);
    thousands(s, sizeof s, (uint32_t)dist_unit(d->odo_m) / 1000u);
    bigv(2, 310, 150, 70, 1, s, u_dist(), &font_v, &font_s, C_WHITE, C_LABEL);
    snprintf(s, sizeof s, "%u|%u", ride_hist_ver(), r->avg_x10);
    if (changed(3, s)) draw_rchart(106, 238, r->avg_x10);
    row_values(10, v, rd_row(d, v));
}

/* =============== battery: charge ring, range by level =============== */
static const ring_t RB = {120, 160, 96, 80, 270, 360, 72, 0};
static uint16_t col_batt(int k, const void *c) {
    const arc_ctx_t *a = c;
    return k < a->lit ? (a->regen ? C_RED : (uint16_t)a->lit >= 15 ? C_GREEN : C_YELLOW) : C_TRACK;
}

static int bt_row(const ui_data_t *d, cell_t *v) {
    const ride_t *r = ride_get();
    int n = 0;
    v[n].label = S_L_VOLT; dec1(v[n].val, 14, (int32_t)(d->vbat_mv / 100)); v[n].unit = "V"; v[n++].c = C_WHITE;
    if (g_set.cells) { v[n].label = S_L_CELL; dec2(v[n].val, 14, (int32_t)(d->vbat_mv / g_set.cells / 10)); v[n].unit = "V"; v[n++].c = C_WHITE; }
    if (r->vmin_mv) { v[n].label = S_L_VMIN; dec1(v[n].val, 14, (int32_t)(r->vmin_mv / 100)); v[n].unit = "V"; v[n++].c = C_WHITE; }
    v[n].label = S_L_USED; dec1(v[n].val, 14, (int32_t)(r->mah_used / 100)); v[n].unit = "Ah"; v[n++].c = C_WHITE;
    return n;
}
static uint8_t bt_key(const ui_data_t *d) { cell_t v[4]; return (uint8_t)(0x80 | bt_row(d, v) | (ride_rem_wh_x10() ? 8 : 0)); }

static void batt_static(void) {
    cell_t v[4];
    if (ride_rem_wh_x10()) lbl(120, 206, tr(S_L_WH_LEFT), 2, C_LABEL);
    lbl(248, 48, tr(S_L_RANGE_LVL), 0, C_LABEL);
    row_labels(v, bt_row(&ld, v));
    layout_key = bt_key(&ld);
}

static void draw_batt(const ui_data_t *d) {
    char s[16], key[40];
    cell_t v[4];
    if (bt_key(d) != layout_key) ui_full_redraw();
    /* ring: 72 segments of 5 deg; red at 10 % and below, yellow at 20 % and below (as on the main screen) */
    int pct = d->batt_pct > 100 ? 100 : d->batt_pct, lit = pct * 72 / 100;
    arc_ctx_t a = {lit, (uint8_t)(pct <= 10)};
    snprintf(key, sizeof key, "%d%d", lit, pct <= 10);
    if (changed(1, key)) ring_draw(&RB, 0, 72, col_batt, &a);
    uint32_t wh = ride_rem_wh_x10() / 10;
    if (wh) snprintf(s, sizeof s, "%lu", (unsigned long)wh); else s[0] = 0;
    bigv(2, 46, 148, 184, 2, s, "", &font_a, &font_s, C_WHITE, C_LABEL);

    /* range per assist level; the current level is highlighted, its number is on the main screen */
    int n = g_set.pas_levels, pitch = n > 5 ? 190 / n : 38, maxkm = 1, known = 0;
    int16_t km[9];
    for (int i = 0; i < n; i++) { km[i] = ride_range_level((uint8_t)(i + 1)); if (km[i] > maxkm) maxkm = km[i]; if (km[i] >= 0) known++; }
    int kp = snprintf(key, sizeof key, "%d%d%d", d->assist, d->walk, n);
    for (int i = 0; i < n && kp < 36; i++) kp += snprintf(key + kp, sizeof key - kp, ",%d", km[i]);
    if (changed(3, key)) {
        lcd_fill_rect(240, 58, 240, 196, C_BG);
        for (int i = 0; i < n && known; i++) {
            if (km[i] < 0) continue;
            int y = 60 + i * pitch, on = (i + 1) == d->assist && !d->walk, bh = pitch > 30 ? 16 : pitch - 8;
            snprintf(s, sizeof s, "%d", i + 1);
            font_draw(248, y + (pitch - font_s.height) / 2, s, &font_s, on ? C_CYAN : C_LABEL, C_BG);
            int bw = 112 * km[i] / maxkm; if (bw < 8) bw = 8;
            ui_rrect(272, y + (pitch - bh) / 2, bw, bh, bh / 2, on ? C_CYAN : C_DIM2);
            if (!on) {
                snprintf(s, sizeof s, "%d %s", mph() ? km[i] * 621 / 1000 : km[i], u_dist());
                font_draw(462 - font_width(s, &font_s), y + (pitch - font_s.height) / 2, s, &font_s, C_LABEL, C_BG);
            }
        }
    }
    row_values(10, v, bt_row(d, v));
}

/* =============== motor and controller gauges =============== */
enum { G_MTEMP, G_CTEMP, G_BATT, G_PHASE, G_ASSIST, G_DUTY, G_THROTTLE, G_N };
static uint8_t gauges[6], n_gauges;

static uint8_t mo_list(const ui_data_t *d, uint8_t *out) {
    uint8_t n = 0;
    if (d->motor_temp_c != -128) out[n++] = G_MTEMP;
    if (d->ctrl_temp_c != -128) out[n++] = G_CTEMP;
    if (d->batt_dA != INT16_MIN) out[n++] = G_BATT;
    if (d->phase_dA != INT16_MIN) out[n++] = G_PHASE;
    if (d->has_assist_used && n < 6) out[n++] = G_ASSIST;
    if (d->duty != 255 && n < 6) out[n++] = G_DUTY;
    if (d->throttle != 255 && n < 6) out[n++] = G_THROTTLE;
    return n;
}
static uint8_t mo_key(const ui_data_t *d) { uint8_t t[8], n = mo_list(d, t), k = (uint8_t)(0x80 | n); for (uint8_t i = 0; i < n; i++) k = (uint8_t)(k * 7 + t[i]) | 0x80; return k; }

static void g_pos(int i, int n, int *cx, int *cy) {
    if (n <= 3) { *cx = LCD_WIDTH * (2 * i + 1) / (2 * n); *cy = 136; return; }
    int cols = n == 4 ? 2 : 3;
    *cx = cols == 2 ? 120 + (i % 2) * 240 : 80 + (i % 3) * 160;
    *cy = 88 + (i / cols) * 140;
}

static void motor_static(void) {
    static const int lab[G_N] = {S_L_MOTOR, S_L_CTRL, S_L_BATT, S_L_PHASE, S_L_ASSIST, S_L_DUTY, S_L_THROTTLE};
    static const char *const unit[G_N] = {"°C", "°C", "A", "A", "%", "%", "%"};
    n_gauges = mo_list(&ld, gauges);
    for (int i = 0; i < n_gauges; i++) {
        int cx, cy;
        g_pos(i, n_gauges, &cx, &cy);
        lbl(cx, cy + 32, unit[gauges[i]], 2, C_LABEL);
        lbl(cx, cy + 66, tr(lab[gauges[i]]), 2, C_LABEL);
    }
    layout_key = mo_key(&ld);
}

static uint16_t g_col;
static uint16_t col_g(int k, const void *c) { return k < ((const arc_ctx_t *)c)->lit ? g_col : C_TRACK; }

static void draw_motor(const ui_data_t *d) {
    if (mo_key(d) != layout_key) ui_full_redraw();
    for (int i = 0; i < n_gauges; i++) {
        int cx, cy, v = 0, full = 100;
        uint16_t col = C_WHITE;
        char s[12], key[16];
        switch (gauges[i]) {
        case G_MTEMP: v = d->motor_temp_c; full = 130; col = v >= 90 ? C_RED : v >= 60 ? C_YELLOW : C_GREEN;
                      snprintf(s, sizeof s, "%d", v); break;
        case G_CTEMP: v = d->ctrl_temp_c; full = 90; col = v >= 70 ? C_RED : v >= 50 ? C_YELLOW : C_GREEN;
                      snprintf(s, sizeof s, "%d", v); break;
        case G_BATT:  v = d->batt_dA < 0 ? -d->batt_dA : d->batt_dA; full = d->batt_full_dA > 0 ? d->batt_full_dA : 200;
                      col = d->batt_dA < 0 ? C_GREEN : C_ORANGE; dec1(s, sizeof s, d->batt_dA); break;
        case G_PHASE: v = d->phase_dA < 0 ? -d->phase_dA : d->phase_dA; full = d->phase_full_dA > 0 ? d->phase_full_dA : 400;
                      col = C_CYAN; dec1(s, sizeof s, d->phase_dA); break;
        case G_ASSIST: v = d->assist_used * 100 / 255; col = C_CYAN; snprintf(s, sizeof s, "%d", v); break;
        case G_DUTY:  v = d->duty; snprintf(s, sizeof s, "%d", v); break;
        default:      v = d->throttle; snprintf(s, sizeof s, "%d", v); break;
        }
        g_pos(i, n_gauges, &cx, &cy);
        int lit = v <= 0 ? 0 : v >= full ? 54 : v * 54 / full;
        if (v > 0 && !lit) lit = 1;
        snprintf(key, sizeof key, "%d|%04x", lit, col);
        if (changed(20 + i, key)) {
            ring_t g = {(int16_t)cx, (int16_t)cy, 52, 43, 135, 270, 54, 1};
            arc_ctx_t a = {lit, 0};
            g_col = col;
            ring_draw(&g, 0, 54, col_g, &a);
        }
        bigv(10 + i, cx - 40, 80, cy + 12, 2, s, "", &font_v, &font_s, C_WHITE, C_LABEL);
    }
}

/* =============== switch-off summary =============== */
void ui_bye(const ui_data_t *d) {
    const ride_t *r = ride_get();
    char a[24], b[24], s[64];
    lcd_clear(C_BG);
    memset(cache, 0, sizeof cache);
    if (r->dist_m < 100) { font_draw_box(0, 144, LCD_WIDTH, tr(S_BYE), &font_m, C_WHITE, C_BG, 2); return; }
    font_draw_box(0, 56 - font_m.ascent, LCD_WIDTH, tr(S_L_DONE), &font_m, C_LABEL, C_BG, 2);
    dec1(a, sizeof a, dist_unit(r->dist_m) / 100);
    int wv = font_width(a, &font_dec), wu = font_width(u_dist(), &font_m), x = (LCD_WIDTH - wv - 6 - wu) / 2;
    font_draw(x, 132 - font_dec.ascent, a, &font_dec, C_WHITE, C_BG);
    font_draw(x + wv + 6, 132 - font_m.ascent, u_dist(), &font_m, C_LABEL, C_BG);
    hms(a, sizeof a, r->moving_s);
    dec1(b, sizeof b, spd_unit(r->avg_x10));
    snprintf(s, sizeof s, "%s   ·   %s %s %s", a, tr(S_L_AVG), b, u_spd());
    font_draw_box(0, 172 - font_s.ascent, LCD_WIDTH, s, &font_s, C_WHITE, C_BG, 2);
    int32_t you = (int32_t)(r->rider_wh_x10 / 10), mot = r->wh_x10 / 10;
    if (r->has_rider && you > 0 && mot > 0) {
        int xm = 60 + 360 * you / (you + mot);
        ui_rrect(60, 198, 360, 22, 11, C_ORANGE);
        if (xm - 60 >= 22) ui_rrect(60, 198, xm - 60, 22, 11, C_RIDER);
        snprintf(s, sizeof s, "%s %ld Wh", tr(S_L_YOU), (long)you);
        font_draw(60, 246 - font_s.ascent, s, &font_s, C_RIDER, C_BG);
        snprintf(s, sizeof s, "%s %ld Wh", tr(S_L_MOTOR), (long)mot);
        font_draw(420 - font_width(s, &font_s), 246 - font_s.ascent, s, &font_s, C_ORANGE, C_BG);
    } else if (mot > 0) {
        snprintf(s, sizeof s, "%s %ld Wh", tr(S_L_ENERGY), (long)mot);
        font_draw_box(0, 232 - font_m.ascent, LCD_WIDTH, s, &font_m, C_ORANGE, C_BG, 2);
    }
    thousands(a, sizeof a, (uint32_t)dist_unit(d->odo_m) / 1000u);
    snprintf(s, sizeof s, "%s %s %s   ·   %s %u %%", tr(S_L_TOTAL), a, u_dist(), tr(S_L_BATT), d->batt_pct);
    font_draw_box(0, 298 - font_s.ascent, LCD_WIDTH, s, &font_s, C_LABEL, C_BG, 2);
}

/* =============== INFO =============== */
static uint8_t info_drawn;
void ui_info(const char *const *names, const char *const *vals, int n, int err_row) {
    if (!info_drawn) {
        lcd_clear(C_BG);
        memset(cache, 0, sizeof cache);
        icon_draw(20, 14, IC_INFO, C_CYAN, C_BG);
        font_draw(60, 38 - font_m.ascent, "INFO", &font_m, C_CYAN, C_BG);
        info_drawn = 1;
    }
    for (int i = 0; i < n && i < 8; i++) {
        int y = 82 + i * 32;
        if (changed(i, names[i])) font_draw_box(24, y - font_s.ascent, 180, names[i], &font_s, C_LABEL, C_BG, 0);
        if (changed(10 + i, vals[i])) font_draw_box(190, y - font_m.ascent, 266, vals[i], &font_m, i == err_row ? C_RED : C_WHITE, C_BG, 1);
    }
}

/* =============== frame =============== */
void ui_full_redraw(void) {
    lcd_clear(C_BG);
    memset(cache, 0, sizeof cache);
    info_drawn = 0;
    graph_dirty = 1;
    layout_key = 0;
    dots();
    if (screen == SCR_MAIN) main_static();
    else if (screen == SCR_POWER) power_static();
    else if (screen == SCR_RIDE) ride_static();
    else if (screen == SCR_BATT) batt_static();
    else motor_static();
}

void ui_update(const ui_data_t *d) {
    ld = *d;
    if (screen == SCR_MAIN) draw_main(d);
    else if (screen == SCR_POWER) draw_power(d);
    else if (screen == SCR_RIDE) draw_ride(d);
    else if (screen == SCR_BATT) draw_batt(d);
    else draw_motor(d);
}
