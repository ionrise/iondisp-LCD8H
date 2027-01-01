/*
 * iondisp - open firmware for the Kunteng KT-LCD8H (MM32F103RBT6 or AT32F415 board revision).
 *
 * Buttons (riding screen):
 *   UP / DOWN click     assist level +/- (0 .. PAS LEVELS, 3..9)
 *   UP hold             light on/off
 *   DOWN hold           walk assist after 1 s, while held (up to WALK SPEED)
 *   POWER click         next screen: riding / trip / live values / battery
 *   POWER hold (1.2 s)  power off on release (saves odometer and settings)
 *   UP + DOWN hold      first 7 s after power on: settings menu;
 *                       later: INFO page (firmware, chip, controller, link, errors), any key = back
 *                       in the menu: UP/DOWN move, POWER selects, UP+DOWN hold = Basic/Advanced,
 *                       POWER hold = save and exit
 *
 * Controller protocol: IONRISE (protocol/IONRISE_PROTOCOL.md), KT, Bafang, or AUTO
 * (IONRISE, falls back to KT when no IONRISE controller answers within 3 s).
 *
 * Error codes (shown as Exx, text on the info line):
 *   21 overcurrent   22 throttle    23 motor phase  24 hall sensor   25 brake
 *   26 motor hot     27 ctrl hot    28 low voltage  29 high voltage  30 NO COMMUNICATION
 *   31 motor stall   32 torque sensor  33 speed sensor  34 settings rejected
 *   (Bafang controllers: their own codes, e.g. 08 hall, 10 controller hot, 21 speed sensor)
 */
#include "board.h"
#include "system.h"
#include "lcd.h"
#include "buttons.h"
#include "kt_proto.h"
#include "bafang.h"
#include "ionlink.h"
#include "bootshare.h"
#include "ionproto.h"
#include "settings.h"
#include "vbat.h"
#include "ui.h"
#include "menu.h"
#include "ride.h"
#include "errlog.h"
#include "lang.h"
#include <stdio.h>
#include <string.h>

#ifndef FW_VER
#define FW_VER "dev"
#endif

#define COMM_TIMEOUT     1000u   /* KT: ms without a valid frame -> E30 */
#define MENU_WINDOW_MS   7000u   /* UP + DOWN opens the menu only this long after power on */
#define MENU_HOLD_MS     1200u
#define AUTO_FALLBACK_MS 3000u
#define WALK_DELAY_MS    1000u   /* DOWN held this long before walk assist starts */

static ui_data_t d;
static uint32_t odo_mm_frac, boot_ms, last_activity;
static uint8_t use_ion, use_bf, comm_was_ok, last_err;
static int32_t pwr_acc, rid_acc; static uint8_t pwr_n, rid_n;
static uint8_t info_mode, info_wait_release;
static int32_t power_seen = 500, regen_seen = 300;      /* fallback arc scales: highest seen */

/* read by the bootloader: starts this image only if the CRC-32 at _app_end matches */
extern uint32_t _app_end;
__attribute__((section(".app_header"), used))
const app_header_t app_header = { APP_MAGIC, (uint32_t)&_app_end, FW_VER };

static void power_off(void) {
    ui_bye(&d);
    g_set.assist = d.assist;
    settings_save();
    while (buttons_held(BTN_POWER)) { buttons_scan(); wdt_kick(); }  /* off happens on release */
    if (ride_get()->dist_m >= 100)                                   /* the ride summary stays 3 s, POWER skips it */
        for (uint32_t t0 = millis(); millis() - t0 < 3000;) { buttons_scan(); wdt_kick(); if (buttons_held(BTN_POWER)) break; }
    board_power_off();
}

