/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Sega Master System (Z80 / z88dk +sms) — Royal Game of Ur, offline ROM.
 *
 * The SMS is the most graphically capable of the Ur ports (64-colour palette, 32
 * on-screen, 16 colours per 8x8 4bpp tile, two palettes, 64 sprites), so this is
 * the designated showpiece: a "Standard of Ur" treatment — lapis-lazuli field,
 * gold, shell-white and carnelian red; carved beveled stone cells, 8-point gold
 * rosette flowers, and shaded round tokens, on the authentic horizontal H-board
 * (3 rows x 8 columns). See src/sms/CLAUDE.md.
 *
 * Rendered through z88dk's classic <sms.h> Mode-4 VDP API (the only path that links
 * on this z88dk: classic sms_clib + sccz80, no devkitSMS/newlib SMS lib). The board
 * tiles are generated procedurally at boot (a 16x16 colour grid -> four 4bpp tiles)
 * rather than stored as art. SN76489 sound + control-pad input. No FujiNet. Reuses
 * src/common; structured like src/adam (game.turn drives the loop; human_turn /
 * computer_turn each return `over`). Build: makefiles/sms.mk -> build/sms/ur.sms.
 */
#include <stdint.h>
#include <sms.h>

#include "ur.h"
#include "ur_game.h"        /* shared local-game controller + plat.h interface */
#include "font8.h"
#include "sound.h"
#include "music.h"          /* the Hurrian Hymn melody (shared) */

/* ---- palette (Standard of Ur materials) -------------------------------- *
 * SMS colour byte = %00BBGGRR (2 bits each). Bank 0 is the board/text palette;
 * bank 1 (reached per-tile via the name-table BKG_ATTR_SPRPAL bit) gives a second
 * "ink" so the white font tiles can render gold for the title. Index 1 == white so
 * the 1bpp font (which always lands on colour index 1) reads as white text. */
enum {
    C_FIELD = 0,    /* lapis field / backdrop  */
    C_WHITE,        /* 1 - font text           */
    C_FACE,         /* 2 - cell face (lapis)   */
    C_HI,           /* 3 - bevel highlight     */
    C_SH,           /* 4 - bevel shadow        */
    C_GOLD,         /* 5 - gold                */
    C_SHELL,        /* 6 - shell / cream       */
    C_RED,          /* 7 - carnelian           */
    C_GREY,         /* 8 - token shadow        */
    C_DGOLD,        /* 9 - dark gold           */
    C_GREEN2,       /* 10 - highlight cell face (green)  */
    C_GRNHI,        /* 11 - highlight bevel highlight    */
    C_GRNSH,        /* 12 - highlight bevel shadow       */
    C_SAND          /* 13 - sandstone (the slab under the board) */
};
static const unsigned char palette0[16] = {
    0x10, 0x3F, 0x20, 0x35, 0x00, 0x0B, 0x2F, 0x03, 0x15, 0x06,
    0x0C, 0x0E, 0x04,         /* [10..12] = green face / hi / shadow: move-dest tint */
    0x1B, 0,0                 /* [13] = sandstone; its light/dark are SHELL/DGOLD */
};
/* CRAM 16..31: doubles as the BG "bank 1" (index 0 = field backdrop, index 1 =
 * gold for INK_GOLD title text) AND the sprite palette for the gliding tokens.
 * 2=shell 3=lapis 4=highlight 5=shadow 6=grey 7=white. */
static const unsigned char palette1[16] = {
    0x10, 0x0B, 0x2F, 0x20, 0x35, 0x00, 0x15, 0x3F,
    0,0,0,0,0,0,0,0
};
/* sprite-palette colour indices (into CRAM 16..31) used by the token sprites */
enum { S_GOLD = 1, S_SHELL, S_LAPIS, S_HI, S_SH, S_GREY, S_WHITE };

#define INK_WHITE 0x0000
#define INK_GOLD  BKG_ATTR_SPRPAL          /* per-tile -> palette bank 1 */

/* tile allocation (font occupies 0..95). Each board cell is 16x16 = 4 tiles. */
#define TILE_CELL  FONT8_COUNT             /* 4: plain carved cell (fallback) */
#define TILE_ROSE  (FONT8_COUNT + 4)       /* 4: gold 8-point rosette flower  */
#define TILE_DOTS  (FONT8_COUNT + 8)       /* 4: five-dot quincunx (lanes)    */
#define TILE_EYE   (FONT8_COUNT + 12)      /* 4: bullseye "eye" (shared lane) */
#define TILE_TOKL  (FONT8_COUNT + 16)      /* 4: 16x16 shell token            */
#define TILE_TOKD  (FONT8_COUNT + 20)      /* 4: 16x16 lapis token            */
#define TILE_TRYL  (FONT8_COUNT + 24)      /* 1: 8x8 shell tray bead          */
#define TILE_TRYD  (FONT8_COUNT + 25)      /* 1: 8x8 lapis tray bead          */
#define TILE_SPRL  (FONT8_COUNT + 26)      /* 4: shell token, sprite palette  */
#define TILE_SPRD  (FONT8_COUNT + 30)      /* 4: lapis token, sprite palette  */
/* green-tinted copies of the three motif cells — the move-destination highlight
 * (carved stone recoloured green, the gold motif kept on top). */
#define TILE_GROSE (FONT8_COUNT + 34)      /* 4: green-tinted rosette */
#define TILE_GDOTS (FONT8_COUNT + 38)      /* 4: green-tinted quincunx */
#define TILE_GEYE  (FONT8_COUNT + 42)      /* 4: green-tinted eye */
/* sandstone slab behind the board: a 32x32 block pattern = 4x4 tiles */
#define TILE_SAND  (FONT8_COUNT + 46)      /* 16 */

