/*
 * menu.c - settings menu: one long Basic list, and an Advanced list. Czech / English.
 *
 *   BASIC    : PAS levels, speed limit, wheel, battery / phase / regen current, max phase current, throttle, legal mode,
 *              brightness, night brightness, units, language, auto off, battery cells, battery Ah,
 *              trip reset
 *   ADVANCED : controller info, protocol, level 1..n %, display battery calibration, every controller
 *              setting of the connected layout (IONRISE_PROTOCOL.md section 8), controller actions,
 *              error log, display reset, KT protocol parameters (when the KT protocol is used)
 *
 * Buttons: UP / DOWN       move to the previous / next line (the cursor stays in the middle)
 *          POWER click     select: run an action, or edit a value (UP / DOWN change it,
 *                          hold = 10 steps, POWER click = done; the line shows a yellow bar)
 *                          Speed limits, wheel size, battery Ah and walk speed are set digit by digit
 *                          on a screen of their own: lowest digit first, POWER = next digit.
 * Settings the connected controller / protocol does not have are not listed.
 *          UP + DOWN hold  switch between Basic and Advanced
 *          POWER hold      save and exit
 * Opened with UP + DOWN held during the first 7 s after power on (main.c).
 */
#include "menu.h"
#include "lcd.h"
#include "font.h"
#include "lang.h"
#include "board.h"
#include "buttons.h"
#include "settings.h"
#include "vbat.h"
#include "errlog.h"
#include "ionlink.h"
#include "ionproto.h"
#include "ui.h"
#include "system.h"
#include <stdio.h>
#include <string.h>

volatile uint8_t menu_trip_reset;
uint8_t g_torque_seen;          /* set by main.c when the controller reports a torque sensor */

enum { K_DISP, K_CTRL, K_ROLE, K_LEVEL, K_ACT, K_INFO, K_LOG };
enum { A_IMPORT, A_HALL, A_MOTOR, A_REBOOT, A_CLEAR, A_TRIP, A_DISP_RESET, A_CLEAR_LOG, A_HEADER, A_LOGHDR };
enum { V_NUM, V_UNITS, V_PROTO, V_AUTOOFF, V_LANG, V_DIGITS, V_DIG1 };   /* V_DIG1: digits, 1 decimal */

typedef struct { const char *name; void *ptr; uint8_t size; int32_t min, max, step; const char *unit; uint8_t view; } disp_t;

static const disp_t D[] = {
    /* 0 */ {"PAS LEVELS", &g_set.pas_levels,    1, 3, 9, 1, "", V_NUM},
    /* 1 */ {"BRIGHTNESS", &g_set.brightness,    1, 10, 100, 10, "%", V_NUM},
    /* 2 */ {"UNITS",      &g_set.units,         1, 0, 1, 1, "", V_UNITS},
    /* 3 */ {"AUTO OFF",   &g_set.auto_off_min,  1, 0, 30, 1, "min", V_AUTOOFF},
    /* 4 */ {"PROTOCOL",   &g_set.proto,         1, 0, 3, 1, "", V_PROTO},
    /* 5 */ {"BATT CELLS", &g_set.cells,         1, 7, 24, 1, "S", V_NUM},
    /* 6 */ {"VBAT CAL",   &g_set.vbat_cal,      4, 10000, 200000, 50, "", V_NUM},
    /* 7 */ {"SPEED LIM",  &g_set.max_speed,     1, 10, 73, 1, "km/h", V_DIGITS},   /* KT, Bafang */
    /* 8 */ {"WHEEL",      &g_set.wheel_circ_mm, 2, 500, 3000, 1, "mm", V_DIGITS},
    /* 9 */ {"KT WHEEL CD",&g_set.wheel_code,    1, 0, 31, 1, "", V_NUM},
    /*10 */ {"KT P1", &g_set.p1, 1, 0, 255, 1, "", V_NUM}, {"KT P2", &g_set.p2, 1, 0, 7, 1, "", V_NUM},
    /*12 */ {"KT P3", &g_set.p3, 1, 0, 1, 1, "", V_NUM},   {"KT P4", &g_set.p4, 1, 0, 1, 1, "", V_NUM},
    /*14 */ {"KT P5", &g_set.p5, 1, 0, 40, 1, "", V_NUM},
    /*15 */ {"KT C1", &g_set.c1, 1, 0, 7, 1, "", V_NUM},   {"KT C2", &g_set.c2, 1, 0, 7, 1, "", V_NUM},
    /*17 */ {"KT C4", &g_set.c4, 1, 0, 4, 1, "", V_NUM},   {"KT C5", &g_set.c5, 1, 0, 10, 1, "", V_NUM},
    /*19 */ {"KT C12", &g_set.c12, 1, 0, 7, 1, "", V_NUM}, {"KT C13", &g_set.c13, 1, 0, 5, 1, "", V_NUM},
    /*21 */ {"KT C14", &g_set.c14, 1, 1, 3, 1, "", V_NUM},
    /*22 */ {"NIGHT BRIGHT", &g_set.night_pct,   1, 10, 100, 10, "%", V_NUM},
    /*23 */ {"BATT AH",    &g_set.batt_ah_x10,   2, 10, 999, 1, "Ah", V_DIG1},
    /*24 */ {"LANGUAGE",   &g_set.lang,          1, 0, 1, 1, "", V_LANG},
    /*25 */ {"WALK SPEED", &g_set.walk_kmh_x10,  1, 5, 60, 1, "km/h", V_DIG1},
    /*26 */ {"TORQUE GAIN",&g_set.ts_gain,       2, 0, 500, 1, "mNm", V_NUM},
};
#define D_KT_FIRST 7
#define D_KT_LAST  21

