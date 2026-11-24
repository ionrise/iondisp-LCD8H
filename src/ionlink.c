/*
 * ionlink.c - IONRISE protocol, display (master) side.
 *
 * One request at a time. Sequence: HELLO -> AUTH -> READ the controller's active settings block ->
 * import it (first contact) or PUSH the stored profile + APPLY -> RUN (TELEMETRY at 10 Hz).
 * 5 missed responses -> comm lost (E30), back to HELLO every 300 ms.
 */
#include "ionlink.h"
#include "ionproto.h"
#include "kt_proto.h"      /* uart_send() */
#include "settings.h"
#include "board.h"
#include "system.h"
#include <string.h>
#include <stddef.h>

#define PROFILE_ADDR   0x0801F400UL
#define PROFILE_MAGIC  0x494F4E50UL   /* "IONP" */
#define RESP_TIMEOUT   150u
#define TELEM_PERIOD   100u
#define HELLO_PERIOD   300u
#define MAX_MISSES     5u
#define CHUNK_READ     60u
#define CHUNK_WRITE    32u
#define MAX_PUSHES     2u             /* per power cycle: stops reboot loops if the controller keeps refusing */

ion_profile_t g_profile;

static ion_rx_t rx;
static volatile uint8_t frame_ready;
static uint8_t frame[ION_MAX_FRAME];

static uint8_t state, seq, waiting, misses, comm_ok, ever_linked, rejected, pushes, import_req;
static uint32_t t_sent, t_next;
static uint32_t nonce_d;
static ion_telem_t tel;
static uint8_t ctrl_req[ION_TQ_LEN];

/* controller identity from HELLO */
static uint8_t c_family, c_layout, c_layout_ver, c_source;
static uint16_t c_fwver, c_size, c_caps;
static const ion_layout_t *c_L;

static uint8_t ctrl_blk[256];          /* controller's active block, as read */
static uint16_t rw_off;                /* progress of READ / PUSH */
static uint8_t apply_mode;

/* ---------------- profile in flash ---------------- */
static uint32_t prof_crc(void) { return ion_crc32((const uint8_t *)&g_profile, offsetof(ion_profile_t, crc)); }

static void profile_load(void) {
    memcpy(&g_profile, (const void *)PROFILE_ADDR, sizeof g_profile);
    if (g_profile.magic != PROFILE_MAGIC || g_profile.crc != prof_crc() || g_profile.size > 256)
        memset(&g_profile, 0, sizeof g_profile);
}

static void profile_save(void) {
    g_profile.magic = PROFILE_MAGIC;
    g_profile.crc = prof_crc();
    settings_store_page(PROFILE_ADDR, &g_profile, sizeof g_profile);
}

uint8_t ionlink_profile_valid(void) { return g_profile.magic == PROFILE_MAGIC && g_profile.size; }
const ion_layout_t *ionlink_layout(void) {
    return ionlink_profile_valid() ? ion_layout_find(g_profile.layout_id, g_profile.layout_ver) : 0;
}

/* ---------------- transport ---------------- */
void ionlink_rx_byte(uint8_t b) {
    if (frame_ready) return;
    if (ion_rx_byte(&rx, b)) { memcpy(frame, rx.buf, (size_t)rx.buf[1] + 4u); frame_ready = 1; }
}

static void send(uint8_t cmd, const uint8_t *p, uint8_t n) {
    uint8_t f[ION_MAX_FRAME];
    seq++;
    frame_ready = 0;
    uart_send(f, ion_build(f, cmd, seq, p, n));
    waiting = cmd;
    t_sent = millis();
}

static void link_restart(uint32_t now) {
    state = IL_HELLO;
    waiting = 0;
    comm_ok = 0;
    t_next = now + HELLO_PERIOD;
}

/* ---------------- requests ---------------- */
static void req_hello(void) {
    uint8_t p[10] = {ION_PROTO_MAJOR, ION_PROTO_MINOR, ION_DISPLAY_IONDISP_LCD8H, 0};
    nonce_d = millis() ^ (SysTick->VAL << 12) ^ (ADC1->ADDATA << 20) ^ 0x5A5A1234u;
    ion_put32(p + 4, nonce_d);
    ion_put16(p + 8, 0x0100);   /* iondisp firmware 1.0 */
    send(ION_CMD_HELLO, p, 10);
}

static void req_read(void) {
    uint8_t p[4] = {ION_SPACE_ACTIVE};
    uint16_t n = c_size - rw_off;
    if (n > CHUNK_READ) n = CHUNK_READ;
    ion_put16(p + 1, rw_off);
    p[3] = (uint8_t)n;
    send(ION_CMD_SET_READ, p, 4);
}

/* next chunk of the profile that differs from the controller block, from rw_off on; 0 = none left */
static uint8_t next_diff(void) {
    while (rw_off < c_size) {
        uint16_t n = c_size - rw_off;
        if (n > CHUNK_WRITE) n = CHUNK_WRITE;
        if (memcmp(g_profile.data + rw_off, ctrl_blk + rw_off, n)) return 1;
        rw_off += n;
    }
    return 0;
}

