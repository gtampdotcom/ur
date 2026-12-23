/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Atari colour + POKEY sound helpers. See atarihw.h. */

#include "atarihw.h"
#include "music.h"
#include "board_glyphs.h"   /* in-game board charset (tools/atari-board-glyphs.py) */

/* POKEY audio registers (channel 1) + colour shadows. The A8 (under the OS) and
 * the 5200 (no OS, cc65 runtime) differ only in base addresses: POKEY is $D200 vs
 * $E800, and the colour shadows the per-frame VBI copies to GTIA are at $02C4-$02C8
 * (A8 OS) vs $0C-$10 (cc65 5200). ANTIC (incl. WSYNC $D40A) is at $D400 on both. */
#ifdef UR_A5200
#define AUDF1  (*(volatile unsigned char *)0xE800)
#define AUDC1  (*(volatile unsigned char *)0xE801)
#define AUDF2  (*(volatile unsigned char *)0xE802)   /* voices 2-3: the Hymn harmony+bass */
#define AUDC2  (*(volatile unsigned char *)0xE803)
#define AUDF3  (*(volatile unsigned char *)0xE804)
#define AUDC3  (*(volatile unsigned char *)0xE805)
#define AUDF4  (*(volatile unsigned char *)0xE806)   /* channel 4: sound effects */
#define AUDC4  (*(volatile unsigned char *)0xE807)
#define AUDCTL (*(volatile unsigned char *)0xE808)
#define COLOR0 (*(volatile unsigned char *)0x000C)   /* COLPF0 shadow */
#define COLOR1 (*(volatile unsigned char *)0x000D)   /* COLPF1        */
#define COLOR2 (*(volatile unsigned char *)0x000E)   /* COLPF2        */
#define COLOR3 (*(volatile unsigned char *)0x000F)   /* COLPF3        */
#define COLOR4 (*(volatile unsigned char *)0x0010)   /* COLBK         */
#else
#define AUDF1  (*(volatile unsigned char *)0xD200)   /* frequency (divisor)   */
#define AUDC1  (*(volatile unsigned char *)0xD201)   /* distortion + volume   */
#define AUDF2  (*(volatile unsigned char *)0xD202)   /* voices 2-3: the Hymn harmony+bass */
#define AUDC2  (*(volatile unsigned char *)0xD203)
#define AUDF3  (*(volatile unsigned char *)0xD204)
#define AUDC3  (*(volatile unsigned char *)0xD205)
#define AUDF4  (*(volatile unsigned char *)0xD206)   /* channel 4: sound effects */
#define AUDC4  (*(volatile unsigned char *)0xD207)
#define AUDCTL (*(volatile unsigned char *)0xD208)   /* audio control         */
/* OS colour shadow registers (copied to the hardware each vertical blank).
 * Shared by the mode-2 text rows and the mode-4 board rows:
 *   mode 2 text:  bg = COLOR2, text luminance = COLOR1
 *   mode 4 board: 00->COLOR4, 01->COLOR0, 10->COLOR1, 11->COLOR2 (COLOR3 if inverse)
 */
#define COLOR0 (*(volatile unsigned char *)0x02C4)   /* light pieces ("01")     */
#define COLOR1 (*(volatile unsigned char *)0x02C5)   /* dark pieces ("10") + text */
#define COLOR2 (*(volatile unsigned char *)0x02C6)   /* text bg + cell lines ("11") */
#define COLOR3 (*(volatile unsigned char *)0x02C7)   /* rosette ("11" inverse)  */
#define COLOR4 (*(volatile unsigned char *)0x02C8)   /* board bg + border        */
#endif
#define WSYNC  (*(volatile unsigned char *)0xD40A)   /* wait for horiz. sync (both) */

/* Display-list pointer shadow: A8 OS SDLSTL=$0230, cc65 5200 runtime SDLSTL=$05.
 * Both point at a GR.0-structured list (the 5200's is built in a5200scr.c), so the
 * board-row mode-4 patch is identical. */
#ifdef UR_A5200
#define DL_PTR 0x0005
#define VDSLST 0x0206      /* 5200 display-list-interrupt vector */
#else
#define DL_PTR 0x0230
#define VDSLST 0x0200      /* A8 OS DLI vector */
#endif

#define PURE_TONE  0xA0   /* distortion bits for a clean tone (OR in volume 0-15) */
#define BUZZ_TONE  0x40   /* buzzy distortion (for capture)                       */

/* ---- music + in-game shimmer state (players/steppers defined further down) -
 * Declared up here so the per-frame driver (delay_lines / atari_wait_frames) can
 * pump the music + animate the gold while the game waits, without forward fuss.
 * The Hymn plays on POKEY voices 1-3; sound effects use voice 4, so they coexist. */