/* SMS VDP R1: bit6 = display enable, bit7 = (legacy, kept set); no frame IRQ. */
#define display_on()   vdp_set_reg(0x01, 0xC0)
#define display_off()  vdp_set_reg(0x01, 0x80)

static void sprites_off(void);              /* defined with the animation code */

static unsigned int ink = INK_WHITE;        /* current text ink */
static void set_ink(unsigned int a) { ink = a; }

/* ---- procedural tiles: a 16x16 colour grid baked into four 4bpp tiles --- */
static unsigned char grid[256];             /* 16x16 colour indices (0..15) */
static unsigned char tbuf[32];              /* one packed 4bpp tile         */

/* a title picture exists for this build (SMS: title.h, Game Gear: title_gg.h) */
#if (defined(UR_SMS_TITLE) && !defined(UR_GG)) || (defined(UR_GG_TITLE) && defined(UR_GG))
#define UR_TITLE_PIC 1
#endif

#ifdef UR_TITLE_PIC
/* The title picture overwrites the board tiles in VRAM. Building them again
 * takes seconds on the Z80, so load_quad() keeps a RAM copy to reload from. */
#define BOARD_TILES (TILE_SAND + 16 - TILE_CELL)
static unsigned char board_cache[BOARD_TILES * 32];
#endif

/* Pack the 8x8 region of `grid` at (sx,sy) into a planar 4bpp tile and load it. */
static void load_quad(unsigned char sx, unsigned char sy, unsigned int tno)
{
    unsigned char r, c, p;
    unsigned int byte;
    for (r = 0; r < 8; r++)
        for (p = 0; p < 4; p++) {
            byte = 0;
            for (c = 0; c < 8; c++) {
                unsigned char v = grid[((sy + r) << 4) + sx + c];
                if ((v >> p) & 1) byte |= (0x80u >> c);
            }
            tbuf[(r << 2) + p] = (unsigned char)byte;
        }
    load_tiles(tbuf, tno, 1, 4);
#ifdef UR_TITLE_PIC
    if (tno >= TILE_CELL && tno < TILE_CELL + BOARD_TILES) {
        unsigned char *d = &board_cache[(tno - TILE_CELL) << 5];
        for (r = 0; r < 32; r++) d[r] = tbuf[r];
    }
#endif
}
/* Load the whole 16x16 grid as four consecutive tiles (TL, TR, BL, BR). */
static void load_cell16(unsigned int first)
{
    load_quad(0, 0, first);
    load_quad(8, 0, first + 1);
    load_quad(0, 8, first + 2);
    load_quad(8, 8, first + 3);
}

static void build_carved(void)              /* raised, beveled lapis tile */
{
    unsigned char x, y, v;
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++) {
            v = C_FACE;
            if (x >= 14 || y >= 14) v = C_SH;     /* bottom/right shadow */
            if (x <= 1  || y <= 1)  v = C_HI;     /* top/left highlight  */
            grid[(y << 4) + x] = v;
        }
}

static void build_rosette(void)             /* 8-point gold star on lapis */
{
    signed char x, y;
    int dx, dy, r2;
    unsigned char v;
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++) {
            v = C_FACE;
            if (x >= 14 || y >= 14) v = C_SH;
            if (x <= 1  || y <= 1)  v = C_HI;
            dx = 2 * x - 15; dy = 2 * y - 15;
            r2 = dx * dx + dy * dy;
            /* bars + diagonals through centre, clipped to a radius -> 8 points */
            if ((x == 7 || x == 8 || y == 7 || y == 8 || dx == dy || dx == -dy)
                && r2 <= 150)
                v = C_GOLD;
            if (r2 <= 12) v = C_SHELL;           /* shell pearl centre */
            grid[(y << 4) + x] = v;
        }
}

/* Fill `grid` with the plain carved cell (used as the base for decorated cells). */
static void grid_carved(void)
{
    unsigned char x, y, v;
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++) {
            v = C_FACE;
            if (x >= 14 || y >= 14) v = C_SH;
            if (x <= 1  || y <= 1)  v = C_HI;
            grid[(y << 4) + x] = v;
        }
}

/* Stamp a small filled diamond of colour `c` centred at (cx,cy), radius ~rad. */
static void stamp_dot(unsigned char cx, unsigned char cy, unsigned char rad, unsigned char c)
{
    signed char x, y;
    for (y = (signed char)(cy - rad); y <= (signed char)(cy + rad); y++)
        for (x = (signed char)(cx - rad); x <= (signed char)(cx + rad); x++)
            if (x >= 0 && x < 16 && y >= 0 && y < 16) {
                signed char dx = (signed char)(x - cx), dy = (signed char)(y - cy);
                if (dx < 0) dx = (signed char)-dx;
                if (dy < 0) dy = (signed char)-dy;
                if (dx + dy <= (signed char)rad) grid[(y << 4) + x] = c;
            }
}

/* Five-dot quincunx — the carved cell with shell studs at centre + corners and a
 * gold centre, echoing the dotted squares of the real Standard of Ur board. */
static void build_dots(void)
{
    grid_carved();
    stamp_dot(4, 4, 1, C_SHELL);  stamp_dot(11, 4, 1, C_SHELL);
    stamp_dot(4, 11, 1, C_SHELL); stamp_dot(11, 11, 1, C_SHELL);
    stamp_dot(7, 7, 2, C_SHELL);  stamp_dot(7, 7, 1, C_GOLD);
}

/* Bullseye "eye" — concentric gold ring with a shell pearl centre, for the shared
 * middle lane so it reads distinctly from the private rows. */
