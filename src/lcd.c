/*
 * TFT driver: MIPI-DBI type B (8080) bus, bit-banged on GPIO.
 * Uses only standard MIPI DCS commands so it lights up most common
 * controllers (ILI9341, ST7789, ILI9488, HX8357...). Once the real
 * controller is known (g_lcd_id / panel datasheet / stock dump),
 * replace lcd_init_sequence() with the vendor init for proper gamma.
 */
#include "lcd.h"
#include "board.h"
#include "system.h"
#include "font5x7.h"

uint32_t g_lcd_id;

#define DATA_MASK (((1u << LCD_BUS_WIDTH) - 1u) << LCD_DATA_SHIFT)

static void bus_dir_out(int out) {
    for (int i = 0; i < LCD_BUS_WIDTH; i++)
        pin_mode((pin_t){LCD_DATA_PORT, (uint8_t)(LCD_DATA_SHIFT + i)},
                 out ? GPIO_OUT_PP : GPIO_IN_FLOAT);
}

static inline void bus_write(uint16_t v) {
    LCD_DATA_PORT->BSRR = (DATA_MASK << 16) | (((uint32_t)v << LCD_DATA_SHIFT) & DATA_MASK);
    pin_clr(PIN_LCD_WR);
    pin_set(PIN_LCD_WR);
}

static uint16_t bus_read(void) {
    pin_clr(PIN_LCD_RD);
    delay_us(1);
    uint16_t v = (uint16_t)((LCD_DATA_PORT->IDR & DATA_MASK) >> LCD_DATA_SHIFT);
    pin_set(PIN_LCD_RD);
    return v;
}

static void wr_cmd(uint8_t c) { pin_clr(PIN_LCD_DC); bus_write(c); pin_set(PIN_LCD_DC); }
static void wr_data(uint8_t d) { bus_write(d); }

static inline void wr_pixel(uint16_t c) {
#if LCD_BUS_WIDTH == 16
    bus_write(c);
#else
    bus_write(c >> 8);
    bus_write(c & 0xFF);
#endif
}

static uint32_t read_id(uint8_t cmd, int nbytes) {
    uint32_t id = 0;
    pin_clr(PIN_LCD_CS);
    wr_cmd(cmd);
    bus_dir_out(0);
    (void)bus_read();                 /* dummy read */
    for (int i = 0; i < nbytes; i++) id = (id << 8) | (bus_read() & 0xFF);
    bus_dir_out(1);
    pin_set(PIN_LCD_CS);
    return id;
}

static void wr_cmd_data(uint8_t c, const uint8_t *d, int n) { wr_cmd(c); while (n--) wr_data(*d++); }

/* ST7796S init (widely used sequence, e.g. TFT_eSPI) */
static void lcd_init_sequence(void) {
    static const uint8_t e8[] = {0x40, 0x8A, 0x00, 0x00, 0x29, 0x19, 0xA5, 0x33};
    static const uint8_t b6[] = {0x80, 0x02, 0x3B};
    static const uint8_t gp[] = {0xF0, 0x09, 0x0B, 0x06, 0x04, 0x15, 0x2F, 0x54, 0x42, 0x3C, 0x17, 0x14, 0x18, 0x1B};
    static const uint8_t gn[] = {0xE0, 0x09, 0x0B, 0x06, 0x04, 0x03, 0x2B, 0x43, 0x42, 0x3B, 0x16, 0x14, 0x17, 0x1B};
    uint8_t v;
    pin_clr(PIN_LCD_CS);
    wr_cmd(0x01); delay_ms(120);                 /* software reset */
    wr_cmd(0x11); delay_ms(120);                 /* sleep out */
    v = 0xC3; wr_cmd_data(0xF0, &v, 1);          /* enable command set 2 */
    v = 0x96; wr_cmd_data(0xF0, &v, 1);
    v = LCD_MADCTL; wr_cmd_data(0x36, &v, 1);
    v = 0x55; wr_cmd_data(0x3A, &v, 1);          /* 16 bit/pixel */
    v = 0x01; wr_cmd_data(0xB4, &v, 1);          /* 1-dot inversion */
    wr_cmd_data(0xB6, b6, sizeof b6);
    wr_cmd_data(0xE8, e8, sizeof e8);
    v = 0x06; wr_cmd_data(0xC1, &v, 1);
    v = 0xA7; wr_cmd_data(0xC2, &v, 1);
    v = 0x18; wr_cmd_data(0xC5, &v, 1);
    wr_cmd_data(0xE0, gp, sizeof gp);
    wr_cmd_data(0xE1, gn, sizeof gn);
    v = 0x3C; wr_cmd_data(0xF0, &v, 1);          /* disable command set 2 */
    v = 0x69; wr_cmd_data(0xF0, &v, 1);
    wr_cmd(LCD_INVERT ? 0x21 : 0x20);
    wr_cmd(0x29); delay_ms(20);                  /* display on */
    pin_set(PIN_LCD_CS);
}

