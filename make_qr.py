#!/usr/bin/env python3
"""Minimal QR encoder: ECC level M (versions 1-3) or Q (1-2). Prints rows of 0/1.
Uses the compact alphanumeric mode when the text allows it (no lowercase), else byte mode."""
import sys

def gf_mul(x, y):
    z = 0
    for i in range(7, -1, -1):
        z = (z << 1) ^ ((z >> 7) * 0x11D)
        z ^= ((y >> i) & 1) * x
    return z & 0xFF

def rs_divisor(deg):
    res = [0] * (deg - 1) + [1]
    root = 1
    for _ in range(deg):
        for j in range(len(res)):
            res[j] = gf_mul(res[j], root)
            if j + 1 < len(res):
                res[j] ^= res[j + 1]
        root = gf_mul(root, 0x02)
    return res

def rs_remainder(data, div):
    res = [0] * len(div)
    for b in data:
        factor = b ^ res.pop(0)
        res.append(0)
        for i, c in enumerate(div):
            res[i] ^= gf_mul(c, factor)
    return res

# level: {version: (data codewords, ec codewords, alignment centers)}, single block only
TABLE = {'M': {1: (16, 10, []), 2: (28, 16, [6, 18]), 3: (44, 26, [6, 22])},
         'Q': {1: (13, 13, []), 2: (22, 22, [6, 18])}}
LEVEL_BITS = {'M': 0, 'Q': 3}

ALNUM = '0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:'

def encode(text, level='M', version=None):
    data = text.encode()
    alnum = all(ch in ALNUM for ch in text)
    need = 13 + 11 * (len(text) // 2) + 6 * (len(text) % 2) if alnum else 12 + 8 * len(data)   # bits
    for ver in ([version] if version else TABLE[level]):
        dcw, ecw, align = TABLE[level][ver]
        if need <= dcw * 8:
            break
    else:
        raise SystemExit('text too long')
    bits = []
    def put(v, n):
        for i in range(n - 1, -1, -1):
            bits.append((v >> i) & 1)
    if alnum:
        put(0b0010, 4); put(len(text), 9)
        for i in range(0, len(text) - 1, 2): put(ALNUM.index(text[i]) * 45 + ALNUM.index(text[i + 1]), 11)
        if len(text) % 2: put(ALNUM.index(text[-1]), 6)
    else:
        put(0b0100, 4); put(len(data), 8)
        for b in data: put(b, 8)
    cap = dcw * 8
    put(0, min(4, cap - len(bits)))
    while len(bits) % 8: bits.append(0)
    pad = [0xEC, 0x11]; k = 0
    while len(bits) < cap:
        put(pad[k % 2], 8); k += 1
    cw = [int(''.join(map(str, bits[i:i + 8])), 2) for i in range(0, cap, 8)]
    allcw = cw + rs_remainder(cw, rs_divisor(ecw))

    size = ver * 4 + 17
    M = [[False] * size for _ in range(size)]
    F = [[False] * size for _ in range(size)]
    def setf(x, y, v):
        M[y][x] = v; F[y][x] = True
    for i in range(size):
        setf(6, i, i % 2 == 0); setf(i, 6, i % 2 == 0)
    for cx, cy in ((3, 3), (size - 4, 3), (3, size - 4)):
        for dy in range(-4, 5):
            for dx in range(-4, 5):
                x, y = cx + dx, cy + dy
                if 0 <= x < size and 0 <= y < size:
                    setf(x, y, max(abs(dx), abs(dy)) not in (2, 4))
    n = len(align)
    for i in range(n):
        for j in range(n):
            if (i == 0 and j == 0) or (i == 0 and j == n - 1) or (i == n - 1 and j == 0):
                continue
            for dy in range(-2, 3):
                for dx in range(-2, 3):
                    setf(align[i] + dx, align[j] + dy, max(abs(dx), abs(dy)) != 1)
    def draw_format(mask):
        data5 = (LEVEL_BITS[level] << 3) | mask
        rem = data5
        for _ in range(10):
            rem = (rem << 1) ^ ((rem >> 9) * 0x537)
        fb = ((data5 << 10) | rem) ^ 0x5412
        g = lambda i: ((fb >> i) & 1) == 1
        for i in range(6): setf(8, i, g(i))
        setf(8, 7, g(6)); setf(8, 8, g(7)); setf(7, 8, g(8))
        for i in range(9, 15): setf(14 - i, 8, g(i))
        for i in range(8): setf(size - 1 - i, 8, g(i))
        for i in range(8, 15): setf(8, size - 15 + i, g(i))
        setf(8, size - 8, True)
    draw_format(0)  # reserve the format areas

    i = 0
    right = size - 1
    while right >= 1:
        if right == 6:
            right = 5
        for vert in range(size):
            for j in range(2):
                x = right - j
                upward = ((right + 1) & 2) == 0
                y = size - 1 - vert if upward else vert
                if not F[y][x] and i < len(allcw) * 8:
                    M[y][x] = ((allcw[i >> 3] >> (7 - (i & 7))) & 1) == 1
                    i += 1
        right -= 2

    masks = [
        lambda x, y: (x + y) % 2 == 0, lambda x, y: y % 2 == 0, lambda x, y: x % 3 == 0,
        lambda x, y: (x + y) % 3 == 0, lambda x, y: (x // 3 + y // 2) % 2 == 0,
        lambda x, y: x * y % 2 + x * y % 3 == 0, lambda x, y: (x * y % 2 + x * y % 3) % 2 == 0,
        lambda x, y: ((x + y) % 2 + x * y % 3) % 2 == 0,
    ]
    def apply(m):
        for y in range(size):
            for x in range(size):
                if not F[y][x] and masks[m](x, y):
                    M[y][x] = not M[y][x]
    def penalty():
        p = 0
        for grid in (M, [list(r) for r in zip(*M)]):
            for row in grid:
                run = 1
                for a, b in zip(row, row[1:]):
                    if a == b:
                        run += 1
                    else:
                        if run >= 5: p += run - 2
                        run = 1
                if run >= 5: p += run - 2
        for y in range(size - 1):
            for x in range(size - 1):
                if M[y][x] == M[y][x + 1] == M[y + 1][x] == M[y + 1][x + 1]:
                    p += 3
        dark = sum(map(sum, M))
        p += abs(dark * 20 - size * size * 10) // (size * size) * 10
        return p
    best = None
    for m in range(8):
        apply(m); draw_format(m)
        s = penalty()
        if best is None or s < best[0]:
            best = (s, m)
        apply(m)  # undo (XOR)
    apply(best[1]); draw_format(best[1])
    return M

if __name__ == '__main__':
    for row in encode(sys.argv[1]):
        print(''.join('1' if v else '0' for v in row))
