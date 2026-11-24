/*
 * ionlink_port.h - what ionlink.c needs from the platform. Implemented by
 * src/ionlink_port.c on the display and by sim/ for the PC simulation, so the
 * protocol logic is the same code in both.
 */
#ifndef IONLINK_PORT_H
#define IONLINK_PORT_H
#include <stdint.h>

uint32_t il_millis(void);
void     il_uart_send(const uint8_t *p, uint8_t n);
void     il_uart_attach(uint8_t on);          /* 1 = UART RX bytes go to ionlink_rx_byte() */
uint32_t il_random(void);
void     il_profile_read(void *dst, unsigned len);
void     il_profile_write(const void *src, unsigned len);

#endif
