#include "system.h"
#include "board.h"

volatile uint32_t g_ms;

void SysTick_Handler(void) { g_ms++; }

void systick_init(void) {
    SysTick->LOAD = g_hclk / 1000u - 1u;
    SysTick->VAL = 0;
    SysTick->CTRL = 7; /* core clock, interrupt, enable */
}

void delay_ms(uint32_t ms) {
    uint32_t t0 = g_ms;
    while ((uint32_t)(g_ms - t0) < ms) {}
}

void delay_us(uint32_t us) {
    /* rough busy loop, ~4 cycles per iteration */
    volatile uint32_t n = us * (g_hclk / 4000000u) + 1u;
    while (n--) {}
}
