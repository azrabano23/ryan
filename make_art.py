#!/usr/bin/env python3
"""Draw the QR screen: a pixel-art planet in a violet nebula, with the QR code on the planet.

    pip install pillow
    python3 make_art.py                     # https://ryanrana.com
    python3 make_art.py "https://your.link"

Writes ipom_keychain/qr_art.h (for the board) and art/qr_art.js (for preview.html).
All drawn here at the screen's own 170x320, so every pixel is a real pixel.
Scan a new one with a phone before flashing.
"""
import base64, io, math, random, sys
from PIL import Image
from make_qr import encode

W, H = 170, 320
MOD = 5                                  # screen pixels per QR module
CX, CY, R = 85, 150, 90                  # the planet
QR_X, QR_Y = CX + 3, CY - 4              # centre of the code, nudged toward the lit side
SHADOW_AT = 74                           # night starts this far from the planet's centre, lower left
# darkest to lightest
SKY = [(14, 8, 24), (30, 15, 52), (46, 24, 92), (60, 37, 140), (80, 58, 172)]
PLANET = [(24, 14, 42), (46, 30, 90), (74, 66, 152), (106, 128, 200),
          (150, 178, 224), (188, 212, 238), (220, 236, 247), (244, 251, 253)]
INK = (22, 12, 52)                       # QR modules
CRATER_DEPTH = 1.0                       # lower = smoother planet, easier to scan
BAYER = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))

def smooth(t):
    return t * t * (3 - 2 * t)

def noise(seed):
    """Value noise: a smooth random field."""
    rng = random.Random(seed)
    grid = [[rng.random() for _ in range(64)] for _ in range(64)]
    def at(x, y):
        xi, yi = math.floor(x), math.floor(y)
        fx, fy = smooth(x - xi), smooth(y - yi)
        a, b = grid[yi % 64][xi % 64], grid[yi % 64][(xi + 1) % 64]
        c, d = grid[(yi + 1) % 64][xi % 64], grid[(yi + 1) % 64][(xi + 1) % 64]
        return (a + (b - a) * fx) * (1 - fy) + (c + (d - c) * fx) * fy
    return at

def dither(palette, level, x, y, hardness=2.0):
    """level 0..1 to a palette colour; flat areas with a thin ordered-dither edge between them."""
    i = min(max(level, 0.0), 1.0) * (len(palette) - 1)
    base = int(i)
    frac = (i - base - 0.5) * hardness + 0.5
    if base < len(palette) - 1 and frac > (BAYER[y % 4][x % 4] + 0.5) / 16:
        base += 1
    return palette[base]

def sky(img):
    streak, grain, clump = noise(1), noise(2), noise(3)
    # a dark dust lane runs steeply from upper left to lower right
    ux, uy = 0.40, 0.92
    for y in range(H):
        for x in range(W):
            along = (x - 30) * ux + (y - 60) * uy
            across = (x - 30) * uy - (y - 60) * ux
            level = (abs(across + 22 * (streak(along / 60, 3.3) - 0.5)) / 62
                     + 0.75 * (streak(along / 22, across / 6) - 0.5)
                     + 0.45 * (grain(x / 5, y / 5) - 0.5)
                     + 0.40 * (clump(along / 34, across / 26) - 0.5))
            img.putpixel((x, y), dither(SKY, level, x, y, 1.6))

def stars(img):
    rng = random.Random(11)
    def dot(x, y, c):
        if 0 <= x < W and 0 <= y < H:
            img.putpixel((x, y), c)
    for _ in range(260):
        x, y = rng.randrange(W), rng.randrange(H)
        dot(x, y, rng.choice(((120, 104, 190), (120, 104, 190), (168, 160, 224), (236, 244, 255))))
    def sparkle(x, y, long, short):
        for d in range(1, long + 1):
            c = (236, 248, 255) if d < long * .4 else (150, 196, 244) if d < long * .7 else (110, 120, 210)
            dot(x, y - d, c)
            dot(x, y + d, c)
            if d <= short:
                dot(x - d, y, c)
                dot(x + d, y, c)
        core = 2 if long > 12 else 1
        for dx in range(-core, core + 1):
            for dy in range(-core, core + 1):
                if abs(dx) + abs(dy) <= core:
                    dot(x + dx, y + dy, (250, 254, 255))
    for x, y, long, short in ((70, 26, 25, 25), (154, 58, 22, 18), (32, 252, 22, 20),
                              (44, 8, 6, 6), (108, 34, 5, 5), (10, 46, 6, 5), (142, 20, 4, 4),
                              (156, 252, 6, 6), (116, 266, 5, 5), (10, 232, 4, 4), (84, 252, 3, 3),
                              (14, 306, 5, 5), (146, 308, 7, 6), (78, 314, 4, 4)):
        sparkle(x, y, long, short)

def planet(img):
    """Shaded, cratered globe lit from the upper right."""
    rough, fine = noise(4), noise(5)
    rng = random.Random(21)
    craters = [(rng.uniform(-R, R), rng.uniform(-R, R), rng.choice((3, 3, 4, 4, 5, 6, 8, 11)))
               for _ in range(70)]
    for y in range(CY - R, CY + R + 1):
        for x in range(CX - R, CX + R + 1):
            dx, dy = x - CX, y - CY
            r = math.hypot(dx, dy)
            if r > R + 0.3 or not (0 <= x < W):
                continue
            nx, ny = dx / R, dy / R
            nz = math.sqrt(max(0.0, 1 - nx * nx - ny * ny))
            level = 0.76 + 0.34 * (0.60 * nx - 0.62 * ny) + 0.06 * nz
            level += 0.34 * (rough(x / 17, y / 17) - 0.5) + 0.16 * (fine(x / 4, y / 4) - 0.5)
            # craters soften under the code, so they never muddy it
            depth = CRATER_DEPTH * min(1.0, 0.08 + max(0.0, math.hypot(x - QR_X, y - QR_Y) - 52) / 26)
            for ccx, ccy, cr in craters:
                d = math.hypot(dx - ccx, dy - ccy)
                if d < cr + 1.2:
                    side = ((dx - ccx) * 0.7 - (dy - ccy) * 0.7) / cr   # +1 faces the light
                    if d < cr - 0.8:
                        level -= (0.10 + 0.09 * side) * depth
                    else:
                        level += -0.17 * side * depth                    # rim
            # the night side: a crescent, like a half-lit moon, that stays clear of the code
            toward = (-dx + dy) / 1.414                     # distance toward the lower left
            across = (dx + dy) / 1.414
            past = toward - SHADOW_AT * math.sqrt(max(0.0, 1 - (across / R) ** 2))
            level -= 0.24 * min(1.0, max(0.0, (past + 18) / 18))     # fades to mid blue first,
            level -= 0.80 * min(1.0, max(0.0, (past + 1) / 8))       # then into the dark
            colour = dither(PLANET, level, x, y)
            if r > R - 1.2 and nx - ny > 0.5:
                colour = PLANET[-1]                                      # bright limb
            img.putpixel((x, y), colour)

def paint(text):
    # Capitals make a smaller code, so more planet shows. Only safe for a bare domain.
    short = text.upper() if text.count('/') <= 2 and '?' not in text else text
    qr = encode(short, level='M')
    n = len(qr)
    x0, y0 = QR_X - n * MOD // 2, QR_Y - n * MOD // 2
    img = Image.new('RGB', (W, H))
    sky(img)
    stars(img)
    planet(img)

    for r in range(n):
        for c in range(n):
            if qr[r][c]:
                x, y = x0 + c * MOD, y0 + r * MOD
                img.paste(INK, (x, y, x + MOD, y + MOD))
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