/* ---------- errors: code + text from the controller's error bits ---------- */
static const struct { uint16_t bit; uint8_t code; const char *text; } err_map[] = {
    {ION_ER_OVERCURRENT, 0x21, "OVERCURRENT"},  {ION_ER_THROTTLE, 0x22, "THROTTLE"},
    {ION_ER_PHASE, 0x23, "MOTOR PHASE"},        {ION_ER_HALL, 0x24, "HALL SENSOR"},
    {ION_ER_BRAKE, 0x25, "BRAKE"},              {ION_ER_MOTOR_TEMP, 0x26, "MOTOR HOT"},
    {ION_ER_CTRL_TEMP, 0x27, "CTRL HOT"},       {ION_ER_UNDERVOLTAGE, 0x28, "LOW VOLTAGE"},
    {ION_ER_OVERVOLTAGE, 0x29, "HIGH VOLTAGE"}, {ION_ER_STALL, 0x31, "MOTOR STALL"},
    {ION_ER_LEARN_STOP, 0x35, "LEARN STOP"},
    {ION_ER_TORQUE, 0x32, "TORQUE SENS"},       {ION_ER_SPEED_SENSOR, 0x33, "SPEED SENS"},
    {ION_ER_SETTINGS, 0x34, "SETTINGS"},        {ION_ER_COMM, 0x30, "NO COMMS"},
};
/* Bafang status codes (0x01 normal, 0x03 braking are not faults) */
static const struct { uint8_t code; const char *text; } bf_err[] = {
    {0x04, "THROTTLE"}, {0x05, "THROTTLE ERR"}, {0x06, "LOW VOLTAGE"}, {0x07, "HIGH VOLTAGE"},
    {0x08, "HALL SENSOR"}, {0x09, "MOTOR PHASE"}, {0x10, "CTRL HOT"}, {0x11, "MOTOR HOT"},
    {0x12, "CURRENT SENS"}, {0x13, "BATT TEMP"}, {0x14, "MOTOR HOT"}, {0x15, "CTRL HOT"},
    {0x21, "SPEED SENS"}, {0x25, "TORQUE SENS"}, {0x26, "TORQUE SENS"},
};

static void set_error(uint8_t code, const char *text) { d.err_code = code; d.err_text = text; }

/* full scale of the power arcs: the controller's battery / regen current limits, else the highest seen */
static const ion_desc_t *role_item(uint8_t role) {
    const ion_layout_t *L = use_ion ? ionlink_layout() : 0;
    for (uint8_t i = 0; L && i < L->count; i++) if (L->items[i].role == role) return &L->items[i];
    return 0;
}
static void arc_scales(void) {
    int32_t p = d.power_w;
    if (p > power_seen) power_seen = p;
    if (-p > regen_seen) regen_seen = -p;
    uint32_t mv = d.vbat_mv ? d.vbat_mv : (uint32_t)g_set.cells * 3700u;
    const ion_desc_t *bi = role_item(ROLE_BATT_CURRENT), *ri = role_item(ROLE_REGEN_CURRENT);
    int32_t ia = bi ? ion_desc_get(bi, g_profile.data) : 0, ir = ri ? ion_desc_get(ri, g_profile.data) : 0;
    if (bi && !bi->dec) ia *= 10;
    if (ri && !ri->dec) ir *= 10;
    int32_t pf = ia > 0 ? (int32_t)(ia * mv / 10000u) : power_seen;
    int32_t rf = ir > 0 ? (int32_t)(ir * mv / 10000u) : regen_seen;
    d.power_full_w = (uint16_t)(pf > 30000 ? 30000 : pf < 100 ? 100 : pf);
    const ion_desc_t *pi = role_item(ROLE_PHASE_CURRENT);
    int32_t ip = pi ? ion_desc_get(pi, g_profile.data) : 0;
    if (pi && !pi->dec) ip *= 10;
    d.batt_full_dA = (int16_t)(ia > 0 && ia < 3000 ? ia : 0);
    d.phase_full_dA = (int16_t)(ip > 0 && ip < 3000 ? ip : 0);
    d.regen_full_w = (uint16_t)(rf > 30000 ? 30000 : rf < 100 ? 100 : rf);
}

