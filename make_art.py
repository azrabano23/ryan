#!/usr/bin/env python3
"""Draw the QR screen art: pixel-art Mars turning in a violet nebula, the QR code built into it.

    pip install pillow numpy
    python3 make_art.py                     # https://ryanrana.com
    python3 make_art.py "https://your.link"

Writes ipom_keychain/qr_art.h (for the board), the ART block in preview.html and art/qr_screen.png.
Drawn here: the sky, and every frame of the planet's turn with the code in it, on a grid of
2x2-pixel blocks. The sketch and the preview animate the rest (stars, moon, rocket, astronaut)
from the sprites and positions written out here. Scan a new one with a phone before flashing.
"""
import base64, io, json, math, random, re, sys
import numpy as np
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
FRAMES = 120                             # pictures in one full turn of the planet
TEXT_ROWS = range(138, 152)              # behind the typed address: no stars

# darkest to lightest
SKY = [(14, 8, 24), (30, 15, 52), (46, 24, 92), (60, 37, 140), (80, 58, 172)]
STAR = [(120, 104, 190), (168, 160, 224), (236, 244, 255)]
MARS = [(28, 8, 14), (64, 16, 16), (108, 32, 22), (154, 52, 30),
        (204, 84, 42), (236, 120, 62), (250, 160, 96), (255, 200, 146)]
ICE = [(214, 176, 168), (244, 226, 214), (255, 250, 240)]
INK = 1                                  # QR dots and corner squares: this MARS maroon
DOT = 'plus'                             # data module shape in its 3x3 cell: 'plus' (round dot) or 'square2'
GROUND = (0.9, 0.9, 0.0)                 # ground under the code: lowest level, middle level, texture kept.
                                         # Any texture there cost scans on some frames, so it is flat.
BAYER = np.array(((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5)))

# Sprites: one character per art pixel, '.' is clear. They stand on the bottom edge.
SPRITES = {
    'ROCKET': ["...r...",
               "..www..",
               "..wwg..",
               ".wwbwg.",
               ".wwwwg.",
               ".rrrrr.",
               ".wwwwg.",
               ".wwwwg.",
               "rwwwwgr",
               "rr.k.rr",
               "r.....r"],
    'FIRE1': ["..oyo..",
              "..yyy..",
              "...o...",
              "......."],
    'FIRE2': ["..yoy..",
              ".oyyyo.",
              "..oyo..",
              "...o..."],
    'ASTRO1': [".www.",
               "wwwvv",
               ".www.",
               "gwwww",
               "gwww.",
               ".ww..",
               ".ww.."],
    'ASTRO2': [".www.",
               "wwwvv",
               ".www.",
               "gwwww",
               "gwww.",
               ".w.w.",
               "w...w"],
    'MOON': [".a.",
             "amm",
             ".m."],
}
INKS = {'w': (240, 238, 232), 'g': (150, 150, 164), 'b': (70, 130, 220), 'r': (230, 30, 45),
        'k': (40, 40, 48), 'o': (255, 140, 40), 'y': (255, 224, 110), 'v': (255, 190, 60),
        'a': (176, 160, 150), 'm': (104, 90, 86), 'd': MARS[7]}
SPARKLES = [(12, 12, 12), (77, 24, 10), (12, 127, 9), (22, 4, 3), (54, 16, 3), (5, 23, 3), (66, 7, 2),
            (78, 127, 3), (58, 134, 3), (5, 116, 2), (7, 154, 3), (73, 154, 4), (39, 157, 2)]   # x, y, arm
SHOOTERS = [(44, 2, 1.0, 0.42), (0, 129, 1.0, 0.18)]                                      # start, heading


def smooth(t):
    return t * t * (3 - 2 * t)

def clamp(t):
    return np.clip(t, 0.0, 1.0)

def noise(seed, period=64):
    """Value noise: a smooth random field that repeats every `period` across."""
    rng = random.Random(seed)
    grid = np.array([[rng.random() for _ in range(period)] for _ in range(64)])
    def at(x, y):
        x, y = np.asarray(x, float), np.asarray(y, float)
        xi, yi = np.floor(x).astype(int), np.floor(y).astype(int)
        fx, fy = smooth(x - xi), smooth(y - yi)
        x0, x1, y0, y1 = xi % period, (xi + 1) % period, yi % 64, (yi + 1) % 64
        a, b, c, d = grid[y0, x0], grid[y0, x1], grid[y1, x0], grid[y1, x1]
        return (a + (b - a) * fx) * (1 - fy) + (c + (d - c) * fx) * fy
    return at