static const char *const act_name[] = {"IMPORT CTRL", "HALL DETECT", "MOTOR DETECT", "CTRL REBOOT", "CLEAR ERRORS",
                                       "TRIP RESET", "DISPLAY RESET", "CLEAR LOG", "- CONTROLLER -", ""};
static const char *const role_name[] = {"", "SPEED LIM", "WHEEL", "BATT CUR", "PHASE CUR", "REGEN CUR",
                                        "THROTTLE", "LEGAL MODE", "WALK CUR", "PHASE TRIP"};

typedef struct { uint8_t kind, idx; } entry_t;
static entry_t E[170];
static uint8_t n_entries, sel, page_adv, ctrl_dirty, disp_dirty, editing, wait_release;
static uint8_t confirm_act;             /* ION_ACT_HALL_DETECT / MOTOR_DETECT waiting for confirmation */
static uint8_t prog_act;                /* the action running: progress screen */
static uint8_t prog_busy_seen, prog_imported;
static uint16_t prog_shown;
static uint32_t prog_t0;
/* digit editor */
static uint8_t dig_on, dig_n, dig_dec, dig_pos;
static int32_t dig_val, dig_min, dig_max;
static const char *dig_unit, *dig_title;
static uint16_t both_ms;
static char drawn[8][80];               /* what each row shows, redraw only on change */

#define ROWS   8
#define ROW_Y0 50
#define ROW_H  34

static void add(uint8_t k, uint8_t i) { if (n_entries < sizeof E / sizeof E[0]) { E[n_entries].kind = k; E[n_entries].idx = i; n_entries++; } }
static uint8_t skip(const entry_t *e) {
    return e->kind == K_INFO || e->kind == K_LOG || (e->kind == K_ACT && (e->idx == A_HEADER || e->idx == A_LOGHDR));
}

static const ion_desc_t *role_desc(uint8_t role) {
    const ion_layout_t *L = ionlink_layout();
    for (uint8_t i = 0; L && i < L->count; i++) if (L->items[i].role == role) return &L->items[i];
    return 0;
}

static void build(void) {
    n_entries = 0;
    if (!page_adv) {
        add(K_DISP, 0);
        for (uint8_t r = ROLE_SPEED_LIMIT; r <= ROLE_ABS_CURRENT; r++) if (role_desc(r)) add(K_ROLE, r);
        if (g_set.proto == PROTO_KT || g_set.proto == PROTO_BAFANG) { add(K_DISP, 7); add(K_DISP, 8); }
        add(K_DISP, 25);
        add(K_DISP, 1);
        add(K_DISP, 22);
        add(K_DISP, 2);
        add(K_DISP, 24);
        add(K_DISP, 3);
        add(K_DISP, 5);
        add(K_DISP, 23);
        add(K_ACT, A_TRIP);
        return;
    }
    add(K_INFO, 0);
    add(K_INFO, 1);
    add(K_INFO, 2);
    add(K_DISP, 4);
    for (uint8_t i = 0; i < g_set.pas_levels && i < 9; i++) add(K_LEVEL, i);
    add(K_DISP, 6);
    if (g_torque_seen) add(K_DISP, 26);
    const ion_layout_t *L = g_set.proto == PROTO_KT || g_set.proto == PROTO_BAFANG ? 0 : ionlink_layout();
    if (L) {
        add(K_ACT, A_HEADER);
        for (uint8_t i = 0; i < L->count; i++) add(K_CTRL, i);
        add(K_ACT, A_IMPORT);
        if (ionlink_caps() & ION_CAP_HALL_DETECT) add(K_ACT, A_HALL);
        if (ionlink_caps() & ION_CAP_MOTOR_DETECT) add(K_ACT, A_MOTOR);
        add(K_ACT, A_CLEAR);
        add(K_ACT, A_REBOOT);
    }
    if (g_set.proto == PROTO_KT) for (uint8_t i = D_KT_FIRST + 2; i <= D_KT_LAST; i++) add(K_DISP, i);
    add(K_ACT, A_LOGHDR);
    if (errlog_count()) for (uint8_t i = 0; i < errlog_count(); i++) add(K_LOG, i);
    else add(K_LOG, 255);
    add(K_ACT, A_CLEAR_LOG);
    add(K_ACT, A_DISP_RESET);
}

