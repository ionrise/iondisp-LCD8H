#ifndef SYSTEM_H
#define SYSTEM_H
#include <stdint.h>
extern volatile uint32_t g_ms;
void systick_init(void);
static inline uint32_t millis(void) { return g_ms; }
void delay_ms(uint32_t ms);
void delay_us(uint32_t us);
#endif
