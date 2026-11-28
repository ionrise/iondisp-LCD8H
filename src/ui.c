/*
 * ui.c - screens (480x320 landscape), anti-aliased Roboto text and icons, Czech / English.
 *   SCR_MAIN : power / regen arc around the speed, rider power (inner arc), battery, assist,
 *              trip, range, consumption (the active fault replaces the bottom line, once, in red)
 *   SCR_TRIP : average / peak speed, cadence, rider power; ride time, energy, total distance
 *   SCR_LIVE : power history (motor up, regen down, rider line) and live controller values
 *   SCR_BATT : energy left, charge used, range per assist level, voltages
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
#define C_BATTFILL RGB565(24, 120, 40)
#define C_REGENBAR RGB565(20, 150, 45)
#define C_HINT     RGB565(110, 110, 110)

#define NF 40
static uint8_t screen;
static char cache[NF][28];               /* last text per field, redraw only on change */
static int16_t pwr_hist[60], rid_hist[60];
static uint8_t pwr_pos, graph_dirty;
static uint8_t layout_key;               /* which optional rows / tiles the screen was built with */

static int changed(int id, const char *key) {
    if (!strcmp(cache[id], key)) return 0;
    strncpy(cache[id], key, sizeof cache[id] - 1);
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
void ui_next_screen(void) { screen = (uint8_t)((screen + 1) % SCR_COUNT); ui_full_redraw(); }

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
static uint16_t col_cyan(int k, const void *c) { return k < ((const arc_ctx_t *)c)->lit ? C_CYAN : C_TRACK; }

static void main_static(void) {
    arc_ctx_t a = {0, 0};
    ring_draw(&RM, 0, RM.nseg, col_motor, &a);
    arc_lit = 0; arc_regen = 0; rid_lit = 0; rid_shown = 0;
    font_draw_box(190, 238 - font_s.ascent, 100, u_spd(), &font_s, C_LABEL, C_BG, 2);
    /* battery outline */
    ui_rrect(44, 39, 18, 9, 2, C_LABEL);
    ui_rrect(30, 46, 46, 138, 7, C_LABEL);
    ui_rrect(33, 49, 40, 132, 5, C_BG);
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

    /* battery: 5 cells + % */
    uint8_t pct = d->batt_pct;
    int lit = (pct + 19) / 20;
    uint16_t bc = pct > 50 ? C_GREEN : pct > 20 ? C_YELLOW : C_RED;
    snprintf(key, sizeof key, "%d%04x", lit, bc);
    if (changed(2, key))
        for (int i = 0; i < 5; i++)
            ui_rrect(36, 178 - (i + 1) * 22 - i * 4, 34, 22, 2, i < lit ? bc : C_TRACK);
    snprintf(s, sizeof s, "%u", pct);
    vu(3, 6, 94, 222, 2, s, "%", C_WHITE, C_LABEL);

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

/* =============== trip screen =============== */
static uint8_t trip_rows(void) {
    const ride_t *r = ride_get();
    return (uint8_t)(1 + (r->has_cadence ? 1 : 0) + (r->has_rider ? 1 : 0));
}

static void trip_static(void) {
    icon_draw(170, 28, IC_AVG, C_LABEL, C_BG);
    icon_draw(334, 28, IC_PEAK, C_LABEL, C_BG);
    const ride_t *r = ride_get();
    int y = 62;
    icon_draw(22, y, IC_GAUGE, C_LABEL, C_BG); y += 52;
    if (r->has_cadence) { icon_draw(22, y, IC_CRANK, C_CYAN, C_BG); y += 52; }
    if (r->has_rider) { icon_draw(22, y, IC_RIDER, C_RIDER, C_BG); y += 52; }
    y += 4;
    icon_draw(22, y, IC_CLOCK, C_LABEL, C_BG);
    icon_draw(262, y, IC_ENERGY, C_ORANGE, C_BG);
    icon_draw(20, y + 56, IC_TOTAL, C_LABEL, C_BG);
    layout_key = trip_rows();
}

static void trip_row(int id, int y, const char *a, const char *b, const char *u) {
    char k[28];
    snprintf(k, sizeof k, "%s|%s|%s", a, b, u);
    if (!changed(id, k)) return;
    int base = y + 30, top = base - font_v.ascent, bot = base - font_s.ascent + font_s.height;
    ui_vu(70, 130, top, bot, base, 1, a, "", &font_v, &font_s, C_WHITE, C_LABEL, 0);
    ui_vu(220, 144, top, bot, base, 1, b, "", &font_v, &font_s, C_WHITE, C_LABEL, 0);
    font_draw_box(376, base - font_s.ascent, 100, u, &font_s, C_LABEL, C_BG, 0);
}

static void draw_trip(const ui_data_t *d) {
    const ride_t *r = ride_get();
    char a[16], b[16];
    if (trip_rows() != layout_key) { ui_full_redraw(); return; }
    int y = 62;
    dec1(a, sizeof a, spd_unit(r->avg_x10)); dec1(b, sizeof b, spd_unit(r->max_x10));
    trip_row(0, y, a, b, u_spd()); y += 52;
    if (r->has_cadence) {
        snprintf(a, sizeof a, "%u", r->cad_avg); snprintf(b, sizeof b, "%u", r->cad_max);
        trip_row(1, y, a, b, "rpm"); y += 52;
    }
    if (r->has_rider) {
        snprintf(a, sizeof a, "%u", r->rider_avg_w); snprintf(b, sizeof b, "%u", r->rider_max_w);
        trip_row(2, y, a, b, "W"); y += 52;
    }
    y += 4;
    snprintf(a, sizeof a, "%lu:%02lu:%02lu", (unsigned long)(r->moving_s / 3600), (unsigned long)(r->moving_s / 60 % 60),
             (unsigned long)(r->moving_s % 60));
    vu(3, 64, 190, y + 30, 0, a, "", C_WHITE, C_LABEL);
    snprintf(a, sizeof a, "%ld", (long)(r->wh_x10 / 10));
    vu(4, 300, 176, y + 30, 0, a, "Wh", C_WHITE, C_LABEL);
    thousands(a, sizeof a, (uint32_t)dist_unit(d->odo_m) / 1000u);
    vu(5, 64, 300, y + 82, 0, a, u_dist(), C_LABEL, C_LABEL);
}

/* =============== live screen =============== */
enum { T_AMP, T_PHASE, T_CAD, T_TORQUE, T_RIDER, T_ASSIST, T_MTEMP, T_CTEMP, T_THROTTLE, T_N };
static uint8_t tiles[T_N], n_tiles;
static int g_top, g_h;

static uint8_t live_tiles(const ui_data_t *d, uint8_t *out) {
    uint8_t n = 0;
    if (d->batt_dA != INT16_MIN) out[n++] = T_AMP;
    if (d->phase_dA != INT16_MIN) out[n++] = T_PHASE;
    if (d->cadence != 255) out[n++] = T_CAD;
    if (d->torque_dnm >= 0) out[n++] = T_TORQUE;
    if (d->rider_w >= 0) out[n++] = T_RIDER;
    if (d->has_assist_used) out[n++] = T_ASSIST;
    if (d->motor_temp_c != -128) out[n++] = T_MTEMP;
    if (d->ctrl_temp_c != -128) out[n++] = T_CTEMP;
    if (d->throttle != 255) out[n++] = T_THROTTLE;
    return n;
}
static uint8_t tiles_key(const uint8_t *t, uint8_t n) { uint8_t k = n; for (uint8_t i = 0; i < n; i++) k = (uint8_t)(k * 3 + t[i]); return k; }

static void live_static(const ui_data_t *d) {
    n_tiles = live_tiles(d, tiles);
    layout_key = tiles_key(tiles, n_tiles);
    int rows = (n_tiles + 2) / 3;
    g_top = 26;
    g_h = (LCD_HEIGHT - 4 - rows * 64) - 8 - g_top;
    for (uint8_t i = 0; i < n_tiles; i++) {
        int x = 16 + (i % 3) * 158, y = LCD_HEIGHT - 4 - rows * 64 + (i / 3) * 64;
        switch (tiles[i]) {
        case T_AMP:      icon_draw(x, y + 8, IC_AMP, C_LABEL, C_BG); break;
        case T_PHASE:    icon_draw(x, y + 8, IC_SINE, C_CYAN, C_BG); break;
        case T_CAD:      icon_draw(x, y + 8, IC_CRANK, C_CYAN, C_BG); break;
        case T_TORQUE:   icon_draw(x, y + 8, IC_TORQUE, C_RIDER, C_BG); break;
        case T_RIDER:    icon_draw(x, y + 8, IC_RIDER, C_RIDER, C_BG); break;
        case T_THROTTLE: icon_draw(x, y + 8, IC_THROTTLE, C_LABEL, C_BG); break;
        case T_MTEMP: case T_CTEMP:
            font_draw(x + 28, y + 42 - font_s.ascent, tiles[i] == T_MTEMP ? "M" : (g_set.lang ? "C" : "ŘJ"), &font_s, C_LABEL, C_BG);
            break;
        default: break;
        }
    }
    graph_dirty = 1;
}

static void draw_graph(void) {
    static uint8_t col_bar[448], col_h[448], col_ry[448];
    static int8_t col_neg[448];
    if (!graph_dirty) return;
    graph_dirty = 0;
    const int gx = 16, gw = 448, gy = g_top, gh = g_h;
    int peak = 200, neg = 0;
    for (int i = 0; i < 60; i++) {
        if (pwr_hist[i] > peak) peak = pwr_hist[i];
        if (rid_hist[i] > peak) peak = rid_hist[i];
        if (pwr_hist[i] < -neg) neg = -pwr_hist[i];
    }
    int zero = neg ? gh * 76 / 100 : gh;                         /* regen gets the bottom quarter */
    int up = zero - 2, down = gh - zero - 2;
    for (int c = 0; c < gw; c++) {
        int i = c * 60 / gw, k = (pwr_pos + i) % 60;
        int x_in = c - i * gw / 60;
        col_bar[c] = (uint8_t)(x_in < gw / 60 - 1);
        int v = pwr_hist[k];
        if (v >= 0) { col_h[c] = (uint8_t)(v * up / peak); col_neg[c] = 0; }
        else { int h = -v * down / (neg ? neg : 1); col_h[c] = (uint8_t)(h > down ? down : h); col_neg[c] = 1; }
        /* rider power line, interpolated between the bar centres */
        int fx = c * 60 * 16 / gw - 8, i0 = fx < 0 ? 0 : fx >> 4, fr = fx < 0 ? 0 : fx & 15;
        int i1 = i0 + 1 > 59 ? 59 : i0 + 1;
        int r0 = rid_hist[(pwr_pos + i0) % 60], r1 = rid_hist[(pwr_pos + i1) % 60];
        col_ry[c] = (r0 < 0 || r1 < 0) ? 255 : (uint8_t)(zero - 1 - ((r0 * (16 - fr) + r1 * fr) / 16) * up / peak);
    }
    lcd_stream_begin(gx, gy, gw, gh);
    for (int y = 0; y < gh; y++) {
        uint16_t shade = 0;
        for (int c = 0; c < gw; c++) {
            uint16_t px = C_BG;
            int ry = col_ry[c];
            if (ry != 255 && (y == ry || y == ry + 1)) px = C_RIDER;
            else if (col_bar[c] && col_h[c]) {
                if (!col_neg[c] && y < zero && y >= zero - col_h[c]) {
                    int f = 256 - 180 * (y - (zero - col_h[c])) / (col_h[c] ? col_h[c] : 1);
                    shade = RGB565(255 * f / 256, 140 * f / 256, 0);
                    px = shade;
                } else if (col_neg[c] && y >= zero + 2 && y < zero + 2 + col_h[c]) px = C_REGENBAR;
            }
            lcd_stream_pixel(px);
        }
    }
    lcd_stream_end();
    char s[16];
    snprintf(s, sizeof s, "%d", peak);
    vu(39, 300, 160, gy - 2, 1, s, "W", C_LABEL, C_LABEL);
}

static void draw_live(const ui_data_t *d) {
    uint8_t t[T_N];
    uint8_t n = live_tiles(d, t);
    if (tiles_key(t, n) != layout_key) { ui_full_redraw(); return; }
    draw_graph();
    int rows = (n_tiles + 2) / 3;
    char s[16];
    for (uint8_t i = 0; i < n_tiles; i++) {
        int x = 16 + (i % 3) * 158 + 44, y = LCD_HEIGHT - 4 - rows * 64 + (i / 3) * 64 + 38;
        const char *u = "";
        uint16_t c = C_WHITE;
        switch (tiles[i]) {
        case T_AMP:    dec1(s, sizeof s, d->batt_dA); u = "A"; break;
        case T_PHASE:  dec1(s, sizeof s, d->phase_dA); u = "A"; break;
        case T_CAD:    snprintf(s, sizeof s, "%u", d->cadence); u = "rpm"; break;
        case T_TORQUE: dec1(s, sizeof s, d->torque_dnm); u = "Nm"; break;
        case T_RIDER:  snprintf(s, sizeof s, "%d", d->rider_w); u = "W"; break;
        case T_ASSIST: snprintf(s, sizeof s, "%u", (unsigned)(d->assist_used * 100u / 255u)); u = "%"; break;
        case T_THROTTLE: snprintf(s, sizeof s, "%u", d->throttle); u = "%"; break;
        case T_MTEMP: case T_CTEMP: {
            int tc = tiles[i] == T_MTEMP ? d->motor_temp_c : d->ctrl_temp_c;
            int warn = tiles[i] == T_MTEMP ? tc >= 90 : tc >= 70, hot = tiles[i] == T_MTEMP ? tc >= 60 : tc >= 50;
            uint16_t ic = warn ? C_RED : hot ? C_YELLOW : C_GREEN;
            char k[8]; snprintf(k, sizeof k, "%04x", ic);
            if (changed(20 + i, k)) icon_draw(x - 44 + 2, y - 38 + 6, IC_THERM, ic, C_BG);
            snprintf(s, sizeof s, "%d", tc); u = "°C"; x += (tiles[i] == T_CTEMP && !g_set.lang) ? 12 : 4;
            break;
        }
        default: s[0] = 0; break;
        }
        if (tiles[i] == T_ASSIST) {                              /* small ring: assist actually applied */
            static const ring_t RA0 = {0, 0, 13, 9, 270, 360, 36, 0};
            ring_t ra = RA0; ra.cx = (int16_t)(x - 44 + 14); ra.cy = (int16_t)(y - 38 + 22);
            int lit = d->assist_used * 36 / 255;
            char k[8]; snprintf(k, sizeof k, "%d", lit);
            if (changed(30 + i % 9, k)) { arc_ctx_t a = {lit, 0}; ring_draw(&ra, 0, 36, col_cyan, &a); }
        }
        vu(10 + i, x, 112, y, 0, s, u, c, C_LABEL);
    }
}

/* =============== battery screen =============== */
static void batt_static(void) {
    ui_rrect(20, 28, 420, 40, 10, C_LABEL);
    ui_rrect(23, 31, 414, 34, 8, C_BG);
    ui_rrect(442, 38, 8, 20, 2, C_LABEL);
    icon_draw(20, 270, IC_VOLT, C_LABEL, C_BG);
    icon_draw(330, 270, IC_BATT, C_LABEL, C_BG);
}

static void draw_batt(const ui_data_t *d) {
    const ride_t *r = ride_get();
    char s[24], v[16];
    int fw = 406 * d->batt_pct / 100;
    snprintf(s, sizeof s, "%d", fw);
    if (changed(0, s)) {
        if (fw > 4) ui_rrect(27, 35, fw, 26, 5, C_BATTFILL);
        lcd_fill_rect(27 + (fw > 4 ? fw : 0), 35, 406 - (fw > 4 ? fw : 0), 26, C_BG);
    }
    uint32_t wh = ride_rem_wh_x10() / 10;
    if (wh) { snprintf(s, sizeof s, "%lu", (unsigned long)wh); vu(1, 20, 200, 100, 0, s, "Wh", C_WHITE, C_LABEL); }
    else clear_field(1, 20, 74, 200, 32);
    dec1(s, sizeof s, (int32_t)(r->mah_used / 100));
    dec1(v, sizeof v, g_set.batt_ah_x10);
    char t[32]; snprintf(t, sizeof t, "%s / %s", s, v);
    vu(2, 240, 200, 100, 1, t, "Ah", C_WHITE, C_LABEL);

    /* range per assist level (the current level's range is on the main screen) */
    int n = g_set.pas_levels, pitch = n > 5 ? 158 / n : 30, maxkm = 1, known = 0;
    int16_t km[9];
    for (int i = 0; i < n; i++) { km[i] = ride_range_level((uint8_t)(i + 1)); if (km[i] > maxkm) maxkm = km[i]; if (km[i] >= 0) known++; }
    char key[40]; int kp = snprintf(key, sizeof key, "%d%d", d->assist, n);
    for (int i = 0; i < n && kp < 36; i++) kp += snprintf(key + kp, sizeof key - kp, ",%d", km[i]);
    if (changed(3, key)) {
        lcd_fill_rect(0, 106, LCD_WIDTH, 158, C_BG);
        if (known) icon_draw(440, 120, IC_ROAD, C_GREEN, C_BG);
        for (int i = 0; i < n; i++) {
            if (km[i] < 0) continue;
            int y = 108 + i * pitch, on = (i + 1) == d->assist && !d->walk;
            char num[4]; snprintf(num, sizeof num, "%d", i + 1);
            font_draw_box(20, y + pitch / 2 - font_s.height / 2 - 1, 22, num, &font_s, on ? C_CYAN : C_LABEL, C_BG, 2);
            int bw = 300 * km[i] / maxkm; if (bw < 6) bw = 6;
            ui_rrect(50, y + 4, bw, pitch - 10, 4, on ? C_CYAN : C_DIM2);
            if (!on) {
                snprintf(s, sizeof s, "%d", mph() ? km[i] * 621 / 1000 : km[i]);
                int bx = 58 + bw;
                int e = font_draw(bx, y + pitch / 2 - font_v.height / 2 + (pitch < 28 ? 2 : 0), s, pitch >= 28 ? &font_v : &font_s, C_LABEL, C_BG);
                font_draw(e + 4, y + pitch / 2 - font_s.height / 2 + 2, u_dist(), &font_s, C_LABEL, C_BG);
            }
        }
    }
    /* voltages */
    dec1(s, sizeof s, (int32_t)(d->vbat_mv / 100));
    vu(4, 58, 112, 298, 0, s, "V", C_WHITE, C_LABEL);
    if (r->vmin_mv) {
        if (changed(5, "i")) icon_draw(178, 270, IC_VMIN, C_LABEL, C_BG);
        dec1(s, sizeof s, (int32_t)(r->vmin_mv / 100));
        vu(6, 216, 110, 298, 0, s, "V", C_WHITE, C_LABEL);
    }
    if (g_set.cells) {
        dec2(s, sizeof s, (int32_t)(d->vbat_mv / g_set.cells / 10));
        vu(7, 370, 108, 298, 0, s, "V", C_WHITE, C_LABEL);
    }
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
    else if (screen == SCR_TRIP) trip_static();
    else if (screen == SCR_BATT) batt_static();
    else n_tiles = 255;                                  /* live: built on the first update */
}

void ui_update(const ui_data_t *d) {
    if (screen == SCR_MAIN) draw_main(d);
    else if (screen == SCR_TRIP) draw_trip(d);
    else if (screen == SCR_LIVE) {
        if (n_tiles == 255) live_static(d);
        draw_live(d);
    } else draw_batt(d);
}
