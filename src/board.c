#include "board.h"

void board_init(void) {
    RCC->APB2ENR |= RCC_APB2_AFIO | RCC_APB2_GPIOA | RCC_APB2_GPIOB |
                    RCC_APB2_GPIOC | RCC_APB2_GPIOD;

    /* Latch power FIRST so the board stays on after the button is released. */
    pin_t hold[] = { PIN_PWR_HOLD, PIN_PWR_HOLD2, PIN_PWR_HOLD3 };
    for (unsigned i = 0; i < 3; i++) {
        pin_write(hold[i], PWR_HOLD_ACTIVE);
        pin_mode(hold[i], GPIO_OUT_PP);
    }

    /* Debug-safe start: give a debugger ~2 s to attach before any other pin is
     * touched (there is no NRST wire on this board). SysTick isn't running yet,
     * so busy-wait. */
    for (volatile uint32_t n = F_CPU / 4u; n; n--) {}

    /* JTAG off, SWD kept (tested on this MM32: SWD survives) - frees PB3/PB4
     * which carry LCD data bits D3/D4. */
    AFIO->MAPR = (AFIO->MAPR & ~(7u << 24)) | (2u << 24);

    /* Buttons: pull towards the idle level (ODR=1 pull-up, ODR=0 pull-down). */
    pin_write(PIN_BTN_POWER, !BTN_POWER_ACTIVE); pin_mode(PIN_BTN_POWER, GPIO_IN_PULL);
    pin_write(PIN_BTN_UP,    !BTN_UP_ACTIVE);    pin_mode(PIN_BTN_UP,    GPIO_IN_PULL);
    pin_write(PIN_BTN_DOWN,  !BTN_DOWN_ACTIVE);  pin_mode(PIN_BTN_DOWN,  GPIO_IN_PULL);

    pin_clr(PIN_BACKLIGHT);
    pin_mode(PIN_BACKLIGHT, GPIO_OUT_PP);
    pin_clr(PIN_BL_EN);
    pin_mode(PIN_BL_EN, GPIO_OUT_PP);
}

void board_power_off(void) {
    pin_clr(PIN_BACKLIGHT);
    pin_clr(PIN_BL_EN);
    pin_write(PIN_PWR_HOLD, !PWR_HOLD_ACTIVE);
    pin_write(PIN_PWR_HOLD2, !PWR_HOLD_ACTIVE);
    pin_write(PIN_PWR_HOLD3, !PWR_HOLD_ACTIVE);
    /* Power drops once the button is released. */
    for (;;) {}
}
