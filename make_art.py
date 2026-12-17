#!/usr/bin/env python3
"""Draw the QR screen: pixel-art Mars in a violet nebula, with the QR code built into the planet.

    pip install pillow
    python3 make_art.py                     # https://ryanrana.com
    python3 make_art.py "https://your.link"

Writes ipom_keychain/qr_art.h (for the board) and the picture inside preview.html.
Everything, code included, is drawn on one grid of 2x2 blocks. Scan a new one with a phone before flashing.
"""
import base64, io, math, random, re, sys
from PIL import Image
from make_qr import encode

W, H = 170, 320                          # the screen
P = 2                                    # one art pixel = P x P screen pixels
AW, AH = W // P, H // P                  # the art grid: all positions below are in art pixels
MOD = 3                                  # art pixels per QR module
CX, CY, R = 42.5, 75, 51                 # the planet
QR_X, QR_Y = 11, 43                      # top left corner of the code
SHADOW_AT = 49                           # night starts this far from the planet's centre, lower left
CALM = 6                                 # margin round the code where the ground stays light, for the scanner
# darkest to lightest
SKY = [(14, 8, 24), (30, 15, 52), (46, 24, 92), (60, 37, 140), (80, 58, 172)]
MARS = [(28, 8, 14), (64, 16, 16), (108, 32, 22), (154, 52, 30),
        (204, 84, 42), (236, 120, 62), (250, 160, 96), (255, 200, 146)]
ICE = [(196, 168, 170), (236, 222, 218), (255, 248, 242)]
INK = [(22, 4, 10), (40, 8, 12), (62, 14, 14)]     # QR modules: deep rust, shaded like the ground
BAYER = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))

def smooth(t):
    return t * t * (3 - 2 * t)

def clamp(t):
    return min(1.0, max(0.0, t))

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
    i = clamp(level) * (len(palette) - 1)
    base = int(i)
    frac = (i - base - 0.5) * hardness + 0.5
    if base < len(palette) - 1 and frac > (BAYER[y % 4][x % 4] + 0.5) / 16:
        base += 1
    return palette[base]

def sky(img):
    streak, grain, clump = noise(1), noise(2), noise(3)
    ux, uy = 0.40, 0.92                  # a dark dust lane runs steeply from upper left to lower right
    for y in range(AH):
        for x in range(AW):
            along = (x - 15) * ux + (y - 30) * uy
            across = (x - 15) * uy - (y - 30) * ux
            level = (abs(across + 11 * (streak(along / 30, 3.3) - 0.5)) / 31
                     + 0.75 * (streak(along / 11, across / 3) - 0.5)
                     + 0.45 * (grain(x / 2.5, y / 2.5) - 0.5)
                     + 0.40 * (clump(along / 17, across / 13) - 0.5))
            img.putpixel((x, y), dither(SKY, level, x, y, 1.6))

def stars(img):
    rng = random.Random(11)
    def dot(x, y, c):
        if 0 <= x < AW and 0 <= y < AH:
            img.putpixel((x, y), c)
    for _ in range(90):
        x, y = rng.randrange(AW), rng.randrange(AH)
        c = rng.choice(((120, 104, 190), (120, 104, 190), (168, 160, 224), (236, 244, 255)))
        if not 138 <= y <= 151:          # no stars behind the typed address
            dot(x, y, c)
    def sparkle(x, y, long):
        for d in range(1, long + 1):
            c = (236, 248, 255) if d < long * .4 else (150, 196, 244) if d < long * .75 else (110, 120, 210)
            for px, py in ((x, y - d), (x, y + d), (x - d, y), (x + d, y)):
                dot(px, py, c)
        if long > 6:
            for px, py in ((x - 1, y - 1), (x + 1, y - 1), (x - 1, y + 1), (x + 1, y + 1)):
                dot(px, py, (168, 190, 244))
        dot(x, y, (255, 255, 255))
    for x, y, long in ((34, 12, 12), (77, 24, 10), (15, 130, 11), (22, 4, 3), (54, 16, 3), (5, 23, 3),
                       (71, 8, 2), (78, 127, 3), (58, 134, 3), (5, 116, 2), (7, 154, 3), (73, 154, 4), (39, 157, 2)):
        sparkle(x, y, long)

