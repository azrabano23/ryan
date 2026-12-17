#!/usr/bin/env python3
"""Paint the QR screen: the link's QR code made of pixel dots, coloured from a painting.

    pip install pillow
    python3 make_art.py                          # https://ryanrana.com over art/lake.png
    python3 make_art.py "https://your.link" photo.png

Writes ipom_keychain/qr_art.h (for the board) and art/qr_art.js (for preview.html).
Every module is 3x3 dots of 2 px. The centre dot carries the QR data; the other 8 mostly
show the painting. Scan a new one with a phone before flashing it.
"""
import base64, io, sys
from PIL import Image, ImageEnhance, ImageOps
from make_qr import encode

W, H = 170, 320
DOT, MOD = 2, 6                 # a dot is 2x2 px, a module is 3x3 dots
QR_Y = 76                       # top of the code on screen
# Brightness (0-255). The painting is squeezed into two ranges, so it shows in both:
# dark modules use 0..DARK_TOP, light modules and the frame use LIGHT_FLOOR..LIGHT_TOP.
# Raise the contrast if a phone struggles; scan-test after any change.
LIGHT_FLOOR, LIGHT_TOP, DARK_TOP = 130, 225, 60
RING_PULL = 0.55                  # how hard the 8 art dots lean toward their module (0 = pure painting)
DITHER = 0.25                     # 0 = smooth painting, 1 = every art dot snaps to light or dark
BAYER = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))
FINDER = (10, 34, 46)             # the three corner squares: deep lake blue

def luma(c):
    return 0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2]

def to_luma(c, y):
    """Same hue, new brightness."""
    now = luma(c)
    if y < now:
        return tuple(v * y / now for v in c)
    t = (y - now) / max(1, 255 - now)
    return tuple(v + (255 - v) * t for v in c)

def mix(a, b, t):
    return tuple(x + (y - x) * t for x, y in zip(a, b))

def backdrop(path):
    """The painting square-cropped behind the code; sky carries on above, the lake reflects below."""
    src = Image.open(path).convert('RGB')
    src = ImageOps.autocontrast(src, cutoff=1)
    src = ImageEnhance.Color(src).enhance(2.1)
    side = min(src.size)
    left = int((src.width - side) * 0.82)          # keeps the tall pine in frame
    square = src.crop((left, 0, left + side, side)).resize((W, W), Image.LANCZOS)
    top = QR_Y + 75 - W // 2                       # centred on the code
    sky = square.crop((40, 0, 110, 14)).resize((W, top), Image.BILINEAR)   # clear sky, no tree
    out = Image.new('RGB', (W, H))
    out.paste(sky, (0, 0))
    out.paste(square.transpose(Image.FLIP_TOP_BOTTOM), (0, top + W))
    fade = Image.new('L', (W, W), 255)             # feather the seam between sky and painting
    for y in range(14):
        fade.paste(int(255 * y / 14), (0, y, W, y + 1))
    out.paste(square.crop((0, 0, W, 14)), (0, top))
    out.paste(sky.crop((0, top - 14, W, top)), (0, top))
    out.paste(square, (0, top), fade)
    return out

def light(c):
    return to_luma(c, LIGHT_FLOOR + (LIGHT_TOP - LIGHT_FLOOR) * luma(c) / 255)

def dark(c):
    return to_luma(c, DARK_TOP * luma(c) / 255)

