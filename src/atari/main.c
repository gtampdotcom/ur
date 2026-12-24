/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Atari 8-bit Royal Game of Ur — playable client.
 *
 * Horizontal board: 3 rows x 8 columns (top = Light, middle = the shared lane,
 * bottom = Dark), each square 4x3 characters in the ANTIC mode-4 band with its
 * own board charset (switched in by the board DLI). Text sits above and below
 * the band because ANTIC's mode is per screen row. Modes:
 * local hot-seat, one player vs the AI, and online via FujiNet (N: TCP).
 *
 * All rules + the AI come from the shared core (src/common/ur); the protocol
 * from src/common/proto. This file only renders, reads input, and talks N:.
 */
#include <stdint.h>
#include <stdbool.h>
#include <conio.h>

#include "ur.h"
#include "ur_game.h"        /* shared local-game controller + plat.h interface */
#include "proto.h"
#include "atarihw.h"
#include "music.h"             /* the Hurrian Hymn title theme (shared melody) */
/* UR_NET: FujiNet online play. Always on the A8; on the 5200 only in the
 * FujiNet-cartridge build (make a5200 ONLINE=1 -> -DUR_A5200_NET). */
#if !defined(UR_A5200) || defined(UR_A5200_NET)
#define UR_NET 1
#endif
#ifdef UR_NET
#include "fujinet-network.h"
#include "fujinet-fuji.h"      /* fuji_*_appkey: persistent profile on the FujiNet SD */
#endif

/* HORIZONTAL board (like the SMS): 3 rows x 8 cols, row 0=Light(top) 1=shared(mid)
 * 2=Dark(bottom). Each cell is 2x2 chars (16x16). Laid out inside the mode-4 board
 * band (char rows 3..18) so the display list + DLI are unchanged. */
#define BOARD_X    4        /* 8 squares x 4 chars = 32 wide, centred on 40 cols */
#define BOARD_Y    6        /* 3 squares x 3 char rows -> rows 6..14             */
#define LTRAY_Y    4        /* Light tray (above the board, in the mode-4 band)  */
#define DTRAY_Y    16       /* Dark tray  (below the board)                      */
#define TRAY_WX    4        /* waiting beads from here, every other column       */
#define TRAY_HX    35       /* borne-off beads from here leftwards               */
#define ROW_TURN   1
#define ROW_ROLL   2
#define SEAT_X     28       /* online: "You: Light" on the title row            */
#define ROW_MOVE   19       /* move list (rows 19..22, below the mode-4 board band) */
#define ROW_MSG    23
#define ANIM_STEP 6         /* frames per cell while a piece glides (~0.1s/cell) */
#define ANIM_FLY  3         /* frames per cell for a captured piece flying back (faster) */
#define NO_ROLL  0xFF
#define UR_DEFAULT_HOST "thefnords.com"   /* the Ur server; runtime-configurable (menu 7) */
#define DIE_MARKED   '^'
#define DIE_UNMARKED '_'

/* POKEY RANDOM register: $D20A on the A8, $E80A on the 5200 (POKEY at $E800). */
#ifdef UR_A5200
#define POKEY_RND_ADDR 0xE80A
#else
#define POKEY_RND_ADDR 0xD20A
#endif

/* FujiNet AppKey (persistent SD storage) for the local player profile. Creator
 * IDs 0x0000-0x00FF are reserved by FujiNet for internal use; apps use > 0xFF.
 * 0x5552 = 'UR'. There is no official registry yet, so this should be confirmed
 * with the FujiNet project (same conversation as the lobby appkey). */
#define UR_CREATOR_ID  0x5552u
#define UR_APP_ID      0x01
#define UR_KEY_PROFILE 0x00

/* FujiNet lobby handoff: when the lobby boots our client it writes the chosen
 * server's URL into AppKey creator 0x0001 / app 0x01 / key = our lobby appkey.
 * Reading it lets us auto-connect to the lobby-selected server. (Convention
 * confirmed against the FujiNet lobby + 5 Card Stud client.) */
#define UR_LOBBY_CREATOR 0x0001u
#define UR_LOBBY_APP     0x01
#define UR_LOBBY_APPKEY  0x06     /* matches the server's lobby appkey (UR_APPKEY=6) */

static char     g_name[UR_NAME_LEN + 1] = "";  /* player name + NUL; empty = unset */
static uint16_t g_wins    = 0;   /* games won vs the computer (persisted)  */
static char     g_host[33] = UR_DEFAULT_HOST;  /* server host/IP (<=32, persisted) */
static char     g_net_url[64];   /* built: N:TCP://<host>:1234/            */
static char     g_top_url[64];   /* built: N:HTTP://<host>:8080/top        */

static void title_idle(void);   /* title music heartbeat (defined with the menu) */

#ifdef UR_NET
#ifdef UR_A5200
/* The FujiNet 5200 cart paints "FN" + its protocol version into its mailbox
 * window; on any other cart those bytes read as ROM filler. fujinet-lib's
 * network_init() always succeeds, and a call to an absent cart only fails
 * after its 6-91 s timeout, so check first. (fujinet-atari5200.h isn't in the
 * release zip, hence the bare declaration.) */
extern bool fuji_a5200_present(void);
#define net_present() fuji_a5200_present()
#else
/* A8: SIO calls fail fast without FujiNet. A function, not a constant, so cc65
 * doesn't flag the 5200-only early returns as unreachable. */
static bool net_present(void) { return true; }
#endif
#endif

static unsigned char cellx(unsigned char col) { return (unsigned char)(BOARD_X + col * 4); }
static unsigned char celly(unsigned char row) { return (unsigned char)(BOARD_Y + row * 3); }

/* The board band is drawn straight into screen RAM in the board charset
 * (board_glyphs.h); every board character is inverse so "11" pixels are gold. */
#define BOARD_SETS_ONLY
#include "board_glyphs.h"
#ifdef UR_A5200
#define SCREEN_PTR (*(unsigned char **)0x001B)   /* our SAVMSC shadow (a5200scr.c) */
#else
#define SCREEN_PTR (*(unsigned char **)0x0058)   /* OS SAVMSC */
#endif
static void board_put(unsigned char x, unsigned char y, unsigned char code)
{
    SCREEN_PTR[(unsigned int)y * 40 + x] = (unsigned char)(code | 0x80);
}

/* Square sets in board_sets[]: 0 dots, 1 eye, 2 rose, 3 Light, 4 Dark; +5 = the
 * same square inside the gold selection frame. */
#define SET_DOTS 0
#define SET_EYE  1
#define SET_ROSE 2
#define SET_TOKL 3
#define SET_TOKD 4
#define SET_SEL  5
static void draw_set(unsigned char col, unsigned char row, unsigned char set)
{
    const unsigned char *g = board_sets[set];
    unsigned char x = cellx(col), y = celly(row), i, j;
    for (j = 0; j < 3; j++)
        for (i = 0; i < 4; i++)
            board_put((unsigned char)(x + i), (unsigned char)(y + j), *g++);
}

