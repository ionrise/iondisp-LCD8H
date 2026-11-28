/*
 * bafang.h - Bafang display protocol (BBS01/BBS02/BBSHD and compatible controllers, e.g. bbs-fw),
 * display side. 1200 baud 8N1, the display asks and the controller answers.
 */
#ifndef BAFANG_H
#define BAFANG_H
#include <stdint.h>

typedef struct {
    uint16_t rpm;            /* wheel revolutions per minute */
    uint8_t  amp_x2;         /* battery current, 0.5 A */
    uint8_t  status;         /* 0x01 normal, 0x03 braking, else error code (Bafang numbering) */
    uint32_t last_ok_ms;     /* last valid answer */
    uint32_t ok, bad;        /* answers: valid / wrong or missing */
} bafang_rx_t;

extern bafang_rx_t g_bf;

void bafang_init(void);
void bafang_rx_byte(uint8_t c);                  /* UART RX interrupt */
void bafang_poll(uint32_t now_ms);               /* main loop, often */
void bafang_control(uint8_t level, uint8_t levels, uint8_t walk, uint8_t light,
                    uint8_t speed_limit_kmh, uint16_t wheel_mm);
uint8_t bafang_comm_ok(uint32_t now_ms);

#endif