static int32_t disp_get(const disp_t *d) {
    return d->size == 1 ? *(uint8_t *)d->ptr : d->size == 2 ? *(uint16_t *)d->ptr : (int32_t)*(uint32_t *)d->ptr;
}
static void disp_put(const disp_t *d, int32_t v) {
    if (v < d->min) v = d->max; else if (v > d->max) v = d->min;     /* wrap */
    if (d->size == 1) *(uint8_t *)d->ptr = (uint8_t)v;
    else if (d->size == 2) *(uint16_t *)d->ptr = (uint16_t)v;
    else *(uint32_t *)d->ptr = (uint32_t)v;
}

static void info_text(uint8_t i, char *name, char *val) {
    static const char *const src[] = {"DEFAULTS", "CTRL FLASH", "REJECTED", "DISPLAY"};
    uint8_t st = ionlink_state();
    switch (i) {
    case 0:
        strcpy(name, tr_name("CONTROLLER"));
        if (!ionlink_ever_linked()) strcpy(val, "-");
        else snprintf(val, 24, "%s %u.%u", ionlink_family() == ION_FW_EBICS_LISHUI ? "Lishui" :
                      ionlink_family() == ION_FW_EBICS_KUNTENG ? "KT" : "?",
                      ionlink_fw_version() >> 8, ionlink_fw_version() & 0xFF);
        break;
    case 1:
        strcpy(name, tr_name("LINK"));
        strcpy(val, tr_name(st == IL_OFF ? "KT PROTOCOL" : st == IL_HELLO ? "SEARCHING" : st == IL_RUN ? "OK" : "SYNC"));
        break;
    default:
        strcpy(name, tr_name("SETTINGS"));
        strcpy(val, ionlink_ever_linked() && ionlink_source() < 4 ? tr_name(src[ionlink_source()]) : "-");
        break;
    }
}

static void line_text(const entry_t *e, char *name, char *val) {
    name[0] = val[0] = 0;
    switch (e->kind) {
    case K_DISP: {
        const disp_t *d = &D[e->idx];
        int32_t v = disp_get(d);
        strcpy(name, tr_name(d->name));
        if (d->view == V_UNITS) strcpy(val, v ? "mph" : "km/h");
        else if (d->view == V_PROTO) strcpy(val, v == 0 ? tr(S_AUTO) : v == 1 ? "IONRISE" : v == 2 ? "KT" : "BAFANG");
        else if (d->view == V_DIG1) {
            snprintf(val, 24, "%ld%c%ld %s", (long)(v / 10), g_set.lang ? '.' : ',', (long)(v % 10), d->unit);
        }
        else if (d->view == V_AUTOOFF && v == 0) strcpy(val, tr(S_NEVER));
        else if (d->view == V_LANG) strcpy(val, v ? "English" : "Čeština");
        else snprintf(val, 24, "%ld %s", (long)v, d->unit);
        break;
    }
    case K_LEVEL:
        snprintf(name, 32, "%s %u", tr_name("LEVEL"), e->idx + 1);
        snprintf(val, 24, "%u %%", g_set.level_pct[e->idx]);
        break;
    case K_ROLE: case K_CTRL: {
        const ion_desc_t *d = e->kind == K_ROLE ? role_desc(e->idx) : &ionlink_layout()->items[e->idx];
        if (!d) { strcpy(name, tr_name(role_name[e->idx])); strcpy(val, "--"); break; }
        snprintf(name, 32, "%s%s", tr_name(d->name), (d->flags & DF_REBOOT) ? " *" : "");
        int32_t v = ion_desc_get(d, g_profile.data);
        if (d->type == DT_FLAG32 || d->type == DT_FLAG8) strcpy(val, tr(v ? S_ON : S_OFF));
        else if ((d->flags & DF_UNSET0) && v == 0) {
            int32_t own = ionlink_abs_owner_ma();
            if (own > 0)
                snprintf(val, 24, "%s %ld.%ld A", tr_name("UNSET"), (long)(own / 1000), (long)((own / 100) % 10));
            else strcpy(val, tr_name("UNSET"));
            if (!g_set.lang) for (char *c = val; *c; c++) if (*c == '.') *c = ',';
        }
        else {
            ion_desc_format(d, v, val, 24);
            if (!g_set.lang) for (char *c = val; *c; c++) if (*c == '.') *c = ',';   /* Czech decimal comma */
        }
        break;
    }
    case K_ACT:
        strcpy(name, e->idx == A_LOGHDR ? tr(S_ERRLOG) : tr_name(act_name[e->idx]));
        break;
    case K_INFO:
        info_text(e->idx, name, val);
        break;
    case K_LOG:
        if (e->idx == 255) { strcpy(name, tr(S_NO_ERRORS)); break; }
        { uint8_t c; uint32_t odo; errlog_get(e->idx, &c, &odo);
          snprintf(name, 32, "E%02X", c);
          snprintf(val, 24, "%lu.%lu km", (unsigned long)(odo / 1000), (unsigned long)(odo / 100 % 10)); }
        break;
    }
}