/* Path position (1..14) -> board cell. HORIZONTAL: row 0=Light, 1=shared, 2=Dark;
 * cols 0..7. (Same mapping as the SMS/C64/GB ports.) False if off-board. */
static bool pos_to_cell(unsigned char player, unsigned char pos,
                        unsigned char *row, unsigned char *col)
{
    if (pos < 1 || pos > 14)
        return false;
    if (pos <= 4) {                       /* private entry */
        *row = player ? 2 : 0;
        *col = (unsigned char)(4 - pos);
    } else if (pos <= 12) {               /* shared middle row */
        *row = 1;
        *col = (unsigned char)(pos - 5);
    } else {                              /* private exit */
        *row = player ? 2 : 0;
        *col = (pos == 13) ? 7 : 6;
    }
    return true;
}

/* H-shape: the shared middle row spans all 8 cols; the private rows skip the
 * bridge (cols 4-5). Rosettes at the 4 block corners + the shared centre. */
static bool cell_exists(unsigned char row, unsigned char col)
{
    return row == 1 || col <= 3 || col >= 6;
}
static bool is_rosette_cell(unsigned char row, unsigned char col)
{
    return (row != 1 && (col == 0 || col == 6)) || (row == 1 && col == 3);
}

static unsigned char count_at(unsigned char player, unsigned char pos)
{
    unsigned char i, n = 0;
    for (i = 0; i < UR_PIECES; i++)
        if (ur_g.piece[player][i] == pos)
            n++;
    return n;
}

static bool opp_on(unsigned char player, unsigned char pos)
{
    return count_at((unsigned char)(1 - player), pos) > 0;
}

/* What sits on a board square: its token if any, else its inlay. */
static unsigned char cell_set(unsigned char row, unsigned char col)
{
    unsigned char pl, i, rr, cc;
    for (pl = 0; pl < UR_NUM_PLAYERS; pl++)
        for (i = 0; i < UR_PIECES; i++)
            if (pos_to_cell(pl, ur_g.piece[pl][i], &rr, &cc) && rr == row && cc == col)
                return pl ? SET_TOKD : SET_TOKL;
    if (is_rosette_cell(row, col)) return SET_ROSE;
    return row == 1 ? SET_EYE : SET_DOTS;
}

static unsigned char cur_r = 0xFF, cur_c;   /* selected square; 0xFF = none */

void plat_draw(unsigned char roll, const char *msg)
{
    unsigned char row, col, pl, i, k, n, y;

    clrscr();
    cur_r = 0xFF;                     /* the redraw drops any selection frame */
    cputsxy(0, 0, "The Royal Game of Ur");

    /* Carved, inlaid squares (skipping the H-shape cut-away), each showing its
     * token if one sits there: gold rosettes, gold eyes down the shared lane,
     * white quincunx studs on the private lanes. */
    for (row = 0; row < 3; row++)
        for (col = 0; col < 8; col++)
            if (cell_exists(row, col))
                draw_set(col, row, cell_set(row, col));

    /* Trays: Light above, Dark below; waiting beads from the left, borne-off
     * beads from the right. */
    for (pl = 0; pl < UR_NUM_PLAYERS; pl++) {
        y = pl ? DTRAY_Y : LTRAY_Y;
        i = pl ? BG_BEAD_D : BG_BEAD_L;
        n = count_at(pl, UR_POS_START);
        for (k = 0; k < n; k++) board_put((unsigned char)(TRAY_WX + k * 2), y, i);
        n = (unsigned char)ur_score(&ur_g, pl);
        for (k = 0; k < n; k++) board_put((unsigned char)(TRAY_HX - k * 2), y, i);
    }

    atari_board_tint(ur_g.turn);     /* frame the board in the active player's hue */
    gotoxy(0, ROW_TURN);
    cprintf("Turn: %s", ur_g.turn ? "Dark (black)" : "Light (white)");
    if (roll != NO_ROLL) {
        gotoxy(0, ROW_ROLL);
        cputs("Roll:");
        for (i = 0; i < 4; i++)
            cputc(i < roll ? DIE_MARKED : DIE_UNMARKED);
        cprintf(" %u", roll);
    }

    /* Start/home counts used to live here; the corner trays now show that, so
     * the rows below the board (19..22) are free for the move list. */
    if (msg && msg[0])
        cputsxy(0, ROW_MSG, msg);
}

/* plat.h: RNG entropy from the POKEY hardware random register (the controller
 * seeds the core with this on the first game). */
uint16_t plat_seed(void)
{
    volatile unsigned char *RANDOM = (volatile unsigned char *)POKEY_RND_ADDR;
    return (uint16_t)(((uint16_t)*RANDOM << 8) ^ (uint16_t)*RANDOM);
}

/* Centre a string on a text row. */
static void center(unsigned char y, const char *s)
{
    unsigned char n = 0;
    while (s[n]) n++;
    cputsxy((unsigned char)((40 - n) / 2), y, s);
}

/* Selection: the chosen square is redrawn inside a gold frame. */
static void cursor_hide(void)
{
    if (cur_r != 0xFF) { draw_set(cur_c, cur_r, cell_set(cur_r, cur_c)); cur_r = 0xFF; }
}
static void cursor_at(unsigned char row, unsigned char col)
{
    cursor_hide();
    cur_r = row; cur_c = col;
    draw_set(col, row, (unsigned char)(cell_set(row, col) + SET_SEL));
}

/* Frame a piece's board square (or drop the frame if it was borne off). */
static void highlight_dest(unsigned char player, unsigned char dest)
{
    unsigned char rr, cc;
    if (pos_to_cell(player, dest, &rr, &cc))
        cursor_at(rr, cc);
    else
        cursor_hide();
}

static void sfx_for_result(const ur_move_result *r)
{
    if (r->won)           sfx_win();
    else if (r->captured) sfx_capture();
    else if (r->scored)   sfx_score();
    else if (r->rosette)  sfx_rosette();
    else                  sfx_move();
}

/* Wait for the player to acknowledge: a fresh trigger press or any key. Paces on
 * the per-frame heartbeat so the music keeps playing (and rosettes glint) while
 * we wait. */
static void wait_action(void)
{
    while (atari_trig()) atari_wait_frames(1);   /* drain a held trigger */
    for (;;) {
        if (kbhit()) { cgetc(); return; }
        if (atari_trig()) return;
        atari_wait_frames(1);
    }
}

/* List the legal moves below the board (rows ROW_MOVE..+3), highlight the
 * selected one, and place the cursor box on its board cell. Scrolls to keep the
 * selection visible when there are more moves than rows. */
