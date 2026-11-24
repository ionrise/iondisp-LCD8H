#ifndef LCD_H
#define LCD_H
#include <stdint.h>

#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define C_BLACK  0x0000
#define C_WHITE  0xFFFF
#define C_RED    RGB565(255, 40, 40)
#define C_GREEN  RGB565(40, 220, 60)
#define C_YELLOW RGB565(255, 210, 0)
#define C_CYAN   RGB565(0, 200, 255)
#define C_GREY   RGB565(110, 110, 110)
#define C_DIM    RGB565(28, 28, 28)
#define C_ORANGE RGB565(255, 140, 0)

extern uint32_t g_lcd_id;   /* read this with the debugger to identify the panel */

void lcd_init(void);
void lcd_fill_rect(int x, int y, int w, int h, uint16_t color);
void lcd_clear(uint16_t color);
void lcd_stream_begin(int x, int y, int w, int h);
void lcd_stream_pixel(uint16_t c);
void lcd_stream_end(void);
/* draws ASCII text with a 5x7 font scaled by 'scale'; returns end x */
int  lcd_text(int x, int y, const char *s, int scale, uint16_t fg, uint16_t bg);
/* 1-bit run-length image (runs alternate bg/fg, starting with bg; 255 = continue) */
void lcd_rle_mono(int x, int y, int w, int h, const uint8_t *rle, unsigned len, uint16_t fg, uint16_t bg);
#endif
