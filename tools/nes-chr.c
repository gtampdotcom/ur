/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Host tool: generate the NES / Famicom CHR-ROM (pattern table 0) for Ur.
 *
 * The NES port bypasses cc65's conio and drives the PPU directly, so it needs its
 * own CHR: an 8x8 HUD font (placed at ASCII codes, so put_str can write characters
 * straight through) plus the carved Standard-of-Ur board squares. Each square is
 * 4x4 tiles (32x32 px, one attribute block), generated procedurally here: lapis
 * tile with a white bevel, gold rosette, gold eye, white quincunx, white Light and
 * black Dark tokens, and the same five inside a gold selection frame. Repeated
 * tiles are stored once, from code 0x60 up; two tray-bead tiles follow.
 *
 * Tiles are 2bpp: 8 bytes of bit-plane 0 then 8 bytes of plane 1; a pixel's colour
 * index (0..3) is plane1:plane0. Colours come from the palette the renderer gives
 * each square via the attribute table (see src/nes/main.c).
 *
 * Emits a ca65 source (the CHARS segment, exactly 4 KB = pattern table 0) on stdout
 * and the square/bead tile map as a C header. Build + run:
 *   cc -o gen tools/nes-chr.c -lm && ./gen src/nes/board_tiles.h > src/nes/chr.s
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define NTILES 256
static unsigned char p0[NTILES][8];   /* plane 0 */
static unsigned char p1[NTILES][8];   /* plane 1 */

/* ---- 8x8 HUD font (only the glyphs Ur actually prints) -------------------- *
 * Each glyph is 8 rows of an 8-char string ('#', 'o' = colour 1; ' ' = 0). */
struct glyph { char c; const char *rows[8]; };
static const struct glyph FONT[] = {
 {'A',{"  ##    "," #  #   "," #  #   "," ####   "," #  #   "," #  #   "," #  #   ","        "}},
 {'B',{" ###    "," #  #   "," #  #   "," ###    "," #  #   "," #  #   "," ###    ","        "}},
 {'C',{"  ###   "," #   #  "," #      "," #      "," #      "," #   #  ","  ###   ","        "}},
 {'D',{" ###    "," #  #   "," #  #   "," #  #   "," #  #   "," #  #   "," ###    ","        "}},
 {'E',{" ####   "," #      "," #      "," ###    "," #      "," #      "," ####   ","        "}},
 {'F',{" ####   "," #      "," #      "," ###    "," #      "," #      "," #      ","        "}},
 {'G',{"  ###   "," #   #  "," #      "," # ##   "," #  #   "," #   #  ","  ###   ","        "}},
 {'H',{" #  #   "," #  #   "," #  #   "," ####   "," #  #   "," #  #   "," #  #   ","        "}},
 {'I',{"  ###   ","   #    ","   #    ","   #    ","   #    ","   #    ","  ###   ","        "}},
 {'J',{"   ###  ","    #   ","    #   ","    #   "," #  #   "," #  #   ","  ##    ","        "}},
 {'K',{" #  #   "," # #    "," ##     "," ##     "," # #    "," #  #   "," #  #   ","        "}},
 {'L',{" #      "," #      "," #      "," #      "," #      "," #      "," ####   ","        "}},
 {'M',{" #   #  "," ## ##  "," # # #  "," #   #  "," #   #  "," #   #  "," #   #  ","        "}},
 {'N',{" #   #  "," ##  #  "," # # #  "," #  ##  "," #   #  "," #   #  "," #   #  ","        "}},
 {'O',{"  ###   "," #   #  "," #   #  "," #   #  "," #   #  "," #   #  ","  ###   ","        "}},
 {'P',{" ###    "," #  #   "," #  #   "," ###    "," #      "," #      "," #      ","        "}},
 {'Q',{"  ###   "," #   #  "," #   #  "," #   #  "," # # #  "," #  #   ","  ## #  ","        "}},
 {'R',{" ###    "," #  #   "," #  #   "," ###    "," # #    "," #  #   "," #  #   ","        "}},
 {'S',{"  ###   "," #   #  "," #      ","  ###   ","     #  "," #   #  ","  ###   ","        "}},
 {'T',{" #####  ","   #    ","   #    ","   #    ","   #    ","   #    ","   #    ","        "}},
 {'U',{" #   #  "," #   #  "," #   #  "," #   #  "," #   #  "," #   #  ","  ###   ","        "}},
 {'V',{" #   #  "," #   #  "," #   #  "," #   #  "," #   #  ","  # #   ","   #    ","        "}},
 {'W',{" #   #  "," #   #  "," #   #  "," # # #  "," # # #  "," ## ##  "," #   #  ","        "}},
 {'X',{" #   #  "," #   #  ","  # #   ","   #    ","  # #   "," #   #  "," #   #  ","        "}},
 {'Y',{" #   #  "," #   #  ","  # #   ","   #    ","   #    ","   #    ","   #    ","        "}},
 {'Z',{" #####  ","     #  ","    #   ","   #    ","  #     "," #      "," #####  ","        "}},
 {'0',{"  ###   "," #   #  "," #  ##  "," # # #  "," ##  #  "," #   #  ","  ###   ","        "}},
 {'1',{"   #    ","  ##    ","   #    ","   #    ","   #    ","   #    ","  ###   ","        "}},
 {'2',{"  ###   "," #   #  ","     #  ","   ##   ","  #     "," #      "," #####  ","        "}},
 {'3',{" ####   ","     #  ","    #   ","   ##   ","     #  "," #   #  ","  ###   ","        "}},
 {'4',{"    #   ","   ##   ","  # #   "," #  #   "," #####  ","    #   ","    #   ","        "}},
 {'5',{" #####  "," #      "," ###    ","     #  ","     #  "," #   #  ","  ###   ","        "}},
 {'6',{"  ###   "," #      "," #      "," ###    "," #   #  "," #   #  ","  ###   ","        "}},
 {'7',{" #####  ","     #  ","    #   ","   #    ","  #     ","  #     ","  #     ","        "}},
 {'8',{"  ###   "," #   #  "," #   #  ","  ###   "," #   #  "," #   #  ","  ###   ","        "}},
 {'9',{"  ###   "," #   #  "," #   #  ","  ####  ","     #  ","     #  ","  ###   ","        "}},
 {' ',{"        ","        ","        ","        ","        ","        ","        ","        "}},
 {':',{"        ","   #    ","   #    ","        ","   #    ","   #    ","        ","        "}},
 {'!',{"   #    ","   #    ","   #    ","   #    ","   #    ","        ","   #    ","        "}},
 {'.',{"        ","        ","        ","        ","        ","   #    ","   #    ","        "}},
 {'-',{"        ","        ","        ","  ###   ","        ","        ","        ","        "}},
 {'+',{"        ","   #    ","   #    "," #####  ","   #    ","   #    ","        ","        "}},
 {'*',{"        "," # # #  ","  ###   "," #####  ","  ###   "," # # #  ","        ","        "}},
 {'>',{" #      ","  #     ","   #    ","    #   ","   #    ","  #     "," #      ","        "}},
 {'(',{"   ##   ","  #     "," #      "," #      "," #      ","  #     ","   ##   ","        "}},
 {')',{"  ##    ","    #   ","     #  ","     #  ","     #  ","    #   ","  ##    ","        "}},
 {'/',{"     #  ","     #  ","    #   ","   #    ","  #     "," #      "," #      ","        "}},
};

