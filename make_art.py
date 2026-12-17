#!/usr/bin/env python3
"""Draw the QR screen: round pixel dots on a moon, a red swoosh across it, black space around.

    pip install pillow
    python3 make_art.py                     # https://ryanrana.com
    python3 make_art.py "https://your.link"

Writes ipom_keychain/qr_art.h (for the board) and art/qr_art.js (for preview.html).
Flat colours only: dark dots on a pale moon, so phones can read it. Scan a new one before flashing.
"""
import base64, io, math, random, sys
from PIL import Image, ImageDraw
from make_qr import encode

W, H = 170, 320
VERSION, LEVEL = 2, 'Q'          # 25 modules, a quarter of it can be lost and still read
MOD = 6                          # pixels per module
EYE_ROUND = (4, 2, 1)            # corner radius of the three eyes, outside to inside
MOON_X, MOON_Y, MOON_R = 85, 142, 112

SPACE = (0, 0, 0)
MOON = (224, 224, 216)           # pale surface: the "light" modules
CRATER = (192, 194, 196)         # flat crater floor
INK = (16, 20, 44)               # dots on the surface
INK_CRATER = (66, 72, 112)       # dots inside a crater
RED = (196, 16, 40)              # dots on the swoosh
PINK = (246, 184, 184)           # its pale ribbon, light enough to count as "light"
SHADE = (196, 197, 196)          # shadowed edge of the moon
CRATERS = [(48, 112, 24), (116, 168, 31), (112, 92, 14), (50, 192, 13), (142, 130, 9),
           (80, 148, 8), (30, 160, 9), (92, 236, 11), (60, 48, 10), (112, 52, 5),
           (54, 232, 5), (132, 222, 7), (84, 41, 4)]             # x, y, radius

# the swoosh: a tapered curve that runs between the corner eyes, so it never covers one
P0, P1, P2 = (-10, 180), (78, 168), (182, 96)
CURVE = [(((1 - t) ** 2) * P0[0] + 2 * (1 - t) * t * P1[0] + t * t * P2[0],
          ((1 - t) ** 2) * P0[1] + 2 * (1 - t) * t * P1[1] + t * t * P2[1],
          2 + 8 * math.sin(math.pi * t) ** 0.7)            # half-width: thin tips, fat middle
         for t in (i / 240 for i in range(241))]

def on_swoosh(x, y):
    return any(math.hypot(x - cx, y - cy) <= w for cx, cy, w in CURVE)

def in_moon(x, y):
    return math.hypot(x - MOON_X, y - MOON_Y) <= MOON_R + 0.4

def in_crater(x, y):
    return any(math.hypot(x - cx, y - cy) <= r + 0.4 for cx, cy, r in CRATERS)

def dot(d, x, y, colour):        # round pixel dot: a module-sized square without its corners
    e = MOD - 1
    d.rectangle((x + 1, y, x + e - 1, y + e), fill=colour)
    d.rectangle((x, y + 1, x + e, y + e - 1), fill=colour)

def paint(text):
    qr = encode(text, level=LEVEL, version=VERSION)
    n = len(qr)
    x0 = (W - n * MOD) // 2
    y0 = MOON_Y - n * MOD // 2
    img = Image.new('RGB', (W, H), SPACE)
    d = ImageDraw.Draw(img)

    rng = random.Random(7)       # same sky every run
    for _ in range(90):
        x, y = rng.randrange(3, W - 4), rng.randrange(3, H - 4)
        if math.hypot(x - MOON_X, y - MOON_Y) < MOON_R + 6 or 272 < y < 306 or (x > 135 and y < 24):
            continue
        g = rng.choice((80, 80, 120, 200))
        d.rectangle((x, y, x + (g > 100), y + (g > 100)), fill=(g, g, g))
    for x, y in ((24, 22), (146, 254), (38, 262), (108, 14)):     # a few bright pixel stars
        d.rectangle((x - 3, y, x + 4, y + 1), fill=(236, 236, 236))
        d.rectangle((x, y - 3, x + 1, y + 4), fill=(236, 236, 236))

    for y in range(H):
        for x in range(W):
            if in_moon(x, y):
                lit = math.hypot(x - MOON_X + 7, y - MOON_Y + 7) <= MOON_R
                base = PINK if on_swoosh(x, y) else CRATER if in_crater(x, y) else MOON if lit else SHADE
                img.putpixel((x, y), base)
            elif on_swoosh(x, y):
                img.putpixel((x, y), RED)

    def finder(r, c):
        return (r < 7 and c < 7) or (r < 7 and c >= n - 7) or (r >= n - 7 and c < 7)

    def align(r, c):   # the small fourth square that versions 2 and 3 carry
        return n - 9 <= r <= n - 5 and n - 9 <= c <= n - 5

    for r in range(n):
        for c in range(n):
            if not qr[r][c] or finder(r, c):
                continue
            x, y = x0 + c * MOD, y0 + r * MOD
            mx, my = x + 2, y + 2
            if align(r, c):
                d.rectangle((x, y, x + MOD - 1, y + MOD - 1), fill=INK)
                continue
            dot(d, x, y, RED if on_swoosh(mx, my) else INK_CRATER if in_crater(mx, my) else INK)

    for r, c in ((0, 0), (0, n - 7), (n - 7, 0)):     # rounded corner eyes
        x, y, s = x0 + c * MOD, y0 + r * MOD, 7 * MOD
        d.rounded_rectangle((x, y, x + s - 1, y + s - 1), radius=EYE_ROUND[0], fill=INK)
        d.rounded_rectangle((x + MOD, y + MOD, x + s - MOD - 1, y + s - MOD - 1), radius=EYE_ROUND[1], fill=MOON)
        d.rounded_rectangle((x + 2 * MOD, y + 2 * MOD, x + s - 2 * MOD - 1, y + s - 2 * MOD - 1), radius=EYE_ROUND[2], fill=INK)
    return img

def to565(c):
    return ((c[0] & 0xF8) << 8) | ((c[1] & 0xFC) << 3) | (c[2] >> 3)

def main():
    text = sys.argv[1] if len(sys.argv) > 1 else 'https://ryanrana.com'
    img = paint(text)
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
