/* font.c - anti-aliased text rendering (2 bit glyphs from tools/mkfont.py, Roboto, SIL OFL 1.1) */
#include "font.h"
#include "lcd.h"
#include "fonts_data.h"

/* next code point of a UTF-8 string (1..3 byte sequences), advances *s */
static uint16_t utf8_next(const char **s) {
    const uint8_t *p = (const uint8_t *)*s;
    uint16_t c = p[0];
    if (c < 0x80) { *s += 1; return c; }
    if ((c & 0xE0) == 0xC0 && p[1]) { *s += 2; return (uint16_t)(((c & 0x1F) << 6) | (p[1] & 0x3F)); }
    if ((c & 0xF0) == 0xE0 && p[1] && p[2]) {
        *s += 3; return (uint16_t)(((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F));
    }
    *s += 1;
    return '?';
}

static const font_glyph_t *find(const font_t *f, uint16_t cp) {
    int lo = 0, hi = f->count - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (f->glyphs[m].cp == cp) return &f->glyphs[m];
        if (f->glyphs[m].cp < cp) lo = m + 1; else hi = m - 1;
    }
    if (cp != '?') return find(f, '?');
    return f->count ? &f->glyphs[0] : 0;
}

/* RGB565 blend: a = 0..3 */
static uint16_t mix(uint16_t fg, uint16_t bg, int a) {
    int rf = fg >> 11, gf = (fg >> 5) & 63, bf = fg & 31;
    int rb = bg >> 11, gb = (bg >> 5) & 63, bb = bg & 31;
    return (uint16_t)(((rb + (rf - rb) * a / 3) << 11) | ((gb + (gf - gb) * a / 3) << 5) | (bb + (bf - bb) * a / 3));
}

int font_width(const char *s, const font_t *f) {
    int w = 0;
    while (*s) { const font_glyph_t *g = find(f, utf8_next(&s)); if (g) w += g->adv; }
    return w;
}

int font_draw(int x, int y, const char *s, const font_t *f, uint16_t fg, uint16_t bg) {
    uint16_t pal[4] = {bg, mix(fg, bg, 1), mix(fg, bg, 2), fg};
    while (*s) {
        const font_glyph_t *g = find(f, utf8_next(&s));
        if (!g) continue;
        int rb = (g->adv + 3) / 4;
        const uint8_t *p = f->bits + g->off;
        lcd_stream_begin(x, y, g->adv, f->height);
        for (int row = 0; row < f->height; row++, p += rb)
            for (int col = 0; col < g->adv; col++)
                lcd_stream_pixel(pal[(p[col >> 2] >> (6 - 2 * (col & 3))) & 3]);
        lcd_stream_end();
        x += g->adv;
    }
    return x;
}

void font_draw_box(int x, int y, int w, const char *s, const font_t *f, uint16_t fg, uint16_t bg, uint8_t align) {
    int tw = font_width(s, f);
    if (tw > w) tw = w;
    int tx = align == 1 ? x + w - tw : align == 2 ? x + (w - tw) / 2 : x;
    if (tx > x) lcd_fill_rect(x, y, tx - x, f->height, bg);
    int ex = font_draw(tx, y, s, f, fg, bg);
    if (ex < x + w) lcd_fill_rect(ex, y, x + w - ex, f->height, bg);
}