/* ILI9488 init (found on a second KT-LCD8H, ID4 = 0x9488; same 16-bit bus and pins as the ST7796 one).
 * Common sequence (power, VCOM, gamma) from the usual Arduino / TFT libraries, 16 bit/pixel on the
 * parallel bus. */
static void lcd_init_ili9488(void) {
    static const uint8_t gp[] = {0x00, 0x03, 0x09, 0x08, 0x16, 0x0A, 0x3F, 0x78, 0x4C, 0x09, 0x0A, 0x08, 0x16, 0x1A, 0x0F};
    static const uint8_t gn[] = {0x00, 0x16, 0x19, 0x03, 0x0F, 0x05, 0x32, 0x45, 0x46, 0x04, 0x0E, 0x0D, 0x35, 0x37, 0x0F};
    static const uint8_t c0[] = {0x17, 0x15};
    static const uint8_t c5[] = {0x00, 0x12, 0x80};
    static const uint8_t b6[] = {0x02, 0x02, 0x3B};
    static const uint8_t f7[] = {0xA9, 0x51, 0x2C, 0x82};
    uint8_t v;
    pin_clr(PIN_LCD_CS);
    wr_cmd(0x01); delay_ms(120);                 /* software reset */
    wr_cmd_data(0xE0, gp, sizeof gp);            /* positive gamma */
    wr_cmd_data(0xE1, gn, sizeof gn);            /* negative gamma */
    wr_cmd_data(0xC0, c0, sizeof c0);            /* power control 1 */
    v = 0x41; wr_cmd_data(0xC1, &v, 1);          /* power control 2 */
    wr_cmd_data(0xC5, c5, sizeof c5);            /* VCOM */
    v = LCD_MADCTL; wr_cmd_data(0x36, &v, 1);
    v = 0x55; wr_cmd_data(0x3A, &v, 1);          /* 16 bit/pixel (parallel bus) */
    v = 0x00; wr_cmd_data(0xB0, &v, 1);          /* interface mode */
    v = 0xA0; wr_cmd_data(0xB1, &v, 1);          /* frame rate 60 Hz */
    v = 0x02; wr_cmd_data(0xB4, &v, 1);          /* 2-dot inversion */
    wr_cmd_data(0xB6, b6, sizeof b6);            /* display function */
    v = 0xC6; wr_cmd_data(0xB7, &v, 1);          /* entry mode */
    wr_cmd_data(0xF7, f7, sizeof f7);            /* adjust control 3 */
    wr_cmd(0x11); delay_ms(120);                 /* sleep out */
    wr_cmd(0x20);                                /* no inversion */
    wr_cmd(0x29); delay_ms(20);                  /* display on */
    pin_set(PIN_LCD_CS);
}

