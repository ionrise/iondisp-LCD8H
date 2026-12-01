/*
 * boot.c - UART bootloader for the KT-LCD8H (MM32F103 and AT32F415 boards), 8 KB at 0x08000000.
 *
 * Updates the application over the cable's TX/RX wires (tools/uart_flash.py, protocol in
 * src/bootshare.h). Never writes below APP_START or into the data pages, so it can't brick itself
 * and the settings survive. Built from the same board / LCD code as the application.
 */
#include <string.h>
#include "board.h"
#include "lcd.h"
#include "system.h"
#include "bootshare.h"

#define PAGE()        (chip_is_at32() ? 2048u : 1024u)
#define IDLE_EXIT_MS  120000u     /* nothing from the PC for 2 min: back to a valid application */
#define BYTE_GAP_MS   200u

/* ---------------- CRC ---------------- */
static uint32_t crc_tab[256];

static void crc32_init(void) {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_tab[i] = c;
    }
}

static uint32_t crc32(const uint8_t *p, uint32_t n) {
    uint32_t c = 0xFFFFFFFFu;
    while (n--) c = crc_tab[(c ^ *p++) & 0xFFu] ^ (c >> 8);
    return ~c;
}

static uint16_t crc16(const uint8_t *p, unsigned n) {
    uint16_t c = 0xFFFFu;
    while (n--) {
        c ^= (uint16_t)(*p++ << 8);
        for (int k = 0; k < 8; k++) c = (c & 0x8000u) ? (uint16_t)((c << 1) ^ 0x1021u) : (uint16_t)(c << 1);
    }
    return c;
}

/* valid header, sane vectors and a matching CRC-32 trailer */
static int app_valid(uint32_t *crc_out) {
    const app_header_t *h = APP_HEADER;
    const uint32_t *v = (const uint32_t *)APP_START;
    if (crc_out) *crc_out = 0;
    if (h->magic != APP_MAGIC) return 0;
    if (h->end < APP_START + APP_HDR_OFF + sizeof *h || h->end > APP_START + APP_MAX - 4u || (h->end & 3u)) return 0;
    if ((v[0] & 0xFFF00000u) != 0x20000000u || v[1] < APP_START || v[1] >= h->end) return 0;
    uint32_t c = crc32((const uint8_t *)APP_START, h->end - APP_START);
    if (crc_out) *crc_out = c;
    return c == *(const uint32_t *)h->end;
}

static void start_app(void) {
    const uint32_t *v = (const uint32_t *)APP_START;
    SCB_VTOR = APP_START;
    __asm volatile("msr msp, %0\n\tbx %1" :: "r"(v[0]), "r"(v[1]));
    for (;;) {}
}

/* ---------------- UART1 (PA9 / PA10), polled ---------------- */
#define USART ((USART_TypeDef *)UART1)

static void uart_setup(uint32_t baud) {
    RCC->APB2ENR |= RCC_APB2_UART1;
    pin_mode(PIN_KT_TX, GPIO_AF_PP);
    pin_set(PIN_KT_RX); pin_mode(PIN_KT_RX, GPIO_IN_PULL);
    uint32_t div16 = (F_CPU + baud / 2u) / baud;        /* APB2 = 72 MHz on both chips */
    if (chip_is_at32()) {
        USART->CR1 = 0; USART->CR2 = 0; USART->CR3 = 0;
        USART->BRR = div16;
        USART->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE;
        return;
    }
    UART1->GCR = 0;
    UART1->BRR = div16 / 16u;
    UART1->FRA = div16 % 16u;
    UART1->CCR = UART_CCR_CHAR8;
    UART1->IER = 0;
    UART1->GCR = UART_GCR_EN | UART_GCR_RXEN | UART_GCR_TXEN;
}

static int uart_get(void) {
    if (chip_is_at32()) return (USART->SR & (USART_SR_RXNE | USART_SR_ORE)) ? (int)(USART->DR & 0xFFu) : -1;
    return (UART1->CSR & UART_CSR_RXAVL) ? (int)(UART1->RDR & 0xFFu) : -1;
}

