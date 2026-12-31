/*
 * ionlink.c - IONRISE protocol, display (master) side.
 *
 * One request at a time. Sequence: HELLO -> AUTH -> READ the controller's active settings block ->
 * import it (first contact) or PUSH the stored profile + APPLY -> RUN (TELEMETRY at 10 Hz).
 * No valid telemetry for 0.7 s -> E30; telemetry keeps being requested. NOT_LINKED -> new handshake.
 */
#include "ionlink.h"
#include "ionproto.h"
#include "ionlink_port.h"
#include <string.h>
#include <stddef.h>

#define PROFILE_MAGIC  0x494F4E51UL   /* "IONQ" (v2: with the synced id) */
#define COMM_LOST_MS   700u           /* no valid telemetry this long -> E30 */
#define TELEM_PERIOD   100u
#define HELLO_PERIOD   300u
#define MAX_RETRIES    6u             /* per handshake / sync request */
#define CHUNK_MIN      8u             /* smallest READ / WRITE chunk on a bad line */
#define CHUNK_READ     60u
#define CHUNK_WRITE    32u
#define MAX_PUSHES     2u             /* per power cycle: stops reboot loops if the controller keeps refusing */

ion_profile_t g_profile;

static ion_rx_t rx;
static volatile uint8_t frame_ready;
static uint8_t frame[ION_MAX_FRAME];

static uint8_t state, seq, waiting, misses, comm_ok, ever_linked, rejected, pushes, import_req;
static uint8_t abs_range, abs_reread;             /* APPLY RANGE: re-read offset 200, revert the shown value */
static int32_t owner_abs_ma;                      /* owner ceiling, learned from flash/compiled block */
static uint32_t t_sent, t_next, t_timeout, t_last_tel;
static uint32_t nonce_d;
static ion_telem_t tel;
static uint32_t n_ok, n_miss;          /* answers received / missed (INFO page) */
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
    il_profile_read(&g_profile, sizeof g_profile);
    if (g_profile.magic != PROFILE_MAGIC || g_profile.crc != prof_crc() || g_profile.size > 256)
        memset(&g_profile, 0, sizeof g_profile);
    if (g_profile.reserved2) owner_abs_ma = g_profile.reserved2;
}

