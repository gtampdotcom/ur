#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Stamp the "THE ROYAL GAME OF / UR" logo onto a title picture.

  tools/title-logo.py sms     art/title/sms.png     build/title-sms.png
  tools/title-logo.py genesis art/title/genesis.png build/title-genesis.png
  tools/title-logo.py gg      art/title/gg.png      build/title-gg.png
  tools/title-logo.py pc      art/title/genesis.png build/title-pc.png

Letters come from art/title/font-atlas.png (a PixelLab create_font atlas: 8x10
cells of 16px, black glyphs on transparent, in the order of ORDER below), so
the spelling is exact. Each letter gets a gold gradient, a dark outline and a
drop shadow in colours the console can show. "UR" is drawn three times the
size under the small line; on the Game Gear's 160px screen the small line is
split ("THE ROYAL" / "GAME OF") and stacked beside a double-size "UR".
gg: the picture is first cut to 16 colours minus the logo's, in 12-bit colour,
so that picture + logo fit the Game Gear's 16-colour background palette.
pc: the Genesis picture cropped to 320x200 (sky above, sand below) for the
DOS, Atari ST/STe/TT/Falcon and Amiga titles (tools/title-pc.py converts it).
The result then goes through tools/title-art.py like any title picture.
"""
import sys
from PIL import Image

ORDER = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.,!?:;'\"-+()0123456789/%*=_$"
CELL = 16

# colour ramps, top of the letter to bottom; outline; shadow
STYLE = {
    "sms":     dict(ramp=[(255, 255, 170), (255, 255, 85), (255, 170, 0), (255, 170, 0), (170, 85, 0)],
                    outline=(85, 0, 0), shadow=(0, 0, 0)),
    "genesis": dict(ramp=[(252, 252, 180), (252, 216, 108), (252, 180, 36), (216, 144, 36), (144, 72, 0)],
                    outline=(72, 0, 0), shadow=(0, 0, 0)),
    "gg":      dict(ramp=[(255, 255, 187), (255, 204, 68), (221, 136, 17), (153, 68, 0)],
                    outline=(68, 0, 0), shadow=(0, 0, 0)),
}
STYLE["pc"] = STYLE["genesis"]
LAYOUT = {           # (top y of the small line, gap, centre x)
    "sms": (3, 2, 128),
    "genesis": (4, 3, 160),
    "gg": (4, 2, 80),
    "pc": (3, 3, 160),
}
CROP = {"pc": (0, 14, 320, 214)}     # the Genesis picture is 320x224

def glyphs(path):
    at = Image.open(path).convert("RGBA")
    out = {}
    for i, ch in enumerate(ORDER):
        cx, cy = (i % 8) * CELL, (i // 8) * CELL
        m = [[at.getpixel((cx + x, cy + y))[3] > 127 for x in range(CELL)] for y in range(CELL)]
        cols = [x for x in range(CELL) if any(m[y][x] for y in range(CELL))]
        out[ch] = (m, (min(cols), max(cols)) if cols else (0, 4))
    return out

def mask_for(text, g, scale=1, space=5, track=1):
    """-> 2-D bool mask of the text (shared baseline: whole 16px cells)."""
    parts = []
    for ch in text:
        if ch == " ":
            parts.append([[False] * space for _ in range(CELL)])
            continue
        m, (x0, x1) = g[ch]
        parts.append([row[x0:x1 + 1] + [False] * track for row in m])
    rows = [sum((p[y] for p in parts), []) for y in range(CELL)]
    while rows and not any(rows[0]):
        rows.pop(0)
    while rows and not any(rows[-1]):
        rows.pop()
    if scale > 1:
        rows = [[v for v in r for _ in range(scale)] for r in rows for _ in range(scale)]
    return rows

def stamp(im, mask, ox, oy, st):
    h, w = len(mask), len(mask[0])
    at = lambda x, y: 0 <= x < w and 0 <= y < h and mask[y][x]
    px = im.load()
    ramp = st["ramp"]
    for y in range(-1, h + 3):
        for x in range(-1, w + 3):
            X, Y = ox + x, oy + y
            if not (0 <= X < im.width and 0 <= Y < im.height):
                continue
            if at(x, y):
                px[X, Y] = ramp[min(len(ramp) - 1, y * len(ramp) // h)]
            elif any(at(x + dx, y + dy) for dx in (-1, 0, 1) for dy in (-1, 0, 1)):
                px[X, Y] = st["outline"]
            elif at(x - 2, y - 2) or at(x - 1, y - 2) or at(x - 2, y - 1):
                px[X, Y] = st["shadow"]

def main():
    if len(sys.argv) != 4 or sys.argv[1] not in STYLE:
        sys.exit(__doc__)
    tgt, src, dst = sys.argv[1:]
    g = glyphs("art/title/font-atlas.png")
    im = Image.open(src).convert("RGB")
    if tgt in CROP:
        im = im.crop(CROP[tgt])
    top, gap, cx = LAYOUT[tgt]
    if tgt == "gg":
        st = STYLE[tgt]
        logo = set(st["ramp"]) | {st["outline"], st["shadow"]}
        q = im.quantize(colors=16 - len(logo), method=Image.Quantize.MEDIANCUT,
                        dither=Image.Dither.NONE).convert("RGB")
        im = q.point(lambda v: (v + 8) // 17 * 17)          # 12-bit: 16 levels
        l1, l2 = mask_for("THE ROYAL", g), mask_for("GAME OF", g)
        big = mask_for("UR", g, scale=2, track=1)
        w = max(len(l1[0]), len(l2[0])) + 6 + len(big[0])
        x0 = cx - w // 2
        stamp(im, l1, x0, top, st)
        stamp(im, l2, x0 + (len(l1[0]) - len(l2[0])) // 2, top + len(l1) + gap + 1, st)
        stamp(im, big, x0 + w - len(big[0]), top + 1, st)
        im.save(dst)
        print("%s: logo %dx%d, bottom y=%d, %d colours" % (dst, w, len(big), top + 1 + len(big) + 3,
              len(im.getcolors(1 << 24))))
        return
    small = mask_for("THE ROYAL GAME OF", g)
    big = mask_for("UR", g, scale=3, track=1)
    stamp(im, small, cx - len(small[0]) // 2, top, STYLE[tgt])
    stamp(im, big, cx - len(big[0]) // 2, top + len(small) + gap + 2, STYLE[tgt])
    im.save(dst)
    print("%s: small line %dx%d, UR %dx%d, logo bottom y=%d" % (
        dst, len(small[0]), len(small), len(big[0]), len(big), top + len(small) + gap + 2 + len(big) + 3))

if __name__ == "__main__":
    main()