static unsigned char m_playing;   /* music engine running                 */
static unsigned char m_step;      /* index into ur_hymn[]                 */
static unsigned char m_steprow;   /* eighth-rows done in current step     */
static unsigned char m_rowframe;  /* frames left in the current row       */
static unsigned char m_grow;      /* global row counter (bass cadence)    */
static unsigned char m_envcnt;    /* frame counter for the decay ramp     */
static unsigned char v_audf[3], v_vol[3];
static unsigned char g_shimmer;   /* in-game gold (rosette/cursor) shimmer on */
static unsigned char sh_lum, sh_up, sh_cnt;   /* shimmer pulse state      */

static void shimmer_step(void);   /* pulse COLOR3 (gold) one frame, if enabled */
static void music_toggle_poll(void); /* OPTION key toggles the music (A8)      */

/* Busy-wait `lines` scanlines via WSYNC, pumping the music ~once per frame so the
 * Hymn keeps playing through a sound effect. The volatile store is never optimised
 * away, so this gives a reliable, audible duration. ~15700 scanlines ~= 1 second. */
static void delay_lines(unsigned int lines)
{
    unsigned int i, next = 0;
    for (i = 0; i < lines; i++) {
        if (i == next) { music_tick(); next += 262u; }   /* one music frame */
        WSYNC = 0;
    }
}

/* Sound effects play on POKEY voice 4, leaving voices 1-3 for the Hymn. */
static void tone(unsigned char pitch, unsigned char vol, unsigned int lines)
{
    AUDF4  = pitch;
    AUDC4  = (unsigned char)(PURE_TONE | (vol & 0x0F));
    delay_lines(lines);
    AUDC4  = 0;
}

static void buzz(unsigned char pitch, unsigned char vol, unsigned int lines)
{
    AUDF4  = pitch;
    AUDC4  = (unsigned char)(BUZZ_TONE | (vol & 0x0F));
    delay_lines(lines);
    AUDC4  = 0;
}

/* SOUNDR ($41): the OS makes the "disk drive" I/O sound during SIO when this is
 * nonzero. FujiNet's constant SIO polling turns that into a continuous drone, so
 * silence it. Our own sound effects write POKEY directly and are unaffected. */
void atari_quiet_sio(void)
{
#ifndef UR_A5200
    *(volatile unsigned char *)0x0041 = 0;   /* SOUNDR (OS SIO drone) — A8 only */
#endif
}

/* The board field / border. Was black; now a dark lapis so the board reads as a
 * carved lapis tablet (the tile faces are a brighter lapis, COLOR2). */
#define BOARD_LAPIS 0x84   /* in-game tile body (board band COLPF1) */
#define BOARD_FIELD 0x90   /* deep lapis (dark) — tile faces (COLOR2 0x94) sit brighter */

void atari_setup_colors(void)
{
    /* Standard-of-Ur palette: lapis + gold, shell-white pieces. */
    COLOR0 = 0x0E;          /* shell white -> Light pieces + tile bevel highlight */
    COLOR1 = 0xCA;          /* green       -> Dark pieces + text                  */
    COLOR2 = 0x94;          /* lapis       -> text bg + tile faces ("11")         */
    COLOR3 = 0x2A;          /* gold        -> rosettes + ziggurat                 */
    COLOR4 = BOARD_FIELD;   /* dark lapis  -> board field + border                */
}

/* ---- custom character sets ---------------------------------------------- *
 * Two 1 KB fonts in RAM. The TEXT font is the ROM font with a few title/HUD
 * glyphs added (title sun '*' '&', solid ']', wedge '\', dice '^' '_'); every
 * other ASCII character is left alone so text reads normally. The BOARD font
 * (board_glyphs.h, from tools/atari-board-glyphs.py) holds the 4x3-character
 * carved squares, tokens, selection frames and tray beads; the board DLI points
 * CHBASE at it for screen rows 3..18 only.
 * Mode-4 glyphs: 4 pixels x 2 bits (00=COLBK, 01=COLPF0, 10=COLPF1,
 * 11=COLPF2, or COLPF3 when the character is inverse), 8 rows, MSB leftmost. */
/* Title sun: the top half of an 8-point gold flower, drawn inverse (gold). */
static const unsigned char g_rose_tl[8] = {0x0F,0x3F,0xFF,0xFF,0xFD,0xF5,0xF5,0xF5};
static const unsigned char g_rose_tr[8] = {0xF0,0xFC,0xFF,0xFF,0x7F,0x5F,0x5F,0x5F};

/* Inlaid mosaic motifs (SMS parity), so every square is decorated, not just the
 * rosettes.  DOTS = a carved lapis tile with a white-stud quincunx (private lanes,
 * non-inverse: "11"->COLOR2 lapis, "01"->COLOR0 white).  EYE = a gold bullseye ring
 * with a white pearl (the shared lane, drawn INVERSE so "11"->COLOR3 gold).  Both
 * are 2x2 chars, generated by tools/atari-mosaic-glyphs.c. */