static void set_font(void)
{
    int g, y, x;
    for (g = 0; g < (int)(sizeof FONT / sizeof FONT[0]); g++) {
        int t = (unsigned char)FONT[g].c;
        for (y = 0; y < 8; y++)
            for (x = 0; x < 8; x++)
                if (FONT[g].rows[y][x] != ' ')
                    p0[t][y] |= (unsigned char)(0x80 >> x);   /* colour 1 */
    }
}

/* ---- procedural 4x4-tile (32x32) board squares --------------------------- *
 * Colour indices (the renderer's palettes, src/nes/main.c):
 *   0 backdrop black (gaps, Dark token body, rims)   1 white (bevel, studs, pearls,
 *   Light token)   2 tile body (lapis in P0, green in P2 = legal landing)   3 gold.
 * A square is one 32x32 attribute block, so it takes exactly one palette. Tiles
 * that repeat across squares are stored once (dedupe), from code 0x60 upward. */
#include <math.h>
static int B[32][32];
static int nexttile = 0x60;

static int tile_code(const unsigned char *a, const unsigned char *b)
{
    int t;
    for (t = 0x60; t < nexttile; t++)
        if (!memcmp(p0[t], a, 8) && !memcmp(p1[t], b, 8)) return t;
    if (t >= NTILES) { fprintf(stderr, "out of tiles\n"); exit(1); }
    memcpy(p0[t], a, 8); memcpy(p1[t], b, 8);
    return nexttile++;
}

/* pack B[] into 16 tiles, row-major, recording their codes in out[16] */
static void pack32(int *out)
{
    int tx, ty, y, x, c;
    unsigned char a[8], b[8];
    for (ty = 0; ty < 4; ty++)
        for (tx = 0; tx < 4; tx++) {
            memset(a, 0, 8); memset(b, 0, 8);
            for (y = 0; y < 8; y++)
                for (x = 0; x < 8; x++) {
                    c = B[ty * 8 + y][tx * 8 + x];
                    if (c & 1) a[y] |= (unsigned char)(0x80 >> x);
                    if (c & 2) b[y] |= (unsigned char)(0x80 >> x);
                }
            *out++ = tile_code(a, b);
        }
}

