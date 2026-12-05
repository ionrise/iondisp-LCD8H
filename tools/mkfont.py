"""Generate the anti-aliased fonts and icons for iondisp.

    python tools/mkfont.py assets/fonts/Roboto-VF.ttf      -> src/fonts_data.h + src/icons.h

Roboto: SIL Open Font License 1.1 (assets/fonts/OFL.txt) - ship the licence with the product.

Pixels are 2 bit (0 = background .. 3 = full ink). Every glyph / icon is stored either
  raw : rows top to bottom, 4 pixels per byte (MSB first), rows padded to whole bytes, or
  RLE : runs of one level, one byte each = level << 6 | (run length - 1), run 1..64,
whichever is smaller for the whole font (font_t.rle). Digit fonts are cropped to the rows that
actually have ink, so the big speed digits carry no empty space above and below.
"""
import math
import sys
from PIL import Image, ImageDraw, ImageFont

CZ = "ÁČĎÉĚÍŇÓŘŠŤÚŮÝŽáčďéěíňóřšťúůýž"
ASCII = "".join(chr(c) for c in range(32, 127))
DIG = "0123456789"
FONTS = [  # name, pixel size, weight, characters, crop to ink
    ("font_xs",  13, 600, ASCII + CZ + "°×·", False),     # labels of the extra screens
    ("font_s",   18, 500, ASCII + CZ + "°×·", False),
    ("font_m",   26, 600, ASCII + CZ + "°×·", False),
    ("font_v",   32, 700, DIG + " .,:-+%/°", True),      # values
    ("font_a",   64, 700, DIG + ":", True),              # assist level, big values, riding time
    ("font_dec", 56, 700, DIG + ".,", True),             # speed tenths
    ("font_sp3", 96, 700, DIG, True),                    # speed 100..655, digit editor
    ("font_sp2", 116, 700, DIG, True),                   # speed 0..99
]
S = 4   # icon supersampling


def font_obj(path, size, weight):
    f = ImageFont.truetype(path, size)
    try:
        f.set_variation_by_axes([weight, 100])          # axes: Weight, Width
    except Exception:
        pass
    return f


