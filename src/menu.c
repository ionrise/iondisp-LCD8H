/*
 * menu.c - settings menu, two pages.
 *
 *   BASIC    (one screen): PAS levels, speed limit, wheel, battery current, brightness, units,
 *            auto off, -> ADVANCED, SAVE + EXIT
 *   ADVANCED (scrolls)   : protocol, level 1..n %, display battery calibration, every controller
 *            setting of the connected layout (IONRISE_PROTOCOL.md section 8), controller actions,
 *            KT protocol parameters (when the KT protocol is used), SAVE + EXIT
 *
 * Buttons: UP / DOWN = move to the previous / next line,
 *          POWER click = select: run an action, or start editing a value
 *          (while editing: UP / DOWN change it, hold = 10 steps, POWER click = done),
 *          POWER hold = save and exit.
 * Entered with UP + DOWN held together during the first 7 s after power on (main.c).
 */
#include "menu.h"
#include "lcd.h"
#include "board.h"
#include "buttons.h"
#include "settings.h"
#include "vbat.h"
#include "ionlink.h"
#include "ionproto.h"
#include <stdio.h>
#include <string.h>

enum { K_DISP, K_CTRL, K_ROLE, K_LEVEL, K_ACT };
enum { A_ADVANCED, A_BASIC, A_SAVE, A_IMPORT, A_HALL, A_REBOOT, A_CLEAR, A_HEADER };
enum { V_NUM, V_UNITS, V_PROTO, V_AUTOOFF };

typedef struct { const char *name; void *ptr; uint8_t size; int32_t min, max, step; const char *unit; uint8_t view; } disp_t;

static const disp_t D[] = {
    /* 0 */ {"PAS LEVELS", &g_set.pas_levels,    1, 3, 9, 1, "", V_NUM},
    /* 1 */ {"BRIGHTNESS", &g_set.brightness,    1, 10, 100, 10, "%", V_NUM},
    /* 2 */ {"UNITS",      &g_set.units,         1, 0, 1, 1, "", V_UNITS},
    /* 3 */ {"AUTO OFF",   &g_set.auto_off_min,  1, 0, 30, 1, "MIN", V_AUTOOFF},
    /* 4 */ {"PROTOCOL",   &g_set.proto,         1, 0, 2, 1, "", V_PROTO},
    /* 5 */ {"CELLS",      &g_set.cells,         1, 7, 24, 1, "", V_NUM},
    /* 6 */ {"VBAT CAL",   &g_set.vbat_cal,      4, 10000, 200000, 50, "", V_NUM},
    /* 7 */ {"KT MAX KMH", &g_set.max_speed,     1, 10, 60, 1, "KMH", V_NUM},
    /* 8 */ {"KT WHEEL MM",&g_set.wheel_circ_mm, 2, 500, 3000, 5, "MM", V_NUM},
    /* 9 */ {"KT WHEEL CD",&g_set.wheel_code,    1, 0, 31, 1, "", V_NUM},
    /*10 */ {"KT P1", &g_set.p1, 1, 0, 255, 1, "", V_NUM}, {"KT P2", &g_set.p2, 1, 0, 7, 1, "", V_NUM},
    /*12 */ {"KT P3", &g_set.p3, 1, 0, 1, 1, "", V_NUM},   {"KT P4", &g_set.p4, 1, 0, 1, 1, "", V_NUM},
    /*14 */ {"KT P5", &g_set.p5, 1, 0, 40, 1, "", V_NUM},
    /*15 */ {"KT C1", &g_set.c1, 1, 0, 7, 1, "", V_NUM},   {"KT C2", &g_set.c2, 1, 0, 7, 1, "", V_NUM},
    /*17 */ {"KT C4", &g_set.c4, 1, 0, 4, 1, "", V_NUM},   {"KT C5", &g_set.c5, 1, 0, 10, 1, "", V_NUM},
    /*19 */ {"KT C12", &g_set.c12, 1, 0, 7, 1, "", V_NUM}, {"KT C13", &g_set.c13, 1, 0, 5, 1, "", V_NUM},
    /*21 */ {"KT C14", &g_set.c14, 1, 1, 3, 1, "", V_NUM},
};
#define D_KT_FIRST 7
#define D_COUNT (sizeof D / sizeof D[0])