static void draw(void) {
    char name[32], val[24], key[80];
    int top = (int)sel - ROWS / 2;                    /* cursor moves to the middle, then the list scrolls */
    if (top > (int)n_entries - ROWS) top = (int)n_entries - ROWS;
    if (top < 0) top = 0;
    for (int r = 0; r < ROWS; r++) {
        unsigned i = (unsigned)(top + r);
        uint16_t fg = C_WHITE, vfg = C_WHITE, bg = C_BLACK;
        name[0] = val[0] = 0;
        if (i < n_entries) {
            line_text(&E[i], name, val);
            if (E[i].kind == K_ACT) fg = C_CYAN;
            if (skip(&E[i])) fg = vfg = RGB565(140, 140, 140);
            if (E[i].kind == K_LOG && E[i].idx != 255) fg = C_RED;
            if (i == sel) { fg = vfg = editing ? C_BLACK : C_YELLOW; bg = editing ? C_YELLOW : RGB565(30, 30, 30); }
        }
        snprintf(key, sizeof key, "%u%u%s|%s", i == sel, editing, name, val);
        if (!strcmp(drawn[r], key)) continue;           /* unchanged row */
        strncpy(drawn[r], key, sizeof drawn[r] - 1);
        int y = ROW_Y0 + r * ROW_H;
        lcd_fill_rect(0, y, 10, font_m.height, bg);
        font_draw_box(10, y, 300, name, &font_m, fg, bg, 0);
        font_draw_box(310, y, 162, val, &font_m, vfg, bg, 1);
        lcd_fill_rect(472, y, 8, font_m.height, bg);
    }
    char hdr[96];
    uint32_t mv = vbat_mv();
    if (ionlink_abs_range())
        snprintf(hdr, sizeof hdr, "%s   %s", tr(page_adv ? S_ADVANCED : S_SETTINGS), tr_name("TRIP RANGE"));
    else
        snprintf(hdr, sizeof hdr, "%s   %lu%c%lu V   %u/%u", tr(page_adv ? S_ADVANCED : S_SETTINGS),
                 (unsigned long)(mv / 1000), g_set.lang ? '.' : ',', (unsigned long)((mv / 100) % 10), sel + 1, n_entries);
    font_draw_box(10, 8, 460, hdr, &font_m, ionlink_abs_range() ? C_YELLOW : C_CYAN, C_BLACK, 0);
}

static void first_selectable(void) { sel = 0; while (sel < n_entries - 1 && skip(&E[sel])) sel++; }

static void enter_page(uint8_t adv) {
    page_adv = adv;
    editing = 0;
    build();
    first_selectable();
    lcd_clear(C_BLACK);
    memset(drawn, 0, sizeof drawn);
    lcd_fill_rect(0, 44, LCD_WIDTH, 2, RGB565(40, 40, 40));
    draw();
}

void menu_enter(void) {
    ctrl_dirty = disp_dirty = 0;
    wait_release = 1;          /* the UP + DOWN that opened the menu must be released first */
    both_ms = 0;
    enter_page(0);
}

static void save_all(void) {
    if (disp_dirty) settings_save();
    if (ctrl_dirty) ionlink_profile_changed();
}

