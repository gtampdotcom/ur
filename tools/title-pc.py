#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Convert the 320x200 title picture into src/common/title_pc.h.

  tools/title-logo.py pc art/title/genesis.png build/title-pc.png
  tools/title-pc.py build/title-pc.png src/common/title_pc.h

The header holds the picture twice, each row run-length coded (PackBits: a
byte n < 128 is followed by n+1 literal indices, n >= 128 by one index repeated
n-126 times; runs never cross a row):

* full colour (TITLE_WANT_FULL): every colour of the picture, at most 128,
  as 8-bit RGB. DOS VGA and the TT load these at palette 128+; the Falcon
  converts them to RGB565.
* 16 colours (TITLE_WANT_16): for the ST, STe and Amiga, whose title shares
  the game's 16-colour palette slots. The colours the menu text uses keep
  their slots (1 shell, 2 gold, 7 white, 8 grey, 10 shadow), so the text code
  needs no change; the picture gets the other 11 and may also use those 5.
  Slot 0 (the ST/STe border colour) gets the darkest sky colour.
  The 8-bit values are ready for 12-bit (STe, Amiga: >>4) or 9-bit (ST: >>5).

Each port defines TITLE_WANT_FULL and/or TITLE_WANT_16 (and TITLE_FAR on DOS)
before including it.
"""
import sys
from collections import Counter
from PIL import Image

W, H = 320, 200
# the text colours, in the 16-colour game palette's own slots (STe/Amiga values)
FIXED = {1: (0xFF, 0xEE, 0xBB), 2: (0xFF, 0xAA, 0x22), 7: (0xFF, 0xFF, 0xFF),
         8: (0x88, 0x99, 0x88), 10: (0x00, 0x11, 0x22)}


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


def d2(a, b):
    return sum((p - q) ** 2 for p, q in zip(a, b))


def snap12(c):
    return tuple(min(255, (v + 8) // 17 * 17) for v in c)


def quant16(counts):
    """k-means (in Lab, weighted by pixel count) to 11 free slots + FIXED."""
    cols = list(counts)
    free = [s for s in range(16) if s not in FIXED]
    # seed: the most common colours that are not near a fixed one
    seeds = []
    for c, _ in counts.most_common():
        if all(d2(lab(c), lab(f)) > 60 for f in FIXED.values()) and \
           all(d2(lab(c), lab(s)) > 60 for s in seeds):
            seeds.append(c)
        if len(seeds) == len(free):
            break
    while len(seeds) < len(free):
        seeds.append(cols[len(seeds) % len(cols)])
    cent = {s: lab(seeds[i]) for i, s in enumerate(free)}
    for s, c in FIXED.items():
        cent[s] = lab(c)
    for _ in range(30):
        acc = {s: [0.0, 0.0, 0.0, 0] for s in free}
        assign = {}
        for c in cols:
            s = min(cent, key=lambda k: d2(lab(c), cent[k]))
            assign[c] = s
            if s in acc:
                n = counts[c]
                a = acc[s]
                for i in range(3):
                    a[i] += c[i] * n
                a[3] += n
        for s in free:
            a = acc[s]
            if a[3]:
                cent[s] = lab(snap12(tuple(int(a[i] / a[3]) for i in range(3))))
    rgb = {}
    for s in free:
        a = acc[s]
        rgb[s] = snap12(tuple(int(a[i] / a[3]) for i in range(3))) if a[3] else (0, 0, 0)
    # slot 0 is also the ST/STe border colour: give it the darkest (night sky)
    dark = min(free, key=lambda k: lab(rgb[k])[0])
    rgb[0], rgb[dark] = rgb[dark], rgb[0]
    rgb.update(FIXED)
    # final assignment against the snapped colours
    assign = {c: min(rgb, key=lambda k: d2(lab(c), lab(rgb[k]))) for c in cols}
    return [rgb[s] for s in range(16)], assign


def packbits(row):
    out, i, n = [], 0, len(row)
    while i < n:
        j = i
        while j + 1 < n and row[j + 1] == row[i] and j - i < 128:
            j += 1
        if j - i >= 1:                       # a run of 2..129
            out += [126 + (j - i + 1), row[i]]
            i = j + 1
            continue
        lit = [row[i]]
        i += 1
        while i < n and len(lit) < 128 and not (i + 1 < n and row[i + 1] == row[i]):
            lit.append(row[i])
            i += 1
        out += [len(lit) - 1] + lit
    return out


def carray(f, ctype, name, data, per=20):
    f.write("static const %s %s[%d] = {\n" % (ctype, name, len(data)))
    for i in range(0, len(data), per):
        f.write("    " + ",".join(str(v) for v in data[i:i + per]) + ",\n")
    f.write("};\n")


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    src, dst = sys.argv[1:]
    im = Image.open(src).convert("RGB")
    if im.size != (W, H):
        sys.exit("title-pc: expected %dx%d, got %dx%d" % ((W, H) + im.size))
    px = list(im.getdata())
    counts = Counter(px)
    if len(counts) > 128:
        sys.exit("title-pc: %d colours, at most 128" % len(counts))
    full = sorted(counts, key=lambda c: -counts[c])
    fidx = {c: i for i, c in enumerate(full)}
    pal16, a16 = quant16(counts)
    rle_full, rle_16 = [], []
    for y in range(H):
        row = px[y * W:(y + 1) * W]
        rle_full += packbits([fidx[c] for c in row])
        rle_16 += packbits([a16[c] for c in row])
    with open(dst, "w") as f:
        f.write("/* Generated by tools/title-pc.py from %s -- do not edit.\n"
                " * See the tool for the format. */\n" % src)
        f.write("#ifndef TITLE_FAR\n#define TITLE_FAR\n#endif\n")
        f.write("#define TITLE_W %d\n#define TITLE_H %d\n" % (W, H))
        f.write("#ifdef TITLE_WANT_FULL\n#define TITLE_NCOL %d\n" % len(full))
        carray(f, "unsigned char", "title_rgb", [v for c in full for v in c], 24)
        carray(f, "unsigned char TITLE_FAR", "title_rle", rle_full)
        f.write("#endif\n#ifdef TITLE_WANT_16\n")
        carray(f, "unsigned char", "title16_rgb", [v for c in pal16 for v in c], 24)
        carray(f, "unsigned char TITLE_FAR", "title16_rle", rle_16)
        f.write("#endif\n")
        f.write('''
/* Unpack one row (TITLE_W indices) from *p, advancing it. */
static void title_row(const unsigned char TITLE_FAR **p, unsigned char *row)
{
    const unsigned char TITLE_FAR *s = *p;
    int x = 0, n;
    while (x < TITLE_W) {
        n = *s++;
        if (n < 128) { for (n++; n; n--) row[x++] = *s++; }
        else { unsigned char v = *s++; for (n -= 126; n; n--) row[x++] = v; }
    }
    *p = s;
}
''')
    err = sum(d2(lab(c), lab(pal16[a16[c]])) ** 0.5 * counts[c] for c in counts) / len(px)
    print("%s: %d colours, full %d bytes, 16-colour %d bytes (mean dE %.1f)" % (
        dst, len(full), len(rle_full), len(rle_16), err))
    im16 = Image.new("RGB", (W, H))
    im16.putdata([pal16[a16[c]] for c in px])
    im16.save("build/title-pc16.png")          # preview of the 16-colour version


if __name__ == "__main__":
    main()
