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
#include "ionproto.h"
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
static unsigned clears;
void lcd_clear(uint16_t c) { clears++; lcd_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, c); }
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
static uint8_t sim_layout=1;
int menu_sim_validate(void);
const ion_layout_t *ionlink_layout(void) { return ion_layout_find(sim_layout, 1); }
uint8_t ionlink_comm_ok(void) { return 1; }
uint8_t ionlink_settings_rejected(void) { return 0; }

void menu_sim_page(uint8_t);
uint8_t ionlink_state(void) { return IL_RUN; }
uint8_t ionlink_ever_linked(void) { return 1; }
uint8_t ionlink_family(void) { return sim_layout; }
static uint16_t sim_version=0x0107;
uint16_t ionlink_fw_version(void) { return sim_version; }
uint8_t ionlink_source(void) { return 3; }
static uint16_t sim_caps=0x0815;
uint16_t ionlink_caps(void) { return sim_caps; }
static ion_telem_t sim_tel;
volatile uint32_t g_ms;
const ion_telem_t *ionlink_telem(void) { return &sim_tel; }
void ionlink_profile_changed(void) {}
static int32_t sim_owner=48000;
int32_t ionlink_abs_owner_ma(void) { return sim_owner; }
uint8_t ionlink_high_current(void) { return sim_layout==1 && sim_version>=0x0109 && (ionlink_caps() & ION_CAP_LEARN_STOP); }
uint8_t ionlink_sync_wait(void) { return 0; }
void ionlink_import(void) {}
static unsigned last_action;
unsigned menu_sim_progress(int);
void ionlink_action(uint8_t a) { last_action=a; }

static void defaults(void) {
    memset(&g_set, 0, sizeof g_set);
    g_set.cells = 13; g_set.brightness = 100; g_set.pas_levels = 5; g_set.batt_ah_x10 = 175; g_set.night_pct = 40;
    g_set.walk_kmh_x10 = 60; g_set.ts_gain = 27; g_set.max_speed = 45; g_set.wheel_circ_mm = 2075;
    settings_default_levels();
    static const uint16_t w[5] = {58, 83, 131, 172, 227};
    memcpy(g_set.lvl_whkm_x10, w, sizeof w);
    const ion_layout_t *L = ion_layout_find(1, 1);
    for (uint8_t i = 0; i < L->count; i++) {
        const ion_desc_t *d = &L->items[i];
        if (!strcmp(d->name, "PHASE CUR")) ion_desc_set(d, g_profile.data, 370);
        if (d->off==196) ion_desc_set(d,g_profile.data,30000);
        if (d->off==160) ion_desc_set(d,g_profile.data,120);
        if (d->off==164) ion_desc_set(d,g_profile.data,100);
        if (d->off==168) ion_desc_set(d,g_profile.data,500);
        if (d->off==172) ion_desc_set(d,g_profile.data,90);
        if (!strcmp(d->name, "CURRENT KP")) ion_desc_set(d, g_profile.data, 107);
        if (!strcmp(d->name, "CURRENT KI")) ion_desc_set(d, g_profile.data, 6);
        if (!strcmp(d->name, "BATT CUR")) ion_desc_set(d, g_profile.data, 180);
        if (!strcmp(d->name, "SPEED LIM")) ion_desc_set(d, g_profile.data, 25);
        if (!strcmp(d->name, "WHEEL")) ion_desc_set(d, g_profile.data, 2070);
        if (!strcmp(d->name, "THROTTLE")) ion_desc_set(d, g_profile.data, 1);
        if (!strcmp(d->name, "WALK CUR")) ion_desc_set(d, g_profile.data, 80);
    }
}

static ui_data_t base(void) {
    ui_data_t d = {0};
    d.speed_x10 = 274; d.assist = 3; d.light = 1; d.power_w = 412; d.rider_w = 145; d.torque_dnm = 220;
    d.motor_temp_c = 62; d.ctrl_temp_c = 41; d.vbat_mv = 41200; d.batt_pct = 78;
    d.trip_m = ride_get()->dist_m; d.odo_m = 1846000; d.batt_dA = 98; d.phase_dA = 185; d.cadence = 74;
    d.assist_used = 158; d.has_assist_used = 1; d.throttle = 255; d.power_full_w = 980; d.regen_full_w = 450;
    d.duty = 61; d.batt_full_dA = 180; d.phase_full_dA = 250;
    return d;
}
static ui_data_t kt(void) {
    ui_data_t d = base();
    d.rider_w = -1; d.torque_dnm = -1; d.ctrl_temp_c = -128; d.batt_dA = INT16_MIN; d.phase_dA = INT16_MIN;
    d.cadence = 255; d.has_assist_used = 0; d.throttle = 255; d.duty = 255;
    return d;
}
extern int ui_screen_for_sim(void);
static void shot(const char *lang, const char *name, int scr, ui_data_t d) {
    char n[48];
    while (1) { extern int ui_screen_for_sim(void); if (ui_screen_for_sim() == scr) break; ui_next_screen(); }
    ui_full_redraw(); ui_update(&d); ui_update(&d);
    snprintf(n, sizeof n, "%s_%s", lang, name); save(n);
}

