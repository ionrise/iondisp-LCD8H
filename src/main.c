/*
 * Open firmware for Kunteng KT-LCD8H (MM32F103RBT6 board revision).
 *
 * Buttons (main screen):
 *   UP / DOWN click   assist level +/-
 *   UP long           toggle light
 *   DOWN hold         walk assist (while held)
 *   POWER click       cycle bottom field (trip / odo / motor temp / voltage)
 *   POWER long (1.2s) power off on release (saves odometer and settings)
 *   POWER+UP long     settings menu (brightness, units, wheel, P/C parameters...)
 *
 * Boot: IONRISE logo with backlight fade-in. ~2 s watchdog runs after boot.
 */
#include "board.h"
#include "system.h"
#include "lcd.h"
#include "buttons.h"
#include "kt_proto.h"
#include "settings.h"
#include "vbat.h"
#include "ui.h"

#define ASSIST_MAX     5
#define COMM_TIMEOUT   1000   /* ms without a valid frame -> E30 */

static ui_data_t d;
static uint32_t trip_mm_frac, odo_mm_frac;

static void power_off(void) {
    ui_message("BYE");
    g_set.assist = d.assist;
    settings_save();
    while (buttons_held(BTN_POWER)) { buttons_scan(); wdt_kick(); }  /* off happens on release */
    board_power_off();
}

static void update_ride(uint32_t dt_ms) {
    uint16_t per = g_kt_rx.wheel_period_ms;
    /* mm per ms = m/s ; km/h*10 = 36 * mm/ms */
    d.speed_x10 = (per > 0 && per < 3000) ? (uint16_t)(36u * g_set.wheel_circ_mm / per) : 0;

    uint32_t mm = (uint32_t)d.speed_x10 * dt_ms / 36u;
    trip_mm_frac += mm;  odo_mm_frac += mm;
    d.trip_m += trip_mm_frac / 1000u; trip_mm_frac %= 1000u;
    g_set.odo_m += odo_mm_frac / 1000u; odo_mm_frac %= 1000u;
    d.odo_m = g_set.odo_m;

    d.power_w = g_kt_rx.power_w;
    d.motor_temp_c = g_kt_rx.motor_temp_c;
    int lost = (uint32_t)(millis() - g_kt_rx.last_rx_ms) > COMM_TIMEOUT || !g_kt_rx.frames_ok;
    d.error = lost ? 30 : g_kt_rx.error;
    if (lost) { d.speed_x10 = 0; d.power_w = 0; }
}

static uint32_t last_activity;

static void handle_buttons_main(int *in_menu) {
    uint8_t ep = buttons_event(BTN_POWER), eu = buttons_event(BTN_UP), ed = buttons_event(BTN_DOWN);
    if (ep || eu || ed) last_activity = millis();

    if (buttons_held(BTN_POWER) && eu == EV_LONG) { *in_menu = 1; ui_menu_enter(); return; }
    if (ep == EV_LONG && !buttons_held(BTN_UP)) power_off();
    if (ep == EV_CLICK) ui_main_next_field();
    if (eu == EV_CLICK && d.assist < ASSIST_MAX) d.assist++;
    if (eu == EV_LONG) d.light = !d.light;
    if (ed == EV_CLICK && d.assist > 0) d.assist--;
    d.walk = buttons_held(BTN_DOWN) && !buttons_held(BTN_POWER) && d.speed_x10 < 60;
}

static void send_to_controller(void) {
    kt_tx_t t = {
        .assist = d.walk ? 6 : d.assist, .light = d.light,
        .max_speed = g_set.max_speed, .wheel_code = g_set.wheel_code,
        .p1 = g_set.p1, .p2 = g_set.p2, .p3 = g_set.p3, .p4 = g_set.p4, .p5 = g_set.p5,
        .c1 = g_set.c1, .c2 = g_set.c2, .c4 = g_set.c4, .c5 = g_set.c5,
        .c12 = g_set.c12, .c13 = g_set.c13, .c14 = g_set.c14,
    };
    kt_send(&t);
}

int main(void) {
    board_init();          /* latches power first */
    systick_init();
    settings_load();
    d.assist = g_set.assist <= ASSIST_MAX ? g_set.assist : 1;
    d.odo_m = g_set.odo_m;

    lcd_init();
    ui_boot_logo();
    for (int b = 0; b <= g_set.brightness; b += 2) { board_backlight((uint8_t)b); delay_ms(12); }  /* fade in */
    vbat_init();
    kt_init();
    delay_ms(900);

    /* wait for power button release so the first press isn't an event */
    for (int i = 0; i < 5; i++) { buttons_scan(); delay_ms(10); }   /* settle debounce */
    for (uint32_t t0 = millis(); buttons_held(BTN_POWER) && millis() - t0 < 10000;) {
        buttons_scan(); delay_ms(10);
    }
    /* drop events from the power-on press (else its long-press would switch off) */
    for (int b = 0; b < BTN_COUNT; b++) (void)buttons_event(b);
    ui_main_full_redraw();
    board_backlight(g_set.brightness);
    wdt_init();

    int in_menu = 0;
    last_activity = millis();
    uint32_t t_btn = 0, t_tx = 0, t_ui = 0, t_ride = 0, t_save = millis();
    uint32_t odo_saved = g_set.odo_m;

    for (;;) {
        uint32_t now = millis();
        wdt_kick();

        if (now - t_btn >= 10) { t_btn = now; buttons_scan(); }

        if (now - t_tx >= 100) { t_tx = now; send_to_controller(); }

        if (now - t_ride >= 100) { update_ride(now - t_ride); t_ride = now; }

        if (now - t_ui >= 150) {
            t_ui = now;
            d.vbat_mv = vbat_mv();
            d.batt_pct = vbat_percent(d.vbat_mv, g_set.cells);
            if (in_menu) {
                if (!ui_menu_handle()) { in_menu = 0; ui_main_full_redraw(); }
            } else {
                handle_buttons_main(&in_menu);
                if (!in_menu) ui_main_update(&d);
            }
        }

        /* auto power-off after AUTO_OFF_MS without buttons or wheel movement */
        if (d.speed_x10 > 0 || in_menu) last_activity = now;
        /* millis(), not 'now': a button handler may have set last_activity after 'now' */
        if ((int32_t)(millis() - last_activity) > (int32_t)AUTO_OFF_MS) power_off();

        /* save odometer while stopped, at most every 5 min, only if it moved >= 100 m */
        if (d.speed_x10 == 0 && now - t_save > 300000u && g_set.odo_m - odo_saved >= 100) {
            t_save = now; odo_saved = g_set.odo_m; settings_save();
        }
    }
}
