#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Turn a title picture into a TMS9928A Graphics II splash: src/adam/title_pic.h
(the Coleco Adam and the ColecoVision share src/adam).

  tools/tms-title.py art/title/tms.png src/adam/title_pic.h [preview.png]

art/title/tms.png is a PixelLab picture drawn at 128x96 in the 15 TMS9918
colours; it is doubled to the 256x192 screen. The "THE ROYAL GAME OF" + "UR"
logo is stamped on at full resolution from art/title/font-atlas.png.

Graphics II gives each 8x1 pixel row of a character two colours, so every
such row keeps the pair of colours that fits it best (tried over every pair
present) and the other pixels go to the nearer of the two.

Output: the pattern table (6144 bytes) and the colour table (6144 bytes,
foreground << 4 | background), each PackBits-coded on its own (n < 128: n+1
literals; n >= 128: next byte n-126 times). The name table is z88dk's
identity mapping (character n of each screen third = pattern n).
"""
import importlib.util
import sys
from itertools import combinations
from PIL import Image

TMS = [None, (0, 0, 0), (33, 200, 66), (94, 220, 120), (84, 85, 237), (125, 118, 252),
       (212, 82, 77), (66, 235, 245), (252, 85, 84), (255, 121, 120), (212, 193, 84),
       (230, 206, 128), (33, 176, 59), (201, 91, 186), (204, 204, 204), (255, 255, 255)]

sys.dont_write_bytecode = True      # no tools/__pycache__ from the import below
spec = importlib.util.spec_from_file_location("tl", "tools/title-logo.py")
tl = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tl)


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


LAB = [None] + [to_lab(c) for c in TMS[1:]]


def d2(a, b):
    return sum((p - q) ** 2 for p, q in zip(a, b))


def nearest(c):
    L = to_lab(c)
    return min(range(1, 16), key=lambda k: d2(L, LAB[k]))


# logo in TMS colours: ramp top -> bottom, outline, shadow
RAMP = [15, 11, 11, 10, 10]
OUTLINE, SHADOW = 1, 1


def stamp(px, mask, ox, oy):
    h, w = len(mask), len(mask[0])
    at = lambda x, y: 0 <= x < w and 0 <= y < h and mask[y][x]
    for y in range(-1, h + 3):
        for x in range(-1, w + 3):
            X, Y = ox + x, oy + y
            if not (0 <= X < 256 and 0 <= Y < 192):
                continue
            if at(x, y):
                px[Y][X] = RAMP[min(len(RAMP) - 1, y * len(RAMP) // h)]
            elif any(at(x + dx, y + dy) for dx in (-1, 0, 1) for dy in (-1, 0, 1)):
                px[Y][X] = OUTLINE
            elif at(x - 2, y - 2) or at(x - 1, y - 2) or at(x - 2, y - 1):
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


def carray(f, name, data):
    f.write("static const unsigned char %s[%d] = {\n" % (name, len(data)))
    for i in range(0, len(data), 24):
        f.write("    " + ",".join(str(v) for v in data[i:i + 24]) + ",\n")
    f.write("};\n")


def main():
    src, dst = sys.argv[1], sys.argv[2]
    prev = sys.argv[3] if len(sys.argv) > 3 else None
    im = Image.open(src).convert("RGB")
    if im.size != (256, 192):
        im = im.resize((256, 192), Image.NEAREST)
    cache, px = {}, []
    for y in range(192):
        row = []
        for x in range(256):
            c = im.getpixel((x, y))
            if c not in cache:
                cache[c] = nearest(c)
            row.append(cache[c])
        px.append(row)
    g = tl.glyphs("art/title/font-atlas.png")
    small = tl.mask_for("THE ROYAL GAME OF", g)
    big = tl.mask_for("UR", g, scale=3, track=1)
    top = 3
    stamp(px, small, 128 - len(small[0]) // 2, top)
    stamp(px, big, 128 - len(big[0]) // 2, top + len(small) + 4)
    pat, col = [0] * 6144, [0] * 6144
    out = [[0] * 256 for _ in range(192)]
    clash = 0
    for r in range(24):
        for c in range(32):
            for l in range(8):
                y = r * 8 + l
                seg = px[y][c * 8:c * 8 + 8]
                cols = sorted(set(seg))
                if len(cols) == 1:
                    pair = (cols[0], cols[0])
                else:
                    pair = min(combinations(cols, 2), key=lambda p: sum(
                        min(d2(LAB[v], LAB[p[0]]), d2(LAB[v], LAB[p[1]])) for v in seg))
                fg, bg = pair[0], pair[1]
                b = 0
                for k, v in enumerate(seg):
                    on = d2(LAB[v], LAB[fg]) < d2(LAB[v], LAB[bg]) if fg != bg else False
                    if v not in pair:
                        clash += 1
                    b = (b << 1) | (1 if on else 0)
                    out[y][c * 8 + k] = fg if on else bg
                off = r * 256 + c * 8 + l
                pat[off], col[off] = b, (fg << 4) | bg
    rp, rc = packbits(pat), packbits(col)
    with open(dst, "w") as f:
        f.write("/* Generated by tools/tms-title.py from %s -- do not edit.\n"
                " * Graphics II pattern + colour tables, each PackBits-coded. */\n" % src)
        f.write("#define TITLE_PAT_LEN %d\n#define TITLE_COL_LEN %d\n" % (len(rp), len(rc)))
        carray(f, "title_pat", rp)
        carray(f, "title_col", rc)
    print("%s: %d clashing pixels, %d + %d bytes packed" % (dst, clash, len(rp), len(rc)))
    if prev:
        p = Image.new("RGB", (256, 192))
        for y in range(192):
            for x in range(256):
                p.putpixel((x, y), TMS[out[y][x]])
        p.resize((768, 576), Image.NEAREST).save(prev)


if __name__ == "__main__":
    main()
