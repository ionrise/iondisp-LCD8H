/* ionlink_port.c - ionlink platform layer for the iondisp hardware (MM32F103). */
#include "ionlink_port.h"
#include "kt_proto.h"
#include "settings.h"
#include "system.h"
#include "board.h"
#include <string.h>

#define PROFILE_ADDR 0x0801F400UL     /* 1 KB page reserved in mm32f103rb.ld */

uint32_t il_millis(void) { return millis(); }
void il_uart_send(const uint8_t *p, uint8_t n) { uart_send(p, n); }
void il_uart_attach(uint8_t on) { g_uart_ion = on; }
uint32_t il_random(void) { return millis() ^ (SysTick->VAL << 12) ^ (ADC1->ADDATA << 20) ^ 0x5A5A1234u; }
void il_profile_read(void *dst, unsigned len) { memcpy(dst, (const void *)PROFILE_ADDR, len); }
void il_profile_write(const void *src, unsigned len) { settings_store_page(PROFILE_ADDR, src, len); }