def dither(n, level, x, y, hardness=2.0):
    """level 0..1 to a palette position 0..n-1: flat areas with a thin ordered-dither edge between."""
    i = clamp(level) * (n - 1)
    base = np.floor(i).astype(int)
    frac = (i - base - 0.5) * hardness + 0.5
    return base + ((base < n - 1) & (frac > (BAYER[y % 4, x % 4] + 0.5) / 16))

def sky():
    """The nebula and the still stars, as indices into SKY + STAR. Also returns the twinkling stars."""
    y, x = np.mgrid[0:AH, 0:AW]
    streak, grain, clump = noise(1), noise(2), noise(3)
    ux, uy = 0.40, 0.92                  # a dark dust lane runs steeply from upper left to lower right
    along = (x - 15) * ux + (y - 30) * uy
    across = (x - 15) * uy - (y - 30) * ux
    level = (np.abs(across + 11 * (streak(along / 30, 3.3) - 0.5)) / 31
             + 0.75 * (streak(along / 11, across / 3) - 0.5)
             + 0.45 * (grain(x / 2.5, y / 2.5) - 0.5)
             + 0.40 * (clump(along / 17, across / 13) - 0.5))
    idx = dither(len(SKY), level, x, y, 1.6)
    rng, twinkles = random.Random(11), []
    for k in range(90):
        sx, sy, c = rng.randrange(AW), rng.randrange(AH), rng.choice((0, 0, 1, 2))
        if sy in TEXT_ROWS:
            continue
        if k % 3 == 0 and math.hypot(sx + 0.5 - CX, sy + 0.5 - CY) > R + 1:
            twinkles.append((sx, sy))
        else:
            idx[sy, sx] = len(SKY) + c
    return idx, twinkles

def despeckle(a):
    """Replace lone pixels whose four neighbours all agree on another colour: no stray crumbs."""
    up, down = np.roll(a, 1, 0), np.roll(a, -1, 0)
    left, right = np.roll(a, 1, 1), np.roll(a, -1, 1)
    lone = (up == down) & (up == left) & (up == right) & (a != up)
    return np.where(lone, up, a)

