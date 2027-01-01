/*
 * sim.c - PC simulation of the IONRISE link with the REAL protocol code:
 *   display side   : src/ionlink.c + src/ion_desc.c + protocol/ionproto.c
 *   controller side: protocol/controller/ionctrl.c + protocol/ionproto.c
 * joined by a simulated 9600 baud cable (1 byte per ms) that can drop bytes, flip bits,
 * insert garbage, be cut, or have the controller reboot.
 *
 * Build: make sim   (EBiCS Lishui layout)   /   make sim-kt (Kunteng layout)
 * Exit code 0 = all scenarios passed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ionproto.h"
#include "ionctrl.h"
#include "ionlink.h"
#include "ionlink_port.h"
#include "ion_desc.h"

/* ------------------------------------------------------------------ simulated time + cable */
static uint32_t now_ms;
typedef struct { uint8_t b[8192]; uint32_t t[8192]; unsigned head, tail; uint32_t free_at; } line_t;
static line_t to_ctrl, to_disp;
static double p_drop, p_flip, p_garbage;
static int line_cut, parked, refuse_range;
static unsigned long bytes_total, bytes_dropped, bytes_flipped, bytes_garbage;

static double rnd(void) { return (double)rand() / ((double)RAND_MAX + 1.0); }

static void line_put(line_t *l, uint8_t b) {
    if (l->free_at < now_ms) l->free_at = now_ms;
    l->free_at += 1;                                   /* ~1.04 ms per byte at 9600 baud */
    bytes_total++;
    if (line_cut) return;
    if (rnd() < p_drop) { bytes_dropped++; return; }
    if (rnd() < p_flip) { b ^= (uint8_t)(1u << (rand() & 7)); bytes_flipped++; }
    unsigned n = (l->head + 1) % 8192;
    if (n == l->tail) return;
    l->b[l->head] = b; l->t[l->head] = l->free_at; l->head = n;
    if (rnd() < p_garbage) {                           /* noise burst on the line */
        uint8_t g = (uint8_t)(rand() & 0xFF);
        if (rand() % 4 == 0) g = ION_SOF;              /* false start bytes on purpose */
        n = (l->head + 1) % 8192;
        if (n != l->tail) { l->b[l->head] = g; l->t[l->head] = ++l->free_at; l->head = n; bytes_garbage++; }
    }
}
static int line_get(line_t *l, uint8_t *b) {
    if (l->tail == l->head || l->t[l->tail] > now_ms) return 0;
    *b = l->b[l->tail]; l->tail = (l->tail + 1) % 8192; return 1;
}
static void line_flush(line_t *l) { l->head = l->tail = 0; l->free_at = now_ms; }

/* ------------------------------------------------------------------ simulated controller */
#ifdef SIM_KT
#define BLK 32
static const uint16_t CAPS = ION_CAP_PERSIST | ION_CAP_HANDOFF | ION_CAP_THROTTLE;
#define FAMILY ION_FW_EBICS_KUNTENG
#define LAYOUT ION_LAYOUT_KT_V1
#else
#define BLK 256
static const uint16_t CAPS = ION_CAP_LIVE_APPLY | ION_CAP_HANDOFF | ION_CAP_HALL_DETECT | ION_CAP_THROTTLE
#ifdef SIM_V19
    | ION_CAP_LEARN_STOP
#endif
    ;
#define FAMILY ION_FW_EBICS_LISHUI
#define LAYOUT ION_LAYOUT_EBICS_V1
#endif

static uint8_t c_active[BLK], c_staging[BLK], c_flash[BLK];
static uint8_t c_handoff[BLK]; static int c_handoff_valid;
#ifdef SIM_V19
#define VERSION 0x0109
static int32_t c_owner = 74974;
#else
#define VERSION 0x0107
#endif
const ionc_info_t ionc_info = { FAMILY, 0, VERSION, LAYOUT, 1, BLK, CAPS, c_active, c_staging };

static int c_reboot_pending, c_reboots, c_link_lost_calls, c_reject_all, c_source;
static uint8_t c_last_ctrl[ION_TQ_LEN];
static uint32_t c_telem_count;
static uint8_t c_sent_tel[64][ION_TR_LEN];          /* history of telemetry payloads sent */
static int c_assist_zeroed;