/* Round 16x16 (2x2-char) charset tokens — the board is now HORIZONTAL (like the
 * SMS) so tokens can't be PMG (a player is one vertical column strip): a row holds
 * several tokens at different X, so they're drawn as charset discs (as the 5200
 * always did). Light = white "01" disc, Dark = green "10" disc; both have a dark
 * centre pip. Generated by tools/atari-token-glyphs.c. TL,TR / BL,BR. */

/* Dice glyphs are 1bpp (drawn on mode-2 text rows): a tetrahedral die,
 * '_' = unmarked (outline), '^' = marked (filled). Internal codes 0x3F / 0x3E. */
static const unsigned char g_die0[8]    = {0x18,0x24,0x24,0x42,0x42,0x81,0xFF,0x00}; /* pyramid outline */
static const unsigned char g_die1[8]    = {0x18,0x24,0x24,0x5A,0x5A,0x81,0xFF,0x00}; /* pyramid + center pip */

/* Title-screen decoration (mode 4): a solid block ("11" -> COLOR2 lapis, or
 * COLOR3 gold when drawn inverse) and a cuneiform wedge/nail. */
static const unsigned char g_solid[8]   = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF}; /* ']' */
static const unsigned char g_wedge[8]   = {0x3C,0x3C,0xFF,0x3C,0x3C,0x3C,0x0C,0x00}; /* '\' cuneiform nail */

/* Off-board tray beads: a small 8px disc, white ("01") Light / green ("10") Dark.
 * Internal codes 0x7D '}' (light) / 0x7E '~' (dark). */

/* Move cursor: a right-pointing gold triangle ("11" -> COLOR3 when drawn inverse),
 * placed in the field column just left of the selected cell.  Internal code 0x07. */

/* Over-allocated so we can align the active 1 KB to a $400 boundary at run time. */
static unsigned char font_ram[1024 + 2048];   /* text font + board font, 1 KB aligned */
unsigned char g_text_chb, g_board_chb;          /* their CHBASE page numbers */

static void put_glyph(unsigned char *font, unsigned char code, const unsigned char *g)
{
    unsigned char i;
    unsigned char *dst = font + (unsigned int)code * 8;
    for (i = 0; i < 8; i++)
        dst[i] = g[i];
}

void atari_setup_charset(void)
{
    unsigned int   base = ((unsigned int)font_ram + 0x3FF) & 0xFC00;  /* 1 KB align */
    unsigned char *font = (unsigned char *)base;
#ifdef UR_A5200
    const unsigned char *rom = (const unsigned char *)0xF800;  /* 5200 CHRORG (BIOS font) */
#else
    const unsigned char *rom = (const unsigned char *)0xE000;  /* A8 OS ROM font */
#endif
    unsigned int i;

    for (i = 0; i < 1024; i++)
        font[i] = rom[i];

    put_glyph(font, 0x0A, g_rose_tl);   put_glyph(font, 0x06, g_rose_tr);   /* '*' '&' title sun */
    put_glyph(font, 0x3F, g_die0);     /* '_' unmarked die */
    put_glyph(font, 0x3E, g_die1);     /* '^' marked die   */
    put_glyph(font, 0x3D, g_solid);    /* ']' solid block (title art) */
    put_glyph(font, 0x3C, g_wedge);    /* '\' cuneiform wedge         */

    /* The in-game board band has its OWN charset in the next 1 KB (switched in by
     * the board DLI), so the text font above keeps every ASCII character. */
    g_text_chb  = (unsigned char)(base >> 8);
    g_board_chb = (unsigned char)((base + 1024) >> 8);
    for (i = 0; i < 1024; i++)
        font[1024 + i] = (i < sizeof board_font) ? board_font[i] : 0;

#ifdef UR_A5200
    *(volatile unsigned char *)0xD409 = (unsigned char)(base >> 8);  /* ANTIC CHBASE (no OS) */
#else
    *(volatile unsigned char *)0x02F4 = (unsigned char)(base >> 8);  /* CHBAS shadow (OS VBI) */
#endif
}

/* Switch the board's character rows to ANTIC mode 4 (multicolour) by patching the
 * OS display list in place. Standard GR.0 DL: 3x$70 (blank), $42+addr (char row 0),
 * then 23x$02 (char rows 1..23), $41+addr. Char row R lives at dl[5 + R], so we
 * set the board rows to $04. Text rows stay mode 2. The vertical board spans
 * screen char rows 4..18. */
void atari_mode4_board(void)
{
    unsigned char *dl = *(unsigned char **)DL_PTR;
    unsigned char r;
    for (r = 3; r <= 18; r++)
        dl[5 + r] = 0x04;
}