#define MOVE_ROWS 4
static void show_option(unsigned char player, const unsigned char *srcs,
                        unsigned char nsrc, unsigned char sel, unsigned char roll)
{
    unsigned char src, dest, cell, rr, cc, k, idx, top;

    src  = srcs[sel];
    dest = (unsigned char)(src + roll);
    cell = (src == UR_POS_START) ? dest : src;     /* on-board 1..14 */
    if (pos_to_cell(player, cell, &rr, &cc))
        cursor_at(rr, cc);

    top = 0;                                        /* scroll window */
    if (nsrc > MOVE_ROWS && sel >= MOVE_ROWS)
        top = (unsigned char)(sel - (MOVE_ROWS - 1));

    for (k = 0; k < MOVE_ROWS; k++) {
        cclearxy(0, (unsigned char)(ROW_MOVE + k), 39);   /* clear the line */
        idx = (unsigned char)(top + k);
        if (idx >= nsrc)
            continue;
        gotoxy(0, (unsigned char)(ROW_MOVE + k));
        src  = srcs[idx];
        dest = (unsigned char)(src + roll);
        if (idx == sel) revers(1);
        if (src == UR_POS_START)
            cprintf("%u) enter -> %u", idx + 1, dest);
        else
            cprintf("%u) %u -> %u", idx + 1, src, dest);
        if (dest == UR_POS_HOME)                              cprintf("  home");
        else if (ur_is_rosette(dest))                         cprintf("  rosette");
        else if (ur_is_shared(dest) && opp_on(player, dest))  cprintf("  capture!");
        if (idx == sel) revers(0);
    }
}

/* Joystick/number-key move chooser, shared by hot-seat and online play. The
 * highlight cursor moves over the legal options; FIRE (or 1..N) selects.
 * Returns the chosen piece index, or -1 if there is no legal move. */
int8_t plat_choose_move(unsigned char player, unsigned char roll)
{
    unsigned char pieces[UR_PIECES], srcs[UR_PIECES];
    unsigned char count, nsrc, i, j, pos, sel, centered, s;
    bool seen;
    char key;

    count = ur_legal_moves(&ur_g, player, roll, pieces);
    if (count == 0)
        return -1;

    nsrc = 0;
    for (i = 0; i < count; i++) {
        pos = ur_g.piece[player][pieces[i]];
        seen = false;
        for (j = 0; j < nsrc; j++)
            if (srcs[j] == pos) { seen = true; break; }
        if (!seen)
            srcs[nsrc++] = pos;
    }

    plat_draw(roll, "Stick: choose   FIRE/1-N: move");
    sel = 0;
    show_option(player, srcs, nsrc, sel, roll);
    while (atari_trig()) { }            /* don't inherit the roll's trigger press */
    centered = 1;
    for (;;) {
        if (kbhit()) {
            key = cgetc();
            if (key >= '1' && key < (char)('1' + nsrc)) { sel = (unsigned char)(key - '1'); break; }
        }
        if (atari_trig())
            break;
        s = atari_stick();
        if ((s & 0x0F) == 0x0F) {
            centered = 1;
        } else if (centered) {
            if (!(s & 0x04) || !(s & 0x01))   /* left/up -> previous */
                sel = (unsigned char)((sel + nsrc - 1) % nsrc);
            else                              /* right/down -> next */
                sel = (unsigned char)((sel + 1) % nsrc);
            show_option(player, srcs, nsrc, sel, roll);
            centered = 0;
        }
        atari_wait_frames(1);                 /* pace the poll + pump the music */
    }

    pos = srcs[sel];
    for (i = 0; i < count; i++)
        if (ur_g.piece[player][pieces[i]] == pos)
            return (int8_t)pieces[i];
    return (int8_t)pieces[0];
}

/* Token glide is retired with the PMG tokens (the horizontal charset board draws
 * tokens as charset cells, which can't slide a single disc). Moves settle instantly
 * via the next draw_all; kept as a no-op so the turn code is unchanged. A brief
 * frame wait keeps the music heartbeat ticking. */
static void anim_glide(unsigned char player, unsigned char from, unsigned char to,
                       unsigned char frames)
{
    (void)player; (void)from; (void)to;
    atari_wait_frames(frames);
}

/* Rattle the four tetrahedral dice through random faces, then settle on `roll`.
 * Panel row, so it's monochrome (matches the text HUD); POKEY RANDOM drives the
 * tumble. The next draw_all repaints the settled dice, so this is just the lead-up. */
static void dice_tumble(unsigned char roll)
{
    volatile unsigned char *RND = (volatile unsigned char *)POKEY_RND_ADDR;
    unsigned char t, i, r;

    gotoxy(0, ROW_ROLL);
    cputs("Roll:");
    for (t = 0; t < 8; t++) {
        r = *RND;
        gotoxy(5, ROW_ROLL);
        for (i = 0; i < 4; i++)
            cputc((r & (unsigned char)(1u << i)) ? DIE_MARKED : DIE_UNMARKED);
        atari_wait_frames(4);
    }
    gotoxy(5, ROW_ROLL);                       /* settle on the real roll */
    for (i = 0; i < 4; i++)
        cputc(i < roll ? DIE_MARKED : DIE_UNMARKED);
    cprintf(" %u", roll);
}

/* plat.h: the shared controller (src/common/ur_game.c) owns the turn loop and calls
 * these. RNG entropy is plat_seed() above. The token "glide" is a no-op pause now
 * (the horizontal charset board settles tokens instantly), but plat_animate keeps
 * the Atari's cursor-hide + destination highlight. */
void plat_wait(void) { wait_action(); }
void plat_roll(unsigned char roll) { sfx_roll(); dice_tumble(roll); }
void plat_sfx_result(const ur_move_result *res) { sfx_for_result(res); }
void plat_animate(unsigned char player, unsigned char from, unsigned char to)
{
    cursor_hide();
    anim_glide(player, from, to, ANIM_STEP);
    highlight_dest(player, to);
}

/* plat.h: choose the AI difficulty (keyboard 1/2/3). */
uint8_t plat_pick_level(void)
{
    char c;
    clrscr();
    cputsxy(0, 1, "Difficulty:");
    cputsxy(2, 4, "1) Easy");
    cputsxy(2, 5, "2) Normal");
    cputsxy(2, 6, "3) Hard");
    cputsxy(0, 8, "Press 1-3");
    do { c = cgetc(); } while (c < '1' || c > '3');
    return (uint8_t)(c - '1');
}

/* End-of-game screen: the finished board (the winner's seven pieces sit borne-off
 * in the corner tray) under a result banner, with a play-again prompt. */
static void show_result(const char *banner)
{
    plat_draw(NO_ROLL, "");
    cclearxy(0, ROW_TURN, 40);          /* wipe the "Turn:" / roll lines so the */
    cclearxy(0, ROW_ROLL, 40);          /* banner sits on a clean row           */
    revers(1); center(ROW_TURN, banner); revers(0);
    center(ROW_MSG, "Press FIRE or a key to play again");
    wait_action();
}

#ifdef UR_NET   /* ===== FujiNet online + profile + name/host entry ===== */
/* ---- online mode (FujiNet N:TCP, server-authoritative) ------------------ */