static void blk_seal(uint8_t *b) {
    const ion_layout_t *L = ion_layout_find(LAYOUT, 1);
    ion_layout_seal(L, b);
}
static int blk_valid(const uint8_t *b) {
#ifdef SIM_KT
    uint8_t s = 0; for (int i = 0; i < 31; i++) s = (uint8_t)(s + b[i]);
    return b[0] == 'K' && b[1] == 'T' && b[2] == 1 && b[3] == 32 && b[31] == (uint8_t)~s;
#else
    uint32_t c = ion_crc32(b, 252);
    return ion_get32(b) == 0xEB1C5E77u && ion_get16(b + 4) == 1 && ion_get16(b + 6) == 256 &&
           ion_get32(b + 252) == c;
#endif
}
static void make_default_block(uint8_t *b) {
    memset(b, 0, BLK);
#ifdef SIM_KT
    b[0] = 'K'; b[1] = 'T'; b[2] = 1; b[3] = 32; b[4] = 13; b[5] = 15; b[19] = 25;
    b[11] = 20; b[12] = 40; b[13] = 60; b[14] = 80; b[15] = 100;
#else
    ion_put32(b, 0xEB1C5E77u); ion_put16(b + 4, 1); ion_put16(b + 6, 256);
    ion_put32(b + 12, 394);          /* 15.0 A phase in 38 mA units */
    ion_put32(b + 16, 12000);        /* 12 A battery */
    ion_put32(b + 60, 25);           /* 25 km/h */
    ion_put32(b + 64, 2070);         /* wheel mm */
    ion_put32(b + 68, 2);            /* gear ratio */
#endif
    blk_seal(b);
}

static void ctrl_boot(void) {                        /* what the firmware does at power-up / reset */
    if (c_handoff_valid) { memcpy(c_active, c_handoff, BLK); c_handoff_valid = 0; c_source = ION_SRC_DISPLAY; }
    else { memcpy(c_active, c_flash, BLK); c_source = ION_SRC_FLASH; }
    ionc_init();
}

/* port hooks */
static int short_read, hello_count, clamp_once;
void ionc_port_send(const uint8_t *f, uint8_t n) {
    uint8_t buf[ION_MAX_FRAME];
    if (f[2] == (ION_CMD_HELLO | ION_RESP)) hello_count++;
    if (short_read && f[2] == (ION_CMD_SET_READ | ION_RESP) && n > 10) {
        short_read = 0;
        n = ion_build(buf, f[2], f[3], f + 4, 4); /* one data byte, valid frame */
        f = buf;
    }
    for (uint8_t i = 0; i < n; i++) line_put(&to_disp, f[i]); }
