/*
 * menu.c - settings menu: one long Basic list, and an Advanced list. Czech / English.
 *
 * Choose Basic or Advanced, then a group. Back returns to the parent.
 * Hold POWER anywhere in a list to save and exit.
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

enum { K_DISP, K_CTRL, K_ROLE, K_LEVEL, K_ACT, K_INFO, K_LOG, K_NAV, K_SAVE };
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
static uint8_t draft[256], blocked;
static uint32_t edit_crc;
static const ion_layout_t *edit_layout;
static const ion_desc_t *field(const entry_t *e);
static uint8_t confirm_act;             /* ION_ACT_HALL_DETECT / MOTOR_DETECT waiting for confirmation */
static uint8_t pending_confirm;
static uint8_t prog_act;                /* the action running: progress screen */
static uint8_t prog_busy_seen, prog_imported, stopping, last_pct;
static uint16_t prog_shown;
static uint32_t prog_t0;
/* digit editor */
static uint8_t dig_on, dig_n, dig_dec, dig_pos;
static int32_t dig_val, dig_min, dig_max;
static const char *dig_unit, *dig_title;
static uint16_t both_ms;
static char drawn[8][144];               /* what each row shows, redraw only on change */

#define C_LBL  RGB565(150, 150, 150)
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

static const ion_desc_t *field(const entry_t *e) {
    const ion_layout_t *L = ionlink_layout();
    if (e->kind == K_ROLE) return role_desc(e->idx);
    return L && e->idx < L->count ? &L->items[e->idx] : 0;
}

static uint8_t *edit_block(void) {
    if (!ctrl_dirty) {
        memcpy(draft, g_profile.data, sizeof draft);
        edit_crc = ion_crc32(g_profile.data, sizeof draft);
        edit_layout = ionlink_layout();
    }
    return draft;
}

enum { ROOT, BASIC, ADV, DISPLAY, BIKE, BATTERY, DRIVE, ASSIST, TRIP,
       LINK, LEARN, VOLT, SENSORS, PEDALS, REGEN, MOTOR, OBS, WEAK, KTSET, ERRORS, RESET };
static uint8_t page;
static const char *const groups[][2] = {
    {"Nastavení","Settings"}, {"Základní","Basic"}, {"Pokročilé","Advanced"},
    {"Displej a jazyk","Display and language"}, {"Kolo a rychlost","Wheel and speed"},
    {"Baterie","Battery"}, {"Pohon a proudy","Drive and current"},
    {"Stupně asistence","Assistance levels"}, {"Jízdní údaje","Trip data"},
    {"Řídicí jednotka","Controller"}, {"Učení motoru","Motor identification"},
    {"Napětí baterie","Battery voltage"}, {"Čidla a teplota","Sensors and temperature"},
    {"Šlapání a plyn","Pedals and throttle"}, {"Rekuperace","Regenerative braking"},
    {"Řízení motoru","Motor control"}, {"Odhad polohy rotoru","Rotor position observer"},
    {"Odbuzování","Field weakening"}, {"Protokol Kunteng","Kunteng protocol"},
    {"Historie chyb","Error history"}, {"Obnova nastavení","Restore defaults"}
};

static uint8_t parent(uint8_t id) {
    return id <= ADV ? ROOT : id < LINK ? BASIC : ADV;
}

static int fw_hidden(unsigned o) {
    if(o<160 || o>172) return 0;
    return ionlink_fw_version() < (o==160 ? 0x0105 : 0x0106);
}
static uint8_t group_of(const ion_layout_t *l, const ion_desc_t *d) {
    unsigned o=d->off;
    switch(d->role) {
    case ROLE_SPEED_LIMIT: case ROLE_WHEEL_MM: case ROLE_LEGAL: return BIKE;
    case ROLE_THROTTLE: return PEDALS;
    case ROLE_REGEN_CURRENT: return REGEN;
    case ROLE_PHASE_CURRENT: case ROLE_BATT_CURRENT: case ROLE_WALK_CURRENT: case ROLE_ABS_CURRENT: return DRIVE;
    }
    if(l->layout_id != ION_LAYOUT_EBICS_V1) {
        if(o==4) return BATTERY;
        if(o==8) {
            static const uint8_t bits[]={MOTOR,PEDALS,VOLT,DRIVE,LEARN,WEAK,DISPLAY,MOTOR};
            return bits[d->bit];
        }
        if(o==7 || o==9 || o==10) return PEDALS;
        if(o>=11 && o<=15) return ASSIST;
        if(o==20) return BIKE;
        if(o==21 || o==23) return LINK;
        if(o>=27) return WEAK;
        return MOTOR;
    }
    if(o==8) return d->bit==5 ? REGEN : d->bit>=6 ? SENSORS : PEDALS;
    if(o==20) return REGEN;
    if(o>=28 && o<=56) return VOLT;
    if(o==196 && ionlink_fw_version()>=0x0105) return WEAK;
    if(o==68 || o==120 || o==196) return MOTOR;
    if(o==76 || o==104 || o==108 || (o>=124 && o<=132)) return SENSORS;
    if(o<=116) return PEDALS;
    if(o>=136 && o<=152) return OBS;
    if(o==156) return DRIVE;
    if(o>=160 && o<=172) return WEAK;
    if(o==176) return DISPLAY;
    if(o>=180 && o<=184) return ASSIST;
    return MOTOR;
}