static void build_eye(void)
{
    signed char x, y;
    int dx, dy, r2;
    grid_carved();
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++) {
            dx = 2 * x - 15; dy = 2 * y - 15;
            r2 = dx * dx + dy * dy;
            if (r2 > 60 && r2 <= 120) grid[(y << 4) + x] = C_GOLD;   /* ring  */
            else if (r2 <= 14)        grid[(y << 4) + x] = C_SHELL;  /* pearl */
        }
}

/* A shaded round token filling the 16x16 cell: an outline ring (shell inlay,
 * so dark pieces pop on the lapis field) around a body with a top-left highlight,
 * bottom-right shadow, and a centre pip. */
static void build_token16(unsigned char body, unsigned char hi, unsigned char sh,
                          unsigned char pip, unsigned char ring, unsigned int first)
{
    signed char x, y;
    int dx, dy, r2;
    unsigned char v;
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++) {
            dx = 2 * x - 15; dy = 2 * y - 15;
            r2 = dx * dx + dy * dy;
            v = C_FIELD;                          /* corners = field (lapis) */
            if (r2 <= 215) {
                v = ring;                         /* outer rim */
                if (r2 <= 150) {
                    v = body;
                    if (dx + dy <= -8) v = hi;    /* top-left sheen    */
                    if (dx + dy >=  12) v = sh;   /* bottom-right edge */
                }
            }
            if (r2 <= 16) v = pip;                /* centre pip */
            grid[(y << 4) + x] = v;
        }
    load_cell16(first);
}

/* An 8x8 tray bead (single tile) with an outline ring. */
static void build_bead8(unsigned char body, unsigned char hi, unsigned char sh,
                        unsigned char ring, unsigned int tno)
{
    signed char x, y;
    int dx, dy, r2;
    unsigned char v;
    for (y = 0; y < 8; y++)
        for (x = 0; x < 8; x++) {
            dx = 2 * x - 7; dy = 2 * y - 7;
            r2 = dx * dx + dy * dy;
            v = C_FIELD;
            if (r2 <= 49) {
                v = ring;
                if (r2 <= 28) {
                    v = body;
                    if (dx + dy <= -4) v = hi;
                    if (dx + dy >=  6) v = sh;
                }
            }
            grid[(y << 4) + x] = v;
        }
    load_quad(0, 0, tno);
}

/* Recolour a just-built motif cell's carved STONE to green (face/highlight/shadow),
 * keeping the gold/shell motif on top — the move-destination "tinted tile". */
static void greenify(void)
{
    unsigned int i;
    for (i = 0; i < 256; i++) {
        if      (grid[i] == C_FACE) grid[i] = C_GREEN2;
        else if (grid[i] == C_HI)   grid[i] = C_GRNHI;
        else if (grid[i] == C_SH)   grid[i] = C_GRNSH;
    }
}

/* Sandstone: staggered 32x16 blocks with dark mortar joints, a light top/left
 * edge and sparse grain. Builds quadrant (qx,qy) of the 32x32 repeat into grid. */
static void build_sand(unsigned char qx, unsigned char qy)
{
    unsigned char x, y, X, Y, xx, yy, v;
    unsigned int h;
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++) {
            X = (unsigned char)((qx << 4) + x);
            Y = (unsigned char)((qy << 4) + y);
            yy = Y & 15;
            xx = (unsigned char)((X + ((Y & 16) ? 16 : 0)) & 31);
            h = (unsigned int)(X * 37u + Y * 91u + X * Y) % 23u;
            if (yy == 15 || xx == 31)    v = C_DGOLD;      /* mortar joint */
            else if (yy == 0 || xx == 0) v = C_SHELL;      /* lit edge     */
            else if (h == 0)             v = C_DGOLD;      /* grain        */
            else if (h == 7)             v = C_SHELL;
            else                         v = C_SAND;
            grid[(y << 4) + x] = v;
        }
}
static void load_sand(void)
{
    unsigned char q;
    for (q = 0; q < 4; q++) {               /* quadrant q -> 2x2 of the 4x4 tiles */
        build_sand((unsigned char)(q & 1), (unsigned char)(q >> 1));
        load_quad(0, 0, TILE_SAND + ((q >> 1) << 3) + ((q & 1) << 1));
        load_quad(8, 0, TILE_SAND + ((q >> 1) << 3) + ((q & 1) << 1) + 1);
        load_quad(0, 8, TILE_SAND + ((q >> 1) << 3) + ((q & 1) << 1) + 4);
        load_quad(8, 8, TILE_SAND + ((q >> 1) << 3) + ((q & 1) << 1) + 5);
    }
}
/* fill tile rows y0..y1-1 with the sandstone repeat */
static void sand_rows(unsigned char y0, unsigned char y1)
{
    unsigned int w[32];
    unsigned char x;
    for (; y0 < y1; y0++) {
        for (x = 0; x < 32; x++) w[x] = TILE_SAND + ((y0 & 3) << 2) + (x & 3);
        set_bkg_map(w, 0, y0, 32, 1);
    }
}