static void set_window(int x0, int y0, int x1, int y1) {
    wr_cmd(0x2A); wr_data(x0 >> 8); wr_data(x0); wr_data(x1 >> 8); wr_data(x1);
    wr_cmd(0x2B); wr_data(y0 >> 8); wr_data(y0); wr_data(y1 >> 8); wr_data(y1);
    wr_cmd(0x2C);
}

void lcd_init(void) {
    pin_t ctl[] = { PIN_LCD_CS, PIN_LCD_DC, PIN_LCD_WR, PIN_LCD_RD };
    for (unsigned i = 0; i < 4; i++) { pin_set(ctl[i]); pin_mode(ctl[i], GPIO_OUT_PP); }
    bus_dir_out(1);
#if LCD_HAS_RST
    pin_mode(PIN_LCD_RST, GPIO_OUT_PP);
    pin_clr(PIN_LCD_RST); delay_ms(20);
    pin_set(PIN_LCD_RST);
#endif
    delay_ms(120);

    /* 0xD3 = ID4: 0x007796 = ST7796, 0x009488 = ILI9488 (both seen in KT-LCD8H displays); 0x04 = MIPI RDDID */
    g_lcd_id = read_id(0xD3, 3);
    if (g_lcd_id == 0 || g_lcd_id == 0xFFFFFF) g_lcd_id = 0x04000000u | read_id(0x04, 3);

    if ((g_lcd_id & 0xFFFF) == 0x9488) lcd_init_ili9488();
    else lcd_init_sequence();                    /* ST7796 */
    lcd_clear(C_BLACK);            /* backlight is switched on by the caller (fade-in) */
}

void lcd_rle_mono(int x, int y, int w, int h, const uint8_t *rle, unsigned len, uint16_t fg, uint16_t bg) {
    pin_clr(PIN_LCD_CS);
    set_window(x, y, x + w - 1, y + h - 1);
    int on = 0;
    uint32_t run = 0;
    for (unsigned i = 0; i < len; i++) {
        run += rle[i];
        if (rle[i] == 255) continue;           /* 255 = keep accumulating */
        uint16_t c = on ? fg : bg;
        while (run--) wr_pixel(c);
        run = 0; on = !on;
    }
    pin_set(PIN_LCD_CS);
}

/* streaming access for the font renderer */
void lcd_stream_begin(int x, int y, int w, int h) { pin_clr(PIN_LCD_CS); set_window(x, y, x + w - 1, y + h - 1); }
void lcd_stream_pixel(uint16_t c) { wr_pixel(c); }
void lcd_stream_end(void) { pin_set(PIN_LCD_CS); }

void lcd_fill_rect(int x, int y, int w, int h, uint16_t color) {
    if (w <= 0 || h <= 0) return;
    pin_clr(PIN_LCD_CS);
    set_window(x, y, x + w - 1, y + h - 1);
    for (uint32_t n = (uint32_t)w * (uint32_t)h; n; n--) wr_pixel(color);
    pin_set(PIN_LCD_CS);
}

void lcd_clear(uint16_t color) { lcd_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, color); }

static void lcd_char(int x, int y, char ch, int s, uint16_t fg, uint16_t bg) {
    if (ch >= 'a' && ch <= 'z') ch -= 32;
    if (ch < FONT_FIRST || ch > FONT_LAST) ch = ' ';
    const uint8_t *g = font5x7[ch - FONT_FIRST];
    pin_clr(PIN_LCD_CS);
    set_window(x, y, x + 6 * s - 1, y + 8 * s - 1);
    for (int row = 0; row < 8 * s; row++) {
        int bit = row / s;
        for (int col = 0; col < 6 * s; col++) {
            int c = col / s;
            int on = (c < 5) && (bit < 7) && ((g[c] >> bit) & 1);
            wr_pixel(on ? fg : bg);
        }
    }
    pin_set(PIN_LCD_CS);
}

int lcd_text(int x, int y, const char *s, int scale, uint16_t fg, uint16_t bg) {
    while (*s) { lcd_char(x, y, *s++, scale, fg, bg); x += 6 * scale; }
    return x;
}