static void change(int dir, uint8_t big) {
    entry_t *e = &E[sel];
    int mult = big ? 10 : 1;
    switch (e->kind) {
    case K_DISP: {
        const disp_t *d = &D[e->idx];
        disp_put(d, disp_get(d) + dir * d->step * mult);
        disp_dirty = 1;
        if (d->ptr == &g_set.brightness || d->ptr == &g_set.night_pct)
            board_backlight(d->ptr == &g_set.night_pct ? g_set.night_pct : g_set.brightness);   /* preview */
        if (d->ptr == &g_set.pas_levels) settings_default_levels();
        if (d->ptr == &g_set.lang) { memset(drawn, 0, sizeof drawn); }
        if ((d->ptr == &g_set.proto || d->ptr == &g_set.pas_levels) && page_adv) {
            uint8_t s = sel; build(); sel = s < n_entries ? s : 0; memset(drawn, 0, sizeof drawn);
        }
        break;
    }
    case K_LEVEL: {
        int v = g_set.level_pct[e->idx] + dir * mult;
        g_set.level_pct[e->idx] = (uint8_t)(v < 0 ? 0 : v > 100 ? 100 : v);
        disp_dirty = 1;
        break;
    }
    case K_ROLE: case K_CTRL: {
        const ion_desc_t *d = e->kind == K_ROLE ? role_desc(e->idx) : &ionlink_layout()->items[e->idx];
        if (!d) break;
        if (d->flags & DF_UNSET0) {
            int32_t v = ion_desc_get(d, g_profile.data);
            int32_t mx = d->max, mn = d->min, own = ionlink_abs_owner_ma();
            const ion_desc_t *ph = role_desc(ROLE_PHASE_CURRENT);
            if (mn < 50) mn = 50;                                /* owner range starts at 5.0 A */
            if (ph) {
                int32_t p = ion_desc_get(ph, g_profile.data);    /* trip must stay at or above phase current */
                if (p > mn) mn = p;
            }
            if (own > 0 && own / 100 < mx) mx = own / 100;       /* display may only lower the owner trip */
            if (mx < mn) mx = mn;
            if (dir > 0) {
                v = (v <= 0) ? mn : v + d->step * mult;
                if (v > mx) v = mx;
            } else {
                if (v <= mn) v = 0;                              /* back to unset / owner default */
                else {
                    v -= d->step * mult;
                    if (v < mn) v = mn;
                }
            }
            ion_desc_set(d, g_profile.data, v);
        } else {
            ion_desc_set(d, g_profile.data, ion_desc_get(d, g_profile.data) + dir * d->step * mult);
        }
        ctrl_dirty = 1;
        break;
    }
    default:
        break;
    }
}

/* ---------------- full-screen editors ---------------- */
#define C_LBL  RGB565(150, 150, 150)
#define C_BOX  RGB565(55, 55, 55)
#define C_BOXI RGB565(0, 40, 55)

static void list_redraw(void) {
    lcd_clear(C_BLACK);
    memset(drawn, 0, sizeof drawn);
    lcd_fill_rect(0, 44, LCD_WIDTH, 2, RGB565(40, 40, 40));
    draw();
}

static void tri(int cx, int y, int up, uint16_t c) {            /* 24 x 14 arrow */
    for (int i = 0; i < 14; i++) {
        int w = up ? (i * 12 / 13) : ((13 - i) * 12 / 13);
        lcd_fill_rect(cx - w, y + i, 2 * w + 1, 1, c);
    }
}

static void keys_hint(int y, int last) {
    icon_draw(20, y, IC_KEY_UP, C_LBL, C_BLACK); icon_draw(54, y, IC_KEY_DN, C_LBL, C_BLACK);
    font_draw_box(90, y + 22 - font_s.ascent, 80, tr(S_CHANGE), &font_s, C_LBL, C_BLACK, 0);
    icon_draw(176, y, IC_KEY_PW, C_LBL, C_BLACK);
    font_draw_box(212, y + 22 - font_s.ascent, 128, tr(last ? S_DONE : S_NEXT_DIGIT), &font_s, C_LBL, C_BLACK, 0);
    icon_draw(342, y, IC_KEY_PW, C_LBL, C_BLACK);
    font_draw_box(378, y + 22 - font_s.ascent, 100, tr(S_HOLD_SAVE), &font_s, C_LBL, C_BLACK, 0);
}

static int32_t pow10i(int n) { int32_t p = 1; while (n-- > 0) p *= 10; return p; }
static int dig_get(int pos) { return (int)(dig_val / pow10i(pos) % 10); }