/* Poll for the next STATE. 1 = got one, 0 = disconnected/error, -1 = the player
 * pressed a key (cancel back to the menu). */
static int8_t read_state(ur_snapshot *snap)
{
    uint8_t  buf[UR_STATE_MSG_LEN];
    uint16_t bw;
    uint8_t  conn, err;
    int16_t  n;

    for (;;) {
        if (kbhit()) { cgetc(); return -1; }       /* let the player bail out */
        if (network_status(g_net_url, &bw, &conn, &err) != FN_ERR_OK)
            return 0;
        if (bw >= UR_STATE_MSG_LEN)
            break;
        if (conn == 0)
            return 0;
        atari_wait_frames(3);          /* ~20 polls/s: gentle on NetSIO */
    }
    n = network_read(g_net_url, buf, UR_STATE_MSG_LEN);
    if (n < (int16_t)UR_STATE_MSG_LEN)
        return 0;
    return ur_proto_decode_state(buf, (uint8_t)n, snap) ? 1 : 0;
}

static void show_seat(const ur_snapshot *snap)
{
    gotoxy(SEAT_X, 0);
    cprintf("You: %s", snap->seat ? "Dark" : "Light");
}

/* Wait for the first STATE, counting down to the server's AI fallback. Returns
 * 1 = got a snapshot, 0 = disconnected, -1 = the player pressed a key (wants to
 * play the computer locally rather than keep waiting). */
static int8_t online_wait(ur_snapshot *snap)
{
    uint8_t  buf[UR_STATE_MSG_LEN];
    uint16_t bw;
    uint8_t  conn, err;
    int16_t  n;
    unsigned char secs = 60, ticks = 0;

    gotoxy(10, 21); cprintf("computer joins in %2u", secs);
    for (;;) {
        if (kbhit()) { cgetc(); return -1; }
        if (network_status(g_net_url, &bw, &conn, &err) != FN_ERR_OK)
            return 0;
        if (bw >= UR_STATE_MSG_LEN) {
            n = network_read(g_net_url, buf, UR_STATE_MSG_LEN);
            return (n >= (int16_t)UR_STATE_MSG_LEN &&
                    ur_proto_decode_state(buf, (uint8_t)n, snap)) ? 1 : 0;
        }
        if (conn == 0)
            return 0;
        atari_wait_frames(6);                 /* ~0.1s per poll */
        if (++ticks >= 10) {                  /* ~1 second elapsed */
            ticks = 0;
            if (secs) secs--;
            gotoxy(10, 21); cprintf("computer joins in %2u", secs);
        }
    }
}

/* Returns true if the player chose to bail out and play the computer locally. */
/* An online failure before the game starts: a plain text screen (the board
 * band isn't set up yet, so plat_draw would show board glyphs as junk). */
static void net_fail(const char *msg)
{
    atari_text_mode();
    clrscr();
    center(10, msg);
    center(23, "FIRE or a key to return");
    wait_action();
    atari_mode4_board();
}

static bool online_game(void)
{
    ur_snapshot snap;
    uint8_t cmd[2 + UR_NAME_LEN + 2];  /* JOIN is type+version+name */
    int8_t picked, rc;

    if (!net_present()) {
        net_fail("No FujiNet cartridge found."); return false;
    }
    if (network_init() != FN_ERR_OK) {
        net_fail("network_init failed."); return false;
    }
    if (network_open(g_net_url, OPEN_MODE_RW, 0) != FN_ERR_OK) {
        net_fail("Could not connect to the server."); return false;
    }
    network_write(g_net_url, cmd, ur_proto_join(cmd, g_name));

    clrscr();
    cputsxy(0, 0, "The Royal Game of Ur");
    center(2, "Connecting to");
    center(3, g_host);
    center(20, "Waiting for an opponent...");
    center(23, "or press a key to play the computer");

    rc = online_wait(&snap);
    if (rc == -1) { network_close(g_net_url); return true; }   /* play computer locally */
    if (rc == 0) {
        plat_draw(NO_ROLL, "Disconnected. FIRE/key."); wait_action();
        network_close(g_net_url); return false;
    }

    atari_board_dli_on();               /* board charset + colours for the band */
    for (;;) {
        ur_g = snap.state;
        if (snap.flags & UR_FLAG_CAPTURED)      sfx_capture();
        else if (snap.flags & UR_FLAG_SCORED)   sfx_score();
        else if (snap.flags & UR_FLAG_ROSETTE)  sfx_rosette();

        if (snap.phase == UR_PHASE_OVER) {
            show_result(snap.winner == (int8_t)snap.seat ? " YOU WIN! " : " YOU LOSE ");
            break;
        }
        if (snap.state.turn != snap.seat) {
            plat_draw(snap.phase == UR_PHASE_MOVE ? snap.roll : NO_ROLL, "Opponent's turn...");
            show_seat(&snap);
        } else if (snap.phase == UR_PHASE_ROLL) {
            plat_draw(NO_ROLL, "Your turn - FIRE/key to roll");
            show_seat(&snap);
            wait_action();
            sfx_roll();
            network_write(g_net_url, cmd, ur_proto_roll(cmd));
        } else {
            picked = plat_choose_move(snap.seat, snap.roll);
            if (picked >= 0)
                network_write(g_net_url, cmd, ur_proto_move(cmd, (unsigned char)picked));
        }
        rc = read_state(&snap);
        if (rc == -1) break;                  /* player quit to the menu */
        if (rc == 0) { plat_draw(NO_ROLL, "Disconnected. FIRE/key."); wait_action(); break; }
    }
    atari_board_dli_off();
    network_close(g_net_url);
    return false;
}

/* ---- persistent player profile (FujiNet AppKey) ------------------------- */

static char *url_append(char *d, const char *s)
{
    while (*s) *d++ = *s++;
    return d;
}

/* Build the N:TCP / N:HTTP device specs from the configured host. Ports fixed. */
static void build_urls(void)
{
    char *p;
    p = g_net_url;
    p = url_append(p, "N:TCP://");
    p = url_append(p, g_host);
    p = url_append(p, ":1234/");
    *p = 0;
    p = g_top_url;
    p = url_append(p, "N:HTTP://");
    p = url_append(p, g_host);
    p = url_append(p, ":8080/top");
    *p = 0;
}

#ifndef UR_A5200
static bool is_host_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '.' || c == '-';
}
#endif