static void uart_putc(uint8_t c) {
    if (chip_is_at32()) { while (!(USART->SR & USART_SR_TXE)) {} USART->DR = c; return; }
    while (UART1->CSR & UART_CSR_TXFULL) {}
    UART1->TDR = c;
}

static void uart_drain(void) {                          /* last stop bit out */
    if (chip_is_at32()) { while (!(USART->SR & (1u << 6))) {} return; }
    while (!(UART1->CSR & UART_CSR_TXC)) {}
}

static void reply(uint8_t status, const uint8_t *data, unsigned n) {
    uint8_t h[4] = {BL_SOF_REPLY, status, (uint8_t)n, (uint8_t)(n >> 8)};
    uint16_t c = 0xFFFFu;
    uint8_t tmp[4 + 48];
    memcpy(tmp, h, 4);
    if (n > sizeof tmp - 4) n = sizeof tmp - 4;
    memcpy(tmp + 4, data, n);
    c = crc16(tmp + 1, 3 + n);
    for (unsigned i = 0; i < 4 + n; i++) uart_putc(tmp[i]);
    uart_putc((uint8_t)c); uart_putc((uint8_t)(c >> 8));
}

/* ---------------- flash ---------------- */
static int flash_err(void) {
    while (FLASH->SR & FLASH_SR_BSY) {}
    uint32_t sr = FLASH->SR;
    FLASH->SR = FLASH_SR_EOP | 0x14u;
    return (sr & 0x14u) != 0;                           /* PGERR | WRPRTERR */
}
static void flash_unlock(void) { irq_disable(); FLASH->KEYR = FLASH_KEY1; FLASH->KEYR = FLASH_KEY2; }
static void flash_lock(void) { FLASH->CR = FLASH_CR_LOCK; irq_enable(); }

static int erase(uint32_t off, uint32_t len) {
    uint32_t pg = PAGE(), a = APP_START + off / pg * pg, end = APP_START + off + len;
    int bad = 0;
    for (; a < end && !bad; a += pg) {
        wdt_kick();
        flash_unlock();
        FLASH->CR = FLASH_CR_PER; FLASH->AR = a; FLASH->CR = FLASH_CR_PER | FLASH_CR_STRT;
        bad = flash_err();
        FLASH->CR = 0;
        flash_lock();
    }
    return bad;
}

static int program(uint32_t a, const uint8_t *src, unsigned n) {
    int bad = 0;
    flash_unlock();
    FLASH->CR = FLASH_CR_PG;
    for (unsigned i = 0; i < n && !bad; i += 2) {
        *(volatile uint16_t *)(a + i) = (uint16_t)(src[i] | src[i + 1] << 8);
        bad = flash_err();
    }
    FLASH->CR = 0;
    flash_lock();
    return bad;
}

/* ---------------- screen ---------------- */
static void text_c(int y, const char *s, int scale, uint16_t fg) {
    int w = (int)strlen(s) * 6 * scale - scale;
    lcd_fill_rect(0, y, LCD_WIDTH, 8 * scale, C_BLACK);
    lcd_text((LCD_WIDTH - w) / 2, y, s, scale, fg, C_BLACK);
}
static void status(const char *s, uint16_t fg) { text_c(170, s, 2, fg); }

static uint32_t bar_total, bar_done;
static void bar(void) {
    const int x = 40, y = 214, w = 400, h = 22;
    int f = bar_total ? (int)((uint64_t)w * (bar_done > bar_total ? bar_total : bar_done) / bar_total) : 0;
    lcd_fill_rect(x, y, f, h, C_CYAN);
    lcd_fill_rect(x + f, y, w - f, h, C_DIM);
}