static void contents(uint8_t id) {
    int legacy=g_set.proto==PROTO_KT || g_set.proto==PROTO_BAFANG;
    const ion_layout_t *l=legacy ? 0 : ionlink_layout();
    switch(id) {
    case DISPLAY:
        add(K_DISP,24); add(K_DISP,2); add(K_DISP,1); add(K_DISP,22); add(K_DISP,3); break;
    case BIKE:
        if(legacy){ add(K_DISP,7); add(K_DISP,8); }
        add(K_DISP,25); break;
    case BATTERY: add(K_DISP,5); add(K_DISP,23); break;
    case DRIVE:
        if(l && ionlink_family()==ION_FW_EBICS_LISHUI && ionlink_fw_version()>=0x0102 &&
           (ionlink_caps() & ION_CAP_LEARN_STOP)) add(K_INFO,3);
        if(l && ionlink_high_current()) add(K_INFO,5);
        break;
    case ASSIST:
        add(K_DISP,0);
        for(uint8_t i=0;i<g_set.pas_levels && i<9;i++) add(K_LEVEL,i);
        break;
    case TRIP: add(K_ACT,A_TRIP); break;
    case LINK:
        add(K_INFO,0); add(K_INFO,1); add(K_INFO,2); add(K_DISP,4);
        if(l){add(K_ACT,A_IMPORT); add(K_ACT,A_REBOOT);}
        break;
    case LEARN:
        if(l && (ionlink_caps() & ION_CAP_HALL_DETECT) &&
           (ionlink_family()!=ION_FW_EBICS_LISHUI || (ionlink_caps() & ION_CAP_LEARN_STOP))) add(K_ACT,A_HALL);
        if(l && (ionlink_caps() & ION_CAP_MOTOR_DETECT)) add(K_ACT,A_MOTOR);
        break;
    case VOLT: add(K_DISP,6); break;
    case PEDALS: if(g_torque_seen) add(K_DISP,26); break;
    case KTSET:
        if(g_set.proto==PROTO_KT) for(uint8_t i=D_KT_FIRST+2;i<=D_KT_LAST;i++) add(K_DISP,i);
        break;
    case ERRORS:
        if(errlog_count()) for(uint8_t i=0;i<errlog_count();i++) add(K_LOG,i);
        else add(K_LOG,255);
        add(K_ACT,A_CLEAR_LOG);
        if(l && l->layout_id!=ION_LAYOUT_EBICS_V1) add(K_ACT,A_CLEAR);
        break;
    case WEAK:
        if(l && l->layout_id==ION_LAYOUT_EBICS_V1 && ionlink_fw_version()==0x0105) add(K_INFO,4);
        break;
    case RESET: add(K_ACT,A_DISP_RESET); break;
    }
    for(uint8_t i=0;l && i<l->count;i++) {
        const ion_desc_t *d=&l->items[i];
        if(l->layout_id==ION_LAYOUT_EBICS_V1 && fw_hidden(d->off)) continue;
        if(group_of(l,d)==id) {
            if(d->role) add(K_ROLE,d->role);
            else add(K_CTRL,i);
        }
    }
}