static void screens(const char *lang) {
    ui_data_t d = base();
    shot(lang, "1_main", SCR_MAIN, d);
    d.speed_x10 = 86; d.power_w = 148; d.rider_w = 120; d.assist = 1; d.light = 0; d.batt_pct = 100; shot(lang, "1b_main_8", SCR_MAIN, d);
    d = base(); d.speed_x10 = 999; d.power_w = 890; d.assist = 5; d.batt_pct = 18; shot(lang, "1c_main_99", SCR_MAIN, d);
    d = base(); d.speed_x10 = 6550; d.power_w = 600; d.rider_w = 0; d.batt_pct = 7; shot(lang, "1d_main_655", SCR_MAIN, d);
    d = base(); d.speed_x10 = 1270; d.power_w = -210; d.rider_w = 0; d.assist = 2; shot(lang, "2_main_regen", SCR_MAIN, d);
    d = kt(); d.walk = 1; d.speed_x10 = 45; d.power_w = 90; shot(lang, "2b_main_walk_kt", SCR_MAIN, d);
    d = base(); d.err_code = 0x24; d.err_text = "HALL SENSOR"; shot(lang, "2c_main_err", SCR_MAIN, d);
    shot(lang, "3_power", SCR_POWER, base());
    shot(lang, "3b_power_kt", SCR_POWER, kt());
    shot(lang, "4_ride", SCR_RIDE, base());
    shot(lang, "5_batt", SCR_BATT, base());
    shot(lang, "5b_motor", SCR_MOTOR, base());
    shot(lang, "5c_motor_kt", SCR_MOTOR, kt());
    { ui_data_t b = base(); ui_bye(&b); char n[48]; snprintf(n, sizeof n, "%s_8_bye", lang); save(n); }
    while (ui_screen_for_sim() != SCR_MAIN) ui_next_screen();
    ui_next_screen();
    menu_enter(); for (int i = 0; i < 2; i++) { ev[BTN_DOWN] = EV_CLICK; menu_handle(150); }
    { char n[48]; snprintf(n, sizeof n, "%s_6_menu", lang); save(n); }
    sim_tel = (ion_telem_t){.volt_x100=3630, .phase_dA=214, .batt_dA=96, .throttle=62, .duty=48,
                            .ctrl_temp=35, .status=ION_ST_MOTOR_ON};
    menu_sim_page(0);
    { char n[48]; snprintf(n, sizeof n, "%s_advanced", lang); save(n); }
    menu_sim_page(1);
    { char n[48]; snprintf(n, sizeof n, "%s_pi", lang); save(n); }
    menu_sim_page(3);
    { char n[48]; snprintf(n, sizeof n, "%s_fw", lang); save(n); }
    sim_version=0x0105;
    menu_sim_page(3);
    { char n[48]; snprintf(n, sizeof n, "%s_fw15", lang); save(n); }
    for(int v=0x0108;v<=0x0109;v++) {
        sim_version=(uint16_t)v;
        ion_phase_raw_max=ionlink_high_current()?ION_PHASE_RAW_V19:ION_PHASE_RAW_OLD;
        int32_t p=ion_get32(g_profile.data+12), t=ion_abs_get_ma(g_profile.data);
        ion_put32(g_profile.data+12,v==0x0109?1316:973); ion_abs_put_ma(g_profile.data,v==0x0109?74974:37582);
        menu_sim_page(4);
        { char n[48]; snprintf(n, sizeof n, "%s_drive%d", lang, v&15); save(n); }
        ion_put32(g_profile.data+12,(uint32_t)p); ion_abs_put_ma(g_profile.data,t);
    }
    ion_phase_raw_max=ION_PHASE_RAW_OLD;
    sim_version=0x0107;
    menu_sim_page(2);
    { char n[48]; snprintf(n, sizeof n, "%s_display", lang); save(n); }
    static const char *const st[] = {"7a_motor_confirm", "7b_motor_running", "7c_motor_done", "7d_motor_failed"};
    for (int k = 0; k < 4; k++) {
        menu_sim_detect(ION_ACT_MOTOR_DETECT, (uint8_t)k);
        char n[48]; snprintf(n, sizeof n, "%s_%s", lang, st[k]); save(n);
    }
}

