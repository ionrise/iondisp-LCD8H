/* font.c - anti-aliased text and icon rendering (2 bit glyphs from tools/mkfont.py, Roboto, SIL OFL 1.1) */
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
    if (cp == '-' ) return 0;
    if (cp != '?' && cp != ' ') return find(f, '?');
    return 0;
}

/* RGB565 blend: a = 0..3 */
uint16_t rgb_mix(uint16_t fg, uint16_t bg, int a) {
    int rf = fg >> 11, gf = (fg >> 5) & 63, bf = fg & 31;
    int rb = bg >> 11, gb = (bg >> 5) & 63, bb = bg & 31;
    return (uint16_t)(((rb + (rf - rb) * a / 3) << 11) | ((gb + (gf - gb) * a / 3) << 5) | (bb + (bf - bb) * a / 3));
}

/* stream w*h pixels of 2 bit coverage (raw rows or RLE) through a palette */
static void stream_bits(const uint8_t *p, int w, int h, uint8_t rle, const uint16_t pal[4]) {
    if (rle) {
        int32_t n = (int32_t)w * h;
        while (n > 0) {
            uint8_t b = *p++;
            int run = (b & 63) + 1;
            uint16_t c = pal[b >> 6];
            n -= run;
            while (run--) lcd_stream_pixel(c);
        }
        return;
    }
    int rb = (w + 3) / 4;
    for (int row = 0; row < h; row++, p += rb)
        for (int col = 0; col < w; col++)
            lcd_stream_pixel(pal[(p[col >> 2] >> (6 - 2 * (col & 3))) & 3]);
}

int font_width(const char *s, const font_t *f) {
    int w = 0;
    while (*s) {
        uint16_t cp = utf8_next(&s);
        const font_glyph_t *g = find(f, cp);
        if (g) w += g->adv;
        else if (cp == ' ' || cp == '-') w += f->height / 4;
    }
    return w;
}

int font_draw(int x, int y, const char *s, const font_t *f, uint16_t fg, uint16_t bg) {
    uint16_t pal[4] = {bg, rgb_mix(fg, bg, 1), rgb_mix(fg, bg, 2), fg};
    while (*s) {
        uint16_t cp = utf8_next(&s);
        const font_glyph_t *g = find(f, cp);
        if (!g) {                                   /* digit fonts: space / minus drawn by hand */
            int w = f->height / 4;
            lcd_fill_rect(x, y, w, f->height, bg);
            if (cp == '-') lcd_fill_rect(x + 1, y + f->height / 2 - f->height / 20, w - 2, f->height / 10 + 1, fg);
            x += w;
            continue;
        }
        lcd_stream_begin(x, y, g->adv, f->height);
        stream_bits(f->bits + g->off, g->adv, f->height, f->rle, pal);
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

int icon_w(int id) { return g_icons[id].w; }
int icon_h(int id) { return g_icons[id].h; }

void icon_draw(int x, int y, int id, uint16_t fg, uint16_t bg) {
    const icon_t *ic = &g_icons[id];
    uint16_t pal[4] = {bg, rgb_mix(fg, bg, 1), rgb_mix(fg, bg, 2), fg};
    lcd_stream_begin(x, y, ic->w, ic->h);
    stream_bits(g_icon_bits + ic->off, ic->w, ic->h, 1, pal);
    lcd_stream_end();
}