static void build(void) {
    n_entries=0;
    if(page==ROOT) {
        add(K_NAV,BASIC); add(K_NAV,ADV); add(K_SAVE,0);
        return;
    }
    if(page<=ADV) {
        for(uint8_t id=DISPLAY;id<=RESET;id++) if(parent(id)==page) {
            uint8_t old=n_entries;
            contents(id);
            if(n_entries>old){n_entries=old;add(K_NAV,id);}
        }
    } else contents(page);
    add(K_NAV,parent(page));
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
        else snprintf(val, 48, "%s %u.%u", ionlink_family() == ION_FW_EBICS_LISHUI ? "Lishui" :
                      ionlink_family() == ION_FW_EBICS_KUNTENG ? "KT" : "?",
                      ionlink_fw_version() >> 8, ionlink_fw_version() & 0xFF);
        break;
    case 3: case 5: {
        /* Firmware caps of the phase current vector: 1.9 gives the full setting at low motor voltage only. */
        const ion_desc_t *d = role_desc(ROLE_PHASE_CURRENT);
        int32_t cap = i == 3 && ionlink_high_current() ? 500 : 300;
        strcpy(name, tr_name(!ionlink_high_current() ? "DRIVE CAP" : i == 3 ? "START CAP" : "SPEED CAP"));
        if (!d) { strcpy(val, "--"); break; }
        int32_t req = ion_desc_get(d, g_profile.data);
        ion_desc_format(d, req > cap ? cap : req, val, 24);
        if (!g_set.lang) for (char *p=val; *p; p++) if (*p=='.') *p=',';
        break;
    }
    case 1:
        strcpy(name, tr_name("LINK"));
        strcpy(val, tr_name(st == IL_OFF ? "KT PROTOCOL" : ionlink_sync_wait() ? (st==IL_HELLO ? "SEARCHING" : "SYNC") : !ionlink_comm_ok() ? "NO COMMS" : st==IL_RUN ? "OK" : "SYNC"));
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
    case K_NAV:
        strcpy(name, e->idx<page ? (g_set.lang?"Back":"Zpět") : groups[e->idx][!!g_set.lang]);
        strcpy(val, e->idx<page ? "<" : ">");
        break;
    case K_SAVE: strcpy(name,g_set.lang?"Save and exit":"Uložit a ukončit"); break;
    case K_DISP: {
        const disp_t *d = &D[e->idx];
        int32_t v = disp_get(d);
        strcpy(name, tr_name(d->name));
        if (d->view == V_UNITS) strcpy(val, v ? "mph" : "km/h");
        else if (d->view == V_PROTO) strcpy(val, v == 0 ? tr(S_AUTO) : v == 1 ? "IONRISE" : v == 2 ? "KT" : "BAFANG");
        else if (d->view == V_DIG1) {
            snprintf(val, 48, "%ld%c%ld %s", (long)(v / 10), g_set.lang ? '.' : ',', (long)(v % 10), d->unit);
        }
        else if (d->view == V_AUTOOFF && v == 0) strcpy(val, tr(S_NEVER));
        else if (d->view == V_LANG) strcpy(val, v ? "English" : "Čeština");
        else snprintf(val, 48, "%ld %s", (long)v, d->unit);
        break;
    }
    case K_LEVEL:
        snprintf(name, 80, "%s %u", tr_name("LEVEL"), e->idx + 1);
        snprintf(val, 48, "%u %%", g_set.level_pct[e->idx]);
        break;
    case K_ROLE: case K_CTRL: {
        const ion_desc_t *d = field(e);
        if (!d) { strcpy(name, e->kind == K_ROLE && e->idx <= ROLE_ABS_CURRENT ? tr_name(role_name[e->idx]) : "-"); strcpy(val, "--"); break; }
        const char *label=tr_name(d->name);
        if(d->off==196 && ionlink_fw_version()>=0x0103 && ionlink_family()==ION_FW_EBICS_LISHUI)
            label=g_set.lang?"Electrical speed limit":"Mez elektrických otáček";
        snprintf(name, 80, "%s%s", label, (d->flags & DF_REBOOT) ? " *" : "");
        int32_t v = ion_desc_get(d, ctrl_dirty ? draft : g_profile.data);
        if (d->off==196 && ionlink_fw_version()>=0x0103 && ionlink_family()==ION_FW_EBICS_LISHUI)
            snprintf(val,48,"%ld %s",(long)(v>0 && v<=(ionlink_fw_version()>=0x0105?30000:10800) ? v:10800),g_set.lang?"rpm":"ot/min");
        else if(d->off==164 && !v) strcpy(val,g_set.lang?"Auto (max 10 A)":"Auto (max. 10 A)");
        else if(d->role==ROLE_ABS_CURRENT) {
            int32_t ma=ion_abs_get_ma(ctrl_dirty ? draft : g_profile.data);
            if(ma<=0) strcpy(val,tr_name("DEFAULT TRIP"));
            else snprintf(val,48,"%ld%c%03ld A",(long)(ma/1000),g_set.lang?'.':',',(long)(ma%1000));
        }
        else if(d->off==160 && !v) strcpy(val,tr(S_OFF));
        else if (!strcmp(d->name,"REVERSE"))
            strcpy(val, v==-1 ? (g_set.lang?"Reverse":"Opačný") : v==1 ? (g_set.lang?"Forward":"Normální") : "--");
        else if (d->type == DT_FLAG32 || d->type == DT_FLAG8) strcpy(val, tr(v ? S_ON : S_OFF));
        else {
            ion_desc_format(d, v, val, 24);
            if (!g_set.lang) for (char *c = val; *c; c++) if (*c == '.') *c = ',';   /* Czech decimal comma */
        }
        break;
    }
    case K_ACT:
        strcpy(name, e->idx == A_LOGHDR ? tr(S_ERRLOG) : tr_name(act_name[e->idx]));
        if (ctrl_dirty && (e->idx == A_HALL || e->idx == A_MOTOR || e->idx == A_REBOOT))
            strcpy(val, tr_name("SAVE FIRST"));
        if (e->idx == A_IMPORT) strcpy(val, tr_name(ionlink_sync_wait() || (ionlink_state()==IL_READ && ionlink_comm_ok()) ? "SYNC" :
            !ionlink_comm_ok() ? "NO COMMS" : ctrl_dirty ? "SAVE FIRST" : ionlink_settings_rejected() ? "REJECTED" : "OK"));
        break;
    case K_INFO:
        if(e->idx==4) {
            strcpy(name,g_set.lang?"Fixed battery limit":"Pevný limit proudu baterie");
            strcpy(val,"10 A");
        } else info_text(e->idx, name, val);
        break;
    case K_LOG:
        if (e->idx == 255) { strcpy(name, tr(S_NO_ERRORS)); break; }
        { uint8_t c; uint32_t odo; errlog_get(e->idx, &c, &odo);
          snprintf(name, 80, "E%02X", c);
          snprintf(val, 48, "%lu.%lu km", (unsigned long)(odo / 1000), (unsigned long)(odo / 100 % 10)); }
        break;
    }
}

