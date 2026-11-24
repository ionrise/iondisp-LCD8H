/*
 * iondisp - open firmware for the Kunteng KT-LCD8H (MM32F103RBT6 board revision).
 *
 * Buttons (riding screen):
 *   UP / DOWN click     assist level +/- (0 .. PAS LEVELS, 3..9)
 *   UP hold             light on/off
 *   DOWN hold           walk assist (while held)
 *   POWER click         next screen: riding / trip statistics / motor and battery
 *   POWER hold (1.2 s)  power off on release (saves odometer and settings)
 *   UP + DOWN hold      settings menu (only during the first 7 s after power on);
 *                       in the menu: UP/DOWN move, POWER selects, UP+DOWN hold = Basic/Advanced,
 *                       POWER hold = save and exit
 *
 * Controller protocol: IONRISE (protocol/IONRISE_PROTOCOL.md), KT, or AUTO
 * (IONRISE, falls back to KT when no IONRISE controller answers within 3 s).
 *
 * Error codes (shown as Exx, text on the info line):
 *   21 overcurrent   22 throttle    23 motor phase  24 hall sensor   25 brake
 *   26 motor hot     27 ctrl hot    28 low voltage  29 high voltage  30 NO COMMUNICATION
 *   31 motor stall   32 torque sensor  33 speed sensor  34 settings rejected
 */
#include "board.h"
#include "system.h"
#include "lcd.h"
#include "buttons.h"
#include "kt_proto.h"
#include "ionlink.h"
#include "ionproto.h"
#include "settings.h"
#include "vbat.h"
#include "ui.h"
#include "menu.h"
#include "ride.h"
#include "errlog.h"
#include "lang.h"

#define COMM_TIMEOUT     1000u   /* KT: ms without a valid frame -> E30 */
#define MENU_WINDOW_MS   7000u   /* UP + DOWN opens the menu only this long after power on */
#define MENU_HOLD_MS     1200u
#define AUTO_FALLBACK_MS 3000u

static ui_data_t d;
static uint32_t odo_mm_frac, boot_ms, last_activity;
static uint8_t use_ion, comm_was_ok, last_err;
static int32_t pwr_acc; static uint8_t pwr_n;

static void power_off(void) {
    ui_message(tr(S_BYE));
    g_set.assist = d.assist;
    settings_save();
    while (buttons_held(BTN_POWER)) { buttons_scan(); wdt_kick(); }  /* off happens on release */
    board_power_off();
}

/* ---------- errors: code + text from the controller's error bits ---------- */
static const struct { uint16_t bit; uint8_t code; const char *text; } err_map[] = {
    {ION_ER_OVERCURRENT, 0x21, "OVERCURRENT"},  {ION_ER_THROTTLE, 0x22, "THROTTLE"},
    {ION_ER_PHASE, 0x23, "MOTOR PHASE"},        {ION_ER_HALL, 0x24, "HALL SENSOR"},
    {ION_ER_BRAKE, 0x25, "BRAKE"},              {ION_ER_MOTOR_TEMP, 0x26, "MOTOR HOT"},
    {ION_ER_CTRL_TEMP, 0x27, "CTRL HOT"},       {ION_ER_UNDERVOLTAGE, 0x28, "LOW VOLTAGE"},
    {ION_ER_OVERVOLTAGE, 0x29, "HIGH VOLTAGE"}, {ION_ER_STALL, 0x31, "MOTOR STALL"},
    {ION_ER_TORQUE, 0x32, "TORQUE SENS"},       {ION_ER_SPEED_SENSOR, 0x33, "SPEED SENS"},
    {ION_ER_SETTINGS, 0x34, "SETTINGS"},        {ION_ER_COMM, 0x30, "NO COMMS"},
};

static void set_error(uint8_t code, const char *text) { d.err_code = code; d.err_text = text; }

