/*
 * Kunteng (KT) display <-> controller protocol, 9600 8N1.
 * Field layout follows the KT-LCD3/S-LCD3 protocol as decoded by the
 * BMSBattery_S_controllers / EBiCS "display_kunteng" code.
 */
#include "kt_proto.h"
#include "board.h"
#include "system.h"
#include "ionlink.h"
#include "bafang.h"
#include "bootshare.h"

volatile kt_rx_t g_kt_rx;
volatile uint8_t g_uart_ion;     /* 1 = bytes go to the IONRISE receiver, 0 = KT protocol */
volatile uint8_t g_uart_bafang;  /* 1 = bytes go to the Bafang receiver */
volatile uint8_t g_boot_req;     /* the PC sent BOOT_ENTER_SEQ: main() reboots into the bootloader */

static uint8_t rx_buf[12];
static uint8_t rx_pos;

static void set_baud(uint32_t baud) {
    if (chip_is_at32()) {
        USART_TypeDef *u = (USART_TypeDef *)KT_UART;
        uint32_t pclk = (KT_UART == UART1) ? F_CPU : F_CPU / 2u;    /* APB2 = 72 MHz, APB1 = 36 MHz */
        u->BRR = (pclk + baud / 2u) / baud;
        return;
    }
    uint32_t div16 = (F_CPU + baud / 2u) / baud;  /* = 16 * divider, rounded */
    KT_UART->BRR = div16 / 16u;
    KT_UART->FRA = div16 % 16u;
}

void uart_baud(uint32_t baud) { set_baud(baud); }

void kt_init(void) {
    if (KT_UART == UART1) RCC->APB2ENR |= RCC_APB2_UART1;
    else                  RCC->APB1ENR |= RCC_APB1_UART2;

    pin_mode(PIN_KT_TX, GPIO_AF_PP);
    pin_mode(PIN_KT_RX, GPIO_IN_PULL);
    pin_set(PIN_KT_RX);                           /* pull-up on idle line */

    if (chip_is_at32()) {                         /* STM32F1-style USART (see mm32f103.h) */
        USART_TypeDef *u = (USART_TypeDef *)KT_UART;
        set_baud(9600);
        u->CR2 = 0;
        u->CR3 = 0;
        u->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;
        nvic_enable(KT_UART_IRQn);
        return;
    }

    /* PCLK = 72 MHz. baud = PCLK / (16 * (BRR + FRA/16)) */
    set_baud(9600);
    KT_UART->CCR = UART_CCR_CHAR8;                /* 8 data, no parity, 1 stop */
    KT_UART->IER = UART_INT_RX;
    KT_UART->GCR = UART_GCR_EN | UART_GCR_RXEN | UART_GCR_TXEN;
    nvic_enable(KT_UART_IRQn);
}

static void parse_frame(const uint8_t *b) {
    uint8_t crc = 0;
    for (int i = 1; i < 12; i++) if (i != 6) crc ^= b[i];
    if (crc != b[6]) { g_kt_rx.frames_bad++; return; }
    g_kt_rx.battery_bars    = b[1];
    g_kt_rx.wheel_period_ms = (uint16_t)((b[3] << 8) | b[4]);
    g_kt_rx.error           = b[5];
    g_kt_rx.flags           = b[7];
    g_kt_rx.power_w         = (uint16_t)(b[8] * 13u);
    g_kt_rx.motor_temp_c    = (int16_t)(b[9] + 15);
    g_kt_rx.last_rx_ms      = millis();
    g_kt_rx.frames_ok++;
}

static void rx_char(uint8_t c) {
    static uint8_t seq;
    if (c == (uint8_t)BOOT_ENTER_SEQ[seq]) { if (++seq == BOOT_ENTER_LEN) { g_boot_req = 1; seq = 0; } }
    else seq = c == (uint8_t)BOOT_ENTER_SEQ[0];
    if (g_uart_ion) { ionlink_rx_byte(c); return; }
    if (g_uart_bafang) { bafang_rx_byte(c); return; }
    if (rx_pos == 0 && c != 0x41) return;         /* hunt for header */
    rx_buf[rx_pos++] = c;
    if (rx_pos == 12) { parse_frame(rx_buf); rx_pos = 0; }
}

void KT_UART_IRQHandler(void) {
    if (chip_is_at32()) {
        USART_TypeDef *u = (USART_TypeDef *)KT_UART;
        while (u->SR & (USART_SR_RXNE | USART_SR_ORE)) rx_char((uint8_t)u->DR);   /* SR then DR clears ORE */
        return;
    }
    while (KT_UART->CSR & UART_CSR_RXAVL) rx_char((uint8_t)KT_UART->RDR);
    KT_UART->ICR = UART_INT_RX;
}

static void tx_byte(uint8_t c) {
    if (chip_is_at32()) {
        USART_TypeDef *u = (USART_TypeDef *)KT_UART;
        while (!(u->SR & USART_SR_TXE)) {}
        u->DR = c;
        return;
    }
    while (KT_UART->CSR & UART_CSR_TXFULL) {}
    KT_UART->TDR = c;
}

void uart_send(const uint8_t *p, uint8_t n) { while (n--) tx_byte(*p++); }

int uart_tx_free(void) {
    if (chip_is_at32()) return (((USART_TypeDef *)KT_UART)->SR & USART_SR_TXE) != 0;
    return !(KT_UART->CSR & UART_CSR_TXFULL);
}
void uart_put(uint8_t c) { tx_byte(c); }

void kt_send(const kt_tx_t *t) {
    uint8_t b[13];
    uint8_t ms = (uint8_t)(t->max_speed - 10u);
    b[0]  = t->p5;
    b[1]  = (uint8_t)((t->assist & 0x07) | (t->light ? 0x80 : 0));
    b[2]  = (uint8_t)(((ms & 0x1F) << 3) | ((t->wheel_code >> 2) & 0x07));
    b[3]  = t->p1;
    b[4]  = (uint8_t)((t->p2 & 0x07) | (t->p3 ? 0x08 : 0) | (t->p4 ? 0x10 : 0) |
                      (ms & 0x20) | ((t->wheel_code & 0x03) << 6));
    b[6]  = (uint8_t)(((t->c1 & 0x07) << 3) | (t->c2 & 0x07));
    b[7]  = (uint8_t)(((t->c14 & 0x03) << 5) | (t->c5 & 0x0F));
    b[8]  = (uint8_t)((t->c4 & 0x07) << 5);
    b[9]  = (uint8_t)(t->c12 & 0x0F);
    b[10] = (uint8_t)((t->c13 & 0x07) << 2);
    b[11] = 50;
    b[12] = 14;
    uint8_t crc = 0;
    for (int i = 0; i < 13; i++) if (i != 5) crc ^= b[i];
    b[5] = crc ^ KT_TX_CRC_XOR;
    for (int i = 0; i < 13; i++) tx_byte(b[i]);
}