/* rider: torque sensor (raw ADC, zero learned while not pedalling) x cadence */
static int32_t tq_zero = -1;
static uint16_t tq_still_ms;
static void rider_power(uint16_t raw, uint8_t cad, uint32_t dt) {
    d.torque_dnm = -1; d.rider_w = -1;
    if (raw == 0xFFFF || cad == 255) return;
    g_torque_seen = 1;
    if (cad == 0) {
        if (tq_still_ms < 2000) tq_still_ms = (uint16_t)(tq_still_ms + dt);
        if (tq_zero < 0) tq_zero = raw << 4;
        else if (tq_still_ms >= 2000) tq_zero += ((int32_t)(raw << 4) - tq_zero) >> 4;
    } else tq_still_ms = 0;
    if (tq_zero < 0 || !g_set.ts_gain) return;
    int32_t c = (int32_t)raw - (tq_zero >> 4);
    if (c < 0) c = 0;
    int32_t dnm = c * g_set.ts_gain / 100;                       /* mNm/count -> 0.1 Nm */
    d.torque_dnm = (int16_t)(dnm > 30000 ? 30000 : dnm);
    int32_t w = dnm * cad * 1047 / 100000;                      /* P = T * 2 pi n / 60 */
    d.rider_w = (int16_t)(w > 30000 ? 30000 : w);
}