static double rad(int x, int y, double *ang)
{
    double dx = x - 14.5, dy = y - 14.5;
    *ang = atan2(dy, dx);
    return sqrt(dx * dx + dy * dy);
}

static int motif(int kind, int x, int y)
{
    double a, r = rad(x, y, &a);
    int i;
    static const double sx[5] = {-7.5, 7.5, 0, -7.5, 7.5}, sy[5] = {-7.5, -7.5, 0, 7.5, 7.5};
    switch (kind) {
    case 0:                                         /* white quincunx studs */
        for (i = 0; i < 5; i++)
            if (hypot(x - 14.5 - sx[i], y - 14.5 - sy[i]) <= 2.7) return 1;
        return -1;
    case 1:                                         /* gold eye + white pupil */
        if (r <= 4.2) return 1;
        if (r >= 7.6 && r <= 11.6) return 3;
        return -1;
    case 2:                                         /* gold 8-petal rosette */
        if (r <= 3.4) return 1;
        if (r <= 5.0) return 3;
        if (r <= 12.8 * (0.36 + 0.64 * fabs(cos(4 * a)))) return 3;
        return -1;
    case 3:                                         /* Light: white, black rim + pip */
        if (r <= 2.6) return 0;
        if (r <= 11.2) return 1;
        if (r <= 13.0) return 0;
        return -1;
    case 4:                                         /* Dark: black, white rim + pip */
        if (r <= 2.6) return 1;
        if (r <= 10.4) return 0;
        if (r <= 12.6) return 1;
        return -1;
    }
    return -1;
}

static void square(int kind, int sel, int *out)
{
    int x, y, m;
    for (y = 0; y < 32; y++)
        for (x = 0; x < 32; x++) {
            if (x >= 30 || y >= 30)                       B[y][x] = 0;  /* gap   */
            else if (sel && (x < 2 || y < 2 || x >= 28 || y >= 28)) B[y][x] = 3;  /* frame */
            else if (x < 2 || y < 2)                      B[y][x] = 1;  /* bevel */
            else {
                m = motif(kind, x, y);
                B[y][x] = m < 0 ? 2 : m;
            }
        }
    pack32(out);
}

static int bead(int dark)
{
    unsigned char a[8], b[8];
    int x, y;
    double r;
    memset(a, 0, 8); memset(b, 0, 8);
    for (y = 0; y < 8; y++)
        for (x = 0; x < 8; x++) {
            r = hypot(x - 3.5, y - 3.5);
            if (r <= 3.4 && !(dark && r < 2.0)) a[y] |= (unsigned char)(0x80 >> x);
        }
    return tile_code(a, b);
}

static int SETS[10][16];

static void emit(void)
{
    int t, i;
    printf("; SPDX-License-Identifier: GPL-3.0-or-later\n");
    printf("; Generated by tools/nes-chr.c -- do not hand-edit.\n");
    printf("; NES CHR-ROM pattern table 0: HUD font (ASCII) + carved board cells.\n");
    printf(".segment \"CHARS\"\n");
    for (t = 0; t < NTILES; t++) {
        printf(".byte ");
        for (i = 0; i < 8; i++) printf("$%02X%s", p0[t][i], i < 7 ? "," : "");
        printf("  ; tile $%02X plane0\n", t);
        printf(".byte ");
        for (i = 0; i < 8; i++) printf("$%02X%s", p1[t][i], i < 7 ? "," : "");
        printf("\n");
    }
}

int main(int argc, char **argv)
{
    int k, i, bl, bd;
    FILE *h;
    memset(p0, 0, sizeof p0); memset(p1, 0, sizeof p1);
    set_font();
    for (k = 0; k < 10; k++)
        square(k % 5, k >= 5, SETS[k]);
    bl = bead(0); bd = bead(1);
    emit();
    if (argc > 1 && (h = fopen(argv[1], "w")) != NULL) {
        fprintf(h, "/* Generated by tools/nes-chr.c - do not edit. */\n");
        fprintf(h, "/* Board squares: 4x4 tiles each, row-major. %d tiles used (0x60..0x%02X). */\n",
                nexttile - 0x60, nexttile - 1);
        fprintf(h, "#define T_BEAD_L 0x%02X\n#define T_BEAD_D 0x%02X\n", bl, bd);
        fprintf(h, "/* [set]: 0 dots, 1 eye, 2 rose, 3 Light, 4 Dark; +5 = gold frame */\n");
        fprintf(h, "static const unsigned char board_sets[10][16] = {\n");
        for (k = 0; k < 10; k++) {
            fprintf(h, "    {");
            for (i = 0; i < 16; i++) fprintf(h, "0x%02X%s", SETS[k][i], i < 15 ? "," : "");
            fprintf(h, "},\n");
        }
        fprintf(h, "};\n");
        fclose(h);
    }
    fprintf(stderr, "%d board tiles\n", nexttile - 0x60);
    return 0;
}
