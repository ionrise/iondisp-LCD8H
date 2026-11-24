/*
 * menu.c - settings menu: one long Basic list, and an Advanced list. Czech / English.
 *
 *   BASIC    : PAS levels, speed limit, wheel, battery / phase / regen current, throttle, legal mode,
 *              brightness, night brightness, units, language, auto off, battery cells, battery Ah,
 *              trip reset
 *   ADVANCED : controller info, protocol, level 1..n %, display battery calibration, every controller
 *              setting of the connected layout (IONRISE_PROTOCOL.md section 8), controller actions,
 *              error log, display reset, KT protocol parameters (when the KT protocol is used)
 *
 * Buttons: UP / DOWN       move to the previous / next line (the cursor stays in the middle)
 *          POWER click     select: run an action, or edit a value (UP / DOWN change it,
 *                          hold = 10 steps, POWER click = done; the line shows a yellow bar)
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
#include <stdio.h>
#include <string.h>

volatile uint8_t menu_trip_reset;

enum { K_DISP, K_CTRL, K_ROLE, K_LEVEL, K_ACT, K_INFO, K_LOG };
enum { A_IMPORT, A_HALL, A_REBOOT, A_CLEAR, A_TRIP, A_DISP_RESET, A_CLEAR_LOG, A_HEADER, A_LOGHDR };
enum { V_NUM, V_UNITS, V_PROTO, V_AUTOOFF, V_LANG };

typedef struct { const char *name; void *ptr; uint8_t size; int32_t min, max, step; const char *unit; uint8_t view; } disp_t;

static const disp_t D[] = {
    /* 0 */ {"PAS LEVELS", &g_set.pas_levels,    1, 3, 9, 1, "", V_NUM},
    /* 1 */ {"BRIGHTNESS", &g_set.brightness,    1, 10, 100, 10, "%", V_NUM},
    /* 2 */ {"UNITS",      &g_set.units,         1, 0, 1, 1, "", V_UNITS},
    /* 3 */ {"AUTO OFF",   &g_set.auto_off_min,  1, 0, 30, 1, "min", V_AUTOOFF},
    /* 4 */ {"PROTOCOL",   &g_set.proto,         1, 0, 2, 1, "", V_PROTO},
    /* 5 */ {"BATT CELLS", &g_set.cells,         1, 7, 24, 1, "S", V_NUM},
    /* 6 */ {"VBAT CAL",   &g_set.vbat_cal,      4, 10000, 200000, 50, "", V_NUM},
    /* 7 */ {"KT MAX KMH", &g_set.max_speed,     1, 10, 60, 1, "km/h", V_NUM},
    /* 8 */ {"KT WHEEL MM",&g_set.wheel_circ_mm, 2, 500, 3000, 5, "mm", V_NUM},
    /* 9 */ {"KT WHEEL CD",&g_set.wheel_code,    1, 0, 31, 1, "", V_NUM},
    /*10 */ {"KT P1", &g_set.p1, 1, 0, 255, 1, "", V_NUM}, {"KT P2", &g_set.p2, 1, 0, 7, 1, "", V_NUM},
    /*12 */ {"KT P3", &g_set.p3, 1, 0, 1, 1, "", V_NUM},   {"KT P4", &g_set.p4, 1, 0, 1, 1, "", V_NUM},
    /*14 */ {"KT P5", &g_set.p5, 1, 0, 40, 1, "", V_NUM},
    /*15 */ {"KT C1", &g_set.c1, 1, 0, 7, 1, "", V_NUM},   {"KT C2", &g_set.c2, 1, 0, 7, 1, "", V_NUM},
    /*17 */ {"KT C4", &g_set.c4, 1, 0, 4, 1, "", V_NUM},   {"KT C5", &g_set.c5, 1, 0, 10, 1, "", V_NUM},
    /*19 */ {"KT C12", &g_set.c12, 1, 0, 7, 1, "", V_NUM}, {"KT C13", &g_set.c13, 1, 0, 5, 1, "", V_NUM},
    /*21 */ {"KT C14", &g_set.c14, 1, 1, 3, 1, "", V_NUM},
    /*22 */ {"NIGHT BRIGHT", &g_set.night_pct,   1, 10, 100, 10, "%", V_NUM},
    /*23 */ {"BATT AH",    &g_set.batt_ah,       1, 1, 60, 1, "Ah", V_NUM},
    /*24 */ {"LANGUAGE",   &g_set.lang,          1, 0, 1, 1, "", V_LANG},
};
#define D_KT_FIRST 7
#define D_KT_LAST  21

static const char *const act_name[] = {"IMPORT CTRL", "HALL DETECT", "CTRL REBOOT", "CLEAR ERRORS",
                                       "TRIP RESET", "DISPLAY RESET", "CLEAR LOG", "- CONTROLLER -", ""};
static const char *const role_name[] = {"", "SPEED LIM", "WHEEL", "BATT CUR", "PHASE CUR", "REGEN CUR",
                                        "THROTTLE", "LEGAL MODE"};

typedef struct { uint8_t kind, idx; } entry_t;
static entry_t E[170];
static uint8_t n_entries, sel, page_adv, ctrl_dirty, disp_dirty, editing, wait_release;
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
        for (uint8_t r = ROLE_SPEED_LIMIT; r <= ROLE_LEGAL; r++) add(K_ROLE, r);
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
    const ion_layout_t *L = ionlink_layout();
    if (L) {
        add(K_ACT, A_HEADER);
        for (uint8_t i = 0; i < L->count; i++) add(K_CTRL, i);
        add(K_ACT, A_IMPORT);
        if (ionlink_caps() & ION_CAP_HALL_DETECT) add(K_ACT, A_HALL);
        add(K_ACT, A_CLEAR);
        add(K_ACT, A_REBOOT);
    }
    if (g_set.proto == 2) for (uint8_t i = D_KT_FIRST; i <= D_KT_LAST; i++) add(K_DISP, i);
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
        else if (d->view == V_PROTO) strcpy(val, v == 0 ? tr(S_AUTO) : v == 1 ? "IONRISE" : "KT");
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
    snprintf(hdr, sizeof hdr, "%s   %lu%c%lu V   %u/%u", tr(page_adv ? S_ADVANCED : S_SETTINGS),
             (unsigned long)(mv / 1000), g_set.lang ? '.' : ',', (unsigned long)((mv / 100) % 10), sel + 1, n_entries);
    font_draw_box(10, 8, 460, hdr, &font_m, C_CYAN, C_BLACK, 0);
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
        ion_desc_set(d, g_profile.data, ion_desc_get(d, g_profile.data) + dir * d->step * mult);
        ctrl_dirty = 1;
        break;
    }
    default:
        break;
    }
}

static void run_action(uint8_t a) {
    switch (a) {
    case A_IMPORT:     ionlink_import(); break;
    case A_HALL:       ionlink_action(ION_ACT_HALL_DETECT); break;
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
            else if (E[sel].kind != K_ROLE || role_desc(E[sel].idx)) editing = 1;
        }
    }
    draw();
    return 1;
}