/* ---------- ride data ---------- */
static void update_ride(uint32_t dt_ms) {
    uint32_t now = millis();
    set_error(0, 0);
    d.rider_w = -1; d.torque_dnm = -1; d.throttle = 255; d.has_assist_used = 0; d.duty = 255;

    if (use_ion) {
        const ion_telem_t *t = ionlink_telem();
        int ok = ionlink_comm_ok();
        d.speed_x10 = (ok && t->speed_x100 != 0xFFFF) ? (uint16_t)(t->speed_x100 / 10u) : 0;
        int32_t p = ok && t->batt_dA != INT16_MIN && t->volt_x100 != UINT16_MAX ? (int32_t)t->volt_x100 * t->batt_dA / 1000 : 0;
        d.power_w = (int16_t)(p > 32767 ? 32767 : p < -32767 ? -32767 : p);
        d.motor_temp_c = ok ? t->motor_temp : -128;
        d.ctrl_temp_c = ok ? t->ctrl_temp : -128;
        d.batt_dA = ok ? t->batt_dA : INT16_MIN;
        d.phase_dA = ok ? t->phase_dA : INT16_MIN;
        d.cadence = ok ? t->cadence : 255;
        d.assist_used = ok ? t->assist_used : 0;
        d.has_assist_used = (uint8_t)ok;
        d.throttle = ok ? t->throttle : 255;
        d.duty = ok ? t->duty : 255;
        if (ok) rider_power(t->torque, t->cadence, dt_ms);
        if (ok && t->volt_x100 && t->volt_x100 != UINT16_MAX) d.vbat_mv = (uint32_t)t->volt_x100 * 10u;
        if (ok) comm_was_ok = 1;
        if (!ok && !ionlink_sync_wait()) set_error(0x30, "NO COMMS");
        else if (ok && !(t->errors & ION_ER_OVERCURRENT) && ionlink_family() == ION_FW_EBICS_LISHUI &&
                 (t->errors & (ION_ER_THROTTLE | ION_ER_STALL)) == (ION_ER_THROTTLE | ION_ER_STALL))
            set_error(0x22, "ADC / THR");
        else if (ok && t->errors) {
            for (unsigned i = 0; i < sizeof err_map / sizeof err_map[0]; i++)
                if (t->errors & err_map[i].bit) { set_error(err_map[i].code, err_map[i].text); break; }
        } else if (ok && t->error_code) set_error(t->error_code, "CTRL ERROR");
        else if (ionlink_settings_rejected()) set_error(0x34, "SETTINGS REJ");
    } else if (use_bf) {
        int ok = bafang_comm_ok(now);
        d.speed_x10 = ok ? (uint16_t)((uint32_t)g_bf.rpm * g_set.wheel_circ_mm * 6u / 10000u) : 0;
        d.batt_dA = ok ? (int16_t)(g_bf.amp_x2 * 5) : INT16_MIN;
        d.power_w = ok ? (int16_t)((int32_t)d.vbat_mv * g_bf.amp_x2 / 2000) : 0;
        d.motor_temp_c = d.ctrl_temp_c = -128; d.phase_dA = INT16_MIN; d.cadence = 255; d.assist_used = 0;
        if (!ok) { if (g_bf.ok || now - boot_ms > AUTO_FALLBACK_MS) set_error(0x30, "NO COMMS"); }
        else {
            comm_was_ok = 1;
            for (unsigned i = 0; i < sizeof bf_err / sizeof bf_err[0]; i++)
                if (g_bf.status == bf_err[i].code) { set_error(g_bf.status, bf_err[i].text); break; }
        }
    } else {
        uint16_t per = g_kt_rx.wheel_period_ms;
        d.speed_x10 = (per > 0 && per < 3000) ? (uint16_t)(36u * g_set.wheel_circ_mm / per) : 0;
        d.power_w = (int16_t)g_kt_rx.power_w;
        d.motor_temp_c = g_kt_rx.motor_temp_c;
        d.ctrl_temp_c = -128; d.batt_dA = INT16_MIN; d.phase_dA = INT16_MIN; d.cadence = 255; d.assist_used = 0;
        int lost = (uint32_t)(now - g_kt_rx.last_rx_ms) > COMM_TIMEOUT || !g_kt_rx.frames_ok;
        if (lost) { d.speed_x10 = 0; d.power_w = 0; set_error(0x30, "NO COMMS"); }
        else { comm_was_ok = 1; if (g_kt_rx.error) set_error(g_kt_rx.error, "CTRL ERROR"); }
    }
    /* no speed in the first second after the link came up (a KT controller reports 655 km/h right after power on),
     * no power below 11 W (a few W of noise when nothing runs) */
    static uint32_t link_ms;
    if (!comm_was_ok || (use_ion && !ionlink_comm_ok())) link_ms = 0;
    else if (!link_ms) link_ms = now ? now : 1u;
    if (!link_ms || now - link_ms < 1000u || now - boot_ms < 1000u) d.speed_x10 = 0;
    if (d.power_w > -11 && d.power_w < 11) d.power_w = 0;
    if (d.rider_w > 0 && d.rider_w < 11) d.rider_w = 0;
    arc_scales();

    /* error log: every new fault once (E30 only after the link had worked in this power cycle) */
    if (d.err_code && d.err_code != last_err && (d.err_code != 0x30 || comm_was_ok)) errlog_add(d.err_code, g_set.odo_m);
    last_err = d.err_code;

    /* ride computer: statistics, state of charge, range */
    if (menu_trip_reset) { menu_trip_reset = 0; ride_reset_trip(); }
    {   /* cell count from the controller's full-charge voltage (EBiCS): 4.2 V per cell; a wrong BATT CELLS
         * setting made 42 V of a 10S pack read 15 % */
        uint32_t full = ionlink_batt_full_mv();
        uint8_t c = (uint8_t)((full + 2100u) / 4200u);
        if (full && c >= 7 && c <= 24 && c != g_set.cells) { g_set.cells = c; settings_save(); ride_soc_restart(); }
    }
    ride_set_level(d.assist, d.walk);
    /* battery % starts from the resting voltage: the controller's, after 1 s of link. The display's own VBAT input
     * (uncalibrated) before the link set a wrong start, then the resting pull walked the % down by itself */
    uint32_t ride_mv = (use_ion && (!link_ms || now - link_ms < 1000u)) ? 0 : d.vbat_mv;
    ride_update(dt_ms, d.speed_x10, ride_mv, d.batt_dA == INT16_MIN ? RIDE_NO_CURRENT : (int32_t)d.batt_dA * 100,
                d.power_w);
    ride_rider(dt_ms, d.cadence, d.rider_w);
    const ride_t *r = ride_get();
    d.trip_m = r->dist_m;
    d.batt_pct = r->soc;

    uint32_t mm = (uint32_t)d.speed_x10 * dt_ms / 36u;
    odo_mm_frac += mm;
    g_set.odo_m += odo_mm_frac / 1000u; odo_mm_frac %= 1000u;
    d.odo_m = g_set.odo_m;

    pwr_acc += d.power_w; pwr_n++;
    if (d.rider_w >= 0) { rid_acc += d.rider_w; rid_n++; }
    if (pwr_n >= 10) {                                       /* 1 per second */
        ui_power_sample((int16_t)(pwr_acc / pwr_n), rid_n ? (int16_t)(rid_acc / rid_n) : -1);
        pwr_acc = 0; pwr_n = 0; rid_acc = 0; rid_n = 0;
    }
}