static void req_write(void) {
    uint8_t p[2 + CHUNK_WRITE];
    uint16_t n = c_size - rw_off;
    if (n > CHUNK_WRITE) n = CHUNK_WRITE;
    ion_put16(p, rw_off);
    memcpy(p + 2, g_profile.data + rw_off, n);
    send(ION_CMD_SET_WRITE, p, (uint8_t)(2 + n));
}

static uint8_t choose_apply_mode(void) {
    uint8_t reboot = 0;
    for (uint8_t i = 0; c_L && i < c_L->count; i++) {
        const ion_desc_t *d = &c_L->items[i];
        if (!(d->flags & DF_REBOOT)) continue;
        uint8_t w = (d->type == DT_I32 || d->type == DT_U32 || d->type == DT_FLAG32) ? 4 : d->type == DT_U16 ? 2 : 1;
        if (memcmp(g_profile.data + d->off, ctrl_blk + d->off, w)) reboot = 1;
    }
    uint8_t m = 0;
    if (c_caps & ION_CAP_PERSIST) m |= ION_APPLY_PERSIST;
    if (reboot || !(c_caps & ION_CAP_LIVE_APPLY)) m |= ION_APPLY_REBOOT;
    else m |= ION_APPLY_LIVE;
    return m;
}

static void start_push_or_run(uint32_t now) {
    if (import_req || !ionlink_profile_valid() || g_profile.family != c_family ||
        g_profile.layout_id != c_layout || g_profile.layout_ver != c_layout_ver || g_profile.size != c_size) {
        /* first contact (or explicit import): take the controller's block as the profile */
        memset(&g_profile, 0, sizeof g_profile);
        g_profile.family = c_family; g_profile.layout_id = c_layout; g_profile.layout_ver = c_layout_ver;
        g_profile.size = c_size;
        memcpy(g_profile.data, ctrl_blk, c_size);
        profile_save();
        import_req = 0;
    }
    rw_off = 0;
    if (pushes < MAX_PUSHES && next_diff()) {
        pushes++;
        apply_mode = choose_apply_mode();
        state = IL_PUSH;
        req_write();
        return;
    }
    state = IL_RUN;
    t_next = now;
}

/* ---------------- responses ---------------- */
static void handle_resp(uint32_t now) {
    uint8_t cmd = frame[2] & 0x7F, len = (uint8_t)(frame[1] - 2);
    const uint8_t *p = frame + 4;
    if (!(frame[2] & ION_RESP) || frame[3] != seq || cmd != waiting) return;   /* stale or foreign */
    waiting = 0;
    misses = 0;

    if (len == 1 && p[0] == ION_E_NOT_LINKED && cmd != ION_CMD_HELLO) { link_restart(now); return; }

    switch (cmd) {
    case ION_CMD_HELLO: {
        if (len < 20 || p[0] != ION_PROTO_MAJOR) { link_restart(now); return; }
        c_family = p[2]; c_fwver = ion_get16(p + 4); c_layout = p[6]; c_layout_ver = p[7];
        c_size = ion_get16(p + 8); c_source = p[10]; c_caps = ion_get16(p + 12);
        if (ion_get16(p + 14) != ion_proof(nonce_d, c_family) || c_size > 256) { link_restart(now); return; }
        c_L = ion_layout_find(c_layout, c_layout_ver);
        uint8_t a[3];
        ion_put16(a, ion_proof(ion_get32(p + 16), ION_DISPLAY_IONDISP_LCD8H));
        a[2] = ION_DISPLAY_IONDISP_LCD8H;
        state = IL_AUTH;
        send(ION_CMD_AUTH, a, 3);
        return;
    }
    case ION_CMD_AUTH:
        if (len < 1 || p[0] != ION_OK) { link_restart(now); return; }
        ever_linked = 1;
        comm_ok = 1;
        rw_off = 0;
        state = IL_READ;
        req_read();
        return;

    case ION_CMD_SET_READ: {
        if (len < 4 || p[0] != ION_OK || ion_get16(p + 1) != rw_off) { link_restart(now); return; }
        uint8_t n = (uint8_t)(len - 3);
        memcpy(ctrl_blk + rw_off, p + 3, n);
        rw_off += n;
        if (rw_off < c_size) { req_read(); return; }
        start_push_or_run(now);
        return;
    }
    case ION_CMD_SET_WRITE:
        if (len < 1 || p[0] != ION_OK) { rejected = 1; state = IL_RUN; return; }
        { uint16_t rem = (uint16_t)(c_size - rw_off); rw_off = (uint16_t)(rw_off + (rem > CHUNK_WRITE ? CHUNK_WRITE : rem)); }
        if (next_diff()) { req_write(); return; }
        state = IL_APPLY;
        send(ION_CMD_SET_APPLY, &apply_mode, 1);
        return;

    case ION_CMD_SET_APPLY:
        if (len < 1 || p[0] != ION_OK) { rejected = 1; state = IL_RUN; t_next = now; return; }
        rejected = 0;
        if (apply_mode & ION_APPLY_REBOOT) { link_restart(now + 700); return; }   /* controller restarts */
        memcpy(ctrl_blk, g_profile.data, c_size);
        state = IL_RUN;
        t_next = now;
        return;

    case ION_CMD_TELEMETRY:
        if (len < ION_TR_LEN) return;
        tel.speed_x100 = ion_get16(p + ION_TR_SPEED);
        tel.volt_x100 = ion_get16(p + ION_TR_VOLTAGE);
        tel.batt_dA = (int16_t)ion_get16(p + ION_TR_BATT_CURRENT);
        tel.phase_dA = (int16_t)ion_get16(p + ION_TR_PHASE_CURRENT);
        tel.motor_temp = (int8_t)p[ION_TR_MOTOR_TEMP];
        tel.ctrl_temp = (int8_t)p[ION_TR_CTRL_TEMP];
        tel.cadence = p[ION_TR_CADENCE];
        tel.throttle = p[ION_TR_THROTTLE];
        tel.torque = ion_get16(p + ION_TR_TORQUE);
        tel.assist_used = p[ION_TR_ASSIST_USED];
        tel.duty = p[ION_TR_DUTY];
        tel.status = ion_get16(p + ION_TR_STATUS);
        tel.errors = ion_get16(p + ION_TR_ERRORS);
        tel.error_code = p[ION_TR_ERROR_CODE];
        comm_ok = 1;
        return;

    default:
        return;    /* ACTION result: nothing to do */
    }
}