static char prev[96];
static void draw(void) {
    char name[80], val[48], key[144];
    int top = (int)sel - ROWS / 2;                    /* cursor moves to the middle, then the list scrolls */
    if (top > (int)n_entries - ROWS) top = (int)n_entries - ROWS;
    if (top < 0) top = 0;
    for (int r = 0; r < ROWS; r++) {
        unsigned i = (unsigned)(top + r);
        uint16_t fg = C_WHITE, vfg = C_WHITE, bg = C_BLACK;
        name[0] = val[0] = 0;
        if (i < n_entries) {
            line_text(&E[i], name, val);
            if (E[i].kind == K_ACT || E[i].kind == K_SAVE || E[i].kind == K_NAV) fg = C_CYAN;
            if (skip(&E[i])) fg = vfg = C_LBL;
            if (E[i].kind == K_LOG && E[i].idx != 255) fg = C_RED;
            if (i == sel) { fg = vfg = editing ? C_BLACK : C_YELLOW; bg = editing ? C_YELLOW : RGB565(30, 30, 30); }
        }
        snprintf(key, sizeof key, "%u%u%s|%s", i == sel, editing, name, val);
        if (!strcmp(drawn[r], key)) continue;           /* unchanged row */
        strncpy(drawn[r], key, sizeof drawn[r] - 1);
        int y = ROW_Y0 + r * ROW_H;
        int vw=font_width(val,&font_m);
        const font_t *vf=vw<=154 ? &font_m : &font_s;
        int split=LCD_WIDTH-12-font_width(val,vf);
        if(split<280){ vf=&font_xs; split=LCD_WIDTH-12-font_width(val,vf); }
        int space=split-24;
        const font_t *nf=font_width(name,&font_m)<=space ? &font_m :
                         font_width(name,&font_s)<=space ? &font_s : &font_xs;
        lcd_fill_rect(0,y,LCD_WIDTH,ROW_H,bg);
        font_draw(12,y+(ROW_H-nf->height)/2,name,nf,fg,bg);
        font_draw(split,y+(ROW_H-vf->height)/2,val,vf,vfg,bg);
    }
    char hdr[96];
    snprintf(hdr,sizeof hdr,"%s%s",groups[page][!!g_set.lang],disp_dirty || ctrl_dirty ? " *" : "");

    if(strcmp(prev,hdr) || !drawn[0][0]) {
        if (page==ROOT) {
            font_draw(12,188,g_set.lang?"Up and down select an item":"Nahoru a dolů vyberete položku",&font_s,C_LBL,C_BLACK);
            font_draw(12,222,g_set.lang?"Press power to open or confirm":"Vypínačem otevřete nebo potvrdíte",&font_s,C_LBL,C_BLACK);
            font_draw(12,256,g_set.lang?"Hold power to save and exit":"Podržením vypínače uložíte a ukončíte",&font_s,C_LBL,C_BLACK);
        }
        strcpy(prev,hdr);
        font_draw_box(10,8,400,hdr,font_width(hdr,&font_m)<=400 ? &font_m : &font_s,C_CYAN,C_BLACK,0);
    }
    char pos[16];
    snprintf(pos,sizeof pos,"%u/%u",sel+1,n_entries);
    font_draw_box(410,12,62,pos,&font_s,C_LBL,C_BLACK,1);
}

static void first_selectable(void) { sel = 0; while (sel < n_entries - 1 && skip(&E[sel])) sel++; }

static void enter_page(uint8_t id) {
    uint8_t old=page;
    page=id;
    page_adv=id==ADV || id>=LINK;
    editing = 0;
    build();
    first_selectable();
    if(old>page) for(uint8_t i=0;i<n_entries;i++)
        if(E[i].kind==K_NAV && E[i].idx==old) sel=i;
    lcd_clear(C_BLACK);
    memset(drawn, 0, sizeof drawn); prev[0]=0;
    lcd_fill_rect(0, 44, LCD_WIDTH, 2, RGB565(40, 40, 40));
    draw();
}

void menu_enter(void) {
    pending_confirm = blocked = dig_on = confirm_act = prog_act = 0;
    ctrl_dirty = disp_dirty = 0;
    wait_release = 1;          /* the UP + DOWN that opened the menu must be released first */
    both_ms = 0;
    page=ROOT; enter_page(ROOT);
}