uint32_t ionc_port_random(void) { return (uint32_t)rand() * 2654435761u ^ now_ms; }
uint8_t ionc_port_source(void) { return (uint8_t)c_source; }
uint8_t ionc_port_motor_stopped(void) { return 1; }
void ionc_port_control(const uint8_t *req) { memcpy(c_last_ctrl, req, ION_TQ_LEN); c_assist_zeroed = 0; }
void ionc_port_telemetry(uint8_t *r) {
    memset(r, 0, ION_TR_LEN);
    c_telem_count++;
    ion_put16(r + ION_TR_SPEED, parked ? 0 : (uint16_t)(2500 + (c_telem_count % 1000)));       /* 25.00 .. 34.99 km/h */
    ion_put16(r + ION_TR_VOLTAGE, (uint16_t)(5062 - (c_telem_count % 50)));
    ion_put16(r + ION_TR_BATT_CURRENT, (uint16_t)(int16_t)(123 - (int)(c_telem_count % 300)));  /* also negative */
    ion_put16(r + ION_TR_PHASE_CURRENT, 250);
    r[ION_TR_MOTOR_TEMP] = 41; r[ION_TR_CTRL_TEMP] = 35; r[ION_TR_CADENCE] = 72; r[ION_TR_THROTTLE] = 255;
    ion_put16(r + ION_TR_TORQUE, 0xFFFF);
    r[ION_TR_ASSIST_USED] = c_last_ctrl[ION_TQ_ASSIST];
    ion_put16(r + ION_TR_STATUS, ION_ST_LINKED | (parked ? 0 : ION_ST_MOTOR_ON));
    ion_put16(r + ION_TR_ERRORS, (uint16_t)((c_telem_count % 200 == 0) ? ION_ER_MOTOR_TEMP : 0));
    memcpy(c_sent_tel[c_telem_count % 64], r, ION_TR_LEN);
}
uint8_t ionc_port_apply(uint8_t mode) {
    if (refuse_range) return ION_E_RANGE;
    if (c_reject_all || !blk_valid(c_staging)) return ION_E_INVALID;
#ifdef SIM_V19
    {   /* limits of Lishui Hall 1.9: owner trip, board ceilings, effective trip written back */
        int32_t ph = (int32_t)ion_get32(c_staging+12), t = ion_abs_get_ma(c_staging);
        if (t && (t < 5000 || t > c_owner || t < ph*38)) return ION_E_RANGE;
        if (ph > 1316) ion_put32(c_staging+12, 1316);
        if (!t) ion_abs_put_ma(c_staging, c_owner);
        blk_seal(c_staging);
    }
#endif
#ifndef SIM_KT
    if (clamp_once) { ion_put32(c_staging+196,15000); blk_seal(c_staging); clamp_once=0; }
#endif
    if ((mode & ION_APPLY_LIVE) && !(CAPS & ION_CAP_LIVE_APPLY)) return ION_E_UNSUPPORTED;
    if ((mode & ION_APPLY_PERSIST) && !(CAPS & ION_CAP_PERSIST)) return ION_E_UNSUPPORTED;
    if (mode & ION_APPLY_PERSIST) memcpy(c_flash, c_staging, BLK);
    if (mode & ION_APPLY_LIVE) { memcpy(c_active, c_staging, BLK); c_source = ION_SRC_DISPLAY; }
    if (mode & ION_APPLY_REBOOT) {
        if (!(mode & ION_APPLY_PERSIST)) { memcpy(c_handoff, c_staging, BLK); c_handoff_valid = 1; }
        c_reboot_pending = 1;                         /* after the response has left */
    }
    return ION_OK;
}
uint8_t ionc_port_action(uint8_t a, const uint8_t *arg) {
    (void)arg;
    if (a == ION_ACT_REBOOT) { c_reboot_pending = 1; return ION_OK; }
    if (a == ION_ACT_CLEAR_ERRORS || a == ION_ACT_HALL_DETECT || a == ION_ACT_MOTOR_STOP) return ION_OK;
    return ION_E_UNSUPPORTED;
}
void ionc_port_link_lost(void) { c_link_lost_calls++; c_assist_zeroed = 1; }

/* ------------------------------------------------------------------ display port */
static uint8_t d_profile_flash[sizeof(ion_profile_t)];
static int d_attached;
uint32_t il_millis(void) { return now_ms; }
void il_uart_send(const uint8_t *p, uint8_t n) { for (uint8_t i = 0; i < n; i++) line_put(&to_ctrl, p[i]); }
void il_uart_attach(uint8_t on) { d_attached = on; }
uint32_t il_random(void) { return (uint32_t)rand() * 2246822519u ^ (now_ms << 7); }
void il_profile_read(void *dst, unsigned len) { memcpy(dst, d_profile_flash, len); }
void il_profile_write(const void *src, unsigned len) { memcpy(d_profile_flash, src, len); }

/* ------------------------------------------------------------------ run loop + checks */
static unsigned long telem_ok, telem_bad, comm_down_ms;
static uint16_t last_seen_speed;

static int telem_in_history(const ion_telem_t *t) {
    for (int i = 0; i < 64; i++) {
        const uint8_t *r = c_sent_tel[i];
        if (ion_get16(r + ION_TR_SPEED) == t->speed_x100 && ion_get16(r + ION_TR_VOLTAGE) == t->volt_x100 &&
            (int16_t)ion_get16(r + ION_TR_BATT_CURRENT) == t->batt_dA && r[ION_TR_CADENCE] == t->cadence &&
            ion_get16(r + ION_TR_ERRORS) == t->errors) return 1;
    }
    return 0;
}

