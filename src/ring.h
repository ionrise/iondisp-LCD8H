/*
 * ring.h - anti-aliased ring / arc gauges, drawn in segments so a changing value only redraws
 * the segments that changed. Angles in whole degrees, clockwise from 3 o'clock (screen y down).
 */
#ifndef RING_H
#define RING_H
#include <stdint.h>

typedef struct {
    int16_t  cx, cy;          /* centre */
    uint8_t  ro, ri;          /* outer / inner radius */
    int16_t  a0;              /* start angle */
    uint16_t sweep;           /* degrees, multiple of nseg */
    uint8_t  nseg;            /* segments (each <= 90 degrees) */
    uint8_t  caps;            /* round caps at both ends of the track */
} ring_t;

typedef uint16_t (*ring_color_fn)(int seg, const void *ctx);

/* draw segments [from, to) with the colour each segment gets from fn (background black) */
void ring_draw(const ring_t *r, int from, int to, ring_color_fn fn, const void *ctx);

uint32_t isqrt32(uint32_t v);

#endif
