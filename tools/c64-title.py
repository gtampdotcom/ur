#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Turn a title picture into a C64 multicolour bitmap splash: src/c64/title_pic.h

  tools/c64-title.py art/title/c64.png src/c64/title_pic.h [preview.png]

art/title/c64.png is a PixelLab picture drawn at 160x100 in the 16 C64 colours;
each row is doubled to the multicolour 160x200, so its pixels stay square. (A
320x224 picture such as genesis.png is cropped to 320x200 and halved instead.) The "THE ROYAL /
GAME OF" + "UR" logo is then stamped at that resolution from
art/title/font-atlas.png (stacked as on the Game Gear: 160 pixels is too
narrow for one line). No key prompt: at this resolution it would cover half
the scene, and any key works.

Colour: every pixel goes to the nearest of the 16 C64 colours (Pepto), then
each 4x8 cell keeps the shared background (the colour that leaves the fewest
clashes, tried all 16) plus its 3 commonest other colours
(screen RAM high/low nibble, colour RAM) and the rest are remapped to those.

Output: the 10000-byte splash (8000 bitmap, 1000 screen RAM, 1000 colour RAM)
PackBits-coded (n < 128: n+1 literals; n >= 128: next byte n-126 times) as
title_pic[], plus TITLE_BG, the background colour.
"""
import importlib.util
import sys
from collections import Counter
from PIL import Image

PEPTO = [(0, 0, 0), (255, 255, 255), (104, 55, 43), (112, 164, 178), (111, 61, 134),
         (88, 141, 67), (53, 40, 121), (184, 199, 111), (111, 79, 37), (67, 57, 0),
         (154, 103, 89), (68, 68, 68), (108, 108, 108), (154, 210, 132), (108, 94, 181),
         (149, 149, 149)]

sys.dont_write_bytecode = True     # no tools/__pycache__ from the import below
spec = importlib.util.spec_from_file_location("tl", "tools/title-logo.py")
tl = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tl)
lab = None


def to_lab(c):
    def f(v):
        v /= 255.0
        return ((v + 0.055) / 1.055) ** 2.4 if v > 0.04045 else v / 12.92
    r, g, b = (f(v) for v in c)
    x = (0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047
    y = 0.2126 * r + 0.7152 * g + 0.0722 * b
    z = (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883
    g3 = lambda t: t ** (1 / 3) if t > 0.008856 else 7.787 * t + 16 / 116
    fx, fy, fz = g3(x), g3(y), g3(z)
    return (116 * fy - 16, 500 * (fx - fy), 200 * (fy - fz))


PL = [to_lab(c) for c in PEPTO]


def d2(a, b):
    return sum((p - q) ** 2 for p, q in zip(a, b))


def nearest(c, allowed=range(16)):
    L = to_lab(c)
    return min(allowed, key=lambda k: d2(L, PL[k]))


def scaled(mask, sx, sy):
    return [[v for v in r for _ in range(sx)] for r in mask for _ in range(sy)]


# logo colours as C64 indices: ramp top -> bottom, outline, shadow
RAMP = [7, 7, 7, 8, 8]          # few colours: a 4x8 cell holds only 3 + background
OUTLINE, SHADOW = 0, 0


def stamp(px, mask, ox, oy):
    """px: 2-D list of C64 indices (160x200), logo in RAMP with outline/shadow."""
    h, w = len(mask), len(mask[0])
    at = lambda x, y: 0 <= x < w and 0 <= y < h and mask[y][x]
    for y in range(-1, h + 3):
        for x in range(-1, w + 2):
            X, Y = ox + x, oy + y
            if not (0 <= X < 160 and 0 <= Y < 200):
                continue
            if at(x, y):
                px[Y][X] = RAMP[min(len(RAMP) - 1, y * len(RAMP) // h)]
            elif any(at(x + dx, y + dy) for dx in (-1, 0, 1) for dy in (-1, 0, 1)):
                px[Y][X] = OUTLINE
            elif at(x - 1, y - 2) or at(x - 1, y - 1):
                px[Y][X] = SHADOW


def packbits(data):
    out, i, n = [], 0, len(data)
    while i < n:
        j = i
        while j + 1 < n and data[j + 1] == data[i] and j - i < 128:
            j += 1
        if j - i >= 1:
            out += [126 + (j - i + 1), data[i]]
            i = j + 1
            continue
        lit = [data[i]]
        i += 1
        while i < n and len(lit) < 128 and not (i + 1 < n and data[i + 1] == data[i]):
            lit.append(data[i])
            i += 1
        out += [len(lit) - 1] + lit
    return out


def main():
    src, dst = sys.argv[1], sys.argv[2]
    prev = sys.argv[3] if len(sys.argv) > 3 else None
    im = Image.open(src).convert("RGB")
    if im.size == (160, 100):
        im = im.resize((160, 200), Image.NEAREST)
    else:
        im = im.crop((0, 14, 320, 214)).resize((160, 200), Image.BOX)
    cache = {}
    px = []
    for y in range(200):
        row = []
        for x in range(160):
            c = im.getpixel((x, y))
            if c not in cache:
                cache[c] = nearest(c)
            row.append(cache[c])
        px.append(row)
    # the logo (stacked, like the Game Gear)
    g = tl.glyphs("art/title/font-atlas.png")
    l1 = scaled(tl.mask_for("THE ROYAL", g), 1, 2)
    l2 = scaled(tl.mask_for("GAME OF", g), 1, 2)
    big = scaled(tl.mask_for("UR", g, track=1), 2, 4)
    w = max(len(l1[0]), len(l2[0])) + 5 + len(big[0])
    x0, top = 80 - w // 2, 4
    stamp(px, l1, x0, top)
    stamp(px, l2, x0 + (len(l1[0]) - len(l2[0])) // 2, top + len(l1) + 4)
    stamp(px, big, x0 + w - len(big[0]), top + 1)
    # background: the commonest colour; then 3 more per 4x8 cell
    def clashes(bg):
        n = 0
        for cy in range(25):
            for cx in range(40):
                cnt = Counter(px[cy * 8 + y][cx * 4 + x] for y in range(8) for x in range(4))
                cnt.pop(bg, None)
                n += sum(c for _, c in cnt.most_common()[3:])
        return n
    bg = min(range(16), key=clashes)
    bitmap, scr, col = [0] * 8000, [0] * 1000, [0] * 1000
    out = [[0] * 160 for _ in range(200)]
    for cy in range(25):
        for cx in range(40):
            cell = [px[cy * 8 + y][cx * 4 + x] for y in range(8) for x in range(4)]
            cnt = Counter(v for v in cell if v != bg)
            keep = [c for c, _ in cnt.most_common(3)]
            while len(keep) < 3:
                keep.append(bg if not keep else keep[0])
            allowed = [bg] + keep
            code = {bg: 0}
            for k, c in enumerate(keep):
                code.setdefault(c, k + 1)
            scr[cy * 40 + cx] = (keep[0] << 4) | keep[1]
            col[cy * 40 + cx] = keep[2]
            for y in range(8):
                b = 0
                for x in range(4):
                    v = px[cy * 8 + y][cx * 4 + x]
                    if v not in code:
                        v = nearest(PEPTO[v], allowed)
                    b = (b << 2) | code[v]
                    out[cy * 8 + y][cx * 4 + x] = v
                bitmap[(cy * 40 + cx) * 8 + y] = b
    blob = bitmap + scr + col
    rle = packbits(blob)
    with open(dst, "w") as f:
        f.write("/* Generated by tools/c64-title.py from %s -- do not edit.\n"
                " * 8000 bitmap + 1000 screen RAM + 1000 colour RAM, PackBits. */\n" % src)
        f.write("#define TITLE_BG %d\n#define TITLE_PIC_LEN %d\n" % (bg, len(rle)))
        f.write("static const unsigned char title_pic[%d] = {\n" % len(rle))
        for i in range(0, len(rle), 24):
            f.write("    " + ",".join(str(v) for v in rle[i:i + 24]) + ",\n")
        f.write("};\n")
    print("%s: background %d, %d clashing pixels, %d bytes packed" % (
        dst, bg, clashes(bg), len(rle)))
    if prev:
        p = Image.new("RGB", (320, 200))
        for y in range(200):
            for x in range(160):
                c = PEPTO[out[y][x]]
                p.putpixel((2 * x, y), c)
                p.putpixel((2 * x + 1, y), c)
        p.resize((640, 400), Image.NEAREST).save(prev)


if __name__ == "__main__":
    main()