static uint8_t save_all(void) {
    if (disp_dirty) { settings_save(); disp_dirty = 0; }
    if (ctrl_dirty && memcmp(draft, g_profile.data, sizeof draft)) {
        const ion_telem_t *t = ionlink_telem();
        if (!edit_layout || edit_layout != ionlink_layout() ||
            edit_crc != ion_crc32(g_profile.data, sizeof draft) ||
            !ionlink_comm_ok() || ionlink_state() != IL_RUN || t->speed_x100 ||
            (t->status & (ION_ST_MOTOR_ON | ION_ST_THROTTLE | ION_ST_WALK | ION_ST_BUSY))) {
            blocked = 1;
            lcd_clear(C_BLACK);
            font_draw_box(0, 68, 480, tr_name("NOT SAVED"), &font_m, C_YELLOW, C_BLACK, 2);
            font_draw_box(0, 134, 480, tr_name("CHECK LINK"), &font_s, C_WHITE, C_BLACK, 2);
            font_draw_box(0, 220, 480, tr_name("RETRY EDIT"), &font_s, C_LBL, C_BLACK, 2);
            font_draw_box(0, 254, 480, tr_name("DROP EDIT"), &font_s, C_LBL, C_BLACK, 2);
            return 1;
        }
        memcpy(g_profile.data, draft, sizeof draft);
        ionlink_profile_changed();
    }
    ctrl_dirty = 0;
    return 0;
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
        if (d->ptr == &g_set.lang) { memset(drawn, 0, sizeof drawn); prev[0]=0; }
        if ((d->ptr == &g_set.proto || d->ptr == &g_set.pas_levels) ) {
            uint8_t s = sel; build(); sel = s < n_entries ? s : 0; if(skip(&E[sel])) first_selectable(); memset(drawn, 0, sizeof drawn); prev[0]=0;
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
        const ion_desc_t *d = field(e);
        if (!d) break;
        uint8_t *b = edit_block();
        int32_t current=ion_desc_get(d,b);
        int32_t max=d->max, min=d->min;
        if(d->role==ROLE_ABS_CURRENT) {
            int32_t owner=ionlink_abs_owner_ma();
            int32_t phase=(int32_t)((ion_get32(b+12)*38u+99u)/100u);
            if(phase>min) min=phase;
            if(ionlink_family()==ION_FW_EBICS_LISHUI && (ionlink_caps() & ION_CAP_LEARN_STOP) &&
               !ionlink_high_current() && (owner<=0 || owner>ION_TRIP_MA_OLD)) owner=ION_TRIP_MA_OLD;
            if(ionlink_high_current()) {
                /* Owner trip not seen yet: nothing above the active one, the controller would refuse it. */
                if(owner<=0) owner=ion_abs_get_ma(g_profile.data);
                if(owner<=0) owner=ION_TRIP_MA_OLD;
                if(owner>ION_TRIP_MA_V19) owner=ION_TRIP_MA_V19;
            }
            if(owner>0 && owner/100<max) max=owner/100;
            if(min>max) break;
            if(dir<0 && current<=min && !ionlink_high_current()) { ion_desc_set(d,b,0); ctrl_dirty=1; break; }
        }
        if(d->role==ROLE_PHASE_CURRENT && ionlink_layout()->layout_id==ION_LAYOUT_EBICS_V1) {
            int32_t trip=ion_abs_get_ma(b);
            max=(ion_phase_raw_max*38+50)/100;
            if(trip>0 && trip/100<max) max=trip/100;
        }
        if(d->off==160) max=120;
        if(d->off==164) max=100;
        if(d->off==168) min=500;
        if(d->off==196 && ionlink_family()==ION_FW_EBICS_LISHUI && ionlink_fw_version()>=0x0103) {
            max=ionlink_fw_version()>=0x0105 ? 30000:10800;
            min=100;
            if(current<=0 || current>max) current=10800;
        }
        int64_t next = (int64_t)current + dir * d->step * mult;
        ion_desc_set(d, b, next < min ? min : next > max ? max : (int32_t)next);
        if(d->role==ROLE_PHASE_CURRENT && ionlink_layout()->layout_id==ION_LAYOUT_EBICS_V1) {
            /* Rounding to counts must not lift the phase current above the trip: the controller refuses that. */
            uint32_t trip=(uint32_t)ion_abs_get_ma(b), raw=trip/38u;
            if(trip && ion_get32(b+12)>raw) ion_put32(b+12,raw);
        }
        ctrl_dirty = 1;
        break;
    }
    default:
        break;
    }
}

/* ---------------- full-screen editors ---------------- */
#define C_BOX  RGB565(55, 55, 55)
#define C_BOXI RGB565(0, 40, 55)