/* Load name + win count from our appkey. False if no FujiNet/SD (keeps defaults). */
static bool profile_load(void)
{
    uint8_t  buf[MAX_APPKEY_LEN + 2];
    uint16_t cnt = 0;
    unsigned char i, n;

    if (!net_present())
        return false;
    fuji_set_appkey_details(UR_CREATOR_ID, UR_APP_ID, DEFAULT);
    if (!fuji_read_appkey(UR_KEY_PROFILE, &cnt, buf) || cnt < UR_NAME_LEN + 2)
        return false;
    /* layout: name[UR_NAME_LEN] (NUL-padded), wins (2), hostlen (1), host[] */
    n = 0;
    for (i = 0; i < UR_NAME_LEN; i++) {
        char ch = (char)buf[i];
        if (ch == 0) break;
        if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == ' ')
            g_name[n++] = ch;
    }
    while (n > 0 && g_name[n - 1] == ' ') n--;   /* trim trailing spaces */
    g_name[n] = 0;
    g_wins = (uint16_t)(buf[UR_NAME_LEN] | ((uint16_t)buf[UR_NAME_LEN + 1] << 8));
    if (cnt >= UR_NAME_LEN + 3) {                /* optional host string follows */
        unsigned char hl = buf[UR_NAME_LEN + 2];
        if (hl > 0 && hl <= 32 && (uint16_t)(UR_NAME_LEN + 3 + hl) <= cnt) {
            for (i = 0; i < hl; i++)
                g_host[i] = (char)buf[UR_NAME_LEN + 3 + i];
            g_host[hl] = 0;
        }
    }
    return true;
}

/* Persist name + win count. Silently no-ops if no FujiNet is attached. */
static void profile_save(void)
{
    uint8_t buf[UR_NAME_LEN + 3 + 32];
    unsigned char hl = 0, nl = 0, i;
    while (g_name[nl] && nl < UR_NAME_LEN) nl++;
    for (i = 0; i < UR_NAME_LEN; i++)        /* name, NUL-padded */
        buf[i] = (i < nl) ? (uint8_t)g_name[i] : 0;
    buf[UR_NAME_LEN]     = (uint8_t)(g_wins & 0xFF);
    buf[UR_NAME_LEN + 1] = (uint8_t)(g_wins >> 8);
    while (g_host[hl] && hl < 32)            /* append the configured host */
        hl++;
    buf[UR_NAME_LEN + 2] = hl;
    for (i = 0; i < hl; i++)
        buf[UR_NAME_LEN + 3 + i] = (uint8_t)g_host[i];
    if (!net_present())
        return;
    fuji_set_appkey_details(UR_CREATOR_ID, UR_APP_ID, DEFAULT);
    fuji_write_appkey(UR_KEY_PROFILE, (uint16_t)(UR_NAME_LEN + 3 + hl), buf);
}

/* If the FujiNet lobby launched us, it left the chosen server's URL in its
 * handoff AppKey. Parse the host out of it (e.g. "tcp://thefnords.com:1234/") into
 * g_host so we auto-connect. Returns true if a host was found. */
static bool lobby_host_from_appkey(void)
{
    uint8_t  buf[MAX_APPKEY_LEN + 2];
    uint16_t cnt = 0;
    unsigned char i, j, start = 0;
    bool found = false;

    if (!net_present())
        return false;
    fuji_set_appkey_details(UR_LOBBY_CREATOR, UR_LOBBY_APP, DEFAULT);
    if (!fuji_read_appkey(UR_LOBBY_APPKEY, &cnt, buf) || cnt == 0)
        return false;
    for (i = 0; (uint16_t)(i + 2) < cnt; i++)        /* find "://" */
        if (buf[i] == ':' && buf[i + 1] == '/' && buf[i + 2] == '/') {
            start = (unsigned char)(i + 3);
            found = true;
            break;
        }
    if (!found)
        return false;
    j = 0;                                            /* host = up to ':' or '/' */
    for (i = start; i < cnt && j < 32; i++) {
        if (buf[i] == ':' || buf[i] == '/')
            break;
        g_host[j++] = (char)buf[i];
    }
    if (j == 0)
        return false;
    g_host[j] = 0;
    return true;
}

#ifdef UR_A5200
/* 5200: no keyboard, so the name is dialled in arcade-style: stick up/down
 * (or keypad 2/8) cycles the letter under the cursor (A-Z, 0-9, space),
 * left/right (keypad 4/6) moves between the UR_NAME_LEN slots, FIRE or # saves.
 * The cursor is a caret under the slot: inverse text doesn't show on the 5200's
 * text screen. */
static const char k_name_chars[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
static unsigned char name_idx(char c)
{
    unsigned char i;
    for (i = 0; k_name_chars[i]; i++)
        if (k_name_chars[i] == c) return i;
    return 0;
}
static void enter_name(void)
{
    char tmp[UR_NAME_LEN + 1];
    unsigned char pos = 0, k, s, prev = 0x0F, idx;
    char c;

    for (k = 0; k < UR_NAME_LEN; k++)
        tmp[k] = (g_name[0] && k < UR_NAME_LEN && g_name[k]) ? g_name[k] : ' ';
    for (k = 0; k < UR_NAME_LEN && g_name[k]; k++) { }
    if (k == 0) tmp[0] = 'A';
    tmp[UR_NAME_LEN] = 0;

    atari_text_mode();
    clrscr();
    revers(1); cputsxy(12, 2, " SET YOUR NAME "); revers(0);
    cputsxy(2, 5,  "Stick up/down (keypad 2/8): letter");
    cputsxy(2, 6,  "Stick left/right (keypad 4/6): move");
    cputsxy(2, 7,  "FIRE or #: save");
    cputsxy(2, 9,  "Shown on the leaderboard.");
    cputsxy(2, 12, "Name:");
    while (atari_trig()) { }
    for (;;) {
        for (k = 0; k < UR_NAME_LEN; k++) {
            cputcxy((unsigned char)(8 + k), 12, tmp[k]);
            cputcxy((unsigned char)(8 + k), 13, k == pos ? '^' : ' ');
        }
        if (atari_trig()) break;
        s = atari_stick();
        if (kbhit()) {                            /* keypad as a d-pad */
            c = cgetc();
            if (c == '#') break;
            if (c == '2') s &= (unsigned char)~0x01;
            if (c == '8') s &= (unsigned char)~0x02;
            if (c == '4') s &= (unsigned char)~0x04;
            if (c == '6') s &= (unsigned char)~0x08;
            prev = 0x0F;                          /* every keypad press counts */
            while (kbhit()) title_idle();         /* the keypad is level-triggered */
        }
        if (s != prev) {                          /* act on each new push */
            idx = name_idx(tmp[pos]);
            if (!(s & 0x01)) idx = (unsigned char)(idx + 1 < sizeof(k_name_chars) - 1 ? idx + 1 : 0);
            if (!(s & 0x02)) idx = (unsigned char)(idx ? idx - 1 : sizeof(k_name_chars) - 2);
            tmp[pos] = k_name_chars[idx];
            if (!(s & 0x04) && pos > 0) pos--;
            if (!(s & 0x08) && pos < UR_NAME_LEN - 1) pos++;
            prev = s;
        }
        title_idle();                             /* keep the hymn going */
    }
    while (atari_trig()) { }

    k = UR_NAME_LEN;
    while (k > 0 && tmp[k - 1] == ' ') k--;       /* trim trailing spaces */
    tmp[k] = 0;
    for (pos = 0; pos <= k; pos++)
        g_name[pos] = tmp[pos];
    profile_save();
    atari_mode4_board();
}
#else
/* Keyboard entry of the player name (up to UR_NAME_LEN chars: A-Z/0-9/space),
 * saved to the profile appkey. Letters are upper-cased. */
static void enter_name(void)
{
    char tmp[UR_NAME_LEN + 1];
    unsigned char len = 0, k;
    char c;

    while (g_name[len] && len < UR_NAME_LEN) { tmp[len] = g_name[len]; len++; }
    tmp[len] = 0;

    atari_text_mode();
    clrscr();
    revers(1); cputsxy(12, 2, " SET YOUR NAME "); revers(0);
    cputsxy(2, 5,  "Type a name (letters/digits),");
    cputsxy(2, 6,  "then press RETURN.  DELETE = back.");
    cputsxy(2, 8,  "Up to 8 chars; shown on the");
    cputsxy(2, 9,  "leaderboard. (needs FujiNet to save)");
    cputsxy(2, 12, "Name:");

    for (;;) {
        gotoxy(2, 14);
        cputs(tmp);
        cputc('_');
        for (k = len; k < UR_NAME_LEN + 2; k++)        /* clear leftovers */
            cputc(' ');
        c = cgetc();
        if (c == 0x9B || c == '\n' || c == '\r')
            break;
        if ((c == 0x7E || c == 0x08) && len > 0) {
            len--; tmp[len] = 0;
        } else if (len < UR_NAME_LEN) {
            if (c >= 'a' && c <= 'z') c = (char)(c - 32);   /* upper-case */
            if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ') {
                tmp[len++] = c; tmp[len] = 0;
            }
        }
    }

    while (len > 0 && tmp[len - 1] == ' ') tmp[--len] = 0;   /* trim trailing */
    for (k = 0; k <= len; k++)
        g_name[k] = tmp[k];
    profile_save();
    atari_mode4_board();
}