def planet(qr):
    """Every frame of one turn, as indices into [clear] + MARS + ICE, for rows y0 .. y0 + rows - 1."""
    n = len(qr)
    y0, y1 = int(CY - R), int(math.ceil(CY + R))
    y, x = np.mgrid[y0:y1 + 1, 0:AW]
    dx, dy = x + 0.5 - CX, y + 0.5 - CY
    disc = np.hypot(dx, dy) <= R
    rim = disc & (np.hypot(dx, dy) > R - 1.2) & ((dx - dy) / R > 0.4)
    nx, ny = dx / R, dy / R
    nz = np.sqrt(clamp(1 - nx ** 2 - ny ** 2))
    lat, lon0 = np.arcsin(np.clip(-ny, -1, 1)), np.arctan2(nx, nz)

    # what does not turn: the sunlight, the night side, the calm ground round the code, the code
    light = 0.76 + 0.20 * (0.60 * nx - 0.62 * ny)
    toward, across = (-dx + dy) / 1.414, (dx + dy) / 1.414
    past = toward - SHADOW_AT * np.sqrt(clamp(1 - (across / R) ** 2))
    night = 0.24 * clamp((past + 9) / 9) + 0.75 * clamp((past + 0.5) / 4)
    half = n * MOD / 2
    u, v = x + 0.5 - QR_X - half, y + 0.5 - QR_Y - half
    calm = clamp((half + CALM + 3 - (u ** 4 + v ** 4) ** 0.25) / 3)
    Q = np.array(qr, bool)
    def on(r, c):
        return (r >= 0) & (r < n) & (c >= 0) & (c < n) & Q[np.clip(r, 0, n - 1), np.clip(c, 0, n - 1)]
    mr, mc = (y - QR_Y) // MOD, (x - QR_X) // MOD
    module = on(mr, mc)
    jr, ic = (y - QR_Y) % MOD, (x - QR_X) % MOD
    shape = (jr == 1) | (ic == 1) if DOT == 'plus' else (jr < 2) & (ic < 2)
    # the three corner squares stay solid and square, so phones can find the code
    ink = np.zeros_like(module)
    for fx0, fy0 in ((QR_X, QR_Y), (QR_X + (n - 7) * MOD, QR_Y), (QR_X, QR_Y + (n - 7) * MOD)):
        ex, ey = x - fx0 - 10, y - fy0 - 10                            # from the square's centre
        ax, ay = np.abs(ex), np.abs(ey)
        d = np.maximum(ax, ay)
        inside = (d <= 10) & True
        ink |= inside & ((d >= 8) | (d <= 4))
        module &= ~(d <= 10)
    ink |= module & shape

    rng = random.Random(21)
    craters = [(rng.uniform(0, 2 * math.pi), rng.uniform(-1.1, 1.1), rng.choice((1.5, 2, 2, 2.5, 3, 4, 5.5)))
               for _ in range(60)]                                   # longitude, latitude, radius
    rough, fine, seas, cap = noise(4, 36), noise(5, 128), noise(6, 20), noise(8, 24)
    frames = []
    for f in range(FRAMES):
        turn = 2 * math.pi * f / FRAMES
        lon = lon0 - turn
        tu, tv = (lon / (2 * math.pi)) % 1.0, lat / math.pi + 0.5
        level = light + 0.36 * (rough(tu * 36, tv * 18) - 0.5) + 0.22 * (fine(tu * 128, tv * 64) - 0.5)
        level = level - 0.55 * clamp((seas(tu * 20, tv * 18) - 0.56) * 4)      # the dark "seas" of Mars
        sx, sy, sz = np.cos(lat) * np.sin(lon), np.sin(lat), np.cos(lat) * np.cos(lon)
        for lc, tc, cr in craters:
            seen = lc + turn
            if math.cos(tc) * math.cos(seen) < -0.2:                 # round the back
                continue
            d = R * np.arccos(np.clip(sx * math.cos(tc) * math.sin(lc) + sy * math.sin(tc)
                                      + sz * math.cos(tc) * math.cos(lc), -1, 1))
            pcx, pcy = CX + R * math.cos(tc) * math.sin(seen), CY - R * math.sin(tc)
            side = ((x + 0.5 - pcx) * 0.7 - (y + 0.5 - pcy) * 0.7) / cr     # +1 faces the light
            level = level - np.where(d < cr - 0.5, 0.12 + 0.10 * side, np.where(d < cr + 0.6, 0.20 * side, 0))
        level = level - night
        lo, mid, keep = GROUND
        level = level + (np.maximum(lo, mid + keep * (level - 0.76)) - level) * calm   # light ground near the code
        ice = lat > 1.06 + 0.18 * (cap(tu * 24, tv * 24) - 0.5)
        idx = np.where(ice, 1 + len(MARS) + dither(len(ICE), level + 0.05, x, y), 1 + dither(len(MARS), level, x, y, 3.0))
        idx = despeckle(idx)
        idx = np.where(ink, 1 + INK, idx)
        idx = np.where(rim, len(MARS), idx)                             # sunlit edge
        frames.append(np.where(disc, idx, 0).astype(np.uint8))
    return y0, frames


def to565(c):
    return ((c[0] & 0xF8) << 8) | ((c[1] & 0xFC) << 3) | (c[2] >> 3)

