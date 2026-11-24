/*
 * Kunteng (KT) display <-> controller protocol, 9600 8N1.
 * Field layout follows the KT-LCD3/S-LCD3 protocol as decoded by the
 * BMSBattery_S_controllers / EBiCS "display_kunteng" code.
 */
#include "kt_proto.h"
#include "board.h"
#include "system.h"
#include "ionlink.h"

volatile kt_rx_t g_kt_rx;
volatile uint8_t g_uart_ion;     /* 1 = bytes go to the IONRISE receiver, 0 = KT protocol */

static uint8_t rx_buf[12];
static uint8_t rx_pos;

void kt_init(void) {
    if (KT_UART == UART1) RCC->APB2ENR |= RCC_APB2_UART1;
    else                  RCC->APB1ENR |= RCC_APB1_UART2;

    pin_mode(PIN_KT_TX, GPIO_AF_PP);
    pin_mode(PIN_KT_RX, GPIO_IN_PULL);
    pin_set(PIN_KT_RX);                           /* pull-up on idle line */

    /* PCLK = F_CPU (no APB division at reset). baud = PCLK / (16 * (BRR + FRA/16)) */
    uint32_t div16 = (F_CPU + 4800u) / 9600u;    /* = 16 * divider, rounded */
    KT_UART->BRR = div16 / 16u;
    KT_UART->FRA = div16 % 16u;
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

void KT_UART_IRQHandler(void) {
    while (KT_UART->CSR & UART_CSR_RXAVL) {
        uint8_t c = (uint8_t)KT_UART->RDR;
        if (g_uart_ion) { ionlink_rx_byte(c); continue; }
        if (rx_pos == 0 && c != 0x41) continue;   /* hunt for header */
        rx_buf[rx_pos++] = c;
        if (rx_pos == 12) { parse_frame(rx_buf); rx_pos = 0; }
    }
    KT_UART->ICR = UART_INT_RX;
}

static void tx_byte(uint8_t c) {
    while (KT_UART->CSR & UART_CSR_TXFULL) {}
    KT_UART->TDR = c;
}

void uart_send(const uint8_t *p, uint8_t n) { while (n--) tx_byte(*p++); }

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
