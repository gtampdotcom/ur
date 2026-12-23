#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Turn a 160x144 title picture into a dual-mode Game Boy splash: src/gb/title_pic.h

  tools/gb-title.py art/title/gb.png src/gb/title_pic.h [preview.png]

The logo ("THE ROYAL / GAME OF" stacked beside "UR", as on the Game Gear) is
stamped in few colours (2-tone gold + a dark outline) so each 8x8 tile can keep
within the Game Boy Color's 4 colours. Then:

* every tile is cut to at most 4 colours (nearest-colour merging);
* the tiles' colour sets are packed into at most 8 CGB palettes of 4 colours
  (a tile that fits no palette goes to the one that changes it least);
* inside each palette the colours are ordered lightest first, so on a plain
  DMG (BGP = 0xE4: index 0 white .. 3 black) the same tiles read as greys;
* identical tiles are shared, and if more than 256 remain (the DMG limit) the
  most alike are merged.

Output: title_pal[32] (RGB555, 8 palettes), title_tiles (2bpp), title_map[360],
title_attr[360] (CGB palette per tile, VRAM bank 1), TITLE_NTILES.
"""
import importlib.util
import sys
from collections import Counter
from PIL import Image

sys.dont_write_bytecode = True      # no tools/__pycache__ from the import below
spec = importlib.util.spec_from_file_location("tl", "tools/title-logo.py")
tl = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tl)

GOLD_HI, GOLD_LO, OUTLINE = (255, 232, 120), (232, 160, 40), (40, 16, 24)


def lab(c):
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


LABC = {}


def L(c):
    if c not in LABC:
        LABC[c] = lab(c)
    return LABC[c]


def d2(a, b):
    return sum((p - q) ** 2 for p, q in zip(L(a), L(b)))


def snap15(c):
    return tuple(min(255, (v >> 3) * 255 // 31) for v in c)


def stamp(px, mask, ox, oy):
    h, w = len(mask), len(mask[0])
    at = lambda x, y: 0 <= x < w and 0 <= y < h and mask[y][x]
    for y in range(-1, h + 2):
        for x in range(-1, w + 2):
            X, Y = ox + x, oy + y
            if not (0 <= X < 160 and 0 <= Y < 144):
                continue
            if at(x, y):
                px[Y][X] = GOLD_HI if y < h // 2 else GOLD_LO
            elif any(at(x + dx, y + dy) for dx in (-1, 0, 1) for dy in (-1, 0, 1)) or \
                    at(x - 1, y - 1):
                px[Y][X] = OUTLINE


def reduce4(cols, counts):
    """merge the colours of one tile down to 4 (rarest into nearest)."""
    cols = dict(counts)
    remap = {}
    while len(cols) > 4:
        rare = min(cols, key=lambda c: cols[c])
        tgt = min((c for c in cols if c != rare), key=lambda c: d2(rare, c))
        cols[tgt] += cols.pop(rare)
        remap[rare] = tgt
        for k, v in list(remap.items()):
            if v == rare:
                remap[k] = tgt
    return set(cols), remap


def main():
    src, dst = sys.argv[1], sys.argv[2]
    prev = sys.argv[3] if len(sys.argv) > 3 else None
    im = Image.open(src).convert("RGB")
    px = [[snap15(im.getpixel((x, y))) for x in range(160)] for y in range(144)]
    g = tl.glyphs("art/title/font-atlas.png")
    l1, l2 = tl.mask_for("THE ROYAL", g), tl.mask_for("GAME OF", g)
    big = tl.mask_for("UR", g, scale=2, track=1)
    w = max(len(l1[0]), len(l2[0])) + 6 + len(big[0])
    x0, top = 80 - w // 2, 4
    stamp(px, l1, x0, top)
    stamp(px, l2, x0 + (len(l1[0]) - len(l2[0])) // 2, top + len(l1) + 3)
    stamp(px, big, x0 + w - len(big[0]), top + 1)
    for y in range(144):
        px[y] = [snap15(c) for c in px[y]]
    # per-tile colour sets, cut to 4
    tiles = []
    for ty in range(18):
        for tx in range(20):
            cells = [px[ty * 8 + y][tx * 8 + x] for y in range(8) for x in range(8)]
            s, remap = reduce4(None, Counter(cells))
            tiles.append(([remap.get(c, c) for c in cells], s))
    # pack colour sets into <= 8 palettes
    pals = []
    order = sorted(range(len(tiles)), key=lambda i: -len(tiles[i][1]))
    for i in order:
        s = tiles[i][1]
        fit = [p for p in pals if len(p | s) <= 4]
        if fit:
            best = min(fit, key=lambda p: len(p | s))
            best |= s
        elif len(pals) < 8:
            pals.append(set(s))
    pals = [sorted(p, key=lambda c: -L(c)[0]) for p in pals]
    while len(pals) < 8:
        pals.append(pals[0])
    for p in pals:
        while len(p) < 4:
            p.append(p[-1])
    # assign each tile the palette with the least error; index pixels
    pats, attr, out = [], [], []
    err = 0
    for cells, s in tiles:
        def cost(p):
            return sum(min(d2(c, q) for q in p) for c in cells)
        pi = min(range(8), key=lambda k: cost(pals[k]))
        p = pals[pi]
        idx = [min(range(4), key=lambda k: d2(c, p[k])) for c in cells]
        err += sum(1 for c, k in zip(cells, idx) if c != p[k])
        pats.append(tuple(idx))
        attr.append(pi)
        out.append([p[k] for k in idx])
    # share identical tiles; merge the most alike while over 256
    uniq = list(dict.fromkeys(pats))
    while len(uniq) > 256:
        best = None
        for a in range(len(uniq)):
            for b in range(a + 1, len(uniq)):
                dd = sum(x != y for x, y in zip(uniq[a], uniq[b]))
                if best is None or dd < best[0]:
                    best = (dd, a, b)
        _, a, b = best
        gone = uniq.pop(b)
        pats = [uniq[a] if t == gone else t for t in pats]
    index = {t: i for i, t in enumerate(uniq)}
    tmap = [index[t] for t in pats]
    data = []
    for t in uniq:
        for y in range(8):
            lo = hi = 0
            for x in range(8):
                v = t[y * 8 + x]
                lo = (lo << 1) | (v & 1)
                hi = (hi << 1) | (v >> 1)
            data += [lo, hi]
    pal15 = []
    for p in pals:
        for c in p:
            pal15.append((c[0] >> 3) | ((c[1] >> 3) << 5) | ((c[2] >> 3) << 10))
    with open(dst, "w") as f:
        f.write("/* Generated by tools/gb-title.py from %s -- do not edit. */\n" % src)
        f.write("#define TITLE_NTILES %d\n" % len(uniq))
        f.write("static const uint16_t title_pal[32] = {\n    %s\n};\n" %
                ",".join("0x%04X" % v for v in pal15))
        for name, arr in (("title_tiles", data), ("title_map", tmap), ("title_attr", attr)):
            f.write("static const uint8_t %s[%d] = {\n" % (name, len(arr)))
            for i in range(0, len(arr), 20):
                f.write("    " + ",".join(str(v) for v in arr[i:i + 20]) + ",\n")
            f.write("};\n")
    print("%s: %d tiles, %d palettes used, %d pixels changed" % (
        dst, len(uniq), len({tuple(p) for p in pals}), err))
    if prev:
        img = Image.new("RGB", (320, 144))
        gm = [(255, 255, 255), (170, 170, 170), (85, 85, 85), (0, 0, 0)]
        for i, (t, pi) in enumerate(zip(pats, attr)):
            tx, ty = i % 20, i // 20
            for y in range(8):
                for x in range(8):
                    k = t[y * 8 + x]
                    img.putpixel((tx * 8 + x, ty * 8 + y), pals[pi][k])
                    img.putpixel((160 + tx * 8 + x, ty * 8 + y), gm[k])
        img.resize((960, 432), Image.NEAREST).save(prev)


if __name__ == "__main__":
    main()
