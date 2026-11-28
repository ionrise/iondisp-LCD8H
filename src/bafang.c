/*
 * bafang.c - Bafang display protocol, display (master) side.
 *
 * As implemented by Bafang controllers and the open bbs-fw firmware (extcom.c):
 *   read  0x11 <cmd> [chk]     the controller answers:
 *     0x20 wheel speed         rpm_hi rpm_lo chk   (chk = hi + lo + 0x20), wheel revolutions / min
 *     0x0A battery current     a a                 (0.5 A units, sent twice)
 *     0x08 status              s                   (0x01 normal, 0x03 braking, else error code)
 *   write 0x16 <cmd> ...       no answer:
 *     0x0B assist level        level chk           (chk = 0x16 + 0x0B + level); 0x06 = walk assist
 *     0x1A light               0xF1 on / 0xF0 off  (no checksum)
 *     0x1F speed limit         rpm_hi rpm_lo chk   (wheel rpm, chk = sum of the 4 bytes before)
 * Bytes are sent one per main loop pass (1200 baud = 8.3 ms per byte), never blocking the loop.
 */
#include "bafang.h"
#include "board.h"
#include "kt_proto.h"
#include "system.h"

#define REPLY_TIMEOUT_MS 120u
#define GAP_MS           15u
#define COMM_LOST_MS     1500u

bafang_rx_t g_bf;

static volatile uint8_t rxb[8];
static volatile uint8_t rxn;
static uint8_t txb[6], txn, txi, expect, cur_cmd, step;
static uint32_t t_sent, t_gap;
static uint8_t c_level, c_levels, c_walk, c_light, c_limit;
static uint16_t c_wheel;

void bafang_init(void) {
    uart_baud(1200);
    g_uart_bafang = 1;
    rxn = 0; txn = txi = 0; expect = 0; step = 0;
}

void bafang_rx_byte(uint8_t c) { if (rxn < sizeof rxb) rxb[rxn++] = c; }

void bafang_control(uint8_t level, uint8_t levels, uint8_t walk, uint8_t light, uint8_t speed_limit_kmh, uint16_t wheel_mm) {
    c_level = level; c_levels = levels; c_walk = walk; c_light = light; c_limit = speed_limit_kmh; c_wheel = wheel_mm;
}

uint8_t bafang_comm_ok(uint32_t now) { return g_bf.ok && now - g_bf.last_ok_ms < COMM_LOST_MS; }

/* our level 0..levels -> Bafang 9-step code (the controller maps 3/5/9-level displays onto these) */
static uint8_t level_code(void) {
    static const uint8_t code9[10] = {0x00, 0x01, 0x0B, 0x0C, 0x0D, 0x02, 0x15, 0x16, 0x17, 0x03};
    if (c_walk) return 0x06;
    if (!c_level || !c_levels) return 0x00;
    unsigned i = (c_level * 9u + c_levels - 1u) / c_levels;       /* 5 levels: 2 4 6 8 9 like a Bafang display */
    return code9[i > 9 ? 9 : i];
}

static void start(const uint8_t *b, uint8_t n, uint8_t reply, uint8_t cmd) {
    for (uint8_t i = 0; i < n; i++) txb[i] = b[i];
    txn = n; txi = 0; expect = reply; cur_cmd = cmd;
    rxn = 0;
}

static void next_transaction(void) {
    /* speed often, current every 2nd, status every 4th, level and light written in between */
    static const uint8_t plan[] = {0x20, 0x0A, 0x20, 0x08, 0x0B, 0x20, 0x0A, 0x20, 0x1A, 0x0B};
    uint8_t cmd = plan[step];
    step = (uint8_t)((step + 1) % sizeof plan);
    static uint8_t lim_cnt;
    if (cmd == 0x1A && ++lim_cnt >= 4) { lim_cnt = 0; cmd = 0x1F; }
    uint8_t b[5];
    switch (cmd) {
    case 0x20: b[0] = 0x11; b[1] = 0x20; b[2] = 0x31; start(b, 3, 3, cmd); break;
    case 0x0A: b[0] = 0x11; b[1] = 0x0A; start(b, 2, 2, cmd); break;
    case 0x08: b[0] = 0x11; b[1] = 0x08; start(b, 2, 1, cmd); break;
    case 0x0B: b[0] = 0x16; b[1] = 0x0B; b[2] = level_code(); b[3] = (uint8_t)(b[0] + b[1] + b[2]); start(b, 4, 0, cmd); break;
    case 0x1A: b[0] = 0x16; b[1] = 0x1A; b[2] = c_light ? 0xF1 : 0xF0; start(b, 3, 0, cmd); break;
    default: {                                              /* 0x1F speed limit as wheel rpm */
        uint32_t rpm = c_wheel ? (uint32_t)c_limit * 1000000u / (60u * c_wheel) : 0;
        if (rpm > 0xFFFF) rpm = 0xFFFF;
        b[0] = 0x16; b[1] = 0x1F; b[2] = (uint8_t)(rpm >> 8); b[3] = (uint8_t)rpm;
        b[4] = (uint8_t)(b[0] + b[1] + b[2] + b[3]);
        start(b, 5, 0, cmd);
        break;
    }
    }
}

static void take_reply(void) {
    const volatile uint8_t *r = rxb;
    int ok = 0;
    switch (cur_cmd) {
    case 0x20:
        if ((uint8_t)(r[0] + r[1] + 0x20) == r[2]) { g_bf.rpm = (uint16_t)(r[0] << 8 | r[1]); ok = 1; }
        break;
    case 0x0A:
        if (r[0] == r[1]) { g_bf.amp_x2 = r[0]; ok = 1; }
        break;
    case 0x08:
        g_bf.status = r[0]; ok = 1;
        break;
    }
    if (ok) { g_bf.ok++; g_bf.last_ok_ms = millis(); } else g_bf.bad++;
}

void bafang_poll(uint32_t now) {
    if (txi < txn) {                                       /* sending: one byte whenever the UART is free */
        if (uart_tx_free()) {
            uart_put(txb[txi++]);
            if (txi == txn) t_sent = now;
        }
        return;
    }
    if (expect) {
        if (rxn >= expect) { take_reply(); expect = 0; t_gap = now; }
        else if (now - t_sent > REPLY_TIMEOUT_MS) { g_bf.bad++; expect = 0; t_gap = now; }
        return;
    }
    if (txn && now - t_sent < 30u) return;                 /* writes: let the last byte leave */
    if (now - t_gap < GAP_MS) return;
    next_transaction();
}