#endif /* 5200 stick / A8 keyboard name entry */

#ifndef UR_A5200
/* Keyboard entry of the server host/IP. Rebuilds the N: URLs and saves it.
 * Joystick is hopeless for a hostname, so this reads the keyboard. */
static void enter_host(void)
{
    char tmp[33];
    unsigned char len = 0, k;
    char c;

    while (g_host[len] && len < 32) { tmp[len] = g_host[len]; len++; }
    tmp[len] = 0;

    atari_text_mode();
    clrscr();
    revers(1); cputsxy(10, 2, " SET SERVER HOST "); revers(0);
    cputsxy(2, 5,  "Type the host name or IP, then");
    cputsxy(2, 6,  "press RETURN.  DELETE = back.");
    cputsxy(2, 8,  "Ports are fixed: 1234 (game),");
    cputsxy(2, 9,  "8080 (leaderboard).");
    cputsxy(2, 12, "Host:");

    for (;;) {
        gotoxy(2, 14);
        cputs(tmp);
        cputc('_');
        for (k = len; k < 34; k++)               /* clear leftovers after edits */
            cputc(' ');
        c = cgetc();
        if (c == 0x9B || c == '\n' || c == '\r')
            break;
        if ((c == 0x7E || c == 0x08) && len > 0) {
            len--; tmp[len] = 0;
        } else if (len < 32 && is_host_char(c)) {
            tmp[len++] = c; tmp[len] = 0;
        }
    }

    if (len == 0) {                              /* empty -> back to default */
        const char *d = UR_DEFAULT_HOST;
        while (*d) tmp[len++] = *d++;
        tmp[len] = 0;
    }
    for (k = 0; k <= len; k++)
        g_host[k] = tmp[k];
    build_urls();
    profile_save();
    atari_mode4_board();
}
#endif /* !UR_A5200 (host entry: keyboard only) */
#endif /* UR_NET (online + profile + name/host entry) */

/* Draw a horizontal run of `n` copies of `ch` at (x,y); `inv` selects the gold
 * (COLOR3) variant of a mode-4 glyph instead of lapis (COLOR2). */
static void hrun(unsigned char x, unsigned char y, unsigned char n, char ch, bool inv)
{
    unsigned char i;
    if (inv) revers(1);
    gotoxy(x, y);
    for (i = 0; i < n; i++)
        cputc(ch);
    if (inv) revers(0);
}

/* Idle one display frame on the title. atari_wait_frames() is the per-frame
 * heartbeat that pumps the Hurrian Hymn, so the tune plays (and loops) under the
 * menu instead of blocking before it. */
static void title_idle(void)
{
    atari_wait_frames(1);
}

/* Sumerian title screen + mode select. Title/menu text live on the mode-2 rows;
 * the ziggurat scene is drawn in the mode-4 colour band (rows 4..18). Returns the
 * chosen mode key ('1'..'3'). The ']' glyph is a solid block, '\' a cuneiform
 * wedge, '*'+'&' the rosette (drawn inverse = gold). */
