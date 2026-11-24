/*
 * uisim.c - renders the real iondisp screens (ui.c, menu.c, font.c, lang.c, ride.c) on the PC
 * into PPM images through a fake LCD. Build: make uisim  ->  build/ui_*.ppm (+ PNG via tools)
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "board.h"
#include "lcd.h"
#include "font.h"
#include "ui.h"
#include "menu.h"
#include "settings.h"
#include "ride.h"
#include "lang.h"
#include "errlog.h"
#include "ionlink.h"
#include "ion_desc.h"
#include "buttons.h"

/* ---------------- fake LCD ---------------- */
static uint16_t fb[LCD_HEIGHT][LCD_WIDTH];
static int wx0, wy0, wx1, wy1, cx, cy;
void lcd_init(void) {}
void lcd_fill_rect(int x, int y, int w, int h, uint16_t c) {
    for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++)
        if (i >= 0 && j >= 0 && i < LCD_WIDTH && j < LCD_HEIGHT) fb[j][i] = c;
}
void lcd_clear(uint16_t c) { lcd_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, c); }
void lcd_stream_begin(int x, int y, int w, int h) { wx0 = x; wy0 = y; wx1 = x + w - 1; wy1 = y + h - 1; cx = x; cy = y; }
void lcd_stream_pixel(uint16_t c) {
    if (cx >= 0 && cy >= 0 && cx < LCD_WIDTH && cy < LCD_HEIGHT) fb[cy][cx] = c;
    if (++cx > wx1) { cx = wx0; cy++; }
}
void lcd_stream_end(void) {}
void lcd_rle_mono(int x, int y, int w, int h, const uint8_t *rle, unsigned len, uint16_t fg, uint16_t bg) {
    lcd_stream_begin(x, y, w, h);
    int on = 0; uint32_t run = 0;
    for (unsigned i = 0; i < len; i++) {
        run += rle[i];
        if (rle[i] == 255) continue;
        while (run--) lcd_stream_pixel(on ? fg : bg);
        run = 0; on = !on;
    }
}
int lcd_text(int x, int y, const char *s, int scale, uint16_t fg, uint16_t bg) { (void)y; (void)s; (void)scale; (void)fg; (void)bg; return x; }

static void save(const char *name) {
    char path[128]; snprintf(path, sizeof path, "build/ui_%s.ppm", name);
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", LCD_WIDTH, LCD_HEIGHT);
    for (int y = 0; y < LCD_HEIGHT; y++) for (int x = 0; x < LCD_WIDTH; x++) {
        uint16_t c = fb[y][x];
        uint8_t px[3] = {(uint8_t)((c >> 11) << 3), (uint8_t)(((c >> 5) & 63) << 2), (uint8_t)((c & 31) << 3)};
        fwrite(px, 1, 3, f);
    }
    fclose(f);
    printf("wrote %s\n", path);
}

/* ---------------- stubs for the platform ---------------- */
settings_t g_set;
void settings_save(void) {}
void settings_default_levels(void) { static const uint8_t l[9] = {40, 55, 70, 85, 95}; memcpy(g_set.level_pct, l, 9); }
void settings_reset_display(void) {}
void settings_store_page(uint32_t a, const void *d, unsigned n) { (void)a; (void)d; (void)n; }
void settings_program(uint32_t a, const void *d, unsigned n) { (void)a; (void)d; (void)n; }
void board_backlight(uint8_t p) { (void)p; }
uint32_t vbat_mv(void) { return 50600; }

static uint8_t ev[3];
uint8_t buttons_event(int b) { uint8_t e = ev[b]; ev[b] = 0; return e; }
int buttons_held(int b) { (void)b; return 0; }
void buttons_scan(void) {}

uint8_t errlog_count(void) { return 3; }
void errlog_get(uint8_t i, uint8_t *c, uint32_t *o) { static const uint8_t cs[] = {0x30, 0x26, 0x24}; *c = cs[i]; *o = 1234500 - i * 80000u; }
void errlog_clear(void) {}

ion_profile_t g_profile;
const ion_layout_t *ionlink_layout(void) { return ion_layout_find(1, 1); }
uint8_t ionlink_state(void) { return IL_RUN; }
uint8_t ionlink_ever_linked(void) { return 1; }
uint8_t ionlink_family(void) { return 1; }
uint16_t ionlink_fw_version(void) { return 0x0203; }
uint8_t ionlink_source(void) { return 3; }
uint16_t ionlink_caps(void) { return 0x0015; }
void ionlink_profile_changed(void) {}
void ionlink_import(void) {}
void ionlink_action(uint8_t a) { (void)a; }

static void defaults(void) {
    memset(&g_set, 0, sizeof g_set);
    g_set.cells = 13; g_set.brightness = 100; g_set.pas_levels = 5; g_set.batt_ah = 14; g_set.night_pct = 40;
    settings_default_levels();
    const ion_layout_t *L = ion_layout_find(1, 1);
    for (uint8_t i = 0; i < L->count; i++) {
        const ion_desc_t *d = &L->items[i];
        if (!strcmp(d->name, "PHASE CUR")) ion_desc_set(d, g_profile.data, 250);
        if (!strcmp(d->name, "BATT CUR")) ion_desc_set(d, g_profile.data, 180);
        if (!strcmp(d->name, "SPEED LIM")) ion_desc_set(d, g_profile.data, 25);
        if (!strcmp(d->name, "WHEEL")) ion_desc_set(d, g_profile.data, 2070);
        if (!strcmp(d->name, "THROTTLE")) ion_desc_set(d, g_profile.data, 1);
    }
}

static void screens(const char *lang) {
    char n[32];
    ui_data_t d = {0};
    d.speed_x10 = 253; d.assist = 3; d.light = 1; d.power_w = 352; d.motor_temp_c = 41; d.ctrl_temp_c = 35;
    d.vbat_mv = 50620; d.batt_pct = ride_get()->soc; d.trip_m = ride_get()->dist_m; d.odo_m = 1234567;
    d.batt_dA = 70; d.phase_dA = 182; d.cadence = 72; d.assist_used = 178;
    for (int s = 0; s < SCR_COUNT; s++) {
        ui_full_redraw(); ui_update(&d);
        snprintf(n, sizeof n, "%s_%d", lang, s); save(n);
        ui_next_screen();
    }
    d.err_code = 0x30; d.err_text = "NO COMMS"; d.speed_x10 = 0; d.power_w = 0;
    ui_full_redraw(); ui_update(&d);
    snprintf(n, sizeof n, "%s_e30", lang); save(n);
    menu_enter(); for (int i = 0; i < 5; i++) { ev[BTN_DOWN] = EV_CLICK; menu_handle(150); }
    snprintf(n, sizeof n, "%s_menu", lang); save(n);
}

int main(void) {
    defaults();
    ride_init();
    /* a short ride for the statistics: accelerate, ride steady 1.2 km at ~25 km/h, ~10 A */
    for (int i = 0; i < 30; i++) ride_update(100, 0, 52000, 200, 0);
    for (int i = 0; i < 1800; i++) ride_update(100, (uint16_t)(i < 100 ? i * 25 / 10 : 250 + (i % 7)), 50600, 9500, 0);
    for (int i = 0; i < 60; i++) ui_power_sample((int16_t)(300 + (i * 37) % 250));
    g_set.lang = 0; screens("cz");
    g_set.lang = 1; screens("en");
    return 0;
}