static void run(uint32_t ms) {
    for (uint32_t end = now_ms + ms; now_ms < end; now_ms++) {
        uint8_t b;
        while (line_get(&to_ctrl, &b)) ionc_rx_byte(b);
        if (now_ms % 5 == 0) {                                   /* controller main loop */
            ionc_service((uint16_t)now_ms);
            if (c_reboot_pending && to_disp.free_at <= now_ms) { /* reset once the reply has left */
                c_reboot_pending = 0; c_reboots++; ctrl_boot();
            }
        }
        while (line_get(&to_disp, &b)) if (d_attached) ionlink_rx_byte(b);
        ionlink_poll(now_ms);
        if (!ionlink_comm_ok()) comm_down_ms++;
        const ion_telem_t *t = ionlink_telem();
        if (ionlink_state() == IL_RUN && t->speed_x100 && t->speed_x100 != last_seen_speed) {
            last_seen_speed = t->speed_x100;
            if (telem_in_history(t)) telem_ok++; else telem_bad++;
        }
    }
}

static int fails;
#define CHECK(cond, ...) do { if (cond) printf("  ok    "); else { printf("  FAIL  "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

static void reset_world(void) {
    memset(&to_ctrl, 0, sizeof to_ctrl); memset(&to_disp, 0, sizeof to_disp);
    p_drop = p_flip = p_garbage = 0; line_cut = 0;
    c_reject_all = 0; c_reboots = 0; c_link_lost_calls = 0; c_telem_count = 0; memset(c_sent_tel, 0, sizeof c_sent_tel);
    telem_ok = telem_bad = comm_down_ms = 0; last_seen_speed = 0;
    bytes_total = bytes_dropped = bytes_flipped = bytes_garbage = 0;
    make_default_block(c_flash); c_handoff_valid = 0; ctrl_boot();
    ionlink_init();
}

static uint32_t time_to_run(uint32_t limit) {
    uint32_t t0 = now_ms;
    while (now_ms - t0 < limit) { run(10); if (ionlink_state() == IL_RUN && ionlink_comm_ok()) return now_ms - t0; }
    return 0xFFFFFFFF;
}

static void set_field(const char *name, int32_t shown) {
    const ion_layout_t *L = ionlink_layout();
    for (uint8_t i = 0; L && i < L->count; i++)
        if (!strcmp(L->items[i].name, name)) { ion_desc_set(&L->items[i], g_profile.data, shown); return; }
    printf("  (no field %s)\n", name);
}