/* Inverse of atari_mode4_board: put the board rows back to mode-2 text, so the
 * whole screen can show ordinary text (e.g. the instructions pages). */
void atari_text_mode(void)
{
    unsigned char *dl = *(unsigned char **)DL_PTR;
    unsigned char r;
    for (r = 3; r <= 18; r++)
        dl[5 + r] = 0x02;
}

/* ---- title-screen lapis gradient (display list interrupt) --------------- *
 * A DLI rewrites COLBK per board-band row, fading dark->light lapis behind the
 * ziggurat. dli.s reads dli_table/dli_len; we flag rows 4..17 in the display
 * list (one DLI each, 14 == dli_len so the index wraps once per frame).        */
extern void dli_handler(void);      /* asm, src/atari/dli.s */
unsigned char dli_table[18];        /* COLBK (field/border) per flagged row (_dli_table)  */
unsigned char dli_table2[18];       /* COLPF2 (tile face / text bg) per flagged row        */
unsigned char dli_table4[18];       /* CHBASE (text font vs board font) per flagged row     */
unsigned char dli_table3[18];       /* COLPF1 (tray pieces / text luminance) per flagged row*/
unsigned char dli_len;              /* number of flagged rows (_dli_len)                  */

/* Turn the DLI on in vertical blank with the table index at 0. Enabling it
 * mid-frame would start the walk partway down the screen, and since the number
 * of flagged rows equals dli_len it would then stay out of step for good. */
extern unsigned char dli_idx;
static void dli_start(void)
{
    volatile unsigned char *VCOUNT = (volatile unsigned char *)0xD40B;
    while (*VCOUNT < 112) { }                       /* below the last text row */
    dli_idx = 0;
    *(volatile unsigned char *)0xD40E = 0xC0;       /* NMIEN: DLI + VBI */
}

void atari_title_sky_on(void)
{
    /* Two-hue sky: deep indigo-violet (hue 7) easing through blue (hue 8) to
     * bright lapis (hue 9), luminance rising top->bottom. Blending hues yields
     * more apparent steps than one hue's 8 luminances, so the fade looks smooth
     * with no dithering (which flickered). Hue changes sit at equal luminance so
     * there's no brightness jump. One steady colour per board-band row. */
    static const unsigned char grad[14] = {
        0x72, 0x72, 0x74, 0x84, 0x86, 0x86, 0x88,   /* indigo-violet -> blue   */
        0x98, 0x9A, 0x9A, 0x9C, 0x9C, 0x9E, 0x9E    /* -> lapis (brightening)  */
    };
    unsigned char *dl = *(unsigned char **)DL_PTR;
    unsigned char i;

    for (i = 0; i < 14; i++) {
        dli_table[i]  = grad[i];
        dli_table2[i] = 0x94;                        /* tile faces unchanged on the title */
        dli_table3[i] = 0x0E;                        /* COLPF1 (unused by title glyphs)   */
        dli_table4[i] = g_text_chb;                  /* title glyphs live in the text font */
    }
    dli_len = 14;
    *(volatile unsigned char *)VDSLST       = (unsigned char)((unsigned int)dli_handler & 0xFF);
    *(volatile unsigned char *)(VDSLST + 1) = (unsigned char)((unsigned int)dli_handler >> 8);
    for (i = 4; i <= 17; i++)
        dl[5 + i] |= 0x80;                          /* DLI bit on each board-band row */
    dli_start();                                    /* NMIEN: DLI + VBI, in step (write-only)  */
}

void atari_title_sky_off(void)
{
    unsigned char *dl = *(unsigned char **)DL_PTR;
    unsigned char i;
    *(volatile unsigned char *)0xD40E = 0x40;       /* NMIEN: VBI only (DLI off) */
    for (i = 4; i <= 17; i++)
        dl[5 + i] &= 0x7F;                          /* clear DLI bits */
    COLOR4 = BOARD_FIELD;                           /* restore the lapis board field */
}

/* ---- in-game board sheen (display list interrupt) ----------------------- *
 * The "living lapis tablet": the same DLI engine, but during play it grades the
 * board FIELD (COLBK, the "00" pixels) down the board band — deep-blue shaded
 * top/bottom edges easing through a brighter lapis in the middle, so the board
 * reads as a raised tablet catching light.  Every shade stays darker than the
 * tile faces (COLOR2 = 0x94), so the carved tiles keep popping; the tiles, gold
 * rosettes, pieces, and text (COLOR0/1/2/3) are all untouched.  This is the
 * Atari's signature: per-scanline colour the flat 5-register board can't have.
 * Mirrors atari_title_sky_on (14 flagged rows == dli_len, so idx self-wraps).   */