static void video_init(void)
{
    clear_vram();
    load_palette((unsigned char *)palette0, 0, 16);     /* bank 0 */
    load_palette((unsigned char *)palette1, 16, 16);    /* bank 1 + backdrop */
    load_tiles(font8, 0, FONT8_COUNT, 1);               /* 1bpp font -> tiles */

    build_carved();  load_cell16(TILE_CELL);
    build_rosette(); load_cell16(TILE_ROSE);
    build_dots();    load_cell16(TILE_DOTS);
    build_eye();     load_cell16(TILE_EYE);
    /* Light = shell bead (grey rim); Dark = lapis bead with a shell rim + gold pip
     * so it reads clearly against the lapis field. */
    build_token16(C_SHELL, C_WHITE, C_GREY, C_SH,   C_GREY,  TILE_TOKL);
    build_token16(C_FACE,  C_HI,    C_SH,   C_GOLD, C_SHELL, TILE_TOKD);
    build_bead8(C_SHELL, C_WHITE, C_GREY, C_GREY,  TILE_TRYL);
    build_bead8(C_FACE,  C_HI,    C_SH,   C_SHELL, TILE_TRYD);
    /* sprite copies of the tokens (same shapes, sprite-palette colour indices;
     * corner index 0 is transparent for sprites) — used for the glide animation */
    build_token16(S_SHELL, S_WHITE, S_GREY, S_SH,   S_GREY,  TILE_SPRL);
    build_token16(S_LAPIS, S_HI,    S_SH,   S_GOLD, S_SHELL, TILE_SPRD);
    build_rosette(); greenify(); load_cell16(TILE_GROSE);   /* green-tinted highlight cells */
    build_dots();    greenify(); load_cell16(TILE_GDOTS);
    build_eye();     greenify(); load_cell16(TILE_GEYE);
    load_sand();

    vdp_set_reg(0x07, C_FIELD);                          /* backdrop = field  */
    sprites_off();
    display_on();
}

/* ---- positioned tiles / text ------------------------------------------- */
static void put_tile(unsigned char x, unsigned char y, unsigned int word)
{
    set_bkg_map(&word, x, y, 1, 1);
}
/* place a 16x16 cell (4 tiles: TL,TR / BL,BR) with top-left at (x,y) */
static void put_cell(unsigned char x, unsigned char y, unsigned int first)
{
    put_tile(x, y, first);     put_tile((unsigned char)(x + 1), y, first + 1);
    put_tile(x, (unsigned char)(y + 1), first + 2);
    put_tile((unsigned char)(x + 1), (unsigned char)(y + 1), first + 3);
}

static void put_ch(unsigned char x, unsigned char y, char c)
{
    unsigned int w = (unsigned int)((unsigned char)c - 0x20) | ink;
    set_bkg_map(&w, x, y, 1, 1);
}
static void put_str(unsigned char x, unsigned char y, const char *s)
{
    unsigned int w[32];
    unsigned char n = 0;
    while (s[n] && n < 32) { w[n] = ((unsigned int)((unsigned char)s[n] - 0x20)) | ink; n++; }
    if (n) set_bkg_map(w, x, y, n, 1);
}
static void put_u(unsigned char x, unsigned char y, unsigned char v)
{
    char buf[4];
    signed char i = 3;
    buf[3] = 0;
    do { buf[--i] = (char)('0' + v % 10); v = (unsigned char)(v / 10); } while (v && i > 0);
    put_str(x, y, &buf[i]);
}
static void screen_clear(void)
{
    unsigned int blanks[32];
    unsigned char i, y;
    for (i = 0; i < 32; i++) blanks[i] = 0;             /* tile 0 = space = field */
    for (y = 0; y < 24; y++) set_bkg_map(blanks, 0, y, 32, 1);
}

/* ---- input: control pad, release-then-press (one tap = one action) ------
 * Edge-tracking a previous state is fragile: at SMS reset the control port floats
 * and reads "pressed", which a naive edge detector counts as input. Instead wait
 * for a full release, then the next press — the Adam/ColecoVision pad pattern. */
#define JOY_ANY (JOY_UP | JOY_DOWN | JOY_LEFT | JOY_RIGHT | JOY_FIREA | JOY_FIREB)

static void spin(unsigned int n) { volatile unsigned int i; for (i = 0; i < n; i++) { } }

static uint16_t g_seed = 0xACE1u;    /* RNG entropy (accumulated in wait_press) */

/* positions as last drawn — the pre-move frame, for the capture knock-back */
static unsigned char shown[UR_NUM_PLAYERS][UR_PIECES];

static int wait_press(void)
{
    int now;
    while (read_joypad1() & JOY_ANY) { g_seed++; spin(300); }   /* wait for release */
    for (;;) {                                        /* wait for a press */
        g_seed += 0x101u;                             /* fold in the wait time -> plat_seed() */
        now = read_joypad1() & 0xFF;
        if (now & JOY_ANY) { spin(4000); return now; }
        spin(300);
    }
}

/* ---- layout: horizontal H-board, 3 rows x 8 cols, 16x16 cells ----------- *
 * Two layouts from one renderer. The SMS shows the full 32x24 name table; the
 * Game Gear (`-DUR_GG`, the gamegear subtype) only shows the top-left 20x18 tiles,
 * so everything is compacted into cols 0..19 / rows 0..17. The board art, tokens,
 * palette and animation are identical — only positions differ. */
#ifdef UR_GG
#  define BX 2          /* board origin: cols 2..17, rows 4..9 */
#  define BY 4
#  define TITLE_X 0
#  define TITLE_Y 0
#  define HUD_Y 1
#  define HUD_TURN_X 5
#  define HUD_ROLL_X 11
#  define HUD_ROLLV_X 14
#  define LTRAY_Y 2
#  define DTRAY_Y 10
#  define TRAY_WX 2     /* waiting-bead start col */
#  define TRAY_HX 11    /* home-bead start col    */
#  define LIST_X 0
#  define LIST_Y 11
#  define MSG_X 0
#  define MSG_Y 17
#  define LBL_X 0
#  define LBL_L "L"
#  define LBL_D "D"
#  define SAND_Y0 3     /* sandstone slab: rows 3..9, text panels above/below */
#  define SAND_Y1 10
#else                   /* SMS: full 32x24 screen */
#  define BX 8          /* board origin: cols 8..23, rows 8..13 */
#  define BY 8
#  define TITLE_X 6
#  define TITLE_Y 1
#  define HUD_Y 3
#  define HUD_TURN_X 8
#  define HUD_ROLL_X 18
#  define HUD_ROLLV_X 24
#  define LTRAY_Y 6
#  define DTRAY_Y 15
#  define TRAY_WX 8
#  define TRAY_HX 24
#  define LIST_X 1
#  define LIST_Y 18
#  define MSG_X 2
#  define MSG_Y 22
#  define LBL_X 2
#  define LBL_L "Light"
#  define LBL_D "Dark"
#  define SAND_Y0 7     /* sandstone slab: rows 7..14, text panels above/below */
#  define SAND_Y1 15
#endif
static unsigned char cellx(unsigned char col) { return (unsigned char)(BX + (col << 1)); }
static unsigned char celly(unsigned char row) { return (unsigned char)(BY + (row << 1)); }

