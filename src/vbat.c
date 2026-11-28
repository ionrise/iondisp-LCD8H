#include "vbat.h"
#include "board.h"
#include "settings.h"
#include "system.h"

static uint32_t filt;   /* ADC counts << 4 */

void vbat_init(void) {
    RCC->APB2ENR |= RCC_APB2_ADC1;
    pin_mode(PIN_VBAT, GPIO_IN_ANALOG);
    if (chip_is_at32()) {                          /* STM32F1-style ADC, clock 12 MHz (board.c) */
        ADCF1->CR1 = 0;
        ADCF1->SMPR2 = 7u << (3u * VBAT_ADC_CH);   /* longest sample time: divider is high-impedance */
        ADCF1->SQR1 = 0;                           /* one conversion */
        ADCF1->SQR3 = VBAT_ADC_CH;
        ADCF1->CR2 = 1u | (7u << 17) | (1u << 20); /* ADON, software trigger */
        delay_us(20);
        ADCF1->CR2 |= 1u << 3;                     /* reset calibration */
        for (uint32_t t = 100000; (ADCF1->CR2 & (1u << 3)) && t; t--) {}
        ADCF1->CR2 |= 1u << 2;                     /* calibrate */
        for (uint32_t t = 100000; (ADCF1->CR2 & (1u << 2)) && t; t--) {}
        return;
    }
    ADC1->ADCFG = ADC_CFG_SAM_MAX | ADC_CFG_PRE_MAX | ADC_CFG_EN;  /* divider is high-impedance */
    ADC1->ADCHS = 1u << VBAT_ADC_CH;
}

static uint16_t adc_read(void) {
    if (chip_is_at32()) {
        ADCF1->SR = 0;
        ADCF1->CR2 |= 1u << 22;                    /* SWSTART */
        for (uint32_t t = 100000; !(ADCF1->SR & 2u) && t; t--) {}
        return (uint16_t)(ADCF1->DR & 0x0FFF);
    }
    ADC1->ADSTA = ADC_STA_IF;
    ADC1->ADCR |= ADC_CR_START;
    for (uint32_t t = 100000; !(ADC1->ADSTA & ADC_STA_IF) && t; t--) {}
    return (uint16_t)(ADC1->ADDATA & 0x0FFF);
}

uint32_t vbat_mv(void) {
    uint32_t raw = adc_read();
    filt = filt ? filt - (filt >> 3) + (raw << 1) : raw << 4;  /* IIR, alpha = 1/8 */
    return ((filt >> 4) * g_set.vbat_cal) / 4095u;
}

uint8_t vbat_percent(uint32_t mv, uint8_t cells) {
    if (!cells) return 0;
    uint32_t cell = mv / cells;              /* linear 3.30 V .. 4.10 V per cell */
    if (cell <= 3300) return 0;
    if (cell >= 4100) return 100;
    return (uint8_t)((cell - 3300) / 8);
}
