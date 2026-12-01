/* ring.c - anti-aliased ring segments (see ring.h). Integer only: the core has no FPU. */
#include "ring.h"
#include "lcd.h"
#include "font.h"

/* sin(0..90 deg) x 16384 */
static const int16_t sin_q14[91] = {
    0, 286, 572, 857, 1143, 1428, 1713, 1997, 2280, 2563, 2845, 3126, 3406, 3686, 3964, 4240, 4516, 4790,
    5063, 5334, 5604, 5872, 6138, 6402, 6664, 6924, 7182, 7438, 7692, 7943, 8192, 8438, 8682, 8923, 9162,
    9397, 9630, 9860, 10087, 10311, 10531, 10749, 10963, 11174, 11381, 11585, 11786, 11982, 12176, 12365,
    12551, 12733, 12911, 13085, 13255, 13421, 13583, 13741, 13894, 14044, 14189, 14330, 14466, 14598,
    14726, 14849, 14968, 15082, 15191, 15296, 15396, 15491, 15582, 15668, 15749, 15826, 15897, 15964,
    16026, 16083, 16135, 16182, 16225, 16262, 16294, 16322, 16344, 16362, 16374, 16382, 16384,
};

static int32_t isin(int a) {
    a %= 360; if (a < 0) a += 360;
    if (a <= 90) return sin_q14[a];
    if (a <= 180) return sin_q14[180 - a];
    if (a <= 270) return -sin_q14[a - 180];
    return -sin_q14[360 - a];
}
static int32_t icos(int a) { return isin(a + 90); }

uint32_t isqrt32(uint32_t v) {
    uint32_t r = 0, b = 1u << 30;
    while (b > v) b >>= 2;
    while (b) {
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1;
        b >>= 2;
    }
    return r;
}

static int clamp8(int v) { return v < 0 ? 0 : v > 8 ? 8 : v; }

/* coverage 0..3 of the pixel at offset (x2, y2) (doubled, from the centre) for segment [A, B) */
static int cover(const ring_t *r, int x2, int y2, int32_t ax, int32_t ay, int32_t bx, int32_t by, int first, int last) {
    int64_t ca = (int64_t)ax * y2 - (int64_t)ay * x2;          /* >= 0: at or past A (clockwise) */
    int64_t cb = (int64_t)bx * y2 - (int64_t)by * x2;          /* < 0: before B */
    uint32_t d2 = (uint32_t)(x2 * x2 + y2 * y2);
    int d8 = (int)isqrt32(d2 * 16u);                             /* 8 x distance */
    int c = 0;
    if (ca >= 0 && cb < 0) {
        int co = clamp8(8 * r->ro + 4 - d8), ci = clamp8(d8 - 8 * r->ri + 4);
        c = co < ci ? co : ci;
    }
    if (r->caps && (first || last)) {                            /* round cap beyond the end */
        int64_t side = first ? ca : cb;
        if (first ? side < 0 : side >= 0) {
            int32_t vx = first ? ax : bx, vy = first ? ay : by;
            int rm2 = r->ro + r->ri;                             /* doubled mid radius */
            int px = (int)(vx * rm2 / 16384), py = (int)(vy * rm2 / 16384);
            int dx = x2 - px, dy = y2 - py;
            int e8 = (int)isqrt32((uint32_t)(dx * dx + dy * dy) * 16u);
            int cc = clamp8(4 * (r->ro - r->ri) + 4 - e8);
            if (cc > c) c = cc;
        }
    }
    return (c * 3 + 4) / 8;
}

void ring_draw(const ring_t *r, int from, int to, ring_color_fn fn, const void *ctx) {
    static uint16_t run[96];
    if (from < 0) from = 0;
    if (to > r->nseg) to = r->nseg;
    int step = r->sweep / r->nseg;
    for (int k = from; k < to; k++) {
        int A = r->a0 + k * step, B = A + step;
        int32_t ax = icos(A), ay = isin(A), bx = icos(B), by = isin(B);
        int first = k == 0, last = k == r->nseg - 1;
        /* bounding box: segment corners, any axis crossed, the caps */
        int x0 = 9999, y0 = 9999, x1 = -9999, y1 = -9999;
        int rads[2] = {r->ro, r->ri};
        for (int i = 0; i < 2; i++) {
            int xs[2] = {(int)(ax * rads[i] / 16384), (int)(bx * rads[i] / 16384)};
            int ys[2] = {(int)(ay * rads[i] / 16384), (int)(by * rads[i] / 16384)};
            for (int j = 0; j < 2; j++) {
                if (xs[j] < x0) { x0 = xs[j]; }
                if (xs[j] > x1) { x1 = xs[j]; }
                if (ys[j] < y0) { y0 = ys[j]; }
                if (ys[j] > y1) { y1 = ys[j]; }
            }
        }
        for (int q = 0; q < 360; q += 90) {
            int a = q; while (a < A) a += 360;
            if (a < B) {
                int px = (int)(icos(q) * r->ro / 16384), py = (int)(isin(q) * r->ro / 16384);
                if (px < x0) { x0 = px; }
                if (px > x1) { x1 = px; }
                if (py < y0) { y0 = py; }
                if (py > y1) { y1 = py; }
            }
        }
        int capr = (r->ro - r->ri) / 2 + 1;
        if (r->caps && (first || last)) { x0 -= capr; y0 -= capr; x1 += capr; y1 += capr; }
        x0 -= 1; y0 -= 1; x1 += 1; y1 += 1;
        uint16_t col = fn(k, ctx);
        uint16_t pal[4] = {0, rgb_mix(col, 0, 1), rgb_mix(col, 0, 2), col};
        for (int y = y0; y <= y1; y++) {
            int rs = 0, n = 0;                                   /* x is relative to the centre: may be < 0 */
            for (int x = x0; x <= x1 + 1; x++) {
                int c = x <= x1 ? cover(r, 2 * x + 1, 2 * y + 1, ax, ay, bx, by, first, last) : 0;
                if (c) {
                    if (!n) rs = x;
                    run[n++] = pal[c];
                }
                if (n && (!c || n == (int)(sizeof run / sizeof run[0]))) {
                    lcd_stream_begin(r->cx + rs, r->cy + y, n, 1);
                    for (int i = 0; i < n; i++) lcd_stream_pixel(run[i]);
                    lcd_stream_end();
                    n = 0;
                }
            }
        }
    }
}