/* The 20-square H-shape: left 4-block (cols 0..3, all rows) + right 2-block
 * (cols 6..7) joined by the shared middle row (row 1, all cols). */
static bool cell_exists(unsigned char row, unsigned char col)
{
    return row == 1 || col <= 3 || col >= 6;
}
/* path position -> board (row,col). Light lane = row 0, Dark = row 2, shared = 1. */
static bool pos_to_cell(unsigned char player, unsigned char pos,
                        unsigned char *row, unsigned char *col)
{
    if (pos < 1 || pos > UR_PATH_LEN) return false;
    if (pos <= 4)       { *row = player ? 2 : 0; *col = (unsigned char)(4 - pos); }   /* entry */
    else if (pos <= 12) { *row = 1;              *col = (unsigned char)(pos - 5); }   /* shared */
    else                { *row = player ? 2 : 0; *col = (pos == 13) ? 7 : 6; }        /* exit */
    return true;
}
static bool is_rosette_cell(unsigned char row, unsigned char col)
{
    return (row != 1 && (col == 0 || col == 6)) || (row == 1 && col == 3);
}

static unsigned char count_at(unsigned char pl, unsigned char pos)
{
    unsigned char i, n = 0;
    for (i = 0; i < UR_PIECES; i++)
        if (ur_g.piece[pl][i] == pos) n++;
    return n;
}

#define NO_ROLL 0xFF

static void draw_tray(unsigned char x, unsigned char y, unsigned char n, unsigned int tile)
{
    unsigned char i;
    for (i = 0; i < n; i++) put_tile((unsigned char)(x + i), y, tile);
}

/* plat.h: draw the board + HUD + message for the active game. */
void plat_draw(unsigned char roll, const char *msg)
{
    unsigned char row, col, pl, i, pos, rr, cc;

    display_off();          /* blank during the full redraw -> no tearing */
    sprites_off();
    screen_clear();
    sand_rows(SAND_Y0, SAND_Y1);   /* the board sits on sandstone; text stays on lapis */

    set_ink(INK_GOLD);
    put_str(TITLE_X, TITLE_Y, "THE ROYAL GAME OF UR");
    set_ink(INK_WHITE);
    put_str(0, HUD_Y, "Turn:");
    put_str(HUD_TURN_X, HUD_Y, ur_g.turn ? "DARK " : "LIGHT");
    put_str(HUD_ROLL_X, HUD_Y, "Rl:");
    if (roll != NO_ROLL) put_u(HUD_ROLLV_X, HUD_Y, roll);

    /* carved, inlaid board cells (skip the H-shape cut-away corners): gold
     * rosette stars at the 5 rosette squares, a bullseye "eye" down the shared
     * lane, a five-dot quincunx on the private lanes. */
    for (row = 0; row < 3; row++)
        for (col = 0; col < 8; col++) {
            unsigned int base;
            if (!cell_exists(row, col)) continue;
            if (is_rosette_cell(row, col)) base = TILE_ROSE;
            else if (row == 1)             base = TILE_EYE;
            else                           base = TILE_DOTS;
            put_cell(cellx(col), celly(row), base);
        }

    /* on-board tokens: shaded 16x16 disc cells */
    for (pl = 0; pl < UR_NUM_PLAYERS; pl++)
        for (i = 0; i < UR_PIECES; i++) {
            pos = ur_g.piece[pl][i];
            shown[pl][i] = pos;              /* snapshot -> knock-back check */
            if (pos_to_cell(pl, pos, &rr, &cc))
                put_cell(cellx(cc), celly(rr), pl ? TILE_TOKD : TILE_TOKL);
        }

    /* trays: Light above the board, Dark below; waiting (left) + home (right) */
    put_str(LBL_X, LTRAY_Y, LBL_L);
    draw_tray(TRAY_WX, LTRAY_Y, count_at(0, UR_POS_START), TILE_TRYL);
    draw_tray(TRAY_HX, LTRAY_Y, ur_score(&ur_g, 0),        TILE_TRYL);
    put_str(LBL_X, DTRAY_Y, LBL_D);
    draw_tray(TRAY_WX, DTRAY_Y, count_at(1, UR_POS_START), TILE_TRYD);
    draw_tray(TRAY_HX, DTRAY_Y, ur_score(&ur_g, 1),        TILE_TRYD);

    if (msg) put_str(MSG_X, MSG_Y, msg);
    display_on();
}

/* ---- token glide animation (hardware sprites) -------------------------- *
 * A move plays as a four-sprite 16x16 token sliding cell-to-cell along the path.
 * Static pieces stay BG tiles; only the moving piece becomes a sprite, so we never
 * approach the per-scanline sprite limit. */