def shown(c):
    """The colour the 16-bit screen really shows."""
    v = to565(c)
    return (((v >> 11) * 255) // 31, ((v >> 5 & 63) * 255) // 63, ((v & 31) * 255) // 31)

def nibbles(a):
    flat = list(np.asarray(a).ravel())
    flat += [0] * (len(flat) % 2)
    return [flat[i] | flat[i + 1] << 4 for i in range(0, len(flat), 2)]

def png_uri(img):
    buf = io.BytesIO()
    img.save(buf, 'PNG', optimize=True)
    return 'data:image/png;base64,' + base64.b64encode(buf.getvalue()).decode()

def c_list(values, per_line=40):
    return ',\n'.join('  ' + ','.join(map(str, values[i:i + per_line])) for i in range(0, len(values), per_line))

def compose(sky_idx, y0, frame):
    """One whole screen without the animated bits, for checking and scanning."""
    pal_sky = np.array([shown(c) for c in SKY + STAR])
    pal_planet = np.array([(0, 0, 0)] + [shown(c) for c in MARS + ICE])
    art = pal_sky[sky_idx]
    rows = art[y0:y0 + frame.shape[0]]
    rows[frame > 0] = pal_planet[frame][frame > 0]
    return Image.fromarray(art.astype(np.uint8)).resize((W, H), Image.NEAREST)

def main():
    text = sys.argv[1] if len(sys.argv) > 1 else 'https://ryanrana.com'
    # Capitals make a smaller code, so its blocks can be bigger. Only safe for a bare domain.
    short = text.upper() if text.count('/') <= 2 and '?' not in text else text
    sky_idx, twinkles = sky()
    y0, frames = planet(encode(short, level='M'))
    rows = frames[0].shape[0]
    shooters = [(x, y, dx / math.hypot(dx, dy), dy / math.hypot(dx, dy)) for x, y, dx, dy in SHOOTERS]

    with open('ipom_keychain/qr_art.h', 'w') as f:
        w = f.write
        w(f'// Made by make_art.py for {text} - do not edit by hand.\n#pragma once\n#include <Arduino.h>\n\n')
        w('// Positions are in art pixels: one art pixel is 2x2 screen pixels.\n')
        w(f'const int ART_W = {AW}, ART_H = {AH};\n')
        w(f'const float MARS_X = {CX:.1f}f, MARS_Y = {CY:.1f}f, MARS_R = {R:.1f}f;\n')
        w(f'const int PLANET_Y = {y0}, PLANET_H = {rows}, PLANET_FRAMES = {FRAMES};\n\n')
        w('// colours; pictures are 4-bit indices, two per byte, low half first\n')
        w(f'const uint16_t SKY_PAL[16] = {{{",".join(str(to565(c)) for c in SKY + STAR)}}};\n')
        w(f'const uint16_t PLANET_PAL[16] = {{0,{",".join(str(to565(c)) for c in MARS + ICE)}}};   // 0 = clear\n')
        w(f'const uint8_t SKY_ART[] = {{\n{c_list(nibbles(sky_idx))}\n}};\n')
        w(f'const uint8_t PLANET_ART[PLANET_FRAMES][{len(nibbles(frames[0]))}] = {{\n')
        w(',\n'.join('{\n' + c_list(nibbles(fr)) + '\n}' for fr in frames))
        w('\n};\n\n')
        ink = [0] * 128
        for ch, c in INKS.items():
            ink[ord(ch)] = to565(c)
        w(f'const uint16_t SPRITE_INK[128] = {{{",".join(map(str, ink))}}};   // 0 = clear\n')
        for name, sprite_rows in SPRITES.items():
            w(f'const char *const SPR_{name}[] = {{{", ".join(json.dumps(r) for r in sprite_rows)}}};\n')
            w(f'const int SPR_{name}_W = {len(sprite_rows[0])}, SPR_{name}_H = {len(sprite_rows)};\n')
        w(f'\nconst uint8_t SPARKLES[][3] = {{{",".join("{%d,%d,%d}" % s for s in SPARKLES)}}};   // x, y, arm\n')
        w(f'const int SPARKLE_N = {len(SPARKLES)};\n')
        w(f'const uint8_t TWINKLES[][2] = {{{",".join("{%d,%d}" % t for t in twinkles)}}};\n')
        w(f'const int TWINKLE_N = {len(twinkles)};\n')
        w(f'const float SHOOTERS[][4] = {{{",".join("{%.1ff,%.1ff,%.3ff,%.3ff}" % s for s in shooters)}}};   // start, heading\n')
        w(f'const int SHOOTER_N = {len(shooters)};\n')

    pal_sky = [shown(c) for c in SKY + STAR]
    sky_img = Image.new('RGB', (AW, AH))
    sky_img.putdata([pal_sky[i] for i in sky_idx.ravel()])
    pal_planet = [(0, 0, 0, 0)] + [shown(c) + (255,) for c in MARS + ICE]
    sheet = Image.new('RGBA', (AW, rows * FRAMES))
    sheet.putdata([pal_planet[i] for fr in frames for i in fr.ravel()])
    hexa = lambda c: '#%02x%02x%02x' % shown(c)
    art = {'w': AW, 'h': AH, 'cx': CX, 'cy': CY, 'r': R, 'planetY': y0, 'planetH': rows, 'frames': FRAMES,
           'sprites': SPRITES, 'inks': {k: hexa(c) for k, c in INKS.items()},
           'sparkles': SPARKLES, 'twinkles': twinkles, 'shooters': shooters,
           'sky': png_uri(sky_img), 'planet': png_uri(sheet)}
    with open('preview.html') as f:   # the pictures live inside preview.html, so that file works on its own
        html, found = re.subn(r'// ART START.*?// ART END', lambda _: '// ART START (written by make_art.py)\nconst ART = '
                              + json.dumps(art, separators=(',', ':')) + ';\n// ART END', f.read(), flags=re.S)
    assert found == 1, 'preview.html has no ART block'
    with open('preview.html', 'w') as f:
        f.write(html)

    compose(sky_idx, y0, frames[0]).save('art/qr_screen.png')
    print('wrote ipom_keychain/qr_art.h, preview.html, art/qr_screen.png')

if __name__ == '__main__':
    main()