static void profile_save(void) {
    g_profile.magic = PROFILE_MAGIC;
    g_profile.crc = prof_crc();
    il_profile_write(&g_profile, sizeof g_profile);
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

/* last request, kept for retransmission (handshake / sync requests are idempotent) */
static uint8_t last_cmd, last_len, last_payload[ION_MAX_PAYLOAD], retries;

/* expected response frame length, for the timeout */
static uint8_t resp_len(void) {
    switch (last_cmd) {
    case ION_CMD_HELLO:     return 26;
    case ION_CMD_TELEMETRY: return ION_TR_LEN + 6;
    case ION_CMD_SET_READ:  return (uint8_t)(last_payload[3] + 9);
    default:                return 7;
    }
}

static void transmit(void) {
    uint8_t f[ION_MAX_FRAME];
    seq++;                                     /* a late answer to the old SEQ is ignored */
    frame_ready = 0;
    uint8_t n = ion_build(f, last_cmd, seq, last_payload, last_len);
    il_uart_send(f, n);
    waiting = last_cmd;
    t_sent = il_millis();
    /* both frames at ~1.04 ms per byte + 30 ms for the controller's main loop */
    t_timeout = (uint32_t)(n + resp_len()) * 105u / 100u + 30u;
}

static void send(uint8_t cmd, const uint8_t *p, uint8_t n) {
    last_cmd = cmd;
    last_len = n;
    memcpy(last_payload, p, n);
    retries = 0;
    transmit();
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
    nonce_d = il_random();
    ion_put32(p + 4, nonce_d);
    ion_put16(p + 8, 0x0100);   /* iondisp firmware 1.0 */
    send(ION_CMD_HELLO, p, 10);
}

/* chunk sizes adapt to the line: halved after a failed attempt, grown after successes */
static uint8_t chunk_r = CHUNK_READ, chunk_w = CHUNK_WRITE, last_n, check_only;

/* the part of the block that identifies its content: the EBiCS CRC-32, or the whole (32 byte) KT block */
static uint8_t integrity(uint16_t *off, uint8_t *len) {
    if (c_layout == ION_LAYOUT_EBICS_V1 && c_size == 256) { *off = 252; *len = 4; return 1; }
    if (c_layout == ION_LAYOUT_KT_V1 && c_size == 32)     { *off = 0;   *len = 32; return 1; }
    return 0;
}

/* content id of a block: its CRC-32 field (EBiCS) or a CRC-32 over it (KT, others) */
static uint32_t blk_id(const uint8_t *b) {
    if (c_layout == ION_LAYOUT_EBICS_V1 && c_size == 256) return ion_get32(b + 252);
    return ion_crc32(b, c_size);
}

static uint8_t same_layout(void) {
    return ionlink_profile_valid() && g_profile.family == c_family && g_profile.layout_id == c_layout &&
           g_profile.layout_ver == c_layout_ver && g_profile.size == c_size;
}

static void req_read(void) {
    uint8_t p[4] = {ION_SPACE_ACTIVE};
    uint16_t n = c_size - rw_off, ioff; uint8_t ilen;
    if (n > chunk_r) n = chunk_r;
    if (check_only && integrity(&ioff, &ilen)) n = ilen;
    ion_put16(p + 1, rw_off);
    p[3] = (uint8_t)n;
    send(ION_CMD_SET_READ, p, 4);
}

static void note_owner_ceiling(void) {
    int32_t v;
    if (c_layout != ION_LAYOUT_EBICS_V1 || c_size != 256) return;
    if (c_source != ION_SRC_FLASH && c_source != ION_SRC_COMPILED) return;
    v = ion_abs_get_ma(ctrl_blk);
    if (v > 0) {
        owner_abs_ma = v;                        /* flashed / compiled trip is the owner value */
        if (owner_abs_ma > 65535) owner_abs_ma = 65535;
        if (g_profile.reserved2 != (uint16_t)owner_abs_ma) {
            g_profile.reserved2 = (uint16_t)owner_abs_ma;
            if (ionlink_profile_valid()) profile_save();
        }
    }
}

static void req_abs_reread(void) {
    uint8_t p[4] = {ION_SPACE_ACTIVE, 0, 0, 4};
    ion_put16(p + 1, ION_ABS_OFF);
    abs_reread = 1;
    send(ION_CMD_SET_READ, p, 4);
}

static void revert_abs_from_controller(const uint8_t *four) {
    memcpy(g_profile.data + ION_ABS_OFF, four, 4);
    memcpy(ctrl_blk + ION_ABS_OFF, four, 4);
    if (c_L) ion_layout_seal(c_L, g_profile.data);
    g_profile.synced = blk_id(g_profile.data);
    profile_save();
    abs_range = 1;
    rejected = 0;
}

/* next chunk of the profile that differs from the controller block, from rw_off on; 0 = none left */
static uint8_t next_diff(void) {
    while (rw_off < c_size) {
        uint16_t n = c_size - rw_off;
        if (n > chunk_w) n = chunk_w;
        if (memcmp(g_profile.data + rw_off, ctrl_blk + rw_off, n)) return 1;
        rw_off += n;
    }
    return 0;
}

static void req_write(void) {
    uint8_t p[2 + CHUNK_WRITE];
    uint16_t n = c_size - rw_off;
    if (n > chunk_w) n = chunk_w;
    ion_put16(p, rw_off);
    memcpy(p + 2, g_profile.data + rw_off, n);
    last_n = (uint8_t)n;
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
    /* two-way sync. The controller runs either its OWN stored block (source flash / compiled) or one the
     * display pushed (source display). If it runs its own block and that block is NEW (not the one seen
     * last time, i.e. changed by the PC / phone app) while the display's profile is unchanged since the last
     * agreement: take the controller's block over. Its own OLD block (power cycle of a controller that keeps
     * the display's settings only in RAM) or a profile changed in the menu: push the profile. */
    uint8_t own = (c_source == ION_SRC_FLASH || c_source == ION_SRC_COMPILED);
    uint32_t cid = blk_id(ctrl_blk);
    if (same_layout() && memcmp(g_profile.data, ctrl_blk, c_size) && own && cid != g_profile.base &&
        blk_id(g_profile.data) == g_profile.synced)
        import_req = 1;
    if (own && same_layout() && g_profile.base != cid) { g_profile.base = cid; if (!import_req) profile_save(); }
    if (import_req || !same_layout()) {
        /* first contact (or explicit import): take the controller's block as the profile */
        memset(&g_profile, 0, sizeof g_profile);
        g_profile.family = c_family; g_profile.layout_id = c_layout; g_profile.layout_ver = c_layout_ver;
        g_profile.size = c_size;
        memcpy(g_profile.data, ctrl_blk, c_size);
        if (c_source == ION_SRC_FLASH || c_source == ION_SRC_COMPILED) g_profile.base = cid;
        /* an older controller firmware reports its measured observer values (motor detect) with the block's old
         * CRC: sealed here, the push below corrects the controller too (it refused the stale block: E_INVALID) */
        if (c_L) ion_layout_seal(c_L, g_profile.data);
        g_profile.synced = blk_id(g_profile.data);
        if (owner_abs_ma > 0) g_profile.reserved2 = (uint16_t)owner_abs_ma;
        profile_save();
        import_req = 0;
    }
    if (c_L && same_layout()) ion_layout_seal(c_L, g_profile.data);   /* never push a block with a stale CRC */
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
    n_ok++;

    if (len == 1 && p[0] == ION_E_NOT_LINKED && cmd != ION_CMD_HELLO) { link_restart(now); return; }

    switch (cmd) {
    case ION_CMD_HELLO: {
        if (len < 20 || p[0] != ION_PROTO_MAJOR) { link_restart(now); return; }
        c_family = p[2]; c_fwver = ion_get16(p + 4); c_layout = p[6]; c_layout_ver = p[7];
        c_size = ion_get16(p + 8); c_source = p[10]; c_caps = ion_get16(p + 12);
        if (ion_get16(p + 14) != ion_proof(nonce_d, c_family) || !c_size || c_size > sizeof ctrl_blk) { link_restart(now); return; }
        c_L = ion_layout_find(c_layout, c_layout_ver);
        if (c_L && c_L->size != c_size) { c_L = 0; link_restart(now); return; }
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
        t_last_tel = now;
        state = IL_READ;
        {   /* known profile: read only the block's integrity value first */
            uint16_t ioff; uint8_t ilen;
            check_only = !import_req && same_layout() && integrity(&ioff, &ilen);
            rw_off = check_only ? ioff : 0;
        }
        req_read();
        return;

    case ION_CMD_SET_READ: {
        if (abs_reread) {
            abs_reread = 0;
            if (len < 7 || p[0] != ION_OK || ion_get16(p + 1) != ION_ABS_OFF || (uint8_t)(len - 3) != 4) {
                /* fall back to the last active block we already hold */
                revert_abs_from_controller(ctrl_blk + ION_ABS_OFF);
                state = IL_RUN;
                t_next = now;
                return;
            }
            revert_abs_from_controller(p + 3);
            state = IL_RUN;
            t_next = now;
            return;
        }
        if (len < 4 || p[0] != ION_OK || ion_get16(p + 1) != rw_off) { link_restart(now); return; }
        uint8_t n = (uint8_t)(len - 3);
        /* A partial integrity read must never count as a matching profile. */
        if (n != last_payload[3] || rw_off + n > c_size) { link_restart(now); return; }
        if (chunk_r < CHUNK_READ) chunk_r = (uint8_t)(chunk_r + 8u > CHUNK_READ ? CHUNK_READ : chunk_r + 8u);
        if (check_only) {
            check_only = 0;
            if (!memcmp(p + 3, g_profile.data + rw_off, n)) {   /* same block as our profile */
                memcpy(ctrl_blk, g_profile.data, c_size);
                note_owner_ceiling();
                uint32_t id = blk_id(g_profile.data);
                uint8_t own = (c_source == ION_SRC_FLASH || c_source == ION_SRC_COMPILED);
                if (g_profile.synced != id || (own && g_profile.base != id)) {
                    g_profile.synced = id;
                    if (own) g_profile.base = id;
                    profile_save();
                }
                state = IL_RUN;
                t_next = now;
                return;
            }
            rw_off = 0;                                       /* differs: read it all, then decide */
            req_read();
            return;
        }
        memcpy(ctrl_blk + rw_off, p + 3, n);
        rw_off += n;
        if (rw_off < c_size) { req_read(); return; }
        note_owner_ceiling();
        start_push_or_run(now);
        return;
    }
    case ION_CMD_SET_WRITE:
        if (len < 1 || p[0] != ION_OK) { rejected = 1; state = IL_RUN; return; }
        rw_off = (uint16_t)(rw_off + last_n);
        if (chunk_w < CHUNK_WRITE) chunk_w = (uint8_t)(chunk_w + 8u > CHUNK_WRITE ? CHUNK_WRITE : chunk_w + 8u);
        if (next_diff()) { req_write(); return; }
        state = IL_APPLY;
        send(ION_CMD_SET_APPLY, &apply_mode, 1);
        return;

    case ION_CMD_SET_APPLY:
        if (len >= 1 && p[0] == ION_E_RANGE && c_layout == ION_LAYOUT_EBICS_V1 && c_size == 256) {
            /* controller refused the absolute max current and changed nothing: read offset 200 back */
            req_abs_reread();
            return;
        }
        if (len < 1 || p[0] != ION_OK) { rejected = 1; state = IL_RUN; t_next = now; return; }
        rejected = 0;
        abs_range = 0;
        g_profile.synced = blk_id(g_profile.data);           /* both sides agree on this block now */
        profile_save();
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
        tel.progress = p[ION_TR_PROGRESS];
        comm_ok = 1;
        t_last_tel = now;
        return;

    default:
        return;    /* ACTION result: nothing to do */
    }
}

/* ---------------- public ---------------- */
void ionlink_init(void) {
    owner_abs_ma = 0;
    profile_load();
    memset(&tel, 0, sizeof tel);  /* no stale speed after a protocol restart */
    memset(&rx, 0, sizeof rx);
    frame_ready = 0;
    pushes = 0;
    abs_range = 0;
    abs_reread = 0;
    il_uart_attach(1);
    link_restart(il_millis());
    t_next = il_millis() + 50;
}

void ionlink_stop(void) { il_uart_attach(0); state = IL_OFF; }

void ionlink_stats(uint32_t *ok, uint32_t *miss) { *ok = n_ok; *miss = n_miss; }

void ionlink_control(uint8_t assist, uint8_t level, uint8_t levels, uint8_t flags,
                     uint16_t speed_limit, uint8_t power_pct, uint8_t walk_x10) {
    ctrl_req[ION_TQ_ASSIST] = assist;
    ctrl_req[ION_TQ_LEVEL] = level;
    ctrl_req[ION_TQ_LEVELS] = levels;
    ctrl_req[ION_TQ_FLAGS] = flags;
    ion_put16(ctrl_req + ION_TQ_SPEED_LIMIT, speed_limit);
    ctrl_req[ION_TQ_POWER_PCT] = power_pct;
    ctrl_req[ION_TQ_WALK_SPEED] = walk_x10;
}

static uint8_t pending_action;

void ionlink_poll(uint32_t now) {
    if (state == IL_OFF) return;
    if (frame_ready) { handle_resp(now); frame_ready = 0; }
    if (comm_ok && state == IL_RUN && now - t_last_tel > COMM_LOST_MS) comm_ok = 0;   /* E30 */

    if (waiting) {
        if (now - t_sent < t_timeout) return;
        waiting = 0;
        if (state != IL_RUN && state != IL_HELLO) {           /* handshake / sync: retry */
            uint8_t r = (uint8_t)(retries + 1);
            if (r > MAX_RETRIES) { link_restart(now); return; }
            if (state == IL_READ) {                           /* smaller chunk, same position */
                chunk_r = (uint8_t)(chunk_r / 2 < CHUNK_MIN ? CHUNK_MIN : chunk_r / 2);
                req_read();
            } else if (state == IL_PUSH) {
                chunk_w = (uint8_t)(chunk_w / 2 < CHUNK_MIN ? CHUNK_MIN : chunk_w / 2);
                req_write();
            } else if (abs_reread) {
                req_abs_reread();
            } else {
                transmit();
            }
            retries = r;
            return;
        }
        /* telemetry missing: keep asking (E30 comes from COMM_LOST_MS); a rebooted controller
         * answers NOT_LINKED and that restarts the handshake */
        if (misses < 255) misses++;
        n_miss++;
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
uint8_t ionlink_abs_range(void) { return abs_range; }
int32_t ionlink_abs_owner_ma(void) { return owner_abs_ma; }
void ionlink_abs_range_clear(void) { abs_range = 0; }
uint16_t ionlink_caps(void) { return c_caps; }
uint8_t ionlink_family(void) { return c_family; }
uint16_t ionlink_fw_version(void) { return c_fwver; }
uint8_t ionlink_source(void) { return c_source; }

/* full-charge pack voltage the controller is set up for (EBiCS battery_voltage_max), mV; 0 = unknown */
uint32_t ionlink_batt_full_mv(void) {
    if (state != IL_RUN || c_layout != ION_LAYOUT_EBICS_V1 || c_size != 256) return 0;
    return ion_get32(ctrl_blk + 32);
}

void ionlink_profile_changed(void) {
    const ion_layout_t *L = ionlink_layout();
    if (L) ion_layout_seal(L, g_profile.data);
    profile_save();
    pushes = 0;                                    /* allow a new push for this change */
    abs_range = 0;
}

void ionlink_import(void) { import_req = 1; pushes = 0; }
void ionlink_action(uint8_t a) { pending_action = a; }