def surface():
    """How light the ground is at every art pixel of the planet: {(x, y): level}."""
    rough, fine, seas = noise(4), noise(5), noise(6)
    rng = random.Random(21)
    craters = [(rng.uniform(-R, R), rng.uniform(-R, R), rng.choice((1.5, 2, 2, 2.5, 3, 4, 5.5)))
               for _ in range(60)]
    half = len(encode('X')) * MOD / 2
    ground = {}
    for y in range(AH):
        for x in range(AW):
            dx, dy = x + 0.5 - CX, y + 0.5 - CY
            r = math.hypot(dx, dy)
            if r > R:
                continue
            nx, ny = dx / R, dy / R
            level = 0.76 + 0.20 * (0.60 * nx - 0.62 * ny)
            level += 0.36 * (rough(x / 9, y / 9) - 0.5) + 0.22 * (fine(x / 2.5, y / 2.5) - 0.5)
            level -= 0.55 * clamp((seas(x / 16 + 3, y / 9) - 0.56) * 4)               # the dark "seas" of Mars
            for ccx, ccy, cr in craters:
                d = math.hypot(dx - ccx, dy - ccy)
                if d < cr + 0.6:
                    side = ((dx - ccx) * 0.7 - (dy - ccy) * 0.7) / cr                 # +1 faces the light
                    level -= (0.12 + 0.10 * side) if d < cr - 0.5 else 0.20 * side
            # the night side: a crescent in the lower left that stays clear of the code
            toward = (-dx + dy) / 1.414
            across = (dx + dy) / 1.414
            past = toward - SHADOW_AT * math.sqrt(max(0.0, 1 - (across / R) ** 2))
            level -= 0.24 * clamp((past + 9) / 9) + 0.75 * clamp((past + 0.5) / 4)
            # under and around the code the same texture plays in the light tones only
            u, v = x + 0.5 - QR_X - half, y + 0.5 - QR_Y - half
            calm = clamp((half + CALM + 7 - (u ** 4 + v ** 4) ** 0.25) / 9)
            level += (0.85 + 0.30 * (level - 0.76) - level) * calm
            ground[x, y] = level
    return ground

def paint(text):
    # Capitals make a smaller code, so its blocks can be bigger. Only safe for a bare domain.
    short = text.upper() if text.count('/') <= 2 and '?' not in text else text
    qr = encode(short, level='M')
    n = len(qr)
    img = Image.new('RGB', (AW, AH))
    sky(img)
    stars(img)

    ground = surface()
    cap = noise(8)
    for (x, y), level in ground.items():
        dx, dy = x + 0.5 - CX, y + 0.5 - CY
        polar = math.hypot((dx - 6) / 17, (dy + R - 1) / 6.5) + 0.5 * (cap(x / 3, y / 3) - 0.5)
        colour = dither(ICE, level - 0.1, x, y) if polar < 1 else dither(MARS, level, x, y)
        img.putpixel((x, y), colour)

    def on(r, c):
        return 0 <= r < n and 0 <= c < n and bool(qr[r][c])

    for j in range(n * MOD):
        for i in range(n * MOD):
            r, c = j // MOD, i // MOD
            if not on(r, c):
                continue
            x, y = QR_X + i, QR_Y + j
            level = ground.get((x, y), 0.6)
            colour = dither(INK, (level - 0.45) * 2.2, x, y, 1.4)
            # soften outer corners with a half-tone pixel, as hand-drawn pixel art does
            dr = -1 if j % MOD == 0 else 1 if j % MOD == MOD - 1 else 0
            dc = -1 if i % MOD == 0 else 1 if i % MOD == MOD - 1 else 0
            if dr and dc and not (on(r + dr, c) or on(r, c + dc) or on(r + dr, c + dc)):
                colour = tuple((a + b) // 2 for a, b in zip(colour, img.getpixel((x, y))))
            img.putpixel((x, y), colour)

    return img.resize((W, H), Image.NEAREST)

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
    uri = 'data:image/png;base64,' + base64.b64encode(buf.getvalue()).decode()
    with open('preview.html') as f:   # the picture lives inside preview.html, so that file works on its own
        html, found = re.subn(r"const QR_ART_URI = '[^']*';", f"const QR_ART_URI = '{uri}';", f.read())
    assert found == 1, 'preview.html has no QR_ART_URI line'
    with open('preview.html', 'w') as f:
        f.write(html)
    shown.save('art/qr_screen.png')
    print('wrote ipom_keychain/qr_art.h, preview.html, art/qr_screen.png')

if __name__ == '__main__':
    main()
