#include "buttons.h"
#include "board.h"

#define LONG_TICKS 120  /* 1.2 s at 10 ms */

static uint8_t stable[BTN_COUNT], cnt[BTN_COUNT], ev[BTN_COUNT], long_sent[BTN_COUNT];
static uint16_t held_ticks[BTN_COUNT];

static int raw(int b) {
    if (b == BTN_POWER) return pin_read(PIN_BTN_POWER) == BTN_POWER_ACTIVE;
    if (b == BTN_UP)    return pin_read(PIN_BTN_UP) == BTN_UP_ACTIVE;
    return pin_read(PIN_BTN_DOWN) == BTN_DOWN_ACTIVE;
}

void buttons_scan(void) {
    for (int b = 0; b < BTN_COUNT; b++) {
        int r = raw(b);
        if (r != stable[b]) { if (++cnt[b] >= 3) { stable[b] = (uint8_t)r; cnt[b] = 0;
                if (!r && !long_sent[b]) ev[b] = EV_CLICK;
                held_ticks[b] = 0; long_sent[b] = 0; } }
        else cnt[b] = 0;
        if (stable[b] && !long_sent[b] && ++held_ticks[b] >= LONG_TICKS) {
            ev[b] = EV_LONG; long_sent[b] = 1;
        }
    }
}

uint8_t buttons_event(int b) { uint8_t e = ev[b]; ev[b] = EV_NONE; return e; }
int buttons_held(int b) { return stable[b]; }
