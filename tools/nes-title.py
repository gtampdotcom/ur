#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Turn a 128x120 title picture (doubled to 256x240) into an NES title splash.

  tools/nes-title.py art/title/nes.png src/nes/title_chr.s src/nes/title_pic.h [preview.png]

The PPU limits, all met here:
* one backdrop colour shared by the whole screen, plus 4 palettes of 3 colours;
* a palette per 16x16 attribute block;
* the picture's tiles fill pattern table 1 ($1000), so at most 256 of them
  (the board and font keep table 0).

The gold logo ("THE ROYAL GAME OF" over a 3x "UR") is stamped at full
resolution in 2 golds + a black outline, so with the sky as the backdrop each
logo block needs exactly 3 colours. Palettes are fitted by alternating: pick
each palette's best 3 colours for its blocks (exhaustively), then move every
block to its best palette. Over 256 distinct tiles, the most alike are merged.

Writes title_chr.s (CHR for pattern table 1) and title_pic.h (title_bgpal[16],
the PackBits-coded nametable + attribute table, TITLE_NT_LEN).
"""
import importlib.util
import itertools
import sys
import numpy as np
from PIL import Image

sys.dont_write_bytecode = True      # no tools/__pycache__ from the import below
spec = importlib.util.spec_from_file_location("tl", "tools/title-logo.py")
tl = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tl)

# 2C02 palette (FCEUX), by PPU colour index
NES = {
    0x00: "747474", 0x01: "24188C", 0x02: "0000A8", 0x03: "44009C", 0x04: "8C0074",
    0x05: "A80010", 0x06: "A40000", 0x07: "7C0800", 0x08: "402C00", 0x09: "004400",
    0x0A: "005000", 0x0B: "003C14", 0x0C: "183C5C", 0x0F: "000000",
    0x10: "BCBCBC", 0x11: "0070EC", 0x12: "2038EC", 0x13: "8000F0", 0x14: "BC00BC",
    0x15: "E40058", 0x16: "D82800", 0x17: "C84C0C", 0x18: "887000", 0x19: "009400",
    0x1A: "00A800", 0x1B: "009038", 0x1C: "008088",
    0x20: "FCFCFC", 0x21: "3CBCFC", 0x22: "5C94FC", 0x23: "CC88FC", 0x24: "F478FC",
    0x25: "FC74B4", 0x26: "FC7460", 0x27: "FC9838", 0x28: "F0BC3C", 0x29: "80D010",
    0x2A: "4CDC48", 0x2B: "58F898", 0x2C: "00E8D8", 0x2D: "787878",
    0x31: "A8E4FC", 0x32: "C4D4FC", 0x33: "D4C8FC", 0x34: "FCC4FC", 0x35: "FCC4D8",
    0x36: "FCBCB0", 0x37: "FCD8A8", 0x38: "FCE4A0", 0x39: "E0FCA0", 0x3A: "A8F0BC",
    0x3B: "B0FCCC", 0x3C: "9CFCF0",
}
RGB = {k: tuple(int(v[i:i + 2], 16) for i in (0, 2, 4)) for k, v in NES.items()}
GOLD_HI, GOLD_LO, OUTLINE = 0x38, 0x28, 0x0F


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
    return np.array((116 * fy - 16, 500 * (fx - fy), 200 * (fy - fz)))


def nearest(c):
    lc = lab(c)
    return min(RGB, key=lambda k: float(((lab(RGB[k]) - lc) ** 2).sum()))


def stamp(px, mask, ox, oy):
    h, w = len(mask), len(mask[0])
    at = lambda x, y: 0 <= x < w and 0 <= y < h and mask[y][x]
    for y in range(-1, h + 3):
        for x in range(-1, w + 3):
            X, Y = ox + x, oy + y
            if not (0 <= X < 256 and 0 <= Y < 240):
                continue
            if at(x, y):
                px[Y, X] = GOLD_HI if y < h // 2 else GOLD_LO
            elif any(at(x + dx, y + dy) for dx in (-1, 0, 1) for dy in (-1, 0, 1)) or \
                    at(x - 2, y - 2) or at(x - 1, y - 2) or at(x - 2, y - 1):
                px[Y, X] = OUTLINE


def packbits(data):
    out, i, n = [], 0, len(data)
    while i < n:
        j = i
        while j < n and j - i < 129 and data[j] == data[i]:
            j += 1
        if j - i >= 3:
            out += [(j - i) + 126, data[i]]          # 129..255 = a run of 3..129
            i = j
            continue
        j = i
        while j < n and j - i < 128 and not (j + 2 < n and data[j] == data[j + 1] == data[j + 2]):
            j += 1
        out += [j - i - 1] + list(data[i:j])
        i = j
    return out


def main():
    src, chr_out, h_out = sys.argv[1:4]
    prev = sys.argv[4] if len(sys.argv) > 4 else None
    im = Image.open(src).convert("RGB").resize((256, 240), Image.NEAREST)
    cache = {}
    px = np.zeros((240, 256), dtype=np.int32)
    for y in range(240):
        for x in range(256):
            c = im.getpixel((x, y))
            if c not in cache:
                cache[c] = nearest(c)
            px[y, x] = cache[c]
    # backdrop: the commonest colour behind the logo
    vals, cnt = np.unique(px[8:90], return_counts=True)
    bd = int(vals[cnt.argmax()])
    g = tl.glyphs("art/title/font-atlas.png")
    small = tl.mask_for("THE ROYAL GAME OF", g)
    big = tl.mask_for("UR", g, scale=3, track=1)
    top = 12                                    # clear of NTSC overscan
    stamp(px, small, 128 - len(small[0]) // 2, top)
    stamp(px, big, 128 - len(big[0]) // 2, top + len(small) + 4)
    cols = sorted(set(int(v) for v in np.unique(px)) - {bd})
    L = np.array([lab(RGB[c]) for c in [bd] + cols])
    D = ((L[:, None, :] - L[None, :, :]) ** 2).sum(-1)      # colour x colour
    ci = {c: i + 1 for i, c in enumerate(cols)}
    ci[bd] = 0
    idx = np.vectorize(ci.get)(px)
    # per-16x16-block histograms
    nb = 15 * 16
    hist = np.zeros((nb, len(cols) + 1))
    for by in range(15):
        for bx in range(16):
            blk = idx[by * 16:by * 16 + 16, bx * 16:bx * 16 + 16]
            hist[by * 16 + bx] = np.bincount(blk.ravel(), minlength=len(cols) + 1)
    triples = [t for t in itertools.combinations(range(1, len(cols) + 1), 3)]
    if not triples:
        triples = [tuple(range(1, len(cols) + 1))]

    def blk_err(t):              # error of every block under palette t (+ backdrop)
        return hist @ D[:, [0] + list(t)].min(axis=1)

    E = np.stack([blk_err(t) for t in triples])           # triples x blocks
    # init: greedily pick 4 triples that cut the total error most
    chosen = []
    for _ in range(4):
        cur = E[chosen].min(axis=0) if chosen else np.full(nb, np.inf)
        best = min(range(len(triples)), key=lambda k: np.minimum(cur, E[k]).sum())
        chosen.append(best)
    for _ in range(20):
        assign = E[chosen].argmin(axis=0)
        new = []
        for p in range(4):
            mask = assign == p
            new.append(int(E[:, mask].sum(axis=1).argmin()) if mask.any() else chosen[p])
        if new == chosen:
            break
        chosen = new
    assign = E[chosen].argmin(axis=0)
    pals = [list(triples[k]) for k in chosen]
    # index every pixel through its block's palette
    pat = np.zeros((240, 256), dtype=np.uint8)
    shown = np.zeros((240, 256), dtype=np.int32)
    for by in range(15):
        for bx in range(16):
            p = [0] + pals[assign[by * 16 + bx]]
            ys, xs = slice(by * 16, by * 16 + 16), slice(bx * 16, bx * 16 + 16)
            blk = idx[ys, xs]
            k = D[blk][:, :, p].argmin(axis=2)
            pat[ys, xs] = k
            shown[ys, xs] = np.array(p)[k]
    changed = int((shown != idx).sum())
    # tiles: share identical, merge the most alike while over 256
    tiles = np.array([pat[ty * 8:ty * 8 + 8, tx * 8:tx * 8 + 8].ravel()
                      for ty in range(30) for tx in range(32)])
    uniq, inv = np.unique(tiles, axis=0, return_inverse=True)
    inv = inv.ravel()
    uses = np.bincount(inv, minlength=len(uniq))
    alive = list(range(len(uniq)))
    rep = list(range(len(uniq)))
    while len(alive) > 256:
        U = uniq[alive]
        H = (U[:, None, :] != U[None, :, :]).sum(-1).astype(float)
        np.fill_diagonal(H, np.inf)
        w = uses[alive][:, None] * 1.0
        cost = H * np.minimum(w, w.T)                   # cheap merges first
        a, b = np.unravel_index(cost.argmin(), cost.shape)
        keep, gone = (alive[a], alive[b]) if uses[alive[a]] >= uses[alive[b]] else (alive[b], alive[a])
        for i in range(len(rep)):
            if rep[i] == gone:
                rep[i] = keep
        uses[keep] += uses[gone]
        alive.remove(gone)
        if len(alive) > 300:                            # big steps first
            continue
    slot = {u: i for i, u in enumerate(alive)}
    nt = [slot[rep[i]] for i in inv]
    merged = int(sum((uniq[rep[i]] != tiles[n]).sum() for n, i in enumerate(inv)))
    # attribute table: 8x8 bytes, each 32x32 px = 2x2 blocks (bottom row half used)
    attr = []
    for ay in range(8):
        for ax in range(8):
            v = 0
            for q, (dy, dx) in enumerate(((0, 0), (0, 1), (1, 0), (1, 1))):
                by, bx = ay * 2 + dy, ax * 2 + dx
                if by < 15:
                    v |= int(assign[by * 16 + bx]) << (q * 2)
            attr.append(v)
    with open(chr_out, "w") as f:
        f.write("; SPDX-License-Identifier: GPL-3.0-or-later\n")
        f.write("; Generated by tools/nes-title.py from %s -- do not hand-edit.\n" % src)
        f.write("; NES CHR pattern table 1 ($1000): the title picture's tiles.\n")
        f.write("; It also stands in for cc65's NESfont, which crt0 would otherwise\n")
        f.write("; link into the CHR (4 KB of an unused conio font).\n")
        f.write(".export NESfont\n.segment \"CHARS\"\nNESfont:          ; follows chr.s, padded to $1000\n")
        for u in alive:
            t = uniq[u].reshape(8, 8)
            p0 = [sum(((t[y, x] & 1) << (7 - x)) for x in range(8)) for y in range(8)]
            p1 = [sum(((t[y, x] >> 1) << (7 - x)) for x in range(8)) for y in range(8)]
            f.write(".byte " + ",".join("$%02X" % v for v in p0) + "\n")
            f.write(".byte " + ",".join("$%02X" % v for v in p1) + "\n")
    packed = packbits(nt + attr)
    pal16 = []
    for p in pals:
        pal16 += [bd] + [cols[k - 1] for k in p]
    with open(h_out, "w") as f:
        f.write("/* Generated by tools/nes-title.py from %s -- do not edit. */\n" % src)
        f.write("static const unsigned char title_bgpal[16] = {\n    %s\n};\n" %
                ",".join("0x%02X" % v for v in pal16))
        f.write("#define TITLE_NT_LEN %d\n" % len(packed))
        f.write("static const unsigned char title_nt[%d] = {\n" % len(packed))
        for i in range(0, len(packed), 20):
            f.write("    " + ",".join(str(v) for v in packed[i:i + 20]) + ",\n")
        f.write("};\n")
    print("%s: backdrop $%02X, %d tiles (%d merged px), %d px recoloured, nametable %d bytes packed" % (
        h_out, bd, len(alive), merged, changed, len(packed)))
    if prev:
        img = Image.new("RGB", (256, 240))
        for n in range(960):
            ty, tx = divmod(n, 32)
            t = uniq[alive[nt[n]]].reshape(8, 8)
            p = [bd] + [cols[k - 1] for k in pals[assign[(ty // 2) * 16 + tx // 2]]]
            for y in range(8):
                for x in range(8):
                    img.putpixel((tx * 8 + x, ty * 8 + y), RGB[p[t[y, x]]])
        img.resize((768, 720), Image.NEAREST).save(prev)


if __name__ == "__main__":
    main()