static void sprites_off(void)
{
    set_sprite(0, 0, 0xD0, 0);          /* y=0xD0 terminates the sprite list */
}
static void put_token_sprite(int x, int y, unsigned int base)
{
    set_sprite(0, x,     y,     base);
    set_sprite(1, x + 8, y,     base + 1);
    set_sprite(2, x,     y + 8, base + 2);
    set_sprite(3, x + 8, y + 8, base + 3);
    set_sprite(4, 0, 0xD0, 0);          /* terminator after our 4 */
}
static unsigned int base_for(unsigned char row, unsigned char col)
{
    if (is_rosette_cell(row, col)) return TILE_ROSE;
    if (row == 1)                  return TILE_EYE;
    return TILE_DOTS;
}
/* the green-tinted twin of base_for() — the move-destination highlight cell */
static unsigned int green_base_for(unsigned char row, unsigned char col)
{
    if (is_rosette_cell(row, col)) return TILE_GROSE;
    if (row == 1)                  return TILE_GEYE;
    return TILE_GDOTS;
}
/* pixel position of a path cell (pos 0 = a tray slot, pos>14 = the home tray) */
static void cell_px(unsigned char player, unsigned char pos, int *px, int *py)
{
    unsigned char r, c;
    if (pos == 0 || pos > UR_PATH_LEN) {
        *px = (pos == 0 ? TRAY_WX : TRAY_HX) * 8;
        *py = (player ? DTRAY_Y : LTRAY_Y) * 8;
        return;
    }
    pos_to_cell(player, pos, &r, &c);
    *px = cellx(c) * 8;
    *py = celly(r) * 8;
}
static void glide(int x0, int y0, int x1, int y1, unsigned int base)
{
    int x = x0, y = y0;
    for (;;) {
        put_token_sprite(x, y, base);
        wait_vblank_noint();
        if (x == x1 && y == y1) break;
        if (x < x1) { x += 4; if (x > x1) x = x1; } else if (x > x1) { x -= 4; if (x < x1) x = x1; }
        if (y < y1) { y += 4; if (y > y1) y = y1; } else if (y > y1) { y -= 4; if (y < y1) y = y1; }
    }
}
/* Glide `player`'s piece from path position p0 to p1, one cell at a time. */
static void anim_move(unsigned char player, unsigned char p0, unsigned char p1)
{
    unsigned int base = player ? TILE_SPRD : TILE_SPRL;
    int x, y, nx, ny;
    unsigned char p, r, c;
    if (p0 >= 1 && p0 <= UR_PATH_LEN) {     /* clear the BG token at the source */
        pos_to_cell(player, p0, &r, &c);
        put_cell(cellx(c), celly(r), base_for(r, c));
    }
    cell_px(player, p0, &x, &y);
    for (p = (unsigned char)(p0 + 1); p <= p1 && p <= UR_POS_HOME; p++) {
        cell_px(player, p, &nx, &ny);
        glide(x, y, nx, ny, base);
        x = nx; y = ny;
    }
    /* capture knock-back: if an enemy token sat on the landing square (the
     * board still shows the pre-move frame), send it flying home — the mover
     * becomes a BG cell so the sprite is free to carry the victim. */
    if (p1 >= UR_SHARED_FIRST && p1 <= UR_SHARED_LAST) {
        unsigned char opp = (unsigned char)(player ^ 1), i;
        for (i = 0; i < UR_PIECES; i++)
            if (shown[opp][i] == p1) {
                int tx, ty;
                if (pos_to_cell(player, p1, &r, &c))
                    put_cell(cellx(c), celly(r), player ? TILE_TOKD : TILE_TOKL);
                cell_px(opp, 0, &tx, &ty);
                glide(x, y, tx, ty, opp ? TILE_SPRD : TILE_SPRL);
                break;
            }
    }
    sprites_off();
}

/* plat.h: move chooser — D-pad up/down over the legal moves, button picks. The
 * board for `roll` is already drawn (by the controller); we add the list on top. */
int8_t plat_choose_move(unsigned char player, unsigned char roll)
{
    unsigned char pieces[UR_PIECES], srcs[UR_PIECES];
    unsigned char count, nsrc, i, j, pos, sel;
    bool seen;
    int k;

    count = ur_legal_moves(&ur_g, player, roll, pieces);
    if (count == 0) return -1;

    nsrc = 0;
    for (i = 0; i < count; i++) {
        pos = ur_g.piece[player][pieces[i]];
        seen = false;
        for (j = 0; j < nsrc; j++)
            if (srcs[j] == pos) { seen = true; break; }
        if (!seen) srcs[nsrc++] = pos;
    }

    {   /* tint every legal landing square green — motif kept (cleared by next redraw) */
        unsigned char d, r, c;
        for (i = 0; i < nsrc; i++) {
            d = (unsigned char)(srcs[i] + roll);
            if (pos_to_cell(player, d, &r, &c))
                put_cell(cellx(c), celly(r), green_base_for(r, c));
        }
    }

    put_str(MSG_X, MSG_Y, "U/D pick FIRE go ");
    sel = 0;
    for (;;) {
        for (i = 0; i < nsrc; i++) {
            unsigned char y = (unsigned char)(LIST_Y + i);
            unsigned char src = srcs[i], dest = (unsigned char)(src + roll);
            put_str(LIST_X, y, "          ");
            put_ch(LIST_X, y, i == sel ? '>' : ' ');
            if (src == UR_POS_START) put_str(LIST_X + 2, y, "ent->");
            else { put_ch(LIST_X + 2, y, 'p'); put_u(LIST_X + 3, y, src); put_str(LIST_X + 5, y, "->"); }
            if (dest == UR_POS_HOME) put_ch(LIST_X + 7, y, 'H');
            else { put_u(LIST_X + 7, y, dest);
                   if (ur_is_rosette(dest)) put_ch(LIST_X + 9, y, '*');
                   else if (ur_dest_captures(&ur_g, player, dest)) put_ch(LIST_X + 9, y, 'X'); }
        }
        k = wait_press();
        if (k & JOY_UP)   sel = (unsigned char)((sel + nsrc - 1) % nsrc);
        if (k & JOY_DOWN) sel = (unsigned char)((sel + 1) % nsrc);
        if (k & (JOY_FIREA | JOY_FIREB)) break;
    }

    pos = srcs[sel];
    for (i = 0; i < count; i++)
        if (ur_g.piece[player][pieces[i]] == pos)
            return (int8_t)pieces[i];
    return (int8_t)pieces[0];
}