/* ---------------- public ---------------- */
void ionlink_init(void) {
    profile_load();
    memset(&rx, 0, sizeof rx);
    frame_ready = 0;
    pushes = 0;
    g_uart_ion = 1;
    link_restart(millis());
    t_next = millis() + 50;
}

void ionlink_stop(void) { g_uart_ion = 0; state = IL_OFF; }

void ionlink_control(uint8_t assist, uint8_t level, uint8_t levels, uint8_t flags,
                     uint16_t speed_limit, uint8_t power_pct) {
    ctrl_req[ION_TQ_ASSIST] = assist;
    ctrl_req[ION_TQ_LEVEL] = level;
    ctrl_req[ION_TQ_LEVELS] = levels;
    ctrl_req[ION_TQ_FLAGS] = flags;
    ion_put16(ctrl_req + ION_TQ_SPEED_LIMIT, speed_limit);
    ctrl_req[ION_TQ_POWER_PCT] = power_pct;
    ctrl_req[ION_TQ_RESERVED] = 0;
}

static uint8_t pending_action;

void ionlink_poll(uint32_t now) {
    if (state == IL_OFF) return;
    if (frame_ready) { handle_resp(now); frame_ready = 0; }

    if (waiting) {
        if (now - t_sent < RESP_TIMEOUT) return;
        waiting = 0;
        if (++misses >= MAX_MISSES) { misses = 0; link_restart(now); return; }
        if (state != IL_RUN) { link_restart(now); return; }   /* handshake/sync: start over */
    }
    if ((int32_t)(now - t_next) < 0) return;

    switch (state) {
    case IL_HELLO:
        req_hello();
        t_next = now + HELLO_PERIOD;
        break;
    case IL_RUN:
        if (pending_action) {
            uint8_t a[4] = {pending_action, 0, 0, 0};
            pending_action = 0;
            send(ION_CMD_ACTION, a, 4);
            break;
        }
        if (import_req || (ionlink_profile_valid() && pushes < MAX_PUSHES && c_size &&
                           memcmp(g_profile.data, ctrl_blk, c_size))) {
            start_push_or_run(now);                 /* import or push after a menu change */
            if (state == IL_RUN) send(ION_CMD_TELEMETRY, ctrl_req, ION_TQ_LEN);
            break;
        }
        send(ION_CMD_TELEMETRY, ctrl_req, ION_TQ_LEN);
        t_next = now + TELEM_PERIOD;
        break;
    default:
        break;    /* AUTH / READ / PUSH / APPLY are driven by the responses */
    }
}

uint8_t ionlink_state(void) { return state; }
uint8_t ionlink_comm_ok(void) { return comm_ok && state != IL_HELLO && state != IL_OFF; }
uint8_t ionlink_ever_linked(void) { return ever_linked; }
const ion_telem_t *ionlink_telem(void) { return &tel; }
uint8_t ionlink_settings_rejected(void) { return rejected; }
uint16_t ionlink_caps(void) { return c_caps; }
uint8_t ionlink_family(void) { return c_family; }
uint16_t ionlink_fw_version(void) { return c_fwver; }
uint8_t ionlink_source(void) { return c_source; }

void ionlink_profile_changed(void) {
    const ion_layout_t *L = ionlink_layout();
    if (L) ion_layout_seal(L, g_profile.data);
    profile_save();
    pushes = 0;                                    /* allow a new push for this change */
}

void ionlink_import(void) { import_req = 1; pushes = 0; }
void ionlink_action(uint8_t a) { pending_action = a; }