static void dig_draw(int full) {
    if (full) {
        lcd_clear(C_BLACK);
        font_draw_box(0, 40 - font_m.ascent, LCD_WIDTH, tr_name(dig_title), &font_m, C_LBL, C_BLACK, 2);
    }
    const int bw = 82, gap = 14, dp = dig_dec ? 18 : 0;
    int tot = dig_n * bw + (dig_n - 1) * gap + dp, x = 240 - tot / 2 - 30;
    char ch[3];
    for (int i = dig_n - 1; i >= 0; i--) {                     /* left = highest digit */
        int on = i == dig_pos;
        ui_rrect(x, 82, bw, 120, 12, on ? C_CYAN : C_BOX);
        ui_rrect(x + 3, 85, bw - 6, 114, 10, on ? C_BOXI : C_BLACK);
        ch[0] = (char)('0' + dig_get(i)); ch[1] = 0;
        int cw = font_width(ch, &font_sp3);
        font_draw(x + (bw - cw) / 2, 107, ch, &font_sp3, on ? C_WHITE : C_LBL, on ? C_BOXI : C_BLACK);
        lcd_fill_rect(x + bw / 2 - 13, 60, 27, 14, C_BLACK);
        lcd_fill_rect(x + bw / 2 - 13, 212, 27, 14, C_BLACK);
        if (on) { tri(x + bw / 2, 60, 1, C_CYAN); tri(x + bw / 2, 212, 0, C_CYAN); }
        x += bw + gap;
        if (dig_dec && i == dig_dec) {
            ch[0] = g_set.lang ? '.' : ','; ch[1] = 0;
            font_draw(x - 6, 177 - font_dec.ascent, ch, &font_dec, C_WHITE, C_BLACK);
            x += dp;
        }
    }
    if (full) font_draw(x + 6, 176 - font_m.ascent, dig_unit, &font_m, C_LBL, C_BLACK);
    /* which digit: dots + name */
    static const uint8_t names[] = {S_D_UNITS, S_D_TENS, S_D_HUNDREDS, S_D_THOUSANDS};
    for (int i = 0; i < dig_n; i++) {
        int cx = 240 - (dig_n - 1) * 22 + (dig_n - 1 - i) * 44;
        lcd_fill_rect(cx - 4, 244, 9, 9, C_BLACK);
        icon_draw(cx - (i == dig_pos ? 3 : 2), 248 - (i == dig_pos ? 3 : 2), i == dig_pos ? IC_DOT_ON : IC_DOT,
                  i == dig_pos ? C_CYAN : C_BOX, C_BLACK);
    }
    int nm = dig_pos - dig_dec;
    font_draw_box(100, 272 - font_s.ascent, 280, tr(nm < 0 ? S_D_TENTHS : names[nm > 3 ? 3 : nm]), &font_s, C_CYAN, C_BLACK, 2);
    keys_hint(286, dig_pos == dig_n - 1);
}

static int digits_of(int32_t v) { int n = 1; while (v >= 10) { v /= 10; n++; } return n; }

/* open the digit editor for the selected entry (returns 0 if it isn't a digit setting) */
static int dig_start(void) {
    entry_t *e = &E[sel];
    if (e->kind == K_DISP && (D[e->idx].view == V_DIGITS || D[e->idx].view == V_DIG1)) {
        const disp_t *d = &D[e->idx];
        dig_val = disp_get(d); dig_min = d->min; dig_max = d->max;
        dig_dec = d->view == V_DIG1; dig_unit = d->unit;
        dig_title = d->ptr == &g_set.batt_ah_x10 ? "BATTERY CAP" : d->ptr == &g_set.max_speed ? "SPEED LIMIT" :
                    d->ptr == &g_set.wheel_circ_mm ? "WHEEL CIRC" : d->name;
    } else if (e->kind == K_ROLE && (e->idx == ROLE_SPEED_LIMIT || e->idx == ROLE_WHEEL_MM)) {
        const ion_desc_t *d = role_desc(e->idx);
        if (!d || d->dec) return 0;
        dig_val = ion_desc_get(d, g_profile.data); dig_min = d->min; dig_max = d->max;
        dig_dec = 0; dig_unit = d->unit;
        dig_title = e->idx == ROLE_SPEED_LIMIT ? "SPEED LIMIT" : "WHEEL CIRC";
    } else return 0;
    if (dig_val < 0) dig_val = 0;
    dig_n = (uint8_t)digits_of(dig_max);
    dig_pos = 0;
    dig_on = 1;
    dig_draw(1);
    return 1;
}

static void dig_apply(void) {
    int32_t v = dig_val < dig_min ? dig_min : dig_val > dig_max ? dig_max : dig_val;
    entry_t *e = &E[sel];
    if (e->kind == K_DISP) { disp_put(&D[e->idx], v); disp_dirty = 1; }
    else { const ion_desc_t *d = role_desc(e->idx); if (d) { ion_desc_set(d, g_profile.data, v); ctrl_dirty = 1; } }
    dig_on = 0;
}

static void dig_change(int dir) {
    int32_t p = pow10i(dig_pos), cur = dig_get(dig_pos), base = dig_val - cur * p;
    int d = (int)cur;
    for (int t = 0; t < 10; t++) {                              /* next digit that keeps the value <= max */
        d = (d + dir + 10) % 10;
        if (base + d * p <= dig_max) break;
    }
    dig_val = base + d * p;
    dig_draw(0);
}