int main(void) {
    defaults();
    ride_init();
    /* a short ride for the statistics: accelerate, ride steady 1.2 km at ~25 km/h, ~10 A, pedalling */
    for (int i = 0; i < 30; i++) ride_update(100, 0, 52000, 200, 0);
    for (int i = 0; i < 15000; i++) {
        int t = i / 10, v = i < 100 ? i * 25 / 10 : 230 + (t * 37 % 90) - (t % 113 < 20 ? 120 : 0) + (t / 60 % 3) * 25;
        if (t > 700 && t < 760) v = 0;                         /* a stop */
        ride_update(100, (uint16_t)(v < 0 ? 0 : v), 50600, v > 0 ? 9500 : 300, 0);
        ride_rider(100, (uint8_t)(v > 0 ? 60 + i % 30 : 0), v > 0 ? 100 + (i * 7) % 160 : 0);
    }
    for (int i = 0; i < 60; i++) {
        int v = 330 + (i * 37) % 250 + (i > 30 && i < 37 ? 300 : 0);
        if (i > 44 && i < 51) v = -180;
        ui_power_sample((int16_t)v, v > 0 ? (int16_t)(120 + (i * 13) % 90) : 0);
    }
    g_set.lang = 0; screens("cz");
    g_set.lang = 1; screens("en");
    for(sim_version=0x0104;sim_version<=0x0109;sim_version++) for(sim_layout=1;sim_layout<=2;sim_layout++) for(g_set.lang=0;g_set.lang<=1;g_set.lang++) {
        int rc=menu_sim_validate();
        if(rc){printf("FAIL menu %d layout %d\n",rc,sim_layout);return 7;}
    }
    puts("PASS menu groups, both languages and controller layouts");
    sim_layout=1; g_set.lang=1;
    int32_t menu_sim_edit(uint8_t role,int dir,int n); void menu_sim_drop(void);
   
    for(int v19=0;v19<2;v19++) {
        sim_version=v19?0x0109:0x0108;
        ion_phase_raw_max=ionlink_high_current()?ION_PHASE_RAW_V19:ION_PHASE_RAW_OLD;
        int32_t old_p=ion_get32(g_profile.data+12);
        sim_owner=110000; ion_put32(g_profile.data+12,789); ion_abs_put_ma(g_profile.data,37582);
        int32_t trip=menu_sim_edit(ROLE_ABS_CURRENT,1,400); menu_sim_drop();
        if(trip!=(v19?74900:37500)) { printf("FAIL trip max %ld\n",(long)trip); return 10; }
        ion_abs_put_ma(g_profile.data,v19?74974:37582);
        int32_t ph=menu_sim_edit(ROLE_PHASE_CURRENT,1,400); menu_sim_drop();
        if(ph!=(v19?1316:973)) { printf("FAIL phase max %ld\n",(long)ph); return 11; }
        for(int32_t t=5000;t<=(v19?74974:37582);t+=487) {   /* never above the trip after rounding */
            ion_abs_put_ma(g_profile.data,t);
            ion_put32(g_profile.data+12,132);
            ph=menu_sim_edit(ROLE_PHASE_CURRENT,1,400); menu_sim_drop();
            if(ph*38>t) { printf("FAIL phase %ld above trip %ld\n",(long)ph,(long)t); return 12; }
        }
        sim_owner=37582; ion_put32(g_profile.data+12,789); ion_abs_put_ma(g_profile.data,30000);
        if(menu_sim_edit(ROLE_ABS_CURRENT,1,400)!=37500) return 13;     /* owner ceiling of the controller */
        menu_sim_drop();
        trip=menu_sim_edit(ROLE_ABS_CURRENT,-1,400); menu_sim_drop();
        if(trip!=(v19?30000:0)) { printf("FAIL trip min %ld\n",(long)trip); return 14; }   /* 1.9 has no unset trip */
        sim_owner=0; ion_abs_put_ma(g_profile.data,60000);
        if(menu_sim_edit(ROLE_ABS_CURRENT,1,400)!=(v19?60000:37500)) return 15;
        menu_sim_drop();
        ion_put32(g_profile.data+12,(uint32_t)old_p); ion_abs_put_ma(g_profile.data,37582);
    }
    ion_phase_raw_max=ION_PHASE_RAW_OLD; sim_version=0x0107;
    puts("PASS editor limits: 1.8 37.0 / 37.5 A, 1.9 50.0 / 74.9 A, owner ceiling, phase below trip");
    sim_tel.status=ION_ST_BUSY;
    sim_tel.progress=52;
    if(menu_sim_progress(1)!=52) return 1;
    unsigned before=clears;
    sim_tel.progress=51;
    if(menu_sim_progress(0)!=52) return 2;
    sim_tel.progress=58;
    if(menu_sim_progress(0)!=58 || clears!=before) return 5;
    ev[BTN_DOWN]=EV_CLICK;
    menu_sim_progress(0);
    if(last_action!=ION_ACT_MOTOR_STOP) return 3;
    sim_tel.status=0;
    sim_tel.progress=ION_PROG_FAILED;
    if(menu_sim_progress(0)!=ION_PROG_FAILED) return 4;
    before=clears;
    sim_tel.status=ION_ST_BUSY;
    sim_tel.progress=40;
    if(menu_sim_progress(0)!=ION_PROG_FAILED || clears!=before) return 6;
    sim_tel.status=0;
    sim_tel.progress=ION_PROG_FAILED;
    sim_tel.errors=ION_ER_LEARN_STOP;
    if(menu_sim_progress(1)!=0xED) return 8;
    sim_tel.errors|=ION_ER_OVERCURRENT;
    if(menu_sim_progress(1)!=0xEC) return 9;
    puts("PASS cancelled learning, overcurrent has priority");
    puts("PASS progress 52 -> 51, DOWN stop and failure");
    return 0;
}
