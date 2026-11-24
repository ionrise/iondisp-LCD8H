#include "board.h"

/* 72 MHz from the internal oscillator, as in MindMotion's SetSysClockTo72_HSI():
 * PLL factor 6, AHB = APB2 = 72 MHz, APB1 = 36 MHz, flash 2 wait states + prefetch. */
static void clock_init(void) {
    RCC->CR |= 1u;                              /* HSION */
    while (!(RCC->CR & 2u)) {}                  /* HSIRDY */
    RCC->CFGR = 4u << 8;                        /* PPRE1 = /2 */
    RCC->CFGR &= ~(1u << 16);                   /* PLLSRC = HSI */
    RCC->CR &= ~(1u << 24);                     /* PLL off */
    RCC->CR = (RCC->CR & ~(0x1Fu << 26)) | ((6u - 1u) << 26);
    FLASH->ACR = 0x10u | 0x02u;                 /* PRFTBE, LATENCY = 2 */
    RCC->CR |= 1u << 24;                        /* PLL on */
    while (!(RCC->CR & (1u << 25))) {}          /* PLLRDY */
    RCC->CFGR = (RCC->CFGR & ~3u) | 2u;         /* SW = PLL */
    while (((RCC->CFGR >> 2) & 3u) != 2u) {}
}

/* Backlight: PA8 switches the driver's supply (slow, RC delayed, on/off only); PA7 is the
 * driver's enable and takes the brightness PWM: TIM3_CH2, 72 MHz / 72 / 1000 = 1 kHz
 * (tested on the display: dims smoothly, no flicker; 18 kHz on PA8 did nothing). */
static void backlight_pwm_init(void) {
    RCC->APB1ENR |= RCC_APB1_TIM3;
    TIM3->PSC = 71;                /* timer clock 72 MHz (APB1 x2) -> 1 MHz */
    TIM3->ARR = 999;               /* 1 kHz, 0..1000 steps */
    TIM3->CCR2 = 0;
    TIM3->CCMR1 = (6u << 12) | (1u << 11);   /* OC2: PWM mode 1, preload */
    TIM3->CCER = 1u << 4;          /* CC2E */
    TIM3->EGR = 1u;
    TIM3->CR1 = (1u << 7) | 1u;    /* ARPE, CEN */
    pin_mode(PIN_BL_EN, GPIO_AF_PP);
    pin_clr(PIN_BACKLIGHT);
    pin_mode(PIN_BACKLIGHT, GPIO_OUT_PP);
}

void board_backlight(uint8_t pct) {
    if (pct > 100) pct = 100;
    TIM3->CCR2 = (uint32_t)pct * 10u;
    if (pct) pin_set(PIN_BACKLIGHT); else pin_clr(PIN_BACKLIGHT);
}

void wdt_init(void) {
    RCC->APB1ENR |= 1u << 28;      /* PWR clock: DBG_CR lives in the PWR block on MM32 */
    DBG_CR |= DBG_IWDG_STOP;       /* freeze the watchdog while a debugger halts the core */
    RCC->CSR |= 1u;                /* LSION: the watchdog's clock */
    for (uint32_t t = 0; !(RCC->CSR & 2u) && t < 1000000u; t++) {}   /* LSIRDY */
    IWDG->KR = 0x5555;
    IWDG->PR = 4;                  /* LSI ~40 kHz / 64 */
    IWDG->RLR = 1250;              /* ~2 s */
    for (uint32_t t = 0; (IWDG->SR & 3u) && t < 1000000u; t++) {}    /* wait PVU/RVU */
    IWDG->KR = 0xAAAA;
    IWDG->KR = 0xCCCC;
}

void board_init(void) {
    RCC->APB2ENR |= RCC_APB2_AFIO | RCC_APB2_GPIOA | RCC_APB2_GPIOB |
                    RCC_APB2_GPIOC | RCC_APB2_GPIOD;

    /* Only a real switch-on may latch the power: POWER held (PA6 high) or a watchdog /
     * software reset (crash recovery, flashing, settings reboot). Any other start is
     * the controller back-feeding the display through the cable: stay off. */
    uint32_t csr = RCC->CSR;
    RCC->CSR |= 1u << 24;                                     /* RMVF: clear reset flags */
    pin_clr(PIN_BTN_POWER); pin_mode(PIN_BTN_POWER, GPIO_IN_PULL);   /* pull-down */
    for (volatile int i = 0; i < 2000; i++) {}                /* let the input settle */
    int soft = (csr & ((1u << 28) | (1u << 29))) != 0;        /* SFTRSTF | IWDGRSTF */
    if (!soft && pin_read(PIN_BTN_POWER) != BTN_POWER_ACTIVE) {
        for (;;) {}                                           /* not switched on: keep dark */
    }

    /* Latch power FIRST so the board stays on after the button is released. */
    pin_t hold[] = { PIN_PWR_HOLD, PIN_PWR_HOLD3 };
    for (unsigned i = 0; i < 2; i++) {
        pin_write(hold[i], PWR_HOLD_ACTIVE);
        pin_mode(hold[i], GPIO_OUT_PP);
    }

    clock_init();

    /* JTAG off, SWD kept (tested on this MM32: SWD survives) - frees PB3/PB4
     * which carry LCD data bits D3/D4. SWD stays usable at all times. */
    AFIO->MAPR = (AFIO->MAPR & ~(7u << 24)) | (2u << 24);

    /* Buttons: pull towards the idle level (ODR=1 pull-up, ODR=0 pull-down). */
    pin_write(PIN_BTN_POWER, !BTN_POWER_ACTIVE); pin_mode(PIN_BTN_POWER, GPIO_IN_PULL);
    pin_write(PIN_BTN_UP,    !BTN_UP_ACTIVE);    pin_mode(PIN_BTN_UP,    GPIO_IN_PULL);
    pin_write(PIN_BTN_DOWN,  !BTN_DOWN_ACTIVE);  pin_mode(PIN_BTN_DOWN,  GPIO_IN_PULL);

    backlight_pwm_init();          /* starts dark (0 %) */
}

void board_power_off(void) {
    board_backlight(0);
    pin_write(PIN_PWR_HOLD, !PWR_HOLD_ACTIVE);
    pin_write(PIN_PWR_HOLD3, !PWR_HOLD_ACTIVE);
    /* Power drops now; keep the watchdog quiet in case something else powers the board. */
    for (;;) wdt_kick();
}