void atari_board_dli_on(void)
{
    /* The board band (rows 3..18) switches to the board charset and pins its
     * colours: COLBK black (gaps, Dark tokens), COLPF1 lapis (tile body); COLPF0
     * white and COLPF3 gold come from the shadows. The DLI fires at the end of a
     * flagged row and sets up the NEXT one, so rows 2..18 are flagged: entries
     * 0..15 = board rows 3..18, entry 16 = the "reset" for the text rows 19..23
     * (text font + the per-turn text colours, filled by atari_board_tint). */
    unsigned char *dl = *(unsigned char **)DL_PTR;
    unsigned char i;

    for (i = 0; i < 16; i++) {
        dli_table[i]  = 0x00;            /* black field                        */
        dli_table2[i] = 0x00;            /* COLPF2: unused by the board glyphs */
        dli_table3[i] = BOARD_LAPIS;     /* tile body ("10")                   */
        dli_table4[i] = g_board_chb;
    }
    dli_table[16] = 0x00; dli_table2[16] = 0x0C; dli_table3[16] = 0x00;
    dli_table4[16] = g_text_chb;
    dli_len = 17;
    *(volatile unsigned char *)VDSLST       = (unsigned char)((unsigned int)dli_handler & 0xFF);
    *(volatile unsigned char *)(VDSLST + 1) = (unsigned char)((unsigned int)dli_handler >> 8);
    for (i = 2; i <= 18; i++)
        dl[5 + i] |= 0x80;
    dli_start();                                    /* NMIEN: DLI + VBI, in step */
    atari_board_shimmer(1);                         /* gold rosettes/frame glint during play */
}

void atari_board_dli_off(void)
{
    unsigned char *dl = *(unsigned char **)DL_PTR;
    unsigned char i;
    atari_board_shimmer(0);                         /* steady gold off the board */
    *(volatile unsigned char *)0xD40E = 0x40;       /* NMIEN: VBI only (DLI off) */
    for (i = 2; i <= 18; i++)
        dl[5 + i] &= 0x7F;                          /* clear DLI bits */
#ifdef UR_A5200
    *(volatile unsigned char *)0xD409 = g_text_chb; /* no OS VBI to restore CHBASE */
#endif
    atari_setup_colors();                           /* undo the per-turn text tint */
}

/* Whose-turn cue: colour the HUD text rows by turn — Light = black text on a
 * light-grey ground, Dark = light text on a deep-green ground. The text rows
 * share COLPF1/COLPF2 with the board, so the top rows (0..2) use the OS shadow
 * registers and the rows below the board (19..23) get them from the DLI's "reset"
 * row (dli_table*[16]); the board band in between keeps grey/green via the DLI.
 * Called from draw_all each redraw, so it tracks the turn for free. */
void atari_board_tint(unsigned char player)
{
    unsigned char bg = (unsigned char)(player ? 0x04 : 0x0C);   /* COLPF2: charcoal / light grey */
    unsigned char tx = (unsigned char)(player ? 0x0E : 0x00);   /* COLPF1: light text / black text */
    COLOR1 = tx;                     /* top rows (0..2): text luminance */
    COLOR2 = bg;                     /* top rows: text background       */
    dli_table3[16] = tx;             /* reset row -> rows 19..23: text luminance */
    dli_table2[16] = bg;             /* reset row: text background      */
    dli_table[16]  = BOARD_FIELD;    /* reset row: keep the dark overscan border */
}

/* ---- player-missile graphics: round two-tone tokens --------------------- *
 * The on-board pieces are PMG round discs, not charset glyphs — true colours (a
 * real brown for Dark, independent of the playfield) and smooth positioning for
 * future animation.  The board is VERTICAL, so a column's pieces share an X: one
 * player covers one column, no multiplexing.  The shared middle column holds both
 * colours, so it takes two players (same X, different rows):
 *   P0 = Light private column (col 0)   PCOLR0 cream
 *   P1 = Dark  private column (col 2)   PCOLR1 brown
 *   P2 = Light in the middle  (col 1)   PCOLR2 cream
 *   P3 = Dark  in the middle  (col 1)   PCOLR3 brown
 * Each disc is a donut: the centre hole shows the cell beneath — the lapis field
 * (a dark pip) under a cream Light disc, or a cream charset dot under a brown Dark
 * disc — giving the two-tone "real Ur set" look.  Off-board tray stacks stay
 * charset glyphs (fixed corners, no spare players).  The move cursor is a charset
 * pointer (main.c), so all four players are free for tokens.
 */
