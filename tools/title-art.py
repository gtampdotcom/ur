#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Convert a full-screen title picture (PNG) into a C header for a tile console.

  tools/title-art.py sms     art/title/sms.png     src/sms/title.h
  tools/title-art.py genesis art/title/genesis.png src/genesis/title.h
  tools/title-art.py gg      build/title-gg.png    src/sms/title_gg.h

sms/gg also write the data as <header>.asm in section BANK_02 (ROM bank 2).

The picture must already be the screen size (SMS 256x192, Genesis 320x224,
Game Gear 160x144) and
should already be drawn in (or near) the console's colours: this tool snaps,
it does not repaint. Tiles are de-duplicated, including H/V-flipped copies.

sms:     <=16 colours from the 64-colour SMS gamut, palette bank 0. Index 0 is the
         colour of the top-left pixel (the sky), which is also the backdrop.
         Emits title_pal[16], title_tiles[N*32] (planar 4bpp), title_map[32*24]
         (name-table words; tile numbers start at 0), and TITLE_C_WHITE /
         _GOLD / _DARK, the palette entries nearest those inks.
gg:      as sms, but 160x144 (the GG shows the name table's top-left 20x18
         tiles) and in the Game Gear's 4096-colour gamut: title_pal[16] holds
         12-bit words (%0000BBBBGGGGRRRR) for load_palette_gamegear(), and
         title_map covers 20x18.
genesis: colours snapped to the 512-colour 9-bit gamut and split across palette
         lines PAL2, PAL3 (15 each) and PAL1 (14: its index 15 stays the gold
         text ink); index 0 is never used, so nothing is transparent. Emits
         title_pal2/3[16] and title_pal1[15], title_tiles[N*8] (u32 rows) and
         title_map[40*28] (tile attributes; add the base tile at load time).