static void hall_draw(void) {
    uint8_t motor = confirm_act == ION_ACT_MOTOR_DETECT;
    lcd_clear(C_BLACK);
    icon_draw(26, 18, IC_WARN_BIG, C_YELLOW, C_BLACK);
    font_draw(84, 56 - font_m.ascent, tr(motor ? S_MOTOR_TITLE : S_HALL_TITLE), &font_m, C_YELLOW, C_BLACK);
    icon_draw(20, 78, IC_BIKE, C_LBL, C_BLACK);
    font_draw(296, 120 - font_m.ascent, tr(S_HALL_1), &font_m, C_WHITE, C_BLACK);
    font_draw(296, 150 - font_m.ascent, tr(S_HALL_2), &font_m, C_WHITE, C_BLACK);
    font_draw(296, 180 - font_m.ascent, tr(S_HALL_3), &font_m, C_WHITE, C_BLACK);
    font_draw(296, 212 - font_s.ascent, tr(motor ? S_MOTOR_4 : S_HALL_4), &font_s, C_LBL, C_BLACK);
    font_draw(296, 238 - font_s.ascent, tr(S_BRAKE_ABORT), &font_s, C_LBL, C_BLACK);
    icon_draw(20, 272, IC_KEY_PW, C_GREEN, C_BLACK);
    font_draw(58, 292 - font_s.ascent, tr(S_START), &font_s, C_GREEN, C_BLACK);
    icon_draw(186, 272, IC_KEY_DN, C_LBL, C_BLACK);
    font_draw(224, 292 - font_s.ascent, tr(S_BACK), &font_s, C_LBL, C_BLACK);
}

/* progress of a hall / motor detect: bar from the telemetry while the controller is BUSY, then the result.
 * After a motor detect the controller uses the measured observer values; the next sync copies its block into the
 * profile, so the display keeps them (and pushes them again after a controller reset). */
static void prog_draw(uint8_t v, uint8_t busy) {
    lcd_clear(C_BLACK);
    uint8_t motor = prog_act == ION_ACT_MOTOR_DETECT;
    font_draw(24, 56 - font_m.ascent, tr(motor ? S_MOTOR_TITLE : S_HALL_TITLE), &font_m, C_WHITE, C_BLACK);
    if (busy) {
        char s[8];
        snprintf(s, sizeof s, "%u %%", v);
        font_draw_box(0, 150 - font_v.ascent, LCD_WIDTH, s, &font_v, C_CYAN, C_BLACK, 2);
        ui_rrect(40, 176, 400, 22, 6, C_DIM);
        if (v) ui_rrect(40, 176, 4 * (v > 100 ? 100 : v), 22, 6, C_CYAN);
        font_draw_box(0, 240 - font_s.ascent, LCD_WIDTH, tr(S_RUNNING), &font_s, C_LBL, C_BLACK, 2);
        font_draw_box(0, 292 - font_s.ascent, LCD_WIDTH, tr(S_BRAKE_ABORT), &font_s, C_LBL, C_BLACK, 2);
        return;
    }
    int ok = v == ION_PROG_OK;
    const char *t = v == 0xEF ? tr(S_NO_ANSWER) : ok ? tr(S_DONE) : tr(S_FAILED);
    font_draw_box(0, 165 - font_m.ascent, LCD_WIDTH, t, &font_m, ok ? C_GREEN : C_RED, C_BLACK, 2);
    font_draw_box(0, 292 - font_s.ascent, LCD_WIDTH, tr(S_ANY_KEY), &font_s, C_LBL, C_BLACK, 2);
}

static uint8_t prog_handle(void) {
    const ion_telem_t *t = ionlink_telem();
    uint8_t busy = (t->status & ION_ST_BUSY) != 0, v;
    if (busy) prog_busy_seen = 1;
    if (busy) v = t->progress > 100 ? 100 : t->progress;
    else if (prog_busy_seen) v = t->progress == ION_PROG_FAILED ? ION_PROG_FAILED : ION_PROG_OK;  /* old controller: 0 = done */
    else if (millis() - prog_t0 > 3000) v = 0xEF;          /* never started */
    else v = 0, busy = 1;                                 /* waiting for the first BUSY telemetry */
    if (!busy && v == ION_PROG_OK && prog_act == ION_ACT_MOTOR_DETECT && !prog_imported) {
        prog_imported = 1;
        ionlink_import();
    }
    uint16_t key = (uint16_t)(busy << 8 | v);
    if (key != prog_shown) { prog_shown = key; prog_draw(v, busy); }
    uint8_t ep = buttons_event(BTN_POWER), eu = buttons_event(BTN_UP), ed = buttons_event(BTN_DOWN);
    if (!busy && (ep || eu || ed)) { prog_act = 0; list_redraw(); }
    return 1;
}