#ifndef UR_A5200   /* PMG tokens are A8-only for v1; the 5200 draws charset disc pieces */
#define PMBASE_R (*(volatile unsigned char *)0xD407)   /* P/M base (high byte)   */
#define GRACTL_R (*(volatile unsigned char *)0xD01D)   /* P/M output enable      */
#define SDMCTL_R (*(volatile unsigned char *)0x022F)   /* DMACTL shadow          */
#define HPOSP0_R (*(volatile unsigned char *)0xD000)   /* P0..P3 = $D000..$D003  */
#define HPOSM0_R (*(volatile unsigned char *)0xD004)   /* M0..M3 = $D004..$D007  */
#define SIZEP0_R (*(volatile unsigned char *)0xD008)   /* P0..P3 width           */
#define SIZEM_R  (*(volatile unsigned char *)0xD00C)   /* all-missile widths     */
#define PCOLR0_R (*(volatile unsigned char *)0x02C0)   /* P0..P3 colour (shadow) */

#define PM_HLEFT 48    /* HPOSP for screen char column 0; a normal player is
                          8 colour clocks = one 2-char board cell wide           */
#define PM_VTOP  16    /* P/M byte offset for screen char row 0 (double-line)     */

#define TOK_LIGHT 0x0E /* cream  -> Light token bodies (P0/P2) */
#define TOK_DARK  0x24 /* brown  -> Dark  token bodies (P1/P3) */

static unsigned char pm_ram[2048];   /* 1 KB P/M area, aligned to 1 KB at run time */
static unsigned char *pm_pl[4];      /* -> the four double-line player strips       */
static unsigned char *pm_mis;        /* -> the shared missile strip (2 bits/missile) */

/* A round donut token that fills the 16x16 board box: 8 double-line bytes (= 16
 * scanlines) by 8 colour clocks (the full 2-char width), so it reads as a round
 * disc, not a squished one. A 2-clock centre hole (bits 3-4) shows the two-tone
 * "Ur set" centre: the lapis tile (a dark pip) under a cream Light disc, or a
 * cream MISSILE pip under a brown Dark disc. */
static const unsigned char tok_disc[8] = { 0x3C, 0x7E, 0xE7, 0xE7, 0xE7, 0xE7, 0x7E, 0x3C };

void atari_pmg_init(void)
{
    unsigned int   base = ((unsigned int)pm_ram + 0x3FF) & 0xFC00;  /* 1 KB align */
    unsigned char *pm   = (unsigned char *)base;
    unsigned int   i;

    for (i = 0; i < 1024; i++)
        pm[i] = 0;
    pm_pl[0] = pm + 0x200;             /* double-line players P0..P3 */
    pm_pl[1] = pm + 0x280;
    pm_pl[2] = pm + 0x300;
    pm_pl[3] = pm + 0x380;
    pm_mis   = pm + 0x180;             /* shared missile strip (M0..M3 = 2 bits each) */

    PMBASE_R = (unsigned char)(base >> 8);
    (&PCOLR0_R)[0] = TOK_LIGHT;        /* P0 cream, P1 brown, P2 cream, P3 brown */
    (&PCOLR0_R)[1] = TOK_DARK;
    (&PCOLR0_R)[2] = TOK_LIGHT;
    (&PCOLR0_R)[3] = TOK_DARK;
    for (i = 0; i < 4; i++) { (&SIZEP0_R)[i] = 0; (&HPOSP0_R)[i] = 0; }
    SIZEM_R = 0;                       /* normal-width missiles; each takes its player's
                                          colour, so M0/M2 are cream (the Dark-token pip) */
    SDMCTL_R = (unsigned char)(SDMCTL_R | 0x0C);  /* + player & missile DMA */
    GRACTL_R = 0x03;                   /* enable P/M output */
}

/* Clear all four player strips + hide them — call before drawing a fresh board,
 * and when leaving the board so no stray discs hang over the menu/title. */
void atari_pmg_tokens_clear(void)
{
    unsigned char s, i;
    for (s = 0; s < 4; s++) {
        for (i = 0; i < 128; i++)
            pm_pl[s][i] = 0;
        (&HPOSP0_R)[s] = 0;
        (&HPOSM0_R)[s] = 0;
    }
    for (i = 0; i < 128; i++)
        pm_mis[i] = 0;                  /* clear the shared missile (pip) strip */
}

/* Place a token disc for player `slot` (0..3) at board cell (char_x, char_y). */
void atari_pmg_token(unsigned char slot, unsigned char char_x, unsigned char char_y)
{
    unsigned char off = (unsigned char)(PM_VTOP + char_y * 4);
    unsigned char k;
    /* the disc spans the full 8-clock (2-char) box, so no centring offset */
    (&HPOSP0_R)[slot] = (unsigned char)(PM_HLEFT + char_x * 4);
    for (k = 0; k < 8; k++)              /* 8 double-line bytes = the full 16px cell */
        pm_pl[slot][off + k] = tok_disc[k];
}

/* Clear one token disc (the 8 PM bytes of the cell at char_y) without touching the
 * other pieces in that player strip — used by the glide / fly-back animation. */