def q2(px):
    return min(3, (px + 42) // 85)


def enc_raw(levels, w, h):
    out = bytearray()
    for y in range(h):
        row = levels[y * w:(y + 1) * w] + [0] * (-w % 4)
        for i in range(0, len(row), 4):
            out.append(row[i] << 6 | row[i + 1] << 4 | row[i + 2] << 2 | row[i + 3])
    return bytes(out)


def enc_rle(levels):
    out = bytearray()
    i = 0
    while i < len(levels):
        v, n = levels[i], 1
        while i + n < len(levels) and levels[i + n] == v and n < 64:
            n += 1
        out.append(v << 6 | (n - 1))
        i += n
    return bytes(out)


def render_font(path, size, weight, chars, crop):
    f = font_obj(path, size, weight)
    asc, desc = f.getmetrics()
    h = asc + desc
    cells = []
    for ch in sorted(set(chars)):                       # sorted: the firmware does a binary search
        adv = max(1, round(f.getlength(ch)))
        im = Image.new("L", (adv, h), 0)
        ImageDraw.Draw(im).text((0, 0), ch, font=f, fill=255)
        cells.append((ord(ch), adv, [q2(p) for p in im.tobytes()]))
    top, bot = 0, h
    if crop:
        rows = [y for _, adv, lv in cells for y in range(h) if any(lv[y * adv:(y + 1) * adv])]
        top, bot = min(rows), max(rows) + 1
        cells = [(cp, adv, lv[top * adv:bot * adv]) for cp, adv, lv in cells]
    return bot - top, asc - top, cells


# ---------------- icons, drawn 4x and scaled down ----------------
class Ic:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.im = Image.new("L", (w * S, h * S), 0)
        self.d = ImageDraw.Draw(self.im)

    def P(self, x, y):
        return (x * S, y * S)

    def line(self, pts, w):
        self.d.line([self.P(x, y) for x, y in pts], fill=255, width=max(1, int(w * S)), joint="curve")
        for x, y in (pts[0], pts[-1]):                   # round ends
            self.circle(x, y, w / 2)

    def circle(self, x, y, r, ring=0):
        bb = [(x - r) * S, (y - r) * S, (x + r) * S, (y + r) * S]
        if ring:
            self.d.ellipse(bb, outline=255, width=max(1, int(ring * S)))
        else:
            self.d.ellipse(bb, fill=255)

    def hole(self, x, y, r):
        self.d.ellipse([(x - r) * S, (y - r) * S, (x + r) * S, (y + r) * S], fill=0)

    def poly(self, pts, v=255):
        self.d.polygon([self.P(x, y) for x, y in pts], fill=v)

    def rect(self, x, y, w, h, r=0, v=255):
        bb = [x * S, y * S, (x + w) * S - 1, (y + h) * S - 1]
        if r:
            self.d.rounded_rectangle(bb, r * S, fill=v)
        else:
            self.d.rectangle(bb, fill=v)

    def arc(self, cx, cy, r, w, a0, a1):
        self.d.arc([(cx - r) * S, (cy - r) * S, (cx + r) * S, (cy + r) * S], a0, a1, fill=255, width=int(w * S))

    def text(self, x, y, s, size, weight=800):
        f = font_obj(FONT_PATH, size * S, weight)
        self.d.text((x * S, y * S), s, font=f, fill=255, anchor="mm")

    def done(self):
        return self.im.resize((self.w, self.h), Image.LANCZOS)


def ic_route():
    c = Ic(28, 28)
    c.circle(4, 24, 3.2)
    for (ax, ay), (bx, by) in zip([(8, 23), (13, 21), (12, 16)], [(13, 21), (12, 16), (16, 13)]):
        c.line([(ax, ay), ((ax + bx) / 2, (ay + by) / 2)], 2.2)
    c.circle(21, 8, 6.5)
    c.poly([(15.5, 11), (26.5, 11), (21, 20)])
    c.hole(21, 8, 2.6)
    return c


def ic_total():
    c = Ic(31, 28)
    c.rect(0, 6, 30, 18, 3)
    c.rect(2.2, 8.2, 25.6, 13.6, 2, 0)
    for i, ch in enumerate("018"):
        if i:
            c.rect(2 + i * 8.6, 8, 1.6, 14)
        c.text(6.5 + i * 8.6, 15.2, ch, 11)
    return c


def ic_road():
    c = Ic(28, 28)
    c.poly([(9, 2), (12, 2), (6, 26), (1, 26)])
    c.poly([(16, 2), (19, 2), (27, 26), (22, 26)])
    c.line([(14, 4), (14, 9)], 2.2)
    c.line([(14, 13), (14, 19)], 2.2)
    return c


def ic_bolt():
    c = Ic(24, 29)
    c.poly([(16, 1), (5, 16), (13, 16), (10, 28), (22, 11), (14, 11)])
    return c


def ic_energy():          # bolt with a small sigma: energy summed over the trip
    c = Ic(30, 29)
    c.poly([(16, 1), (5, 16), (13, 16), (10, 28), (22, 11), (14, 11)])
    c.text(25.5, 23, "Σ", 11)
    return c


def ic_clock():
    c = Ic(28, 28)
    c.circle(14, 14, 12, 2.6)
    c.line([(14, 7), (14, 14), (20, 17)], 2.6)
    return c


def ic_avg(k=1.0):
    c = Ic(round(28 * k), round(28 * k))
    c.circle(14 * k, 14 * k, 10 * k, 2.8 * k)
    c.line([(4 * k, 25 * k), (24 * k, 3 * k)], 2.8 * k)
    return c


def ic_peak(k=1.0):
    c = Ic(round(28 * k), round(28 * k))
    c.line([(2 * k, 24 * k), (9 * k, 14 * k), (15 * k, 19 * k), (23 * k, 7 * k)], 2.8 * k)
    c.poly([(18 * k, 3 * k), (27 * k, 2 * k), (26 * k, 11 * k)])
    return c


def ic_gauge():
    c = Ic(28, 28)
    c.arc(14, 18, 13, 3, 180, 360)
    c.line([(14, 18), (21, 9)], 2.8)
    c.circle(14, 18, 3)
    return c


def ic_crank():
    c = Ic(28, 28)
    c.circle(12, 13, 8, 2.6)
    c.line([(12, 13), (22, 24)], 3)
    c.rect(17, 23, 10, 4, 1.5)
    return c


def ic_rider():
    c = Ic(28, 28)
    c.circle(20, 4, 3.6)
    c.line([(18, 9), (11, 16)], 3.4)
    c.line([(18, 10), (25, 14)], 2.8)
    c.line([(11, 16), (19, 20), (15, 27)], 3.2)
    c.circle(12, 22, 6, 1.8)
    return c


def ic_torque():
    c = Ic(28, 28)
    c.arc(14, 14, 12, 3, 200, 470)
    a = math.radians(110)
    px, py = 14 + 10.5 * math.cos(a), 14 + 10.5 * math.sin(a)
    c.poly([(px - 6, py - 1), (px + 3, py - 6), (px + 3, py + 4)])
    c.circle(14, 14, 3.5)
    return c


def ic_letter(ch):
    c = Ic(28, 28)
    c.circle(14, 14, 12, 2.4)
    c.text(14, 14.5, ch, 15)
    return c


def ic_sine():
    c = Ic(28, 28)
    c.line([(1 + i, 14 - 9 * math.sin(i / 26 * 2 * math.pi)) for i in range(27)], 2.6)
    return c


def ic_vmin():
    c = Ic(30, 28)
    c.text(10, 15, "V", 22)
    c.poly([(20, 14), (28, 14), (24, 22)])
    return c


def ic_batt():
    c = Ic(30, 28)
    c.rect(1, 6, 24, 16, 3)
    c.rect(3.5, 8.5, 19, 11, 1.5, 0)
    c.rect(25, 10, 3, 8)
    c.rect(5.5, 10.5, 12, 7, 1)
    return c


def ic_therm():
    c = Ic(28, 30)
    c.rect(9, 1, 8, 20, 4)
    c.rect(11, 3, 4, 16, 2, 0)
    c.circle(13, 22, 6)
    c.rect(11.5, 10, 3, 12)
    return c


def ic_throttle():
    c = Ic(30, 28)
    c.rect(2, 14, 26, 11, 5)
    c.rect(0, 16, 6, 7, 2)
    c.arc(15, 14, 10, 2.6, 200, 320)
    c.poly([(22, 2), (27, 9), (19, 9)])
    return c


def ic_lowbeam():
    c = Ic(44, 28)
    c.d.pieslice([10 * S, 2 * S, 42 * S, 26 * S], -90, 90, fill=255)
    for y in (5, 11, 17, 23):
        c.line([(21, y), (3, y + 4)], 2.6)
    return c


def ic_warn(k=1.0):
    c = Ic(round(30 * k), round(28 * k))
    c.poly([(15 * k, 1 * k), (29 * k, 27 * k), (1 * k, 27 * k)])
    c.rect(13.5 * k, 9 * k, 3 * k, 10 * k, 1 * k, 0)
    c.hole(15 * k, 22.5 * k, 1.9 * k)
    return c


def ic_walk():
    k = 1.6
    c = Ic(46, 46)
    c.circle(15 * k, 4 * k, 3.5 * k)
    c.line([(14 * k, 9 * k), (12 * k, 18 * k), (7 * k, 27 * k)], 3.4 * k)
    c.line([(12 * k, 18 * k), (18 * k, 27 * k)], 3.4 * k)
    c.line([(6 * k, 15 * k), (10 * k, 10 * k), (19 * k, 15 * k)], 3 * k)
    return c


def ic_info():
    c = Ic(28, 28)
    c.circle(14, 14, 13)
    c.hole(14, 8, 2.2)
    c.rect(12, 12, 4, 10, 1.2, 0)
    return c


def ic_key(sym):
    c = Ic(30, 26)
    c.rect(0, 0, 30, 26, 6)
    c.rect(1.6, 1.6, 26.8, 22.8, 5, 0)
    if sym == "up":
        c.poly([(15, 7), (22, 18), (8, 18)])
    elif sym == "dn":
        c.poly([(15, 19), (22, 8), (8, 8)])
    else:
        c.arc(15, 13, 7.5, 2.2, 300, 600)
        c.line([(15, 5), (15, 12)], 2.2)
    return c


def ic_dot(r):
    c = Ic(2 * r + 1, 2 * r + 1)
    c.circle(r + 0.5, r + 0.5, r)
    return c


def ic_bike():
    """Hall detection: bike with the motor wheel lifted, a spin arrow round it, an up arrow below."""
    c = Ic(250, 170)
    ox, oy = -40, -78                      # mockup coordinates -> icon
    gy = 214
    fx, fy, rx, ry, R = 236, gy - 36, 112, gy - 64, 34
    T = lambda x, y: (x + ox, y + oy)
    c.rect(60 + ox, gy + oy, 230, 3)
    c.circle(*T(fx, fy), R, 4)
    c.circle(*T(rx, ry), R, 5)
    c.circle(*T(rx, ry), 9)
    c.line([T(rx, ry), T(160, fy - 36), T(205, fy - 38), T(fx, fy)], 4)
    c.line([T(160, fy - 36), T(150, ry - 52), T(205, fy - 70), T(205, fy - 38)], 4)
    c.line([T(rx, ry), T(150, ry - 52)], 4)
    c.line([T(138, ry - 58), T(162, ry - 58)], 5)
    c.line([T(205, fy - 70), T(214, fy - 82), T(228, fy - 82)], 4)
    c.arc(*T(rx, ry), R + 14, 4, 200, 300)
    c.poly([T(rx + 18, ry - R - 22), T(rx + 30, ry - R - 12), T(rx + 16, ry - R - 6)])
    c.line([T(rx, gy - 6), T(rx, ry + R + 8)], 3)
    c.poly([T(rx - 7, ry + R + 10), T(rx + 7, ry + R + 10), T(rx, ry + R + 1)])
    return c


ICONS = [
    ("IC_ROUTE", ic_route), ("IC_TOTAL", ic_total), ("IC_ROAD", ic_road), ("IC_BOLT", ic_bolt),
    ("IC_ENERGY", ic_energy), ("IC_CLOCK", ic_clock), ("IC_AVG", lambda: ic_avg(0.85)),
    ("IC_PEAK", lambda: ic_peak(0.85)), ("IC_GAUGE", ic_gauge), ("IC_CRANK", ic_crank),
    ("IC_RIDER", ic_rider), ("IC_TORQUE", ic_torque), ("IC_AMP", lambda: ic_letter("A")),
    ("IC_VOLT", lambda: ic_letter("V")), ("IC_SINE", ic_sine), ("IC_VMIN", ic_vmin), ("IC_BATT", ic_batt),
    ("IC_THERM", ic_therm), ("IC_THROTTLE", ic_throttle), ("IC_LOWBEAM", ic_lowbeam), ("IC_WARN", ic_warn),
    ("IC_WARN_BIG", lambda: ic_warn(1.6)), ("IC_WALK", ic_walk), ("IC_INFO", ic_info),
    ("IC_KEY_UP", lambda: ic_key("up")), ("IC_KEY_DN", lambda: ic_key("dn")), ("IC_KEY_PW", lambda: ic_key("pw")),
    ("IC_DOT", lambda: ic_dot(2)), ("IC_DOT_ON", lambda: ic_dot(3)), ("IC_BIKE", ic_bike),
]


def blob_lines(name, blob):
    out = [f"static const uint8_t {name}[{len(blob)}] = {{"]
    for i in range(0, len(blob), 24):
        out.append("    " + ",".join(str(b) for b in blob[i:i + 24]) + ",")
    out.append("};")
    return out


FONT_PATH = None


def main():
    global FONT_PATH
    FONT_PATH = sys.argv[1]
    out = ["/* Generated by tools/mkfont.py from Roboto (SIL OFL 1.1, see assets/fonts/OFL.txt). Do not edit. */",
           "#ifndef FONTS_DATA_H", "#define FONTS_DATA_H", '#include "font.h"', '#include "icons.h"', ""]
    total = 0
    for name, size, weight, chars, crop in FONTS:
        h, asc, cells = render_font(FONT_PATH, size, weight, chars, crop)
        raw = [enc_raw(lv, adv, h) for _, adv, lv in cells]
        rle = [enc_rle(lv) for _, _, lv in cells]
        use_rle = sum(map(len, rle)) < sum(map(len, raw))
        data = rle if use_rle else raw
        blob = b"".join(data)
        total += len(blob) + 8 * len(cells)
        out += blob_lines(f"{name}_bits", blob)
        out.append(f"static const font_glyph_t {name}_glyphs[{len(cells)}] = {{")
        off = 0
        for (cp, adv, _), d in zip(cells, data):
            out.append(f"    {{{cp}, {adv}, {off}}},")
            off += len(d)
        out.append("};")
        out.append(f"const font_t {name} = {{{h}, {asc}, {len(cells)}, {int(use_rle)}, {name}_glyphs, {name}_bits}};")
        out.append("")
        print(f"{name}: {size}px wght {weight}, height {h}, {len(cells)} glyphs, {len(blob)} bytes "
              f"({'RLE' if use_rle else 'raw'}, raw would be {sum(map(len, raw))})", file=sys.stderr)
    # icons: always RLE
    hdr = ["/* Generated by tools/mkfont.py. Do not edit. */", "#ifndef ICONS_H", "#define ICONS_H",
           "#include <stdint.h>", "enum {"]
    blobs, table = [], []
    off = 0
    for name, fn in ICONS:
        im = fn().done()
        lv = [q2(p) for p in im.tobytes()]
        b = enc_rle(lv)
        table.append((im.width, im.height, off))
        blobs.append(b)
        off += len(b)
        hdr.append(f"    {name},   /* {im.width}x{im.height} */")
    hdr += ["    IC_COUNT", "};",
            "typedef struct { uint8_t w, h; uint16_t off; } icon_t;",
            "extern const icon_t g_icons[IC_COUNT];", "extern const uint8_t g_icon_bits[];",
            "#endif", ""]
    blob = b"".join(blobs)
    total += len(blob) + 4 * len(ICONS)
    out += [f"const uint8_t g_icon_bits[{len(blob)}] = {{"]
    for i in range(0, len(blob), 24):
        out.append("    " + ",".join(str(x) for x in blob[i:i + 24]) + ",")
    out.append("};")
    out.append("const icon_t g_icons[IC_COUNT] = {")
    for (w, h, o), (name, _) in zip(table, ICONS):
        out.append(f"    {{{w}, {h}, {o}}},   /* {name} */")
    out.append("};")
    out.append("#endif")
    print(f"icons: {len(ICONS)}, {len(blob)} bytes; total ~{total} bytes", file=sys.stderr)
    with open("src/fonts_data.h", "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    with open("src/icons.h", "w", encoding="utf-8") as f:
        f.write("\n".join(hdr))
    # preview of all icons for checking by eye
    prev = Image.new("L", (sum(t[0] for t in table) + 4 * len(table), max(t[1] for t in table)), 0)
    x = 0
    for name, fn in ICONS:
        im = fn().done()
        prev.paste(im, (x, 0))
        x += im.width + 4
    prev.save("build/icons_preview.png")


if __name__ == "__main__":
    main()