int main(void) {
    srand(12345);
    printf("IONRISE link simulation, layout %s (%d bytes)\n", LAYOUT == 1 ? "EBiCS v1" : "KT v1", BLK);

    /* 1. clean line: handshake, import, telemetry */
    printf("\n[1] clean line, first contact\n");
    memset(d_profile_flash, 0, sizeof d_profile_flash);
    reset_world();
    uint32_t t = time_to_run(3000);
    CHECK(t < 1500, "linked and running after %lu ms", (unsigned long)t);
    CHECK(ionlink_profile_valid() && !memcmp(g_profile.data, c_active, BLK), "profile imported = controller block");
    comm_down_ms = 0; telem_ok = telem_bad = 0;
    run(10000);
    CHECK(telem_bad == 0 && telem_ok >= 95, "telemetry: %lu exact, %lu wrong (10 s, expect ~100)", telem_ok, telem_bad);
    CHECK(comm_down_ms == 0, "no communication gaps (%lu ms)", comm_down_ms);
    ionlink_control(153, 3, 5, ION_CF_LIGHT, 0, 100, 0);
    run(300);
    CHECK(c_last_ctrl[ION_TQ_ASSIST] == 153 && c_last_ctrl[ION_TQ_LEVEL] == 3 && c_last_ctrl[ION_TQ_FLAGS] == ION_CF_LIGHT,
          "control reaches the controller (assist %u, level %u, flags %02X)", c_last_ctrl[0], c_last_ctrl[1], c_last_ctrl[3]);

    reset_world();
    hello_count = 0;
    short_read = 1;
    run(3000);
    CHECK(!short_read && hello_count >= 2 && ionlink_state() == IL_RUN && !memcmp(g_profile.data, c_active, BLK),
          "recovers after a short settings response");

    /* 2. live setting change */
    printf("\n[2] change a live setting from the menu\n");
#ifdef SIM_KT
    set_field("SPEED LIM", 32);
#else
    set_field("SPEED LIM", 32);
#endif
    ionlink_profile_changed();
    int reb0 = c_reboots;
    run(3000);
    CHECK(!memcmp(c_active, g_profile.data, BLK) && blk_valid(c_active), "controller uses the new block, block valid");
#ifdef SIM_KT
    CHECK(c_reboots == reb0 + 1 && !memcmp(c_flash, g_profile.data, BLK), "KT: persisted + rebooted (%d reboot)", c_reboots - reb0);
#else
    CHECK(c_reboots == reb0, "Lishui: applied live, no reboot");
#endif
    CHECK(ionlink_comm_ok(), "link up afterwards");

#ifndef SIM_KT
    set_field("PHASE CUR", 280);
    ionlink_profile_changed();
    reb0 = c_reboots;
    run(4000);
    CHECK(c_reboots == reb0 + 1 && !memcmp(c_active, g_profile.data, BLK),
          "phase current change reloads protection and ramp settings via reboot");
    /* 3. reboot-only setting */
    printf("\n[3] change a reboot-only setting (gear ratio)\n");
    set_field("GEAR RATIO", 5);
    ionlink_profile_changed();
    reb0 = c_reboots;
    run(4000);
    CHECK(c_reboots == reb0 + 1, "controller rebooted once (RAM hand-off)");
    CHECK(!memcmp(c_active, g_profile.data, BLK) && c_source == ION_SRC_DISPLAY, "booted with the display's block");
    CHECK(ionlink_state() == IL_RUN && ionlink_comm_ok(), "display re-linked after the reboot");
#endif

    /* 4. power cycle of the controller: display pushes its profile again */
    printf("\n[4] controller power cycle (loses RAM, flash block is the old one)\n");
    c_handoff_valid = 0;
    ctrl_boot();
    run(5000);
    CHECK(!memcmp(c_active, g_profile.data, BLK), "display pushed its profile again");
    CHECK(ionlink_comm_ok(), "link up");

    /* 4b. settings changed on the controller by the PC / phone app (display profile unchanged) */
    printf("\n[4b] controller block changed by the PC app, display profile unchanged\n");
    {   uint8_t blk[BLK]; memcpy(blk, c_active, BLK);
#ifdef SIM_KT
        blk[19] = 255;                         /* speed limit 255 */
#else
        ion_put32(blk + 60, 45);               /* speed limit 45 km/h */
#endif
        blk_seal(blk);
        memcpy(c_flash, blk, BLK); c_handoff_valid = 0;
        int reb = c_reboots;
        ctrl_boot();                           /* the app restarts the controller with its new block */
        run(5000);
        CHECK(!memcmp(g_profile.data, blk, BLK), "display took the controller's new settings over");
        CHECK(!memcmp(c_active, blk, BLK) && c_reboots == reb, "controller keeps them (no push back, no reboot)");
        CHECK(ionlink_comm_ok(), "link up");
    }

    /* 5. controller refuses the block */
    printf("\n[5] controller rejects every block\n");
    c_reject_all = 1;
    set_field("SPEED LIM", 40);
    ionlink_profile_changed();
    reb0 = c_reboots;
    run(6000);
    CHECK(ionlink_settings_rejected(), "display reports 'settings rejected' (E34)");
    CHECK(c_reboots == reb0, "no reboot loop");
    CHECK(ionlink_comm_ok() && telem_bad == 0, "telemetry keeps running");
    c_reject_all = 0;

    /* 6. realistic bad cable */
    printf("\n[6] bad cable: 0.1%% drops, 0.1%% bit flips, 0.2%% garbage bytes (60 s)\n");
    reset_world();
    run(3000);
    p_drop = 0.001; p_flip = 0.001; p_garbage = 0.002;
    telem_ok = telem_bad = 0; comm_down_ms = 0;
    run(60000);
    CHECK(telem_bad == 0, "no corrupted value accepted (%lu good, %lu bad)", telem_ok, telem_bad);
    CHECK(telem_ok >= 480, "updates arrive at the physical limit (%lu of 600; max ~85%% at 0.4%% bad bytes)", telem_ok);
    CHECK(comm_down_ms == 0, "never shows E30 (%lu ms)", comm_down_ms);
    printf("        line: %lu bytes, %lu dropped, %lu flipped, %lu garbage\n", bytes_total, bytes_dropped, bytes_flipped, bytes_garbage);

    /* 7. very noisy line */
    printf("\n[7] very noisy: 1%% drops, 1%% flips, 2%% garbage = ~4%% bad bytes (60 s)\n");
    p_drop = 0.01; p_flip = 0.01; p_garbage = 0.02;
    telem_ok = telem_bad = 0; comm_down_ms = 0;
    run(60000);
    CHECK(telem_bad == 0, "no corrupted value accepted (%lu good, %lu bad)", telem_ok, telem_bad);
    CHECK(telem_ok > 60, "data keeps flowing (%lu updates; ~18%% of exchanges can survive this noise)", telem_ok);
    printf("        display showed E30 for %lu ms of 60000\n", comm_down_ms);

    /* 7b. extreme line */
    printf("\n[7b] extreme: 5%% drops, 5%% flips, 10%% garbage (60 s)\n");
    p_drop = 0.05; p_flip = 0.05; p_garbage = 0.10;
    telem_ok = telem_bad = 0;
    run(60000);
    CHECK(telem_bad == 0, "still no corrupted value accepted (%lu good, %lu bad)", telem_ok, telem_bad);
    p_drop = p_flip = p_garbage = 0;
    t = time_to_run(5000);
    CHECK(t != 0xFFFFFFFF && t < 1000, "back to normal %lu ms after the line is clean", (unsigned long)t);

    /* 8. cable cut */
    printf("\n[8] cable cut for 3 s\n");
    run(2000);
    int lost0 = c_link_lost_calls;
    line_cut = 1;
    uint32_t cut_start = now_ms, e30_at = 0, ctrl_lost_at = 0;
    while (now_ms - cut_start < 3000) {
        run(10);
        if (!e30_at && !ionlink_comm_ok()) e30_at = now_ms - cut_start;
        if (!ctrl_lost_at && c_link_lost_calls > lost0) ctrl_lost_at = now_ms - cut_start;
    }
    CHECK(e30_at && e30_at <= 1000, "display shows E30 after %lu ms", (unsigned long)e30_at);
    CHECK(ctrl_lost_at && ctrl_lost_at <= 600 && c_assist_zeroed, "controller turns assist off after %lu ms", (unsigned long)ctrl_lost_at);
    line_cut = 0; line_flush(&to_ctrl); line_flush(&to_disp);
    t = time_to_run(3000);
    CHECK(t != 0xFFFFFFFF && t < 1500, "re-linked %lu ms after reconnecting", (unsigned long)t);

    /* 9. fuzz both receivers */
    printf("\n[9] fuzz: 2 000 000 random bytes into each receiver\n");
    { ion_rx_t rx = {0}; unsigned long frames = 0;
      for (long i = 0; i < 2000000; i++) frames += ion_rx_byte(&rx, (uint8_t)(rand() & 0xFF));
      CHECK(rx.pos < ION_MAX_FRAME, "receiver index stays in range");
      printf("        %lu random frames passed the CRC (expected ~1 per 65536 candidates)\n", frames); }
    ionc_init();
    for (long i = 0; i < 2000000; i++) { ionc_rx_byte((uint8_t)(rand() & 0xFF)); if (i % 70 == 0) ionc_service((uint16_t)i); }
    CHECK(!ionc_linked(), "random bytes never authenticate a link");

    /* 10. wrong handshake proof */
    printf("\n[10] impostor display (wrong proof)\n");
    reset_world();
    run(2000);
    { uint8_t f[ION_MAX_FRAME], p[3] = {0x34, 0x12, 1};
      ionlink_stop(); ionc_init(); line_flush(&to_ctrl);
      uint8_t hello[10] = {1, 0, 1, 0, 1, 2, 3, 4, 0, 1};
      uint8_t n = ion_build(f, ION_CMD_HELLO, 1, hello, 10); for (uint8_t i = 0; i < n; i++) line_put(&to_ctrl, f[i]);
      run(100);
      n = ion_build(f, ION_CMD_AUTH, 2, p, 3); for (uint8_t i = 0; i < n; i++) line_put(&to_ctrl, f[i]);
      run(100);
      CHECK(!ionc_linked(), "controller refuses AUTH with a wrong proof"); }

#ifdef SIM_V19
    printf("\n[19] 50 A / 75 A controller\n");
    memset(d_profile_flash, 0, sizeof d_profile_flash);
    reset_world(); run(2000);
    CHECK(ionlink_high_current(), "1.9 recognised");
    set_field("PHASE TRIP", 749); set_field("PHASE CUR", 600); ionlink_profile_changed(); run(5000);
    CHECK(ion_get32(c_active+12)==1316 && ion_abs_get_ma(c_active)==74900 && !ionlink_settings_rejected() &&
          !memcmp(g_profile.data,c_active,BLK), "50 A / 74.9 A accepted, no false rejection");
    CHECK(ion_desc_get(&ionlink_layout()->items[0],c_active)==500, "1316 counts displays as 50.0 A");
    int b19=c_reboots;
    ion_abs_put_ma(g_profile.data,0); ionlink_profile_changed(); run(8000);
    CHECK(ion_abs_get_ma(g_profile.data)==74900 && !memcmp(g_profile.data,c_active,BLK) &&
          !ionlink_settings_rejected() && c_reboots==b19, "unset trip shows the active limit, nothing pushed");
    ion_abs_put_ma(g_profile.data,0); set_field("SPEED LIM",33); ionlink_profile_changed(); run(8000);
    CHECK(ion_abs_get_ma(g_profile.data)==74974 && ion_get32(c_active+60)==33 && !memcmp(g_profile.data,c_active,BLK) &&
          !ionlink_settings_rejected() && c_reboots==b19, "unset trip with another edit: filled in by the controller, no loop");
    c_owner=37582; ion_abs_put_ma(c_flash,37582); blk_seal(c_flash); c_handoff_valid=0; ctrl_boot(); run(8000);
    CHECK(ion_abs_get_ma(c_active)==37582 && !memcmp(g_profile.data,c_active,BLK) && ionlink_comm_ok(),
          "owner trip lowered on the controller wins over the display profile");
    c_owner=74974;
    memset(d_profile_flash, 0, sizeof d_profile_flash);
#endif
#if !defined(SIM_KT) && !defined(SIM_V19)
    memset(d_profile_flash, 0, sizeof d_profile_flash);
    reset_world();
    run(2000);
    ion_put32(g_profile.data+12,1316); ion_abs_put_ma(g_profile.data,74974); ionlink_profile_changed(); run(5000);
    CHECK(ion_get32(c_active+12)==394 && !ion_abs_get_ma(c_active) && !memcmp(g_profile.data,c_active,BLK) &&
          ionlink_settings_rejected(), "a 50 A profile never reaches an older controller");
    memset(d_profile_flash, 0, sizeof d_profile_flash);
    reset_world(); run(2000);
    set_field("PHASE CUR", 600);
    set_field("CURRENT KP", 107);
    set_field("CURRENT KI", 6);
    set_field("FW ERPM", 70000);
    ionlink_profile_changed();
    run(4000);
    CHECK(ion_get32(c_active+12)==973 && ion_get32(c_active+188)==107 &&
          ion_get32(c_active+192)==6 && ion_get32(c_active+196)==30000 && blk_valid(c_active),
          "37 A ceiling, PI 107/6, FW eRPM range and reboot");
    const ion_layout_t *layout=ionlink_layout();
    CHECK(ion_desc_get(&layout->items[0],c_active)==370, "973 counts displays as 37.0 A");
    int boots=c_reboots;
    ion_put32(c_active+188,106);
    blk_seal(c_active);
    ionlink_import(); run(2000);
    CHECK(ion_get32(g_profile.data+188)==106 && c_reboots==boots, "READ fetches fresh controller settings");
    set_field("SPEED LIM", 31); ionlink_profile_changed(); run(2000);
    CHECK(ion_get32(c_active+60)==31 && ion_get32(c_active+188)==106 && !ionlink_settings_rejected(),
          "edit after read preserves measured settings even with stale staging");
    c_active[188] ^= 1;
    ionlink_import(); run(1800);
    CHECK(ionlink_settings_rejected() && ion_get32(g_profile.data+188)==106 && ionlink_comm_ok(),
          "invalid block CRC preserves last good profile and telemetry");
    c_active[188] ^= 1;
    ionlink_import(); run(2000);
    CHECK(!ionlink_settings_rejected(), "valid re-read clears rejection");
    set_field("FW CUR",120); set_field("FW BATT",100);
    ionlink_profile_changed(); run(5000);
    CHECK(ion_get32(c_active+160)==315 && ion_get32(c_active+164)==10000 && !ionlink_settings_rejected(),
          "explicit enable from zero, 12 A Id, 10 A battery");
    set_field("FW CUR",0); ionlink_profile_changed(); run(5000);
    CHECK(!ion_get32(c_active+160),"disable weakening");
    set_field("FW CUR",60); set_field("FW BATT",45); ionlink_profile_changed();run(5000);
    CHECK(ion_get32(c_active+160)==158 && ion_get32(c_active+164)==4500,"explicit re-enable");
    boots=c_reboots;
    ion_put32(g_profile.data+196,32709);ionlink_profile_changed();run(5000);
    CHECK(boots==c_reboots && ionlink_settings_rejected() && !memcmp(g_profile.data,c_active,BLK),
          "unsupported legacy value rejected without reboot, display follows active value");
    clamp_once=1;set_field("FW ERPM",22000);ionlink_profile_changed();run(8000);
    CHECK(c_reboots==boots+1 && ionlink_settings_rejected() && ion_get32(g_profile.data+196)==15000,
          "unexpected controller clamp read back after a single reboot");
    ion_put32(g_profile.data+12,1053); ion_put32(g_profile.data+160,100);
    ionlink_profile_changed();
    reset_world(); run(3000);
    CHECK(ion_get32(g_profile.data+12)==394 && !ion_get32(g_profile.data+160) && !c_reboots,
          "legacy 40 A / FW profile cannot override lower controller settings");
#endif
    memset(d_profile_flash,0,sizeof d_profile_flash);
    reset_world(); line_cut=1; run(5000);
    CHECK(ionlink_sync_wait() && !ionlink_comm_ok(),"slow startup: UI waiting, link still invalid");
    run(1600);
    CHECK(!ionlink_sync_wait() && !ionlink_comm_ok(),"startup timeout survives HELLO retries");
    parked=1; line_cut=0; run(3000);
    CHECK(!ionlink_sync_wait() && ionlink_comm_ok(),"connected after delay");
    ionlink_import(); run(100);
    CHECK(ionlink_sync_wait(),"READ shows sync until telemetry returns");
    run(1700);
    CHECK(ionlink_comm_ok() && !ionlink_sync_wait(),"READ completed");
#ifndef SIM_KT
    set_field("PHASE TRIP",1100);
    CHECK(ion_abs_get_ma(g_profile.data)==110000,"trip field mA does not truncate at 65535");
    refuse_range=1; ionlink_profile_changed(); run(3500);
    CHECK(ionlink_settings_rejected() && !memcmp(g_profile.data,c_active,BLK),"RANGE restores controller block");
    refuse_range=0;
    set_field("PHASE TRIP",400); ionlink_profile_changed(); run(900);
    CHECK(ionlink_sync_wait() && !ionlink_comm_ok(),"expected reboot does not show E30");
    run(3000);
    CHECK(!ionlink_sync_wait() && ionlink_comm_ok() && ion_abs_get_ma(c_active)==40000,"trip synchronized after reboot");
#endif
    ionlink_import(); line_cut=1; run(1200);
    CHECK(!ionlink_comm_ok() && ionlink_sync_wait(),"failed parked READ does not fake live telemetry");
    run(3000);
    CHECK(!ionlink_comm_ok() && !ionlink_sync_wait(),"failed READ has a bounded warning delay");
    parked=0; reset_world(); run(3000);
    ionlink_import(); line_cut=1; run(900);
    CHECK(!ionlink_comm_ok() && !ionlink_sync_wait(),"moving READ cannot hide a cable cut");
    printf("\n%s: %d check(s) failed\n", fails ? "FAILED" : "ALL PASSED", fails);
    return fails ? 1 : 0;
}