#ifdef UISIM
void menu_sim_detect(uint8_t act, uint8_t stage) {
    if (stage == 0) { confirm_act = act; hall_draw(); confirm_act = 0; return; }
    prog_act = act;
    prog_draw(stage == 1 ? 40 : stage == 2 ? ION_PROG_OK : ION_PROG_FAILED, stage == 1);
    prog_act = 0;
}
#endif

static void run_action(uint8_t a) {
    switch (a) {
    case A_IMPORT:     ionlink_import(); break;
    case A_HALL:       confirm_act = ION_ACT_HALL_DETECT; hall_draw(); break;   /* wheel must be lifted: confirm first */
    case A_MOTOR:      confirm_act = ION_ACT_MOTOR_DETECT; hall_draw(); break;
    case A_CLEAR:      ionlink_action(ION_ACT_CLEAR_ERRORS); break;
    case A_REBOOT:     ionlink_action(ION_ACT_REBOOT); break;
    case A_TRIP:       menu_trip_reset = 1; break;
    case A_CLEAR_LOG:  errlog_clear(); { uint8_t s = sel; build(); sel = s < n_entries ? s : 0; memset(drawn, 0, sizeof drawn); } break;
    case A_DISP_RESET: settings_reset_display(); disp_dirty = 1; board_backlight(g_set.brightness);
                       enter_page(page_adv); break;
    }
}

static void move(int dir) {
    do sel = (uint8_t)((sel + n_entries + dir) % n_entries);
    while (skip(&E[sel]));
}

uint8_t menu_handle(uint32_t dt) {
    int up = buttons_held(BTN_UP), dn = buttons_held(BTN_DOWN);

    if (prog_act) return prog_handle();
    if (confirm_act) {
        uint8_t ep = buttons_event(BTN_POWER), ed = buttons_event(BTN_DOWN);
        (void)buttons_event(BTN_UP);
        if (ep == EV_CLICK) {
            ionlink_action(confirm_act);
            prog_act = confirm_act; prog_t0 = millis(); prog_busy_seen = 0; prog_shown = 0xFFFF; prog_imported = 0;
            confirm_act = 0;
            lcd_clear(C_BLACK);
        }
        else if (ed == EV_CLICK || ep == EV_LONG) { confirm_act = 0; list_redraw(); }
        return 1;
    }
    if (dig_on) {
        uint8_t ep = buttons_event(BTN_POWER), eu = buttons_event(BTN_UP), ed = buttons_event(BTN_DOWN);
        if (ep == EV_LONG) { dig_apply(); save_all(); return 0; }
        if (eu) dig_change(+1);
        if (ed) dig_change(-1);
        if (ep == EV_CLICK) {
            if (++dig_pos >= dig_n) { dig_apply(); list_redraw(); }
            else dig_draw(0);
        }
        return 1;
    }

    /* UP + DOWN held: switch Basic <-> Advanced (not while editing) */
    if (wait_release) {
        if (!up && !dn) wait_release = 0;
        (void)buttons_event(BTN_UP); (void)buttons_event(BTN_DOWN);
    } else if (up && dn && !editing) {
        (void)buttons_event(BTN_UP); (void)buttons_event(BTN_DOWN);
        both_ms = (uint16_t)(both_ms + dt);
        if (both_ms >= 1200) { both_ms = 0; wait_release = 1; enter_page(!page_adv); }
        return 1;
    } else {
        both_ms = 0;
    }

    uint8_t ep = buttons_event(BTN_POWER), eu = buttons_event(BTN_UP), ed = buttons_event(BTN_DOWN);
    if (ep == EV_LONG) { save_all(); return 0; }
    if (editing) {
        if (eu) change(+1, eu == EV_LONG);
        if (ed) change(-1, ed == EV_LONG);
        if (ep == EV_CLICK) {
            editing = 0;
            if (E[sel].kind == K_DISP && D[E[sel].idx].ptr == &g_set.night_pct) board_backlight(g_set.brightness);
        }
    } else {
        if (eu == EV_CLICK) move(-1);              /* UP = previous line */
        if (ed == EV_CLICK) move(+1);              /* DOWN = next line */
        if (ep == EV_CLICK) {
            if (E[sel].kind == K_ACT) run_action(E[sel].idx);
            else if (dig_start()) {}
            else if (E[sel].kind != K_ROLE || role_desc(E[sel].idx)) editing = 1;
        }
    }
    if (!confirm_act && !prog_act && !dig_on) {
        static uint8_t range_drawn;
        if (ionlink_abs_range()) {
            if (!range_drawn) { memset(drawn, 0, sizeof drawn); range_drawn = 1; }
        } else range_drawn = 0;
        draw();
    }
    return 1;
}