static void screen(int ok) {
    lcd_clear(C_BLACK);
    text_c(40, "IONRISE", 5, C_CYAN);
    text_c(100, "FIRMWARE UPDATE", 3, C_WHITE);
    status(ok ? "WAITING FOR PC" : "NO FIRMWARE - CONNECT PC", ok ? C_WHITE : C_YELLOW);
    bar();
    char s[40] = "BOOT 1  ";
    strcat(s, chip_is_at32() ? "AT32" : "MM32");
    if (ok) { strcat(s, "  FW "); strncat(s, APP_HEADER->ver, 16); }
    text_c(276, s, 2, C_GREY);
}

/* ---------------- main ---------------- */
static uint8_t buf[4 + 8 + BL_MAX_DATA + 2];

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

int main(void) {
    uint32_t req = BOOT_REQ;
    BOOT_REQ = 0;
    wdt_kick();                                         /* the application's watchdog may be running */

    /* buttons, read before anything is switched on: UP held while switching on = stay here */
    RCC->APB2ENR |= RCC_APB2_GPIOA | RCC_APB2_GPIOC;
    pin_write(PIN_BTN_UP, !BTN_UP_ACTIVE); pin_mode(PIN_BTN_UP, GPIO_IN_PULL);
    pin_write(PIN_BTN_POWER, !BTN_POWER_ACTIVE); pin_mode(PIN_BTN_POWER, GPIO_IN_PULL);
    for (volatile int i = 0; i < 2000; i++) {}
    int up = pin_read(PIN_BTN_UP) == BTN_UP_ACTIVE, pwr = pin_read(PIN_BTN_POWER) == BTN_POWER_ACTIVE;

    /* latch the power now, by the application's rule (POWER held or a software / watchdog reset,
     * never when the controller only back-feeds us): the CRC check below takes ~0.1 s and a short
     * press on POWER must still switch the display on. The reset flags stay for the application. */
    if (pwr || (RCC->CSR & ((1u << 28) | (1u << 29)))) {
        pin_t hold[] = { PIN_PWR_HOLD, PIN_PWR_HOLD3 };
        for (unsigned i = 0; i < 2; i++) { pin_write(hold[i], PWR_HOLD_ACTIVE); pin_mode(hold[i], GPIO_OUT_PP); }
    }

    crc32_init();
    int ok = app_valid(0);
    if (ok && req != BOOT_REQ_MAGIC && !(up && pwr)) start_app();

    board_init();          /* latches power (or stays dark when the controller only back-feeds us) */
    systick_init();
    lcd_init();
    screen(ok);
    board_backlight(100);
    uart_setup(9600);

    uint32_t t_rx = millis(), t_last = millis(), t_baud = 0, t_pwr = 0;
    unsigned idx = 0;
    int pwr_released = 0;
    for (;;) {
        wdt_kick();
        uint32_t now = millis();

        /* POWER held 2 s: off (after it was released once since switching on) */
        if (pin_read(PIN_BTN_POWER) == BTN_POWER_ACTIVE) {
            if (!t_pwr) t_pwr = now ? now : 1;
            if (pwr_released && now - t_pwr > 2000u) { lcd_clear(C_BLACK); board_power_off(); }
        } else { t_pwr = 0; pwr_released = 1; }

        if (t_baud && now - t_baud > 1500u) { t_baud = 0; uart_setup(9600); }    /* new speed failed */
        if (ok && now - t_rx > IDLE_EXIT_MS) system_reset();

        int c = uart_get();
        if (c < 0) {
            if (idx && now - t_last > BYTE_GAP_MS) idx = 0;
            continue;
        }
        t_last = now;
        if (!idx && c != BL_SOF_CMD) continue;
        buf[idx++] = (uint8_t)c;
        if (idx < 4) continue;
        unsigned len = buf[2] | buf[3] << 8;
        if (len > BL_MAX_DATA + 8u) { idx = 0; continue; }
        if (idx < 4 + len + 2) continue;
        idx = 0;
        if (crc16(buf + 1, 3 + len) != (uint16_t)(buf[4 + len] | buf[5 + len] << 8)) continue;
        t_rx = now; t_baud = 0;

        const uint8_t *p = buf + 4;
        uint8_t out[48];
        switch (buf[1]) {
        case CMD_INFO: {
            uint32_t crc;
            int v = app_valid(&crc);
            memset(out, 0, sizeof out);
            out[0] = BOOT_VERSION; out[1] = (uint8_t)chip_is_at32();
            out[2] = (uint8_t)PAGE(); out[3] = (uint8_t)(PAGE() >> 8);
            wr32(out + 4, APP_START); wr32(out + 8, APP_MAX); out[12] = (uint8_t)v;
            if (v) memcpy(out + 13, APP_HEADER->ver, 23);
            reply(ST_OK, out, 36);
            status("CONNECTED", C_GREEN);
            break;
        }
        case CMD_BAUD: {
            uint32_t b = len == 4 ? rd32(p) : 0;
            if (b < 1200u || b > 1000000u) { reply(ST_BAD_ARG, 0, 0); break; }
            reply(ST_OK, 0, 0);
            uart_drain();
            uart_setup(b);
            t_baud = now ? now : 1;
            break;
        }
        case CMD_ERASE: {
            uint32_t off = len == 8 ? rd32(p) : 0xFFFFFFFFu, n = len == 8 ? rd32(p + 4) : 0;
            if (off >= APP_MAX || n > APP_MAX - off) { reply(ST_BAD_ARG, 0, 0); break; }
            status("ERASING", C_YELLOW);
            ok = 0;
            int bad = erase(off, n);
            bar_total = n; bar_done = 0; bar();
            reply(bad ? ST_FLASH : ST_OK, 0, 0);
            status(bad ? "ERASE FAILED" : "WRITING", bad ? C_RED : C_WHITE);
            break;
        }
        case CMD_WRITE: {
            static uint32_t last_off = 0xFFFFFFFFu, last_crc;
            uint32_t off = len >= 6 ? rd32(p) : 0xFFFFFFFFu, n = len - 4;
            if (len < 6 || (n & 1u) || (off & 1u) || off >= APP_MAX || n > APP_MAX - off) { reply(ST_BAD_ARG, 0, 0); break; }
            /* the PC repeats a frame whose answer got lost: already written, flash can't take it twice */
            uint32_t fcrc = buf[4 + len] | buf[5 + len] << 8;
            if (off == last_off && fcrc == last_crc) { reply(ST_OK, 0, 0); break; }
            int bad = program(APP_START + off, p + 4, n);
            if (!bad) { last_off = off; last_crc = fcrc; }
            /* the AT32 keeps running from a copy of the flash made at power-up: reading back only
             * shows the new data after a power cycle, so only the flash status counts there */
            if (!bad && !chip_is_at32() && memcmp((const void *)(APP_START + off), p + 4, n)) bad = 2;
            reply(bad == 1 ? ST_FLASH : bad ? ST_VERIFY : ST_OK, 0, 0);
            if (bad) status("WRITE FAILED", C_RED);
            else if (off + n > bar_done) {
                uint32_t step = bar_total / 50u + 1u, old = bar_done / step;
                bar_done = off + n;
                if (bar_done / step != old) bar();
            }
            break;
        }
        case CMD_CHECK: {
            uint32_t crc;
            ok = app_valid(&crc);
            out[0] = (uint8_t)ok; wr32(out + 1, crc); wr32(out + 5, APP_HEADER->end);
            reply(ST_OK, out, 9);
            break;
        }
        case CMD_RUN:
            reply(ST_OK, 0, 0);
            uart_drain();
            if (chip_is_at32()) {
                status("DONE - SWITCH OFF AND ON", C_GREEN);
                delay_ms(1500);
                board_power_off();      /* the new image is loaded at the next power-up */
            }
            status("DONE - STARTING", C_GREEN);
            delay_ms(300);
            system_reset();
            break;
        default:
            reply(ST_BAD_CMD, 0, 0);
            break;
        }
    }
}