/* plat.h: confirm wait, token glide, sound, RNG entropy. The shared controller
 * (ur_game.c) owns the turn loop and calls these; the glide is the SMS showpiece. */
void plat_wait(void) { wait_press(); }
void plat_animate(unsigned char player, unsigned char from, unsigned char to)
{
    anim_move(player, from, to);
}
void plat_roll(uint8_t roll) { (void)roll; sfx_roll(); }
void plat_sfx_result(const ur_move_result *res) { sfx_for_result(res); }
uint16_t plat_seed(void) { return g_seed; }

/* plat.h: choose the AI difficulty (D-pad Up = Easy, Down = Hard, FIRE = Normal). */
uint8_t plat_pick_level(void)
{
    static const char *const opt[3] = { "EASY", "NORMAL", "HARD" };
    unsigned char sel = UR_AI_NORMAL, i, y;   /* start on Normal */
    int k;
    display_off();
    sprites_off();
    screen_clear();
    set_ink(INK_GOLD); put_str(TITLE_X, 2, "DIFFICULTY"); set_ink(INK_WHITE);
    put_str(2, 13, "U/D PICK  FIRE OK");
    display_on();
    for (;;) {
        for (i = 0; i < 3; i++) {                 /* a gold rosette marks the choice */
            y = (unsigned char)(6 + i * 2);
            set_ink(INK_GOLD);  put_ch(4, y, (i == sel) ? '*' : ' ');
            set_ink(INK_WHITE); put_str(6, y, opt[i]);
        }
        k = wait_press();
        if (k & JOY_UP)   sel = (unsigned char)((sel + 2) % 3);
        if (k & JOY_DOWN) sel = (unsigned char)((sel + 1) % 3);
        if (k & (JOY_FIREA | JOY_FIREB)) return sel;   /* 0/1/2 = UR_AI_EASY/NORMAL/HARD */
    }
}

/* ---- title music: the Hurrian Hymn, once at boot (skippable) ------------ */
static bool played_music = false;
static void play_hymn(void)
{
    uint16_t i;
    if (played_music) return;
    played_music = true;
    snd_silence();
    for (i = 0; i < ur_hymn_len; i++) {
        if (read_joypad1() & JOY_ANY) break;     /* any press skips */
        sms_music_note(ur_hymn[i].note, ur_hymn[i].dur);
    }
    snd_silence();
}

/* ---- title picture (PixelLab ziggurat, see art/title/SOURCES.md) -------- *
 * tools/title-art.py makes title.h (SMS, 256x192) and title_gg.h (Game Gear,
 * 160x144 in 12-bit colour): a full-screen picture with the logo stamped on,
 * as tiles from tile 0 up with its own bank-0 palette. The data itself lives
 * in ROM bank 2 (title.asm / title_gg.asm), paged in at 0x8000 by
 * title_picture() and left there while the menu reads it. SMS background tiles
 * have no transparent colour, so each menu letter is a fresh tile: a copy of
 * the picture tile under it with the glyph (and a dark shadow) painted over.
 * Leaving the title reloads the font, the bank-0 palette and the board tiles
 * (from board_cache: rebuilding them takes seconds). */
#ifdef UR_TITLE_PIC
#ifdef UR_GG
#include "title_gg.h"
#else
#include "title.h"
#endif
/* letter tiles fill VRAM from the picture up to the name table (448) */
#define TTXT_MAX (448 - TITLE_NTILES > 64 ? 64 : 448 - TITLE_NTILES)
static unsigned char ttxt_key[TTXT_MAX][4];          /* x, y, char, ink */
static unsigned char ttxt_n;