void atari_pmg_token_clear(unsigned char slot, unsigned char char_y)
{
    unsigned char off = (unsigned char)(PM_VTOP + char_y * 4);
    unsigned char k;
    for (k = 0; k < 8; k++)
        pm_pl[slot][off + k] = 0;
}

/* Cream pip in the centre of a Dark token's donut hole, via a missile (mslot 0 or
 * 2 — both take a Light player's cream colour). The hole is 2 colour clocks at the
 * disc's centre (HPOS+1 +3) and the box-centre rows; a 2-clock missile fills it,
 * so a brown disc reads as "brown with a cream centre" — the real Ur dark piece. */
void atari_pmg_pip(unsigned char mslot, unsigned char char_x, unsigned char char_y)
{
    unsigned char off  = (unsigned char)(PM_VTOP + char_y * 4 + 3);   /* box centre */
    unsigned char bits = (unsigned char)(mslot == 0 ? 0x03 : 0x30);   /* M0 / M2 bits */
    (&HPOSM0_R)[mslot] = (unsigned char)(PM_HLEFT + char_x * 4 + 3);   /* over the hole (bits 3-4) */
    pm_mis[off]     |= bits;
    pm_mis[off + 1] |= bits;            /* ~4 scanlines tall */
}
#else  /* UR_A5200: no PMG — main.c draws pieces as charset disc glyphs */
void atari_pmg_init(void) { }
void atari_pmg_tokens_clear(void) { }
void atari_pmg_pip(unsigned char mslot, unsigned char char_x, unsigned char char_y)
{ (void)mslot; (void)char_x; (void)char_y; }
void atari_pmg_token(unsigned char slot, unsigned char char_x, unsigned char char_y)
{ (void)slot; (void)char_x; (void)char_y; }
void atari_pmg_token_clear(unsigned char slot, unsigned char char_y)
{ (void)slot; (void)char_y; }
#endif /* !UR_A5200 (PMG) */

#ifndef UR_A5200
/* ---- joystick input (port 1, OS shadow registers) ----------------------- */
#define STICK0_R (*(volatile unsigned char *)0x0278)
#define STRIG0_R (*(volatile unsigned char *)0x0284)

unsigned char atari_stick(void) { return STICK0_R; }
unsigned char atari_trig(void)  { return (unsigned char)(STRIG0_R == 0); }
#endif /* !UR_A5200 (input is in a5200scr.c) */

/* Busy-wait roughly `frames` display frames (~262 scanlines each, NTSC). This is
 * the game's per-frame heartbeat: each frame it advances the music one tick, steps
 * the in-game gold shimmer, and polls the music-toggle key — so the Hymn plays
 * (and the rosettes glint) smoothly while the game animates or waits for input. */
void atari_wait_frames(unsigned char frames)
{
    unsigned char f;
    unsigned int i;
    for (f = 0; f < frames; f++) {
        music_tick();
        shimmer_step();
        music_toggle_poll();
        for (i = 0; i < 262u; i++)
            WSYNC = 0;
    }
}

/* Lower AUDF1 = higher pitch (it's a divisor). Durations in scanlines. */
void sfx_roll(void)    { tone(96, 8, 500);  tone(72, 8, 500); }
void sfx_move(void)    { tone(80, 6, 600); }
void sfx_capture(void) { buzz(200, 12, 2400); }
void sfx_rosette(void) { tone(64, 8, 500);  tone(48, 8, 900); }
void sfx_score(void)   { tone(72, 8, 400);  tone(50, 8, 400);  tone(36, 8, 600); }
void sfx_win(void)
{
    tone(121, 8, 700);
    tone(96,  8, 700);
    tone(72,  8, 700);
    tone(60,  8, 1200);
}

/* ---- title music: the Hurrian Hymn, 3-voice POKEY player ----------------- *
 * A small frame-tick player (music_start / music_tick / music_stop): one tick
 * per display frame advances three POKEY voices and writes their registers. The
 * caller ticks it once per frame from a wait loop (the title menu), so it is
 * non-blocking and loops the tune under the menu. Voices, after the QuickMusic
 * shape borrowed from Ultima V (channel 4 is left free for SFX):
 *   v0 melody  — ur_hymn, full volume
 *   v1 harmony — the melody an octave below (AUDF≈2*x+1), softer: a second lyre
 *   v2 bass    — a low B drone (the tonic), re-plucked slowly, grounding the key
 * Each note is a pluck: attack to a set volume, then a gentle linear decay, so
 * the chip "breathes" like a lyre instead of the old flat single tone.
 *
 * POKEY AUDF divisor for each scale note, indexed by (midi - music_note_lo) over
 * B4..A5 (lower divisor = higher pitch; f = 63921 / (2*(AUDF+1))). */