static char title_screen(void)
{
    char key;

    clrscr();
    atari_pmg_tokens_clear();                /* clear any tokens left from a game */
#ifdef UR_NET
    gotoxy(0, 0);
    cprintf("Server: %s", g_host);          /* where Online connects (menu 7) */
#endif
    revers(1);
    cputsxy(9, 1, " THE ROYAL GAME OF UR ");
    revers(0);
    cputsxy(5, 2, "Ur - Mesopotamia - c.2600 BCE");
    if (g_name[0]) {                          /* row 22: rows 3-18 are the board band */
#ifdef UR_A5200
        gotoxy(3, 22);
#else
        gotoxy(22, 22);
#endif
        cprintf("%s: %u wins", g_name, g_wins);
    }

#ifdef UR_A5200
    /* 5200: charset ziggurat in the mode-4 board band (no GR.8); keypad menu. */
    hrun(6, 5, 28, '\\', false);              /* upper cuneiform frieze (lapis) */
    revers(1);                                /* rosette "sun" over the apex (gold) */
    cputcxy(19, 7, '*'); cputcxy(20, 7, '&');
    revers(0);
    hrun(19,  8,  2, ']', true);              /* ziggurat: gold stepped tiers */
    hrun(18,  9,  4, ']', true);
    hrun(17, 10,  6, ']', true);
    hrun(16, 11,  8, ']', true);
    hrun(15, 12, 10, ']', true);
    hrun(14, 13, 12, ']', true);
    hrun( 8, 14, 24, ']', false);             /* lapis ground band */
    hrun(6, 16, 28, '\\', false);             /* lower cuneiform frieze */

    /* no keyboard — the controller's numeric keypad stands in (digits read through
     * cgetc), and the stick + FIRE drive a highlight selector. */
#ifdef UR_NET
    /* FujiNet cartridge build: two columns, stick moves over all six. */
    {
        static const char k_keys[6] = { '1', '2', '3', '4', '5', '6' };
        unsigned char sel = 1, s, prev = 0x0F, i;
        cputsxy(3, 19, "1) Two players");  cputsxy(22, 19, "4) How to play");
        cputsxy(3, 20, "2) vs Computer");  cputsxy(22, 20, "5) Set name");
        cputsxy(3, 21, "3) Online");       cputsxy(22, 21, "6) Leaderboard");
        cputsxy(3, 23, "Keypad 1-6  -or-  stick/FIRE");
        while (atari_trig()) { }
        for (;;) {
            for (i = 0; i < 6; i++)
                cputcxy((unsigned char)(i < 3 ? 1 : 20), (unsigned char)(19 + i % 3),
                        sel == i ? '>' : ' ');
            if (kbhit()) {
                key = cgetc();
                if (key >= '1' && key <= '6') break;
            }
            s = atari_stick();
            if (s != prev) {
                if (!(s & 0x01) && sel % 3) sel--;            /* up    */
                if (!(s & 0x02) && sel % 3 != 2) sel++;       /* down  */
                if (!(s & 0x04) && sel >= 3) sel -= 3;        /* left  */
                if (!(s & 0x08) && sel < 3) sel += 3;         /* right */
                prev = s;
            }
            if (atari_trig()) { key = k_keys[sel]; break; }
            title_idle();
        }
#else
    cputsxy(3, 19, "1) Two players");
    cputsxy(3, 20, "2) One player vs computer");
    cputsxy(3, 21, "4) How to play");
    cputsxy(3, 23, "Keypad 1/2/4  -or-  stick/FIRE");
    {
        unsigned char sel = 1;                /* 0 = two players, 1 = vs computer */
        unsigned char s;
        while (atari_trig()) { }              /* don't inherit a held trigger */
        for (;;) {
            cputcxy(1, 19, sel == 0 ? '>' : ' ');
            cputcxy(1, 20, sel == 1 ? '>' : ' ');
            if (kbhit()) {                    /* keypad digit picks a mode directly */
                key = cgetc();
                if (key == '1' || key == '2' || key == '4') break;
            }
            s = atari_stick();
            if (!(s & 0x01)) sel = 0;         /* up   -> two players */
            if (!(s & 0x02)) sel = 1;         /* down -> vs computer */
            if (atari_trig()) { key = (char)(sel == 0 ? '1' : '2'); break; }
            title_idle();                     /* keep the music going while waiting */
        }
#endif
        while (atari_trig()) { }
        while (kbhit()) { }                   /* drain the held key before play */
    }
    return key;
#else
    /* A8: charset ziggurat in the mode-4 board band + a lapis sky DLI; keyboard menu. */
    hrun(6, 5, 28, '\\', false);              /* upper cuneiform frieze (lapis) */
    revers(1);                                /* rosette "sun" over the apex (gold) */
    cputcxy(19, 7, '*'); cputcxy(20, 7, '&');
    revers(0);
    hrun(19,  8,  2, ']', true);              /* ziggurat: gold stepped tiers */
    hrun(18,  9,  4, ']', true);
    hrun(17, 10,  6, ']', true);
    hrun(16, 11,  8, ']', true);
    hrun(15, 12, 10, ']', true);
    hrun(14, 13, 12, ']', true);
    hrun( 8, 14, 24, ']', false);             /* lapis ground band */
    hrun(6, 16, 28, '\\', false);             /* lower cuneiform frieze */

    cputsxy(3, 19, "1) Two players");    cputsxy(22, 19, "2) vs Computer");
    cputsxy(3, 20, "3) Online");         cputsxy(22, 20, "4) How to play");
    cputsxy(3, 21, "5) Set name");       cputsxy(22, 21, "6) Leaderboard");
    cputsxy(3, 22, "7) Set server host");
    cputsxy(3, 23, "Select 1-7:");

    atari_title_sky_on();
    for (;;) {
        if (kbhit()) { key = cgetc(); if (key >= '1' && key <= '7') break; }
        title_idle();                         /* music heartbeat while waiting */
    }
    atari_title_sky_off();
    atari_setup_colors();
    return key;
#endif  /* 5200 charset/keypad title vs A8 charset title */
}

/* Manual page 3: animate each player's 14-step path across the real board -
 * Light along the top lane and the shared middle, then Dark along the bottom -
 * looping until the player presses a key/FIRE. */
static void show_path_demo(void)
{
    unsigned char p, pos, r, c, i;
    char done = 0;

    atari_mode4_board();
    atari_board_dli_on();
    while (atari_trig()) { }                     /* drop the trigger that got us here */

    for (i = 0; i < UR_PIECES; i++)              /* an empty board */
        ur_g.piece[0][i] = ur_g.piece[1][i] = UR_POS_START;

    while (!done) {
        for (p = 0; p < 2 && !done; p++) {
            clrscr();
            revers(1); cputsxy(0, 0, " THE PATH                         3/3 "); revers(0);
            cputsxy(0, 1, p == 0 ? "LIGHT: right to left on top, then"
                                 : "DARK: right to left below, then");
            cputsxy(0, 2, "along the middle and back, off home.");
            cputsxy(0, 23, "FIRE or a key: back to menu");
            atari_board_tint(0);
            for (r = 0; r < 3; r++)
                for (c = 0; c < 8; c++)
                    if (cell_exists(r, c))
                        draw_set(c, r, cell_set(r, c));
            for (pos = 1; pos <= 14; pos++) {
                if (pos_to_cell(p, pos, &r, &c))
                    draw_set(c, r, p ? SET_TOKD : SET_TOKL);
                for (i = 0; i < 16 && !done; i++) {   /* poll every frame */
                    atari_wait_frames(1);
                    if (kbhit() || atari_trig()) done = 1;
                }
                if (done) break;
            }
            if (!done) atari_wait_frames(40);
            if (kbhit() || atari_trig()) done = 1;
        }
    }
    if (kbhit()) cgetc();                         /* consume the exit key */
    atari_board_dli_off();
}

/* Three manual pages: two of rules text, then an animated path demo. Flips the
 * board rows to mode-2 text for the text pages; the demo restores the colour band. */
static void show_instructions(void)
{
    atari_text_mode();

    clrscr();
    revers(1); cputsxy(0, 0, " HOW TO PLAY                      1/3 "); revers(0);
    cputsxy(0, 2,  "Race your 7 pieces from your start,");
    cputsxy(0, 3,  "along the track and off the far end.");
    cputsxy(0, 4,  "First to bear all 7 off wins!");
    cputsxy(0, 6,  "THE BOARD");
    cputsxy(0, 7,  " Light (white) starts on the top row,");
    cputsxy(0, 8,  " Dark (black) on the bottom row; the");
    cputsxy(0, 9,  " middle row is shared ground.");
    cputsxy(0, 11, "THE DICE");
    cputsxy(0, 12, " Roll 4 dice (FIRE or a key). The");
    cputsxy(0, 13, " marked corners showing, 0 to 4,");
    cputsxy(0, 14, " is how far you move. 0 = no move.");
    cputsxy(0, 16, "YOUR MOVE");
    cputsxy(0, 17, " Push the stick to pick a legal move");
    cputsxy(0, 18, " (gold frame shows it), FIRE to play.");
    cputsxy(0, 19, " Bring on a new piece, or move one");
    cputsxy(0, 20, " already on the track.");
    cputsxy(0, 23, "        FIRE or a key for more...");
    wait_action();

    clrscr();
    revers(1); cputsxy(0, 0, " HOW TO PLAY                      2/3 "); revers(0);
    cputsxy(0, 2,  "ROSETTES (the flower squares)");
    cputsxy(0, 3,  " Land exactly on a rosette to earn");
    cputsxy(0, 4,  " an extra roll - and there you are");
    cputsxy(0, 5,  " safe: you cannot be captured.");
    cputsxy(0, 7,  "CAPTURE");
    cputsxy(0, 8,  " In the shared middle row, land");
    cputsxy(0, 9,  " on an opponent's piece to send it");
    cputsxy(0, 10, " home to their start. (Rosettes are");
    cputsxy(0, 11, " always safe.)");
    cputsxy(0, 13, "BEARING OFF");
    cputsxy(0, 14, " To take a piece off the board you");
    cputsxy(0, 15, " must roll the EXACT count needed.");
    cputsxy(0, 17, "WINNING");
    cputsxy(0, 18, " The first to bear off all seven");
    cputsxy(0, 19, " pieces wins. A game fit for kings!");
    cputsxy(0, 21, "Rules deciphered by Dr Irving Finkel,");
    cputsxy(0, 22, "British Museum - with thanks.");
    cputsxy(0, 23, "     FIRE or a key: see the path...");
    wait_action();

    show_path_demo();           /* page 3: animated Light/Dark path */
}

#ifdef UR_NET   /* leaderboard is online (N:HTTP) */
/* Fetch the compact /top leaderboard over N:HTTP and show it. The body is
 * 1 count byte then up to 10 records of name[3] + wins (uint16 LE). */
static void show_leaderboard(void)
{
    uint8_t  buf[128];
    uint16_t bw;
    uint8_t  conn, err;
    int16_t  n = 0;
    unsigned char count, i, j, base;
    char name[UR_NAME_LEN + 1];
    uint16_t wins;

    atari_text_mode();
    clrscr();
    revers(1); cputsxy(13, 0, " LEADERBOARD "); revers(0);

    if (!net_present() || network_init() != FN_ERR_OK ||
        network_open(g_top_url, 4 /* HTTP GET */, 0) != FN_ERR_OK) {
        cputsxy(2, 4, "Could not reach the server.");
        cputsxy(2, 6, "Needs FujiNet and the Ur server's");
        cputsxy(2, 7, "web port (8080) reachable.");
        cputsxy(2, 23, "FIRE or a key to return");
        wait_action();
        atari_mode4_board();
        return;
    }

    for (i = 0; i < 100; i++) {                 /* wait briefly for the body */
        if (network_status(g_top_url, &bw, &conn, &err) != FN_ERR_OK)
            break;
        if (bw > 0) { n = network_read(g_top_url, buf, sizeof(buf)); break; }
        if (conn == 0)
            break;
        atari_wait_frames(3);
    }
    network_close(g_top_url);

    if (n < 1) {
        cputsxy(2, 4, "No reply from server.");
    } else if (buf[0] == 0) {
        cputsxy(2, 4, "No games recorded yet.");
    } else {
        count = buf[0];
        cputsxy(3, 2, "#   NAME       WINS");
        for (i = 0; i < count; i++) {
            base = (unsigned char)(1 + i * (UR_NAME_LEN + 2));
            if ((int16_t)(base + UR_NAME_LEN + 2) > n)
                break;
            for (j = 0; j < UR_NAME_LEN; j++)
                name[j] = (char)buf[base + j];
            name[UR_NAME_LEN] = 0;
            wins = (uint16_t)(buf[base + UR_NAME_LEN] | ((uint16_t)buf[base + UR_NAME_LEN + 1] << 8));
            gotoxy(3, (unsigned char)(4 + i));
            cprintf("%-2u  %-8s   %u", i + 1, name, wins);
        }
    }
    cputsxy(2, 23, "FIRE or a key to return");
    wait_action();
    atari_mode4_board();
}
#endif /* UR_NET (leaderboard) */

/* Run a local game to completion and show the result. ai1 = player 1 (Dark) is
 * the computer; otherwise hot-seat. */
/* Run a local game (via the shared controller) and show the result. */
static void run_and_show(bool ai1)
{
    unsigned char winner;

    atari_board_dli_on();               /* living-lapis board sheen during play */
    winner = ur_run_game(ai1 ? 1 : 0);  /* shared controller turn loop */
    if (ai1) {
        if (winner == 0) {              /* you beat the computer: record it */
            g_wins++;
#ifdef UR_NET
            profile_save();             /* persisted to the FujiNet appkey */
#endif
        }
        show_result(winner == 0 ? " YOU WIN! " : " YOU LOSE ");
    } else {
        show_result(winner == 0 ? " LIGHT (WHITE) WINS! " : " DARK (BLACK) WINS! ");
    }
    atari_board_dli_off();              /* flat field back for the menu/title */
    atari_pmg_tokens_clear();           /* no stray token discs over the menu */
}

int main(void)
{
    char key;


#ifdef UR_A5200
    atari_screen_init();        /* 5200: build our own 40-col display (no OS) */
#endif
    atari_setup_colors();
    atari_setup_charset();
    atari_mode4_board();
    atari_pmg_init();
    atari_quiet_sio();          /* no OS SIO "drive" drone during FujiNet polling */
    music_start();              /* the Hurrian Hymn plays throughout (OPTION toggles it) */

#ifdef UR_NET
    profile_load();             /* name/wins/host from the FujiNet appkey, if any */
    lobby_host_from_appkey();   /* launched from the lobby? use its server host */
    build_urls();               /* N: URLs from the resolved host */
#endif

    for (;;) {                  /* play again forever; never falls out to Memo Pad */
        do {
            key = title_screen();
            if (key == '4')      show_instructions();
#ifdef UR_NET
            else if (key == '5') enter_name();
            else if (key == '6') show_leaderboard();
#ifndef UR_A5200
            else if (key == '7') enter_host();
#endif
#endif
        } while (key == '4'
#ifdef UR_NET
                 || key == '5' || key == '6' || key == '7'
#endif
                );

#ifdef UR_NET
        if (key == '3') {
            if (online_game())  /* bailed out of waiting -> play the computer */
                run_and_show(true);
            continue;
        }
#endif
        run_and_show(key == '2'); /* 1 = hot-seat, 2 = vs computer */
    }
    return 0;                   /* not reached: the play-again loop never exits */
}