/* ---------- ride data ---------- */
static void update_ride(uint32_t dt_ms) {
    uint32_t now = millis();
    set_error(0, 0);

    if (use_ion) {
        const ion_telem_t *t = ionlink_telem();
        int ok = ionlink_comm_ok();
        d.speed_x10 = (ok && t->speed_x100 != 0xFFFF) ? (uint16_t)(t->speed_x100 / 10u) : 0;
        int32_t p = ok ? (int32_t)t->volt_x100 * t->batt_dA / 1000 : 0;
        d.power_w = (int16_t)(p > 32767 ? 32767 : p < -32767 ? -32767 : p);
        d.motor_temp_c = ok ? t->motor_temp : -128;
        d.ctrl_temp_c = ok ? t->ctrl_temp : -128;
        d.batt_dA = ok ? t->batt_dA : INT16_MIN;
        d.phase_dA = ok ? t->phase_dA : INT16_MIN;
        d.cadence = ok ? t->cadence : 255;
        d.assist_used = ok ? t->assist_used : 0;
        if (ok && t->volt_x100) d.vbat_mv = (uint32_t)t->volt_x100 * 10u;
        if (ok) comm_was_ok = 1;
        if (!ok && (ionlink_ever_linked() || now - boot_ms > AUTO_FALLBACK_MS)) set_error(0x30, "NO COMMS");
        else if (ionlink_settings_rejected()) set_error(0x34, "SETTINGS REJ");
        else if (ok && t->errors) {
            for (unsigned i = 0; i < sizeof err_map / sizeof err_map[0]; i++)
                if (t->errors & err_map[i].bit) { set_error(err_map[i].code, err_map[i].text); break; }
        } else if (ok && t->error_code) set_error(t->error_code, "CTRL ERROR");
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

    /* error log: every new fault once (E30 only after the link had worked in this power cycle) */
    if (d.err_code && d.err_code != last_err && (d.err_code != 0x30 || comm_was_ok)) errlog_add(d.err_code, g_set.odo_m);
    last_err = d.err_code;

    /* ride computer: statistics, state of charge, range */
    if (menu_trip_reset) { menu_trip_reset = 0; ride_reset_trip(); }
    ride_update(dt_ms, d.speed_x10, d.vbat_mv, d.batt_dA == INT16_MIN ? RIDE_NO_CURRENT : (int32_t)d.batt_dA * 100,
                d.power_w);
    const ride_t *r = ride_get();
    d.trip_m = r->dist_m;
    d.batt_pct = r->soc;

    uint32_t mm = (uint32_t)d.speed_x10 * dt_ms / 36u;
    odo_mm_frac += mm;
    g_set.odo_m += odo_mm_frac / 1000u; odo_mm_frac %= 1000u;
    d.odo_m = g_set.odo_m;

    pwr_acc += d.power_w; pwr_n++;
    if (pwr_n >= 10) { ui_power_sample((int16_t)(pwr_acc / pwr_n)); pwr_acc = 0; pwr_n = 0; }   /* 1 per second */
}

/* ---------- buttons on the riding screen ---------- */
static uint16_t both_held_ms;

static void handle_buttons_main(int *in_menu, uint32_t dt) {
    int up = buttons_held(BTN_UP), dn = buttons_held(BTN_DOWN);
    if (up && dn) {
        /* UP + DOWN together: menu (first 7 s only); eat the single-button events */
        (void)buttons_event(BTN_UP); (void)buttons_event(BTN_DOWN);
        both_held_ms = (uint16_t)(both_held_ms + dt);
        d.walk = 0;
        if (both_held_ms >= MENU_HOLD_MS && millis() - boot_ms < MENU_WINDOW_MS) {
            both_held_ms = 0;
            *in_menu = 1;
            menu_enter();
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
    if (ed == EV_CLICK && d.assist > 0) d.assist--;
    d.walk = dn && !buttons_held(BTN_POWER) && d.speed_x10 < 60;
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
    ionlink_control(assist_byte(), d.assist, g_set.pas_levels, f, 0, 100);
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

    lcd_init();
    ui_boot_logo();
    vbat_init();
    kt_init();
    use_ion = g_set.proto != 2;
    if (use_ion) ionlink_init();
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
    uint32_t t_btn = 0, t_tx = 0, t_ui = millis(), t_ride = 0, t_save = millis();
    uint32_t odo_saved = g_set.odo_m;

    for (;;) {
        uint32_t now = millis();
        wdt_kick();

        if (now - t_btn >= 10) { t_btn = now; buttons_scan(); }

        if (use_ion) {
            update_ion_control();
            ionlink_poll(now);
            /* AUTO: no IONRISE controller answered -> KT protocol for this power cycle */
            if (g_set.proto == 0 && !ionlink_ever_linked() && now - boot_ms > AUTO_FALLBACK_MS) {
                ionlink_stop();
                use_ion = 0;
            }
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
                if (!in_menu) ui_update(&d);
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