static const unsigned char hymn_pokey[11] = {
    64, 60, 57, 53, 50, 47, 45, 42, 40, 37, 35   /* B4 C5 C#5 D5 D#5 E5 F5 F#5 G5 G#5 A5 */
};

#define ROW_FRAMES   13   /* frames per eighth-note row (tempo) */
#define ENV_DECAY     6   /* frames between each volume-- (pluck decay rate) */
#define ATT_MEL      13   /* attack volume: melody  */
#define ATT_HARM      7   /*                harmony */
#define ATT_BASS      9   /*                bass    */
#define BASS_AUDF   129   /* B3 drone (B4 divisor 64 -> octave below 2*64+1) */

/* (player + shimmer state declared near the top of the file) */

void music_start(void)
{
    AUDCTL = 0;
    m_step = m_steprow = m_grow = m_envcnt = 0;
    m_rowframe = 0;                 /* 0 -> first tick processes row 0 immediately */
    v_vol[0] = v_vol[1] = v_vol[2] = 0;
    v_audf[0] = v_audf[1] = v_audf[2] = 0;
    m_playing = 1;
}

void music_stop(void)
{
    m_playing = 0;
    AUDC1 = AUDC2 = AUDC3 = 0;      /* silence the three music voices */
}

void music_tick(void)
{
    if (!m_playing)
        return;

    if (++m_envcnt >= ENV_DECAY) {  /* pluck decay: ease every voice toward silence */
        m_envcnt = 0;
        if (v_vol[0]) v_vol[0]--;
        if (v_vol[1]) v_vol[1]--;
        if (v_vol[2]) v_vol[2]--;
    }

    if (m_rowframe == 0) {          /* start of an eighth-note row */
        if (m_steprow == 0) {       /* a new note -> (re)pluck melody + harmony */
            unsigned char note = ur_hymn[m_step].note;
            if (note == MUSIC_REST) {
                v_vol[0] = v_vol[1] = 0;
            } else {
                unsigned char a = hymn_pokey[note - music_note_lo];
                v_audf[0] = a;                              v_vol[0] = ATT_MEL;
                v_audf[1] = (unsigned char)(a + a + 1);     v_vol[1] = ATT_HARM; /* 8ve below */
            }
        }
        if ((m_grow & 3) == 0) {    /* re-pluck the drone every half-note */
            v_audf[2] = BASS_AUDF;
            v_vol[2]  = ATT_BASS;
        }
        m_grow++;
        if (++m_steprow >= ur_hymn[m_step].dur) {
            m_steprow = 0;
            if (++m_step >= (unsigned char)ur_hymn_len) { m_step = 0; m_grow = 0; }
        }
        m_rowframe = ROW_FRAMES;
    }
    m_rowframe--;

    AUDF1 = v_audf[0]; AUDC1 = (unsigned char)(PURE_TONE | v_vol[0]);
    AUDF2 = v_audf[1]; AUDC2 = (unsigned char)(PURE_TONE | v_vol[1]);
    AUDF3 = v_audf[2]; AUDC3 = (unsigned char)(PURE_TONE | v_vol[2]);
}

/* ---- in-game gold shimmer (rosettes + cursor share COLOR3) --------------- *
 * While the board is up (gated by g_shimmer, set with the board DLI) the gold
 * COLOR3 breathes a slow luminance pulse, so the rosettes and move cursor glint
 * like worked metal. Cheap: one register write every few frames off the heartbeat
 * (the per-tile flame idea from Ultima V, applied to the whole COLOR3 plane). */
void atari_board_shimmer(unsigned char on)
{
    g_shimmer = on;
    if (!on) COLOR3 = 0x2A;        /* restore steady gold */
    else { sh_lum = 10; sh_up = 1; sh_cnt = 0; }
}

static void shimmer_step(void)
{
    if (!g_shimmer)
        return;
    if (++sh_cnt < 6)              /* slow the pulse to ~10 Hz */
        return;
    sh_cnt = 0;
    if (sh_up) { sh_lum += 2; if (sh_lum >= 14) sh_up = 0; }
    else       { sh_lum -= 2; if (sh_lum <= 8)  sh_up = 1; }
    COLOR3 = (unsigned char)(0x20 | sh_lum);   /* gold hue, pulsing luminance */
}

/* OPTION key (A8) toggles the music on/off, edge-detected so one press flips it
 * once. CONSOL bit 2 reads 0 while OPTION is held. (The 5200 has no console keys
 * on this path; its toggle can ride the keypad later.) */
static void music_toggle_poll(void)
{
#ifndef UR_A5200
    static unsigned char prev;
    unsigned char now = (unsigned char)(*(volatile unsigned char *)0xD01F & 0x04);
    if (!now && prev) {            /* freshly pressed */
        if (m_playing) music_stop();
        else           music_start();
    }
    prev = now;
#endif
}