static const char *const act_name[] = {"ADVANCED  >", "<  BASIC", "SAVE + EXIT", "IMPORT CTRL",
                                       "HALL DETECT", "CTRL REBOOT", "CLEAR ERRORS", ""};

typedef struct { uint8_t kind, idx; } entry_t;
static entry_t E[140];
static uint8_t n_entries, sel, page_adv, ctrl_dirty, disp_dirty, editing;
static char header_txt[48];

#define ROWS 9

static void add(uint8_t k, uint8_t i) { if (n_entries < sizeof E / sizeof E[0]) { E[n_entries].kind = k; E[n_entries].idx = i; n_entries++; } }

static const ion_desc_t *role_desc(uint8_t role) {
    const ion_layout_t *L = ionlink_layout();
    for (uint8_t i = 0; L && i < L->count; i++) if (L->items[i].role == role) return &L->items[i];
    return 0;
}

static void build(void) {
    n_entries = 0;
    if (!page_adv) {
        add(K_DISP, 0);
        add(K_ROLE, ROLE_SPEED_LIMIT);
        add(K_ROLE, ROLE_WHEEL_MM);
        add(K_ROLE, ROLE_BATT_CURRENT);
        add(K_DISP, 1);
        add(K_DISP, 2);
        add(K_DISP, 3);
        add(K_ACT, A_ADVANCED);
        add(K_ACT, A_SAVE);
        return;
    }
    add(K_ACT, A_BASIC);
    add(K_DISP, 4);
    for (uint8_t i = 0; i < g_set.pas_levels && i < 9; i++) add(K_LEVEL, i);
    add(K_DISP, 5);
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
    if (g_set.proto == 2) for (uint8_t i = D_KT_FIRST; i < D_COUNT; i++) add(K_DISP, i);
    add(K_ACT, A_SAVE);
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

static void line_text(const entry_t *e, char *name, char *val) {
    name[0] = val[0] = 0;
    switch (e->kind) {
    case K_DISP: {
        const disp_t *d = &D[e->idx];
        int32_t v = disp_get(d);
        strcpy(name, d->name);
        if (d->view == V_UNITS) strcpy(val, v ? "MPH" : "KM/H");
        else if (d->view == V_PROTO) strcpy(val, v == 0 ? "AUTO" : v == 1 ? "IONRISE" : "KT");
        else if (d->view == V_AUTOOFF && v == 0) strcpy(val, "NEVER");
        else snprintf(val, 16, "%ld %s", (long)v, d->unit);
        break;
    }
    case K_LEVEL:
        snprintf(name, 16, "LEVEL %u", e->idx + 1);
        snprintf(val, 16, "%u %%", g_set.level_pct[e->idx]);
        break;
    case K_ROLE: case K_CTRL: {
        const ion_desc_t *d = e->kind == K_ROLE ? role_desc(e->idx) : &ionlink_layout()->items[e->idx];
        if (!d) {
            strcpy(name, e->idx == ROLE_SPEED_LIMIT ? "SPEED LIM" : e->idx == ROLE_WHEEL_MM ? "WHEEL" : "BATT CUR");
            strcpy(val, "--");
            break;
        }
        snprintf(name, 16, "%s%s", d->name, (d->flags & DF_REBOOT) ? "*" : "");
        ion_desc_format(d, ion_desc_get(d, g_profile.data), val, 16);
        break;
    }
    case K_ACT:
        if (e->idx == A_HEADER) { strcpy(name, "- CONTROLLER -"); break; }
        strcpy(name, act_name[e->idx]);
        break;
    }
}

static void draw(void) {
    char name[24], val[24], row[64];
    unsigned top = (sel / ROWS) * ROWS;
    for (unsigned r = 0; r < ROWS; r++) {
        unsigned i = top + r;
        if (i < n_entries) {
            line_text(&E[i], name, val);
            snprintf(row, sizeof row, "%-13s%11s", name, val);
        } else {
            snprintf(row, sizeof row, "%24s", "");
        }
        uint16_t fg = (i == sel) ? (editing ? C_BLACK : C_YELLOW)
                    : (i < n_entries && E[i].kind == K_ACT) ? C_CYAN : C_WHITE;
        uint16_t bg = (i == sel) ? (editing ? C_YELLOW : C_DIM) : C_BLACK;   /* yellow bar = editing */
        lcd_text(12, 52 + (int)r * 28, row, 3, fg, bg);
    }
    uint32_t mv = vbat_mv();
    snprintf(header_txt, sizeof header_txt, "%-9s %2lu.%luV %u/%u", page_adv ? "ADVANCED" : "BASIC",
             (unsigned long)(mv / 1000), (unsigned long)((mv / 100) % 10), sel + 1, n_entries);
    lcd_text(12, 10, header_txt, 3, C_CYAN, C_BLACK);
    lcd_text(12, 306, "* = APPLIED WITH CONTROLLER REBOOT", 1, C_GREY, C_BLACK);
}

static void enter_page(uint8_t adv) {
    page_adv = adv;
    sel = 0;
    editing = 0;
    build();
    lcd_clear(C_BLACK);
    draw();
}

void menu_enter(void) { ctrl_dirty = disp_dirty = 0; enter_page(0); }

static void save_all(void) {
    if (disp_dirty) settings_save();
    if (ctrl_dirty) ionlink_profile_changed();
}

/* returns 1 when the menu should close */
static uint8_t change(int dir, uint8_t big) {
    entry_t *e = &E[sel];
    int mult = big ? 10 : 1;
    switch (e->kind) {
    case K_DISP: {
        const disp_t *d = &D[e->idx];
        disp_put(d, disp_get(d) + dir * d->step * mult);
        disp_dirty = 1;
        if (d->ptr == &g_set.brightness) board_backlight(g_set.brightness);
        if (d->ptr == &g_set.pas_levels) settings_default_levels();
        if ((d->ptr == &g_set.proto || d->ptr == &g_set.pas_levels) && page_adv) {
            uint8_t s = sel; build(); sel = s < n_entries ? s : 0; lcd_clear(C_BLACK);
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
    case K_ACT:                                   /* actions run on POWER (dir 0) */
        if (dir) break;
        switch (e->idx) {
        case A_ADVANCED: enter_page(1); return 0;
        case A_BASIC:    enter_page(0); return 0;
        case A_SAVE:     save_all(); return 1;
        case A_IMPORT:   ionlink_import(); break;
        case A_HALL:     ionlink_action(ION_ACT_HALL_DETECT); break;
        case A_CLEAR:    ionlink_action(ION_ACT_CLEAR_ERRORS); break;
        case A_REBOOT:   ionlink_action(ION_ACT_REBOOT); break;
        }
        break;
    }
    return 0;
}

static void move(int dir) {
    uint8_t old_page = sel / ROWS;
    do sel = (uint8_t)((sel + n_entries + dir) % n_entries);
    while (E[sel].kind == K_ACT && E[sel].idx == A_HEADER);
    if (sel / ROWS != old_page) lcd_clear(C_BLACK);
}

uint8_t menu_handle(void) {
    uint8_t ep = buttons_event(BTN_POWER), eu = buttons_event(BTN_UP), ed = buttons_event(BTN_DOWN);
    if (ep == EV_LONG) { save_all(); return 0; }
    if (editing) {
        if (eu) change(+1, eu == EV_LONG);
        if (ed) change(-1, ed == EV_LONG);
        if (ep == EV_CLICK) editing = 0;
    } else {
        if (eu) move(-1);                          /* UP = previous line */
        if (ed) move(+1);                          /* DOWN = next line */
        if (ep == EV_CLICK) {
            if (E[sel].kind == K_ACT) { if (change(0, 0)) return 0; }
            else if (E[sel].kind != K_ROLE || role_desc(E[sel].idx)) editing = 1;
        }
    }
    draw();
    return 1;
}