def paint(text, art_path):
    art = backdrop(art_path)
    small = art.resize((W // DOT, H // DOT), Image.BOX)   # one colour per dot

    def dot_colour(x, y):
        return small.getpixel((x // DOT, y // DOT))

    def mismatch(m):   # choose the QR mask whose dark/light layout already follows the painting
        n = len(m)
        x0 = (W - n * MOD) // 2
        return sum((luma(dot_colour(x0 + c * MOD + 2, QR_Y + r * MOD + 2)) - 110) * (1 if m[r][c] else -1)
                   for r in range(n) for c in range(n))

    qr = encode(text, level='Q', score=mismatch)
    n = len(qr)
    x0, size = (W - n * MOD) // 2, n * MOD

    def finder(r, c):
        return (r < 8 and c < 8) or (r < 8 and c >= n - 8) or (r >= n - 8 and c < 8)

    def solid(r, c):   # these stay whole modules, or phones miss them
        align = n > 21 and n - 9 <= r <= n - 5 and n - 9 <= c <= n - 5
        timing = r == 6 or c == 6
        fmt = (r == 8 and (c < 9 or c >= n - 8)) or (c == 8 and (r < 9 or r >= n - 8))
        return finder(r, c) or align or timing or fmt

    out = Image.new('RGB', (W, H))
    for y in range(0, H, DOT):
        for x in range(0, W, DOT):
            col = dot_colour(x, y)
            r, c = (y - QR_Y) // MOD, (x - x0) // MOD
            if 0 <= r < n and 0 <= c < n:
                on = qr[r][c]
                centre = (x - x0) % MOD // DOT == 1 and (y - QR_Y) % MOD // DOT == 1
                if finder(r, c):
                    col = FINDER if on else light(col)
                elif solid(r, c) or centre:
                    col = to_luma(col, DARK_TOP * 0.3) if on else to_luma(col, 215)
                else:
                    v = luma(col) / 255 + (BAYER[y // DOT % 4][x // DOT % 4] / 16 - 0.47) * 0.9
                    v += -0.22 if on else 0.22
                    speck = dark(col) if v < 0.5 else light(col)
                    col = mix(mix(col, dark(col) if on else light(col), RING_PULL), speck, DITHER)
            else:
                d = max(x0 - x - DOT, x - (x0 + size), QR_Y - y - DOT, y - (QR_Y + size), 0)
                lift = max(0.0, min(1.0, (26 - d) / 18))   # frame the scanner needs, melting away
                col = mix(col, light(col), lift)
                fade = max(0.0, min(1.0, (d - 30) / 80))   # then down into black
                col = tuple(v * (1 - 0.9 * fade) for v in col)
            out.paste(tuple(int(max(0, min(255, v))) for v in col), (x, y, x + DOT, y + DOT))
    return out

def to565(c):
    return ((c[0] & 0xF8) << 8) | ((c[1] & 0xFC) << 3) | (c[2] >> 3)

def main():
    text = sys.argv[1] if len(sys.argv) > 1 else 'https://ryanrana.com'
    art = sys.argv[2] if len(sys.argv) > 2 else 'art/lake.png'
    img = paint(text, art)
    words = [to565(img.getpixel((x, y))) for y in range(H) for x in range(W)]

    with open('ipom_keychain/qr_art.h', 'w') as f:
        f.write(f'// Made by make_art.py for {text} - do not edit by hand.\n')
        f.write(f'#pragma once\n#include <Arduino.h>\n\nconst uint16_t QR_ART[{W} * {H}] PROGMEM = {{\n')
        for i in range(0, len(words), 16):
            f.write('  ' + ','.join(f'0x{v:04X}' for v in words[i:i + 16]) + ',\n')
        f.write('};\n')

    # the preview shows exactly what the 16-bit screen will: round-trip through 565
    shown = Image.new('RGB', (W, H))
    shown.putdata([(((v >> 11) * 255) // 31, ((v >> 5 & 63) * 255) // 63, ((v & 31) * 255) // 31) for v in words])
    buf = io.BytesIO()
    shown.save(buf, 'PNG', optimize=True)
    with open('art/qr_art.js', 'w') as f:
        f.write('// Made by make_art.py - do not edit by hand.\n')
        f.write(f"const QR_ART_URI = 'data:image/png;base64,{base64.b64encode(buf.getvalue()).decode()}';\n")
    shown.save('art/qr_screen.png')
    print('wrote ipom_keychain/qr_art.h, art/qr_art.js, art/qr_screen.png')

if __name__ == '__main__':
    main()
