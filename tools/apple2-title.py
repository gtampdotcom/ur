#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Turn a 140x96 title picture into an Apple II double-hi-res screen file.

  tools/apple2-title.py art/title/apple2.png build/apple2/ur.pic [preview.png]

The picture is drawn in the 15 Apple II colours; each row is doubled to give
140x192 DHGR pixels (about square on screen). The logo is stamped first, as
three centred lines ("THE ROYAL" / "GAME OF" / a double-size "UR"), because the
side-by-side Game Gear layout is 152 pixels wide.

Output: 16384 bytes = the AUX half of DHGR page 2 ($4000-$5FFF image) then the
MAIN half, in the hi-res memory layout. src/apple2/title_loader.s (TITLE.SYSTEM)
reads the AUX half into main $4000, copies it to aux with AUXMOVE, then reads
the MAIN half over it.
"""
import importlib.util
import sys
from PIL import Image

sys.dont_write_bytecode = True      # no tools/__pycache__ from the import below
spec = importlib.util.spec_from_file_location("tl", "tools/title-logo.py")
tl = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tl)

# DHGR colour number (4 bits, first-displayed bit = bit 0) -> RGB
DHGR = {
    0: (0, 0, 0), 1: (64, 51, 127), 2: (14, 89, 64), 3: (27, 154, 254),
    4: (64, 76, 0), 5: (128, 128, 128), 6: (27, 203, 1), 7: (141, 217, 191),
    8: (114, 38, 64), 9: (228, 52, 254), 10: (128, 128, 128), 11: (191, 179, 255),
    12: (228, 101, 1), 13: (241, 166, 191), 14: (191, 204, 128), 15: (255, 255, 255),
}
GOLD_HI, GOLD_LO, OUTLINE = 14, 12, 0          # yellow, orange, black


def nearest(c):
    return min(DHGR, key=lambda k: sum((a - b) ** 2 for a, b in zip(c, DHGR[k])))


def stamp(px, mask, ox, oy):
    h, w = len(mask), len(mask[0])
    at = lambda x, y: 0 <= x < w and 0 <= y < h and mask[y][x]
    for y in range(-1, h + 2):
        for x in range(-1, w + 2):
            X, Y = ox + x, oy + y
            if not (0 <= X < 140 and 0 <= Y < 96):
                continue
            if at(x, y):
                px[Y][X] = GOLD_HI if y < (h + 1) // 2 else GOLD_LO
            elif any(at(x + dx, y + dy) for dx in (-1, 0, 1) for dy in (-1, 0, 1)) or \
                    at(x - 1, y - 1):
                px[Y][X] = OUTLINE


def row_base(y):
    return ((y & 7) << 10) + (((y >> 3) & 7) << 7) + (y >> 6) * 40


def main():
    src, dst = sys.argv[1], sys.argv[2]
    prev = sys.argv[3] if len(sys.argv) > 3 else None
    im = Image.open(src).convert("RGB")
    assert im.size == (140, 96), im.size
    px = [[nearest(im.getpixel((x, y))) for x in range(140)] for y in range(96)]
    g = tl.glyphs("art/title/font-atlas.png")
    l1, l2 = tl.mask_for("THE ROYAL", g), tl.mask_for("GAME OF", g)
    big = tl.mask_for("UR", g, scale=2, track=1)
    y = 3
    for m, gap in ((l1, 3), (l2, 3), (big, 0)):
        stamp(px, m, 70 - len(m[0]) // 2, y)
        y += len(m) + gap
    aux, mainb = bytearray(8192), bytearray(8192)
    for yy in range(192):
        row = px[yy // 2]
        bits = []
        for c in row:
            bits += [(c >> b) & 1 for b in range(4)]
        base = row_base(yy)
        for j in range(80):
            v = 0
            for b in range(7):
                v |= bits[j * 7 + b] << b
            if j & 1:
                mainb[base + (j >> 1)] = v
            else:
                aux[base + (j >> 1)] = v
    with open(dst, "wb") as f:
        f.write(bytes(aux) + bytes(mainb))
    print("%s: 16384 bytes, logo bottom y=%d of 96" % (dst, y))
    if prev:
        out = Image.new("RGB", (140, 192))
        for yy in range(192):
            for x in range(140):
                out.putpixel((x, yy), DHGR[px[yy // 2][x]])
        out.resize((560, 384), Image.NEAREST).save(prev)


if __name__ == "__main__":
    main()