/* ---------- INFO page ---------- */
static void show_info(void) {
    static char v[7][40];
    static const char *names[7];
    const int ids[7] = {S_I_FW, S_I_CHIP, S_I_PANEL, S_I_CTRL, S_I_LINK, S_I_UPTIME, S_I_ERRORS};
    for (int i = 0; i < 7; i++) names[i] = tr(ids[i]);
    const char *dt = __DATE__;                                  /* "Nov 26 2026" */
    snprintf(v[0], sizeof v[0], "%s  %.6s", FW_VER, dt);
    snprintf(v[1], sizeof v[1], "%s  %lu MHz", chip_is_at32() ? "AT32F415" : "MM32F103", (unsigned long)(g_hclk / 1000000u));
    uint32_t id = g_lcd_id & 0xFFFF;
    if (id == 0x9488) strcpy(v[2], "ILI9488"); else if (id == 0x7796) strcpy(v[2], "ST7796");
    else snprintf(v[2], sizeof v[2], "0x%06lX", (unsigned long)(g_lcd_id & 0xFFFFFF));
    uint32_t ok = 0, bad = 0;
    if (use_ion) {
        if (!ionlink_ever_linked()) strcpy(v[3], "IONRISE");
        else snprintf(v[3], sizeof v[3], "%s %u.%u · IONRISE", ionlink_family() == ION_FW_EBICS_LISHUI ? "Lishui" :
                      ionlink_family() == ION_FW_EBICS_KUNTENG ? "KT" : "?", ionlink_fw_version() >> 8, ionlink_fw_version() & 0xFF);
        ionlink_stats(&ok, &bad);
    } else if (use_bf) { strcpy(v[3], "Bafang"); ok = g_bf.ok; bad = g_bf.bad; }
    else { strcpy(v[3], "KT"); ok = g_kt_rx.frames_ok; bad = g_kt_rx.frames_bad; }
    if (ok + bad) {
        uint32_t q = (uint32_t)((uint64_t)ok * 1000u / (ok + bad));
        snprintf(v[4], sizeof v[4], "%lu%c%lu %%  ·  %lu %s", (unsigned long)(q / 10), g_set.lang ? '.' : ',',
                 (unsigned long)(q % 10), (unsigned long)bad, tr(S_ERRS));
    } else strcpy(v[4], "-");
    uint32_t s = millis() / 1000u;
    snprintf(v[5], sizeof v[5], "%lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
    /* errors: codes in the log with how often each appears (newest first) */
    uint8_t codes[4] = {0}, cnt[4] = {0}, nc = 0;
    for (uint8_t i = 0; i < errlog_count(); i++) {
        uint8_t c; uint32_t o; errlog_get(i, &c, &o);
        uint8_t j = 0;
        while (j < nc && codes[j] != c) j++;
        if (j == nc && nc < 4) { codes[nc] = c; nc++; }
        if (j < 4) cnt[j]++;
    }
    int n = 0;
    v[6][0] = 0;
    for (uint8_t j = 0; j < nc && j < 3; j++)
        n += snprintf(v[6] + n, sizeof v[6] - n, "%sE%02X ×%u", j ? "   " : "", codes[j], cnt[j]);
    if (!nc) strcpy(v[6], tr(S_NONE));
    const char *vals[7] = {v[0], v[1], v[2], v[3], v[4], v[5], v[6]};
    ui_info(names, vals, 7, nc ? 6 : -1);
}

/* ---------- buttons on the riding screen ---------- */
static uint16_t both_held_ms, down_ms;
static uint8_t walk_req, walk_used, walk_cut;

static void handle_buttons_main(int *in_menu, uint32_t dt) {
    int up = buttons_held(BTN_UP), dn = buttons_held(BTN_DOWN);
    if (info_mode) {                                         /* INFO: any key (after release) = back */
        uint8_t ep = buttons_event(BTN_POWER), eu = buttons_event(BTN_UP), ed = buttons_event(BTN_DOWN);
        if (info_wait_release) { if (!up && !dn) info_wait_release = 0; return; }
        if (ep || eu || ed) { info_mode = 0; ui_full_redraw(); }
        return;
    }
    if (up && dn) {
        /* UP + DOWN together: menu (first 7 s), INFO later; eat the single-button events */
        (void)buttons_event(BTN_UP); (void)buttons_event(BTN_DOWN);
        both_held_ms = (uint16_t)(both_held_ms + dt);
        walk_req = 0; walk_used = 1; d.walk = 0;
        if (both_held_ms >= MENU_HOLD_MS) {
            both_held_ms = 0;
            if (millis() - boot_ms < MENU_WINDOW_MS) { *in_menu = 1; menu_enter(); }
            else { info_mode = 1; info_wait_release = 1; ui_full_redraw(); show_info(); }
        }
        return;
    }
    both_held_ms = 0;

    uint8_t ep = buttons_event(BTN_POWER), eu = buttons_event(BTN_UP), ed = buttons_event(BTN_DOWN);
    if (ep || eu || ed) last_activity = millis();
    if (ep == EV_LONG) power_off();
    if (ep == EV_CLICK) ui_next_screen();
    if (eu == EV_CLICK && d.assist < g_set.pas_levels) d.assist++;
    if (eu == EV_LONG) d.light = !d.light;
    if (ed == EV_CLICK && !walk_used && d.assist > 0) d.assist--;    /* not after walk assist */

    /* walk assist: DOWN held 1 s; stops above the walk speed limit and resumes a little below it
     * (IONRISE controllers regulate to the limit themselves, the display only cuts off as a backup) */
    if (dn && !buttons_held(BTN_POWER)) {
        if (down_ms < WALK_DELAY_MS) down_ms = (uint16_t)(down_ms + dt);
        if (down_ms >= WALK_DELAY_MS) { walk_req = 1; walk_used = 1; }
    } else {
        down_ms = 0; walk_req = 0;
        if (!dn) walk_used = 0;
    }
    int lim = g_set.walk_kmh_x10, margin = use_ion ? 10 : 5;
    if (walk_cut) { if (d.speed_x10 + 3 < lim) walk_cut = 0; }
    else if (d.speed_x10 > lim + margin) walk_cut = 1;
    d.walk = walk_req && !walk_cut;
}

/* ---------- controller link ---------- */
static uint8_t assist_byte(void) {
    if (d.assist == 0 || d.assist > 9) return 0;
    return (uint8_t)((g_set.level_pct[d.assist - 1] * 255u + 50u) / 100u);
}

static void send_kt(void) {
    uint8_t lvl = d.assist;
    if (g_set.pas_levels > 5) lvl = (uint8_t)((d.assist * 5u + g_set.pas_levels - 1u) / g_set.pas_levels);  /* KT has 5 */
    kt_tx_t t = {
        .assist = d.walk ? 6 : lvl, .light = d.light,
        .max_speed = g_set.max_speed, .wheel_code = g_set.wheel_code,
        .p1 = g_set.p1, .p2 = g_set.p2, .p3 = g_set.p3, .p4 = g_set.p4, .p5 = g_set.p5,
        .c1 = g_set.c1, .c2 = g_set.c2, .c4 = g_set.c4, .c5 = g_set.c5,
        .c12 = g_set.c12, .c13 = g_set.c13, .c14 = g_set.c14,
    };
    kt_send(&t);
}

static void update_ion_control(void) {
    uint8_t f = (uint8_t)((d.light ? ION_CF_LIGHT : 0) | (d.walk ? ION_CF_WALK : 0));
    ionlink_control(assist_byte(), d.assist, g_set.pas_levels, f, 0, 100, g_set.walk_kmh_x10);
}

int main(void) {
    board_init();          /* latches power first */
    systick_init();
    settings_load();
    if (g_set.pas_levels < 3 || g_set.pas_levels > 9) settings_default_levels();
    d.assist = g_set.assist <= g_set.pas_levels ? g_set.assist : 1;
    d.odo_m = g_set.odo_m;
    boot_ms = millis();
    ride_init();
    errlog_init();
    d.motor_temp_c = d.ctrl_temp_c = -128; d.batt_dA = d.phase_dA = INT16_MIN; d.cadence = 255;
    d.rider_w = -1; d.torque_dnm = -1; d.throttle = 255;
    d.power_full_w = 500; d.regen_full_w = 300; d.duty = 255;

    lcd_init();
    ui_boot_logo();
    vbat_init();
    kt_init();
    use_bf = g_set.proto == PROTO_BAFANG;
    use_ion = g_set.proto != PROTO_KT && !use_bf;
    if (use_ion) ionlink_init();
    if (use_bf) bafang_init();
    for (int b = 0; b <= g_set.brightness; b += 2) {             /* fade in, link already starting */
        board_backlight((uint8_t)b);
        for (uint32_t t = millis(); millis() - t < 12;) if (use_ion) ionlink_poll(millis());
    }
    for (uint32_t t = millis(); millis() - t < 900;) if (use_ion) ionlink_poll(millis());

    /* wait for power button release so the first press isn't an event */
    for (int i = 0; i < 5; i++) { buttons_scan(); delay_ms(10); }
    for (uint32_t t0 = millis(); buttons_held(BTN_POWER) && millis() - t0 < 10000;) {
        buttons_scan(); delay_ms(10);
        if (use_ion) ionlink_poll(millis());
    }
    for (int b = 0; b < BTN_COUNT; b++) (void)buttons_event(b);
    ui_full_redraw();
    board_backlight(g_set.brightness);
    wdt_init();

    int in_menu = 0;
    uint8_t night_applied = 0;
    last_activity = millis();
    uint32_t t_btn = 0, t_tx = 0, t_ui = millis(), t_ride = 0, t_save = millis(), t_info = 0;
    uint32_t odo_saved = g_set.odo_m;

    for (;;) {
        uint32_t now = millis();
        wdt_kick();
        if (g_boot_req) {                       /* firmware update from the PC */
            g_set.assist = d.assist;
            settings_save();
            board_backlight(0);
            BOOT_REQ = BOOT_REQ_MAGIC;
            system_reset();
        }

        if (now - t_btn >= 10) { t_btn = now; buttons_scan(); }

        if (use_ion) {
            update_ion_control();
            ionlink_poll(now);
            /* AUTO: no IONRISE controller answered -> KT protocol for this power cycle */
            if (g_set.proto == PROTO_AUTO && !ionlink_ever_linked() && !ionlink_sync_wait()) {
                ionlink_stop();
                use_ion = 0;
            }
        } else if (use_bf) {
            bafang_control(d.assist, g_set.pas_levels, d.walk, d.light, g_set.max_speed, g_set.wheel_circ_mm);
            bafang_poll(now);
        } else if (now - t_tx >= 100) {
            t_tx = now;
            send_kt();
        }

        if (now - t_ride >= 100) { update_ride(now - t_ride); t_ride = now; }

        if (now - t_ui >= 150) {
            uint32_t dt = now - t_ui;
            t_ui = now;
            uint32_t own = vbat_mv();                     /* keeps the filter running */
            if (!use_ion || !ionlink_comm_ok()) d.vbat_mv = own;
            if (in_menu) {
                if (!menu_handle(dt)) { in_menu = 0; ui_full_redraw(); night_applied = 255; }
            } else {
                handle_buttons_main(&in_menu, dt);
                if (info_mode) { if (now - t_info >= 1000) { t_info = now; show_info(); } }
                else if (!in_menu) ui_update(&d);
            }
            /* night mode: dimmer backlight while the light is on */
            if (!in_menu && d.light != night_applied) {
                night_applied = d.light;
                board_backlight(d.light ? (g_set.night_pct ? g_set.night_pct : 40) : g_set.brightness);
            }
        }

        /* auto power-off after auto_off_min without buttons or wheel movement */
        if (d.speed_x10 > 0 || in_menu) last_activity = now;
        if (g_set.auto_off_min &&
            (int32_t)(millis() - last_activity) > (int32_t)(g_set.auto_off_min * 60000UL)) power_off();

        /* save odometer while stopped, at most every 5 min, only if it moved >= 100 m */
        if (d.speed_x10 == 0 && now - t_save > 300000u && g_set.odo_m - odo_saved >= 100) {
            t_save = now; odo_saved = g_set.odo_m; settings_save();
        }
    }
}