"""
import sys
from PIL import Image

def redmean(a, b):
    rm = (a[0] + b[0]) / 2
    dr, dg, db = a[0] - b[0], a[1] - b[1], a[2] - b[2]
    return (2 + rm / 256) * dr * dr + 4 * dg * dg + (2 + (255 - rm) / 256) * db * db

def _lab(c):
    def lin(v):
        v /= 255
        return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4
    r, g, b = (lin(v) for v in c)
    x = (0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047
    y = 0.2126 * r + 0.7152 * g + 0.0722 * b
    z = (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883
    f = lambda t: t ** (1 / 3) if t > 0.008856 else 7.787 * t + 16 / 116
    fx, fy, fz = f(x), f(y), f(z)
    return (116 * fy - 16, 500 * (fx - fy), 200 * (fy - fz))
_labc = {}
def labdist(a, b):
    """CIELAB distance squared: keeps hue (8-level snapping by RGB turns browns olive)."""
    la = _labc.get(a) or _labc.setdefault(a, _lab(a))
    lb = _labc.get(b) or _labc.setdefault(b, _lab(b))
    return sum((x - y) ** 2 for x, y in zip(la, lb))

def tiles_of(idx, w, h):
    """idx: 2-D list of palette indices -> list of (tx, ty, 64-tuple)."""
    out = []
    for ty in range(h // 8):
        for tx in range(w // 8):
            out.append((tx, ty, tuple(idx[ty * 8 + y][tx * 8 + x] for y in range(8) for x in range(8))))
    return out

def flips(t):
    rows = [t[i * 8:(i + 1) * 8] for i in range(8)]
    h = tuple(v for r in rows for v in r[::-1])
    v = tuple(v for r in rows[::-1] for v in r)
    hv = tuple(v for r in rows[::-1] for v in r[::-1])
    return [(t, 0, 0), (h, 1, 0), (v, 0, 1), (hv, 1, 1)]

def dedupe(tiles):
    """-> (unique tile list, map of (tile number, hflip, vflip) per input tile)."""
    uniq, seen, refs = [], {}, []
    for _, _, t in tiles:
        hit = None
        for ft, hf, vf in flips(t):
            if ft in seen:
                hit = (seen[ft], hf, vf)
                break
        if hit is None:
            seen[t] = len(uniq)
            uniq.append(t)
            hit = (seen[t], 0, 0)
        refs.append(hit)
    return uniq, refs

def c_bytes(name, data, per=16, ctype="unsigned char", fmt="0x%02X"):
    lines = ["static const %s %s[%d] = {" % (ctype, name, len(data))]
    for i in range(0, len(data), per):
        lines.append("    " + ",".join(fmt % v for v in data[i:i + per]) + ",")
    lines.append("};")
    return "\n".join(lines)

# ---------------------------------------------------------------------------
def do_sms(src, dst, gg=False):
    W, H = (160, 144) if gg else (256, 192)
    im = Image.open(src).convert("RGB")
    if im.size != (W, H):
        sys.exit("title must be %dx%d, got %dx%d" % ((W, H) + im.size))
    lv = list(range(0, 256, 17)) if gg else [0, 85, 170, 255]
    snap = lambda c: tuple(min(lv, key=lambda v: abs(v - x)) for x in c)
    px = im.load()
    pix = [[snap(px[x, y]) for x in range(W)] for y in range(H)]
    cols = sorted({c for r in pix for c in r})
    first = pix[0][0]
    cols.remove(first)
    cols = [first] + cols
    if len(cols) > 16:
        sys.exit("title has %d colours after snapping; need <= 16" % len(cols))
    pal = cols + [(0, 0, 0)] * (16 - len(cols))
    ix = {c: i for i, c in enumerate(cols)}
    idx = [[ix[c] for c in r] for r in pix]
    uniq, refs = dedupe(tiles_of(idx, W, H))
    if len(uniq) > 448 - 32:
        sys.exit("sms title needs %d tiles; keep it under 416 so text tiles fit" % len(uniq))
    if gg:
        smsb = lambda c: (c[0] // 17) | ((c[1] // 17) << 4) | ((c[2] // 17) << 8)
    else:
        smsb = lambda c: (c[0] // 85) | ((c[1] // 85) << 2) | ((c[2] // 85) << 4)
    tiles = []
    for t in uniq:
        for r in range(8):
            for p in range(4):
                b = 0
                for c in range(8):
                    if (t[r * 8 + c] >> p) & 1:
                        b |= 0x80 >> c
                tiles.append(b)
    mp = [n | (hf << 9) | (vf << 10) for n, hf, vf in refs]
    near = lambda want: min(range(len(cols)), key=lambda i: redmean(cols[i], want))
    # The data goes in ROM bank 2 (an assembly file next to the header, section
    # BANK_02, seen at 0x8000 through mapper slot 2); the header has only the
    # sizes, ink indices and externs. The game selects bank 2 before using it.
    asm = dst[:-2] + ".asm" if dst.endswith(".h") else dst + ".asm"
    pal_words = [smsb(c) for c in pal]
    with open(dst, "w") as f:
        f.write("/* Generated by tools/title-art.py from %s -- do not edit. */\n" % src)
        f.write("#ifndef UR_SMS_TITLE_H\n#define UR_SMS_TITLE_H\n")
        f.write("/* data: %s, in ROM bank TITLE_BANK at 0x8000 */\n" % asm.split("/")[-1])
        f.write("#define TITLE_BANK 2\n")
        f.write("#define TITLE_W %d\n#define TITLE_H %d\n" % (W // 8, H // 8))
        f.write("#define TITLE_NTILES %d\n" % len(uniq))
        f.write("#define TITLE_C_WHITE %d\n#define TITLE_C_GOLD %d\n#define TITLE_C_DARK %d\n"
                % (near((255, 255, 255)), near((255, 170, 0)), near((0, 0, 0))))
        f.write("extern const %s title_pal[16];\n" % ("unsigned int" if gg else "unsigned char"))
        f.write("extern const unsigned char title_tiles[%d];\n" % len(tiles))
        f.write("extern const unsigned int title_map[%d];\n" % len(mp))
        f.write("#endif\n")
    def rows(label, vals, per, d):
        out = ["    PUBLIC  _%s" % label, "_%s:" % label]
        for i in range(0, len(vals), per):
            out.append("    %s %s" % (d, ",".join("$%0*X" % (4 if d == "defw" else 2, v) for v in vals[i:i + per])))
        return "\n".join(out) + "\n"
    with open(asm, "w") as f:
        f.write("; Generated by tools/title-art.py from %s -- do not edit.\n" % src)
        f.write("    SECTION BANK_02\n")
        f.write(rows("title_pal", pal_words, 16, "defw" if gg else "defb"))
        f.write(rows("title_tiles", tiles, 32, "defb"))
        f.write(rows("title_map", mp, 16, "defw"))
    print("%s: %d colours, %d tiles (%d bytes), %d tiles left for text" % (
          dst, len(cols), len(uniq), len(tiles) + 2 * len(mp), 448 - len(uniq)))

# ---------------------------------------------------------------------------
def do_genesis(src, dst):
    from collections import Counter
    im = Image.open(src).convert("RGB")
    if im.size != (320, 224):
        sys.exit("genesis title must be 320x224, got %dx%d" % im.size)
    px = im.load()
    pix = [[px[x, y] for x in range(320)] for y in range(224)]
    tiles = tiles_of(pix, 320, 224)
    # snap each source colour to the 9-bit gamut by CIELAB distance (keeps hue)
    gam = [(r, g, b) for r in range(8) for g in range(8) for b in range(8)]
    rgb = lambda c: tuple(v * 36 for v in c)
    snap = {c: min(gam, key=lambda g: labdist(rgb(g), c)) for c in {c for r in pix for c in r}}
    # palette lines the picture may use: (VDP line, colours). PAL1 keeps index 15
    # for the gold text ink, so it lends 14; PAL0 (white ink, board) is untouched.
    LINES = [(2, 15), (3, 15), (1, 14)]
    near = {}
    def nearest(line, c):
        k = (tuple(line), c)
        if k not in near:
            near[k] = min(range(len(line)), key=lambda i: labdist(rgb(line[i]), c))
        return near[k]
    def assign(lines):
        out, tot = [], 0
        for _, _, t in tiles:
            best = None
            for li, line in enumerate(lines):
                if not line:
                    continue
                m = [nearest(line, c) for c in t]
                e = sum(labdist(rgb(line[mi]), c) for mi, c in zip(m, t))
                if best is None or e < best[0]:
                    best = (e, li, m)
            out.append(best)
            tot += best[0]
        return out, tot
    # seed: split the tiles by brightness into one group per line, then refine
    order = sorted(range(len(tiles)), key=lambda i: sum(sum(c) for c in tiles[i][2]))
    seed = [0] * len(tiles)
    for k, i in enumerate(order):
        seed[i] = k * len(LINES) // len(tiles)
    def build(groups):
        lines = []
        for li, (_, cap) in enumerate(LINES):
            cnt = Counter(snap[c] for g, (_, _, t) in zip(groups, tiles) if g == li for c in t)
            lines.append(sorted(c for c, _ in cnt.most_common(cap)))
        return lines
    lines = build(seed)
    res, tot = assign(lines)
    for _ in range(20):
        new = build([li for e, li, m in res])
        r2, t2 = assign(new)
        if t2 >= tot:
            break
        lines, res, tot = new, r2, t2
    idx = [tuple(v + 1 for v in m) for e, li, m in res]      # index 0 stays unused
    attr = [li for e, li, m in res]
    exact = sum(1 for (e, li, m), (_, _, t) in zip(res, tiles)
                if all(lines[li][mi] == snap[c] for mi, c in zip(m, t)))
    uniq, refs, seen = [], [], {}
    for t, li in zip(idx, attr):
        hit = None
        for ft, hf, vf in flips(t):
            if (ft, li) in seen:
                hit = (seen[(ft, li)], hf, vf)
                break
        if hit is None:
            seen[(t, li)] = len(uniq)
            uniq.append(t)
            hit = (len(uniq) - 1, 0, 0)
        refs.append(hit)
    vdp = lambda c: (c[0] << 1) | (c[1] << 5) | (c[2] << 9)
    pals = [[0] + [vdp(c) for c in l] + [0] * (cap - len(l)) for l, (_, cap) in zip(lines, LINES)]
    tw = []
    for t in uniq:
        for r in range(8):
            w = 0
            for c in range(8):
                w = (w << 4) | t[r * 8 + c]
            tw.append(w)
    # TILE_ATTR_FULL: pri<<15 | pal<<13 | vflip<<12 | hflip<<11 | index
    mp = [(LINES[li][0] << 13) | (vf << 12) | (hf << 11) | n for (n, hf, vf), li in zip(refs, attr)]
    with open(dst, "w") as f:
        f.write("/* Generated by tools/title-art.py from %s -- do not edit. */\n" % src)
        f.write("#ifndef UR_GENESIS_TITLE_H\n#define UR_GENESIS_TITLE_H\n")
        f.write("#define TITLE_NTILES %d\n" % len(uniq))
        f.write("/* palette lines: load colours 0..N-1 of each; PAL1 index 15 (gold ink) is kept */\n")
        for (ln, cap), pl in zip(LINES, pals):
            f.write(c_bytes("title_pal%d" % ln, pl, 16, "u16", "0x%03X") + "\n")
        f.write(c_bytes("title_tiles", tw, 8, "u32", "0x%08X") + "\n")
        f.write(c_bytes("title_map", mp, 20, "u16", "0x%04X") + "\n")
        f.write("#endif\n")
    print("%s: %d source colours -> lines %s, %d tiles, %d/%d tiles exact" % (
        dst, len(snap), [len(l) for l in lines], len(uniq), exact, len(tiles)))

if __name__ == "__main__":
    if len(sys.argv) != 4 or sys.argv[1] not in ("sms", "gg", "genesis"):
        sys.exit(__doc__)
    if sys.argv[1] == "genesis":
        do_genesis(sys.argv[2], sys.argv[3])
    else:
        do_sms(sys.argv[2], sys.argv[3], gg=sys.argv[1] == "gg")
