/*
 * Board pin map for Kunteng KT-LCD8H (PCB "KT-LCD8H ... 2021-4-9", MM32F103RBT6).
 *
 * !!! EVERY PIN BELOW IS A PLACEHOLDER UNTIL VERIFIED !!!
 * Find the real mapping by (a) disassembling a dump of the stock firmware
 * or (b) buzzing FPC/button/connector pads to MCU pins with a multimeter.
 * See README.md, "Finding the pin map". When done, define BOARD_PINS_VERIFIED.
 *
 * Never put PA13 (SWDIO) / PA14 (SWCLK) in this list - you'd lock out SWD.
 */
#ifndef BOARD_H
#define BOARD_H
#include "mm32f103.h"

#ifndef BOARD_PINS_VERIFIED
#warning "board.h: LCD/backlight pins verified, buttons/UART/VBAT/power-hold still guesses"
#endif

#define F_CPU  72000000UL  /* peripheral clock base: APB2 = 72 MHz, APB1 = 36 MHz on both chips */
extern uint32_t g_hclk;    /* core clock: 72 MHz (MM32) or 144 MHz (AT32), set in board_init */

typedef struct { GPIO_TypeDef *port; uint8_t pin; } pin_t;

/* ---- Power ---- */
/* Power latch: CONFIRMED PA4 (board stays on only while PA4 is high).
 * PC13 kept from the first guess (harmless). */
#define PIN_PWR_HOLD     ((pin_t){GPIOA, 4})
#define PIN_PWR_HOLD3    ((pin_t){GPIOC, 13})
#define PWR_HOLD_ACTIVE  1
#define AUTO_OFF_MS      (5UL * 60UL * 1000UL)   /* release latch after 5 min idle */
#define PIN_BACKLIGHT    ((pin_t){GPIOA, 8})   /* CONFIRMED: backlight supply on/off (slow, RC delayed: no PWM) */
#define PIN_BL_EN        ((pin_t){GPIOA, 7})   /* CONFIRMED: backlight driver enable = brightness PWM (TIM3_CH2,
                                                  1 kHz, tested), external pull-down */

/* ---- Buttons (CONFIRMED by watching pins while pressing):
 *   red wire    = POWER -> PA6, active HIGH (also switches power in hardware)
 *   yellow wire = PC1, active low   (UP for now - swap with green if needed)
 *   green wire  = PC2, active low   (DOWN for now)
 *   PC0, PC6, PC7 have pull-ups but no button seen yet. ---- */
#define PIN_BTN_POWER    ((pin_t){GPIOA, 6})
#define BTN_POWER_ACTIVE 1
#define PIN_BTN_UP       ((pin_t){GPIOC, 1})
#define BTN_UP_ACTIVE    0
#define PIN_BTN_DOWN     ((pin_t){GPIOC, 2})
#define BTN_DOWN_ACTIVE  0

/* ---- Controller link (5-wire cable: V+, GND, lock, TX, RX) ---- */
#define KT_UART          UART1          /* UART1 = PA9 TX / PA10 RX, UART2 = PA2 / PA3 */
#define KT_UART_IRQn     UART1_IRQn
#define KT_UART_IRQHandler UART1_IRQHandler
#define PIN_KT_TX        ((pin_t){GPIOA, 9})   /* probed: drives a transistor base (~0.6 V) */
#define PIN_KT_RX        ((pin_t){GPIOA, 10})

/* ---- Battery voltage sense: CONFIRMED PA5 / ADC ch5, divider ~31.4:1
 * (2001 counts at 50.6 V). Only PA0-PA7 have ADC channels on this chip. ---- */
#define PIN_VBAT         ((pin_t){GPIOA, 5})
#define VBAT_ADC_CH      5

/* ---- TFT: ST7796 (ID 0x7796), 320x480, 16-bit 8080 bus - FOUND BY SWD PROBING ---- */
#define LCD_BUS_WIDTH    16
#define LCD_DATA_PORT    GPIOB
#define LCD_DATA_SHIFT   0              /* PB0..PB15 (needs JTAG off for PB3/PB4) */
#define PIN_LCD_RD       ((pin_t){GPIOC, 8})
#define PIN_LCD_WR       ((pin_t){GPIOC, 9})
#define PIN_LCD_DC       ((pin_t){GPIOC, 10})
#define PIN_LCD_CS       ((pin_t){GPIOC, 11})
#define LCD_HAS_RST      0              /* no MCU reset line found (RC reset); uses SWRESET */

#define LCD_WIDTH        480
#define LCD_HEIGHT       320
#define LCD_MADCTL       0x28           /* landscape (portrait 0x48 rotated 90 deg CW), BGR.
                                           0xE8 = the other landscape, 0x48/0x88 = portrait */
#define LCD_INVERT       0              /* set 1 if colours look inverted (IPS panels) */

/* ---- helpers ---- */
static inline void pin_mode(pin_t p, uint32_t mode) {
    __IO uint32_t *cr = (p.pin < 8) ? &p.port->CRL : &p.port->CRH;
    uint32_t sh = (p.pin & 7u) * 4u;
    *cr = (*cr & ~(0xFu << sh)) | (mode << sh);
}
static inline void pin_set(pin_t p)   { p.port->BSRR = 1u << p.pin; }
static inline void pin_clr(pin_t p)   { p.port->BRR  = 1u << p.pin; }
static inline void pin_write(pin_t p, int v) { if (v) pin_set(p); else pin_clr(p); }
static inline int  pin_read(pin_t p)  { return (p.port->IDR >> p.pin) & 1u; }

void board_init(void);
void board_power_off(void);
void board_backlight(uint8_t pct);   /* 0..100 %, PWM on PA7 (TIM3_CH2), PA8 = supply */
void wdt_init(void);                 /* ~2 s independent watchdog */
static inline void wdt_kick(void) { IWDG->KR = 0xAAAA; }

#endif