static void list_redraw(void) {
    lcd_clear(C_BLACK);
    memset(drawn, 0, sizeof drawn); prev[0]=0;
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
        dig_val = ion_desc_get(d, ctrl_dirty ? draft : g_profile.data); dig_min = d->min; dig_max = d->max;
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
    else { const ion_desc_t *d = role_desc(e->idx); if (d) { ion_desc_set(d, edit_block(), v); ctrl_dirty = 1; } }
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

static void warning_line(int baseline, const char *text, int large) {
    const font_t *f = large && font_width(text,&font_m)<=180 ? &font_m :
                      font_width(text,&font_s)<=180 ? &font_s : &font_xs;
    font_draw(296,baseline-f->ascent,text,f,large ? C_WHITE : C_LBL,C_BLACK);
}
static void hall_draw(void) {
    uint8_t motor = confirm_act == ION_ACT_MOTOR_DETECT;
    lcd_clear(C_BLACK);
    icon_draw(26, 18, IC_WARN_BIG, C_YELLOW, C_BLACK);
    font_draw(84, 56 - font_m.ascent, tr(motor ? S_MOTOR_TITLE : S_HALL_TITLE), &font_m, C_YELLOW, C_BLACK);
    icon_draw(20, 78, IC_BIKE, C_LBL, C_BLACK);
    warning_line(120, tr(S_HALL_1), 1);
    warning_line(150, tr(S_HALL_2), 1);
    warning_line(180, tr(S_HALL_3), 1);
    warning_line(212, tr(motor ? S_MOTOR_4 : S_HALL_4), 0);
    warning_line(238, tr(S_BRAKE_ABORT), 0);
    icon_draw(20, 272, IC_KEY_PW, C_GREEN, C_BLACK);
    font_draw(58, 292 - font_s.ascent, tr(S_START), &font_s, C_GREEN, C_BLACK);
    icon_draw(186, 272, IC_KEY_DN, C_LBL, C_BLACK);
    font_draw(224, 292 - font_s.ascent, tr(S_BACK), &font_s, C_LBL, C_BLACK);
}

/* progress of a hall / motor detect: bar from the telemetry while the controller is BUSY, then the result.
 * After a motor detect the controller uses the measured observer values; the next sync copies its block into the
 * profile, so the display keeps them (and pushes them again after a controller reset). */
static void prog_draw(uint8_t v, uint8_t busy) {
    int fresh = prog_shown == 0xffff || !(prog_shown & 256);
    int prior = fresh ? 0 : (prog_shown & 255);
    if (fresh || !busy) {
        lcd_clear(C_BLACK);
        font_draw_box(0, 56-font_m.ascent, LCD_WIDTH,
            tr(prog_act == ION_ACT_MOTOR_DETECT ? S_MOTOR_TITLE : S_HALL_TITLE),
            &font_m, C_WHITE, C_BLACK, 2);
    }
    if (busy) {
        if (fresh) {
            ui_rrect(35,171,410,32,8,C_DIM);
            font_draw_box(0,292-font_s.ascent,LCD_WIDTH,
                (ionlink_caps() & ION_CAP_LEARN_STOP) ? tr_name("DOWN STOP") : tr(S_BRAKE_ABORT),
                &font_s,C_LBL,C_BLACK,2);
        }
        if (fresh || prior != v) {
            char text[8];
            snprintf(text,sizeof text,"%u %%",v);
            font_draw_box(90,150-font_v.ascent,300,text,&font_v,C_CYAN,C_BLACK,2);
            if (v>prior) lcd_fill_rect(40+4*prior,176,4*(v-prior),22,C_CYAN);
        }
        if (fresh || (prog_shown>>9)!=stopping)
            font_draw_box(0,240-font_s.ascent,LCD_WIDTH,stopping ? tr_name("STOPPING") : tr(S_RUNNING),
                          &font_s,C_LBL,C_BLACK,2);
        return;
    }
    int ok = v == ION_PROG_OK;
    const char *t = v == 0xED ? (g_set.lang?"Stopped. Restart controller.":"Zrušeno. Restartujte jednotku.") :
        v == 0xEC ? (g_set.lang?"Overcurrent":"Nadproud") : v == 0xEF ? tr(S_NO_ANSWER) : ok ? tr(S_DONE) : tr(S_FAILED);
    font_draw_box(0, 165 - font_m.ascent, LCD_WIDTH, t, font_width(t,&font_m)>464 ? &font_s : &font_m, ok ? C_GREEN : v==0xED ? C_YELLOW : C_RED, C_BLACK, 2);
    font_draw_box(0, 292 - font_s.ascent, LCD_WIDTH, tr(S_ANY_KEY), &font_s, C_LBL, C_BLACK, 2);
}

static uint8_t prog_handle(void) {
    const ion_telem_t *t = ionlink_telem();
    uint8_t busy = (t->status & ION_ST_BUSY) != 0, v;
    uint8_t ep = buttons_event(BTN_POWER), eu = buttons_event(BTN_UP), ed = buttons_event(BTN_DOWN);
    /* Keep a terminal result visible until a new button event. */
    if (!(prog_shown & 256)) {
        if (ep || eu || ed) { prog_act = 0; list_redraw(); }
        return 1;
    }
    if (!ionlink_comm_ok() || millis()-prog_t0 > 120000) {
        prog_draw(0xEF,0);
        prog_shown=0xEF;
        return 1;
    }
    if (!prog_imported && (busy || !prog_busy_seen) && (ionlink_caps() & ION_CAP_LEARN_STOP) &&
        (ed || buttons_held(BTN_DOWN) || millis()-prog_t0 > 35000 || t->errors)) stopping = 1;
    if (stopping && (busy || !prog_busy_seen) && t->progress != ION_PROG_FAILED)
        ionlink_action(ION_ACT_MOTOR_STOP);
    if (busy) prog_busy_seen = 1;
    if (prog_imported) v = ION_PROG_OK;
    else if (busy) {
        if (t->progress <= 99 && t->progress > last_pct) last_pct = t->progress;
        v = last_pct;
    }
    else if (stopping && !prog_busy_seen && t->progress != ION_PROG_FAILED && millis()-prog_t0 < 3000) {
        v=last_pct; busy=1;
    }
    else if (t->errors & ION_ER_OVERCURRENT) v=0xEC;
    else if (t->errors & ION_ER_LEARN_STOP) v=0xED;
    else if (stopping || t->errors || t->progress == ION_PROG_FAILED) v = ION_PROG_FAILED;
    else if (prog_busy_seen) v = t->progress == ION_PROG_OK ? ION_PROG_OK : ION_PROG_FAILED;
    else if (millis() - prog_t0 > 3000) v = 0xEF;          /* never started */
    else v = 0, busy = 1;                                 /* waiting for the first BUSY telemetry */
    if (!busy && v == ION_PROG_OK && !prog_imported && ionlink_state() == IL_RUN && ionlink_comm_ok()) {
        prog_imported = 1;
        ionlink_import();
    }
    uint16_t key = (uint16_t)(stopping << 9 | busy << 8 | v);
    if (key != prog_shown) { prog_draw(v, busy); prog_shown = key; }
    return 1;
}

#ifdef UISIM
unsigned menu_sim_progress(int start) {
    if (start) {
        prog_act = ION_ACT_HALL_DETECT;
        prog_shown=0xffff; stopping=last_pct=prog_busy_seen=prog_imported=0;
        prog_t0=millis();
    }
    prog_handle();
    return prog_shown & 255;
}

void menu_sim_detect(uint8_t act, uint8_t stage) {
    if (stage == 0) { confirm_act = act; hall_draw(); confirm_act = 0; return; }
    prog_act = act; prog_shown=0xffff; stopping=0;
    prog_draw(stage == 1 ? 40 : stage == 2 ? ION_PROG_OK : ION_PROG_FAILED, stage == 1);
    prog_act = 0;
}
#endif

#ifdef UISIM
int menu_sim_validate(void) {
    const ion_layout_t *l=ionlink_layout();
    uint8_t seen[256]={0};
    for(page=DISPLAY;page<=RESET;page++) {
        build();
        if (!n_entries || E[n_entries-1].kind!=K_NAV) return 1;
        for(int i=0;i<n_entries;i++) {
            char name[80], val[48];
            line_text(&E[i],name,val);
            if(font_width(name,&font_xs)+font_width(val,&font_xs)>LCD_WIDTH-36) {
                printf("FAIL width %s %s\n",name,val); return 2;
            }
            if(E[i].kind!=K_ROLE && E[i].kind!=K_CTRL) continue;
            const ion_desc_t *d=field(&E[i]);
            if(!d || seen[d-l->items]++) return 3;
        }
    }
    for(int i=0;i<l->count;i++) {
        int o=l->items[i].off;
        if(l->layout_id==ION_LAYOUT_EBICS_V1 && fw_hidden(o)) continue;
        if(!seen[i]) { printf("FAIL missing %s\n",l->items[i].name); return 4; }
    }
    return 0;
}
/* real editor: n steps on a field, returns the raw value of the draft */
int32_t menu_sim_edit(uint8_t role, int dir, int n) {
    enter_page(DRIVE);
    for(int i=0;i<n_entries;i++) if(E[i].kind==K_ROLE && E[i].idx==role) sel=(uint8_t)i;
    while(n-->0) change(dir,0);
    const ion_desc_t *d=role_desc(role);
    return (int32_t)ion_get32((ctrl_dirty?draft:g_profile.data)+d->off);
}
void menu_sim_drop(void) { ctrl_dirty=0; }
void menu_sim_page(uint8_t id) { enter_page(id==0 ? ADV : id==1 ? MOTOR : id==2 ? DISPLAY : id==3 ? WEAK : id==4 ? DRIVE : BASIC); }
#endif

static void run_action(uint8_t a) {
    if (!pending_confirm && (a==A_TRIP || a==A_DISP_RESET || a==A_CLEAR_LOG || a==A_REBOOT || a==A_CLEAR)) {
        pending_confirm=a+1;
        lcd_clear(C_BLACK);
        font_draw_box(0,86,LCD_WIDTH,tr_name(act_name[a]),&font_s,C_YELLOW,C_BLACK,2);
        font_draw_box(0,160,LCD_WIDTH,g_set.lang?"Power button to confirm":"Potvrďte vypínačem",&font_s,C_WHITE,C_BLACK,2);
        font_draw_box(0,214,LCD_WIDTH,g_set.lang?"Down to cancel":"Tlačítkem dolů zrušíte akci",&font_s,C_LBL,C_BLACK,2);
        return;
    }
    switch (a) {
    case A_IMPORT:     if (!ctrl_dirty && ionlink_state() == IL_RUN && ionlink_comm_ok()) ionlink_import(); break;
    case A_HALL:       if (ctrl_dirty || !ionlink_comm_ok() || ionlink_state()!=IL_RUN) break; confirm_act = ION_ACT_HALL_DETECT; hall_draw(); break;   /* wheel must be lifted: confirm first */
    case A_MOTOR:      if (ctrl_dirty || !ionlink_comm_ok() || ionlink_state()!=IL_RUN) break; confirm_act = ION_ACT_MOTOR_DETECT; hall_draw(); break;
    case A_CLEAR:      ionlink_action(ION_ACT_CLEAR_ERRORS); break;
    case A_REBOOT:     if (ctrl_dirty) break; ionlink_action(ION_ACT_REBOOT); break;
    case A_TRIP:       menu_trip_reset = 1; break;
    case A_CLEAR_LOG:  errlog_clear(); { uint8_t s = sel; build(); sel = s < n_entries ? s : 0; if(skip(&E[sel])) first_selectable(); memset(drawn, 0, sizeof drawn); prev[0]=0; } break;
    case A_DISP_RESET: settings_reset_display(); disp_dirty = 1; board_backlight(g_set.brightness);
                       enter_page(ROOT); break;
    }
}

static void move(int dir) {
    sel = (uint8_t)((sel + n_entries + dir) % n_entries);
}

uint8_t menu_handle(uint32_t dt) {
    int up = buttons_held(BTN_UP), dn = buttons_held(BTN_DOWN);

    if (blocked) {
        uint8_t ep = buttons_event(BTN_POWER), ed = buttons_event(BTN_DOWN);
        (void)buttons_event(BTN_UP);
        if (ed == EV_CLICK) { ctrl_dirty = blocked = 0; return 0; }
        if (ep == EV_CLICK) { blocked = 0; list_redraw(); }
        return 1;
    }
    if (pending_confirm) {
        uint8_t ep=buttons_event(BTN_POWER), ed=buttons_event(BTN_DOWN);
        (void)buttons_event(BTN_UP);
        if (ed || ep) {
            if (!ed && ep==EV_CLICK) run_action(pending_confirm-1);
            pending_confirm=0;
            list_redraw();
        }
        return 1;
    }
    if (prog_act) return prog_handle();
    if (confirm_act) {
        uint8_t ep = buttons_event(BTN_POWER), ed = buttons_event(BTN_DOWN);
        (void)buttons_event(BTN_UP);
        if (ep == EV_CLICK) {
            ionlink_action(confirm_act);
            prog_act = confirm_act; prog_t0 = millis(); stopping = last_pct = prog_busy_seen = 0; prog_shown = 0xFFFF; prog_imported = 0;
            confirm_act = 0;
            prog_draw(0,1); prog_shown=256;
        }
        else if (ed == EV_CLICK || ep == EV_LONG) { confirm_act = 0; list_redraw(); }
        return 1;
    }
    if (dig_on) {
        uint8_t ep = buttons_event(BTN_POWER), eu = buttons_event(BTN_UP), ed = buttons_event(BTN_DOWN);
        if (ep == EV_LONG) { dig_apply(); dig_on = 0; return save_all(); }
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
        if (both_ms >= 1200) { both_ms = 0; wait_release = 1; enter_page(page_adv ? BASIC : ADV); }
        return 1;
    } else {
        both_ms = 0;
    }

    uint8_t ep = buttons_event(BTN_POWER), eu = buttons_event(BTN_UP), ed = buttons_event(BTN_DOWN);
    if (ep == EV_LONG) { return save_all(); }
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
            if (skip(&E[sel])) return 1;
            if (E[sel].kind == K_NAV) { enter_page(E[sel].idx); return 1; }
            if (E[sel].kind == K_SAVE) return save_all();
            if (E[sel].kind == K_ACT) run_action(E[sel].idx);
            else if (dig_start()) {}
            else if (E[sel].kind != K_ROLE || role_desc(E[sel].idx)) editing = 1;
        }
    }
    if (!pending_confirm && !confirm_act && !prog_act && !dig_on) draw();
    return 1;
}