static unsigned char rev8(unsigned char b)           /* mirror a tile row */
{
    unsigned char r = 0, i;
    for (i = 0; i < 8; i++) { r = (unsigned char)((r << 1) | (b & 1)); b >>= 1; }
    return r;
}
/* Draw one letter at (x,y) over the picture; ' ' puts the picture tile back. */
static void title_ch(unsigned char x, unsigned char y, char ch, unsigned char fg)
{
    unsigned int m = title_map[y * TITLE_W + x];
    const unsigned char *src, *g;
    unsigned char i, r, p, o, gr, sh, prev = 0;
    if (ch == ' ') { put_tile(x, y, m); return; }
    for (i = 0; i < ttxt_n; i++)
        if (ttxt_key[i][0] == x && ttxt_key[i][1] == y &&
            ttxt_key[i][2] == (unsigned char)ch && ttxt_key[i][3] == fg) {
            put_tile(x, y, TITLE_NTILES + i);
            return;
        }
    if (ttxt_n == TTXT_MAX) return;
    src = &title_tiles[(m & 0x1FF) << 5];
    g = &font8[((unsigned char)ch - 0x20) << 3];
    for (r = 0; r < 8; r++) {
        gr = g[r];
        sh = (unsigned char)((prev | (prev >> 1) | (gr >> 1)) & ~gr);   /* shadow down-right */
        prev = gr;
        for (p = 0; p < 4; p++) {
            o = src[(((m & 0x400) ? 7 - r : r) << 2) + p];
            if (m & 0x200) o = rev8(o);
            tbuf[(r << 2) + p] = (unsigned char)((o & ~(gr | sh)) |
                                 (((fg >> p) & 1) ? gr : 0) |
                                 (((TITLE_C_DARK >> p) & 1) ? sh : 0));
        }
    }
    load_tiles(tbuf, TITLE_NTILES + ttxt_n, 1, 4);
    put_tile(x, y, TITLE_NTILES + ttxt_n);
    ttxt_key[ttxt_n][0] = x;
    ttxt_key[ttxt_n][1] = y;
    ttxt_key[ttxt_n][2] = (unsigned char)ch;
    ttxt_key[ttxt_n][3] = fg;
    ttxt_n++;
}
static void title_str(unsigned char x, unsigned char y, const char *s, unsigned char fg)
{
    while (*s) title_ch(x++, y, *s++, fg);
}
static void title_picture(void)
{
    ttxt_n = 0;
    *(volatile unsigned char *)0xFFFF = TITLE_BANK;  /* mapper slot 2 (0x8000) */
#ifdef UR_GG
    load_palette_gamegear((unsigned int *)title_pal, 0, 16);
#else
    load_palette((unsigned char *)title_pal, 0, 16);
#endif
    load_tiles((unsigned char *)title_tiles, 0, TITLE_NTILES, 4);
    set_bkg_map((unsigned int *)title_map, 0, 0, TITLE_W, TITLE_H);
}
static void title_picture_off(void)          /* put back what the picture used */
{
    display_off();
    load_palette((unsigned char *)palette0, 0, 16);
    load_tiles(font8, 0, FONT8_COUNT, 1);
    load_tiles(board_cache, TILE_CELL, BOARD_TILES, 4);
    screen_clear();
    display_on();
}
#endif

/* ---- title / menu ------------------------------------------------------ */
static bool title_menu(void)         /* returns ai1 (true = vs computer) */
{
    unsigned char sel = 1;           /* 0 = two players, 1 = vs computer */
    int k;

    display_off();
#ifdef UR_TITLE_PIC
    /* the logo is part of the picture (tools/title-logo.py); the menu sits in
     * the sky between the logo and the ziggurat's top */
#  ifdef UR_GG
#    define TMENU_X 5
#    define TMENU_A 5
#    define TMENU_B 7
#  else
#    define TMENU_X 11
#    define TMENU_A 8
#    define TMENU_B 10
#  endif
    title_picture();
    title_str(TMENU_X, TMENU_A, "Two Players", TITLE_C_WHITE);
    title_str(TMENU_X, TMENU_B, "Vs Computer", TITLE_C_WHITE);
    display_on();
    play_hymn();
    for (;;) {
        title_str(TMENU_X - 2, TMENU_A, sel == 0 ? ">" : " ", TITLE_C_WHITE);
        title_str(TMENU_X - 2, TMENU_B, sel == 1 ? ">" : " ", TITLE_C_WHITE);
        k = wait_press();
        if (k & JOY_UP)   sel = 0;
        if (k & JOY_DOWN) sel = 1;
        if (k & (JOY_FIREA | JOY_FIREB)) break;
    }
    title_picture_off();             /* font, board tiles, palette back */
    return sel == 1;
#endif
    screen_clear();
    set_ink(INK_GOLD);
    put_str(TITLE_X, TITLE_Y, "THE ROYAL GAME OF UR");
    set_ink(INK_WHITE);
#ifdef UR_GG
    put_str(3, 2, "Mesopotamia");
    put_cell(0, 5, TILE_ROSE);
    put_cell(18, 5, TILE_ROSE);
    put_str(5, 6, "Two Players");
    put_str(5, 8, "Vs Computer");
    put_str(2, 11, "D-pad: pick");
    put_str(2, 12, "FIRE: start");
#  define MENU_SEL_X 3
#  define MENU_A_Y 6
#  define MENU_B_Y 8
#else
    put_str(4, 5, "Mesopotamia - c.2600 BCE");
    put_cell(6, 9, TILE_ROSE);          /* two decorative rosettes flanking */
    put_cell(24, 9, TILE_ROSE);
    put_str(11, 10, "Two Players");
    put_str(11, 12, "Vs Computer");
    put_str(4, 18, "D-pad to choose");
    put_str(4, 19, "FIRE to start");
#  define MENU_SEL_X 9
#  define MENU_A_Y 10
#  define MENU_B_Y 12
#endif
    display_on();
    play_hymn();                     /* hymn plays with the title on screen (skippable) */
    for (;;) {
        put_ch(MENU_SEL_X, MENU_A_Y, sel == 0 ? '>' : ' ');
        put_ch(MENU_SEL_X, MENU_B_Y, sel == 1 ? '>' : ' ');
        k = wait_press();
        if (k & JOY_UP)   sel = 0;
        if (k & JOY_DOWN) sel = 1;
        if (k & (JOY_FIREA | JOY_FIREB)) break;
    }
    return sel == 1;
}

int main(void)
{
    unsigned char winner;

    video_init();
    snd_silence();

    for (;;) {
        /* The shared controller (ur_game.c) drives the turn loop; it seeds the RNG
         * from plat_seed() (g_seed, folded from the menu's input timing — replacing
         * the old fixed seed that made every game roll the same). title_menu() draws
         * the title FIRST, then plays the hymn (so the screen isn't blank while the
         * seconds-long busy-wait hymn runs), then handles the menu. */
        winner = ur_run_game(title_menu() ? 1 : 0);
        plat_draw(NO_ROLL, winner == 0 ? "LIGHT WINS! - FIRE"
                                       : "DARK WINS! - FIRE");
        wait_press();
    }
    return 0;
}
