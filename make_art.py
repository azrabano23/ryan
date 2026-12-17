#!/usr/bin/env python3
"""Draw the QR screen: Trouvelot's 1877 Mars in big pixels, with the QR code built from the same pixels.

    pip install pillow
    python3 make_art.py                     # https://ryanrana.com
    python3 make_art.py "https://your.link"

Writes ipom_keychain/qr_art.h (for the board) and art/qr_art.js (for preview.html).
Everything sits on one 6 px grid, the size of a QR module, so the code is part of the planet.
Scan a new one with a phone before flashing.
"""
import base64, bisect, io, math, sys
from PIL import Image, ImageDraw, ImageOps
from make_qr import encode

W, H = 170, 320
CELL = 6                          # one big pixel = one QR module
GAP_SHADE = 0.88                  # the 1 px seam round each pixel, as a fraction of its colour
MARS_X, MARS_Y, MARS_R = 85, 142, 112
EQUALIZE = 0.85                   # 0 = the painting's own tones, 1 = stretch them evenly
SHADOW = 0.55                     # how dark the lower right of the planet falls, for roundness
ART = 'art/mars.jpg'
ART_CENTRE, ART_RADIUS = (481, 371), 236          # the disc inside the scanned plate

SKY = (14, 13, 26)
LIGHT = ((172, 70, 38), (255, 230, 200))         # ramp for the planet and "light" modules
DARK = ((20, 3, 6), (72, 16, 10))                 # ramp for "dark" modules

def ramp(pair, t):
    lo, hi = pair
    return tuple(int(a + (b - a) * t) for a, b in zip(lo, hi))

# a small rocket heading up and to the right: body, window, fins, flame, trail
ROCKET = ("......ww",
          ".....www",
          "..r.wbw.",
          "..rwww..",
          "...wwrr.",
          "..of.r..",
          ".of.....",
          "o.......")
ROCKET_INK = {'w': (240, 238, 232), 'b': (70, 130, 220), 'r': (230, 30, 45),
              'o': (255, 150, 40), 'f': (255, 214, 90)}

def paint(text):
    qr = encode(text, level='Q', version=2)
    n = len(qr)
    x0 = (W - n * CELL) // 2
    y0 = MARS_Y - n * CELL // 2
    gx0, gy0 = x0 % CELL - CELL, y0 % CELL - CELL          # grid lines up with the code
    cols, rows = (W - gx0) // CELL + 1, (H - gy0) // CELL + 1

    # one brightness per big pixel, averaged from the painting
    k = ART_RADIUS / MARS_R
    ax, ay = ART_CENTRE[0] + (gx0 - MARS_X) * k, ART_CENTRE[1] + (gy0 - MARS_Y) * k
    plate = Image.open(ART).convert('L')
    tones = plate.resize((cols, rows), Image.BOX, box=(ax, ay, ax + cols * CELL * k, ay + rows * CELL * k))
    inside = [(c, r) for r in range(rows) for c in range(cols)
              if (gx0 + c * CELL + 3 - MARS_X) ** 2 + (gy0 + r * CELL + 3 - MARS_Y) ** 2 <= MARS_R ** 2]
    values = sorted(tones.getpixel(p) for p in inside)
    lo, hi = values[0], values[-1]
    planet = set(inside)

    def tone(c, r):   # 0..1 brightness of one big pixel: painting detail, then a soft shadow
        v = tones.getpixel((c, r))
        t = (v - lo) / max(1, hi - lo)
        t += (min(1.0, bisect.bisect_left(values, v) / len(values)) - t) * EQUALIZE
        x, y = gx0 + c * CELL + 3 - (MARS_X - 34), gy0 + r * CELL + 3 - (MARS_Y - 44)
        fall = min(1.0, max(0.0, (math.hypot(x, y) - 50) / (MARS_R + 10)))
        return min(1.0, max(0.0, t * (1 - SHADOW * fall) + 0.04))

    img = Image.new('RGB', (W, H), SKY)
    d = ImageDraw.Draw(img)

    def block(x, y, colour):
        d.rectangle((x, y, x + CELL - 1, y + CELL - 1), fill=tuple(int(v * GAP_SHADE) for v in colour))
        d.rectangle((x, y, x + CELL - 2, y + CELL - 2), fill=colour)

    for r in range(rows):
        for c in range(cols):
            x, y = gx0 + c * CELL, gy0 + r * CELL
            mc, mr = (x - x0) // CELL, (y - y0) // CELL
            t = tone(c, r)
            if 0 <= mc < n and 0 <= mr < n and qr[mr][mc]:
                block(x, y, ramp(DARK, t))
            elif (c, r) in planet:
                block(x, y, ramp(LIGHT, t))

    # stars, on the same grid
    for x, y, g in ((10, 1, 200), (20, 46, 90), (27, 48, 90), (2, 43, 140), (4, 46, 220), (13, 49, 100),
                    (25, 44, 180), (8, 52, 90), (18, 2, 90), (1, 4, 120), (22, 51, 130)):
        sx, sy = gx0 + x * CELL, gy0 + y * CELL
        if (x, y) not in planet:
            d.rectangle((sx + 2, sy + 2, sx + 3, sy + 3), fill=(g, g, g))

    for j, row in enumerate(ROCKET):
        for i, ch in enumerate(row):
            if ch in ROCKET_INK:
                d.rectangle((7 + i * 4, 8 + j * 4, 10 + i * 4, 11 + j * 4), fill=ROCKET_INK[ch])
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
