#ifndef KT_PROTO_H
#define KT_PROTO_H
#include <stdint.h>

/* XOR constant added to the display->controller checksum. S-LCD3/KT-LCD3 docs
 * say 2; some KT displays/controllers use a different value. Match whatever
 * your controller firmware checks (EBiCS: display_kunteng.c). */
#ifndef KT_TX_CRC_XOR
#define KT_TX_CRC_XOR 2
#endif

typedef struct {            /* controller -> display (12-byte frame, 0x41 header) */
    uint8_t  battery_bars;  /* B1 */
    uint16_t wheel_period_ms; /* B3:B4, ~3500 when stopped */
    uint8_t  error;         /* B5, shown as Exx */
    uint8_t  flags;         /* B7 moving/brake/cruise bits - VERIFY meaning */
    uint16_t power_w;       /* B8 * 13 W */
    int16_t  motor_temp_c;  /* B9 + 15 - VERIFY */
    uint32_t last_rx_ms;
    uint32_t frames_ok, frames_bad;
} kt_rx_t;

typedef struct {            /* display -> controller (13-byte frame) */
    uint8_t assist;         /* 0..5, 6 = walk */
    uint8_t light;
    uint8_t max_speed;      /* km/h, 10..73 */
    uint8_t wheel_code;     /* KT wheel-size code (5 bits) */
    uint8_t p1, p2, p3, p4, p5;
    uint8_t c1, c2, c4, c5, c12, c13, c14;
} kt_tx_t;

extern volatile kt_rx_t g_kt_rx;
void kt_init(void);
void kt_send(const kt_tx_t *t);
void uart_send(const uint8_t *p, uint8_t n);   /* blocking, shared by both protocols */
extern volatile uint8_t g_uart_ion, g_uart_bafang, g_boot_req;
void uart_baud(uint32_t baud);
int  uart_tx_free(void);                       /* a byte can be written without waiting */
void uart_put(uint8_t c);                 /* KT / IONRISE 9600, Bafang 1200 */
#endif
