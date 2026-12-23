# src/c64 — Commodore 64 platform layer (3rd target)

> **Status: horizontal "Standard of Ur" board + two-tone sprite tokens + SID sound
> + FujiNet online.** Build variants of `src/c64/main.c`, picked with make flags:
>
> - **`make c64` (default, local) — the big carved board in VIC bank 3.** The
>   horizontal 3×8 H-board drawn as **4×4 multicolour characters per square**
>   (32×32 px, 256 px across): blue lapis tiles with a light-blue bevel on a black
>   field, gold rosettes and eyes, white quincunx dots, and the tokens (white Light /
>   red Dark) carved onto their squares. Tray beads above/below, the roll + four
>   dice and the move list under the board, a green **move-destination highlight**
>   (colour RAM). Glyphs come from
>   [`tools/c64-board-glyphs.py`](../../tools/c64-board-glyphs.py) →
>   `board_glyphs.h`: four sets of 16 chars at codes `0x80..0xBF` + a bead at `0xC0`.
>   **Memory:** the program outgrew VIC bank 0 (a 2K charset at `$3800` collided
>   with the code), so `setup_charset()` moves the VIC to **bank 3**: screen RAM
>   `$C000`, charset `$F000` (RAM under the KERNAL; the lower-case ROM font is copied
>   in first, since bank 3 has no ROM charset image), `$D018 = $0C`, and
>   **HIBASE `$0288 = $C0`** so the KERNAL screen editor — and with it every cc65
>   conio call — writes to `$C000`. `put_glyph` uses `SCREEN_BASE`. Keep the
>   program + BSS below `$C000` (local ends ~`$5510`, online ~`$7A60`) and clear of
>   cc65's stack at `$C800`. With the splash, `board_setup()` runs **after**
>   `title_splash()`, whose bitmap shares `$E000-$FF3F`.
> - **`make c64 ONLINE=1` — FujiNet online (same board).** The same bank-3 board
>   plus `N:TCP` server-authoritative play (same wire protocol + server as the
>   Atari/Adam): the lobby/profile menu, the AppKey profile, lobby host pickup.
>   See **FujiNet** below. Ships as `ur-online.prg` alongside the local `ur.prg`.
>   The older ROM-charset + raster-multiplexed sprite renderer (`CUSTOM_CHARSET 0`,
>   [`mux.s`](mux.s)) is still in the source, but no build selects it now.
> - **`make c64 CHARSET=1` — charset fallback (vertical board).** A smaller vertical
>   layout with a custom charset that DOES fit under `$3800`; the known-good baseline.
>
> All reuse the shared core, the menu/turn loop, and **SID sound** (`src/c64/sound.c`).
> `cgetc`/`kbhit` work natively. `make c64` → `build/c64/ur.prg` (run in VICE
> `x64sc`; online needs FujiNet). Builds clean under cc65 2.18.
>
> **Why no sprite tokens:** the carved board needs the three rows adjacent, but the
8-sprite multiplexer needs them ~56 raster lines apart (a sprite is 21 px tall, 8
reused per row), so the tokens are charset squares instead.

## Title splash (`-DUR_C64_TITLE`)

With `src/c64/title_pic.h` present (`tools/c64-title.py`, see
`art/title/SOURCES.md`) both builds open with a multicolour bitmap of the
PixelLab ziggurat and logo while the hymn plays; any key goes to the text menu
(the hymn is skipped as before). It is shown once, at boot. The picture is
PackBits-coded in the program (~6 KB) and unpacked into **VIC bank 3** (before the
board charset is installed there): bitmap at `$E000` (RAM under the
KERNAL — writes land in RAM, the VIC reads RAM), screen RAM at `$C000` (below
cc65's stack at `$C800`), colour RAM at `$D800`. `title_splash()` saves and
restores `$D011/$D016/$D018/$DD00` and calls `clrscr()` to repaint the colour
RAM. Keep the program + BSS below `$C000` (online build ends ~`$7A60`).

## Sprite multiplexer (`mux.s`)

The board's three rows are placed ~56 raster lines apart, far more than a sprite's
21 lines, so a chain of raster interrupts can reprogram the same 8 hardware sprites
per row:

- **Band 0** (top/Light row) is the frame-top IRQ: it programs the row's tokens
  **and chains to the KERNAL IRQ (`$EA31`)** so keyboard scan / jiffy clock keep
  running (`cgetc` still works). Bands 1 (shared) and 2 (Dark) just reprogram the
  sprites and restore+RTI via `$EA81`.
- C fills per-band tables (`band_x/ptr/col/en/y/trig`, exported from `mux.s`) each
  redraw; the IRQ just blits the active band's table into the VIC registers
  ($D000.. positions, `$07F8` pointers, `$D027..` colours, `$D015` enable).
- Sprite **shapes** live in the cassette buffer (`$0340`/`$0380`, blocks 13/14 —
  free and 64-byte aligned, no linker-config fuss). Multicolor: MC1 (`$D025`)=brown,
  MC2 (`$D026`)=bone, shared; each sprite's individual colour is the body, and the
  pip uses MC1 (Light) or MC2 (Dark) — so one disc shape gives both inverted tokens.
- `mux_install()` on entering a game, `mux_stop()` on leaving (restores the normal
  KERNAL IRQ + CIA timer and disables sprites).

> **Verified in VICE** (all 3 rows lit at once, multiple tokens per row, no flicker).
> Raster multiplexers can be timing-sensitive on real hardware, but the 56-line band
> separation gives wide margins — still, confirm on a real C64.

## Sound (SID)

`src/c64/sound.c` drives the SID at `$D400` (voice 1) directly: set frequency
(`Fn = Hz / 0.0596` PAL, precomputed), a punchy ADSR, then waveform|gate; busy-wait;
gate off. `sfx_roll/move/capture/rosette/score/win` + `sfx_for_result()` fire on
the same events as the other builds (triangle/sawtooth tones, noise for the dice
rattle). Verified by recording VICE audio (`-soundrecdev wav`) and confirming tone
energy. `-DUR_SNDTEST` plays the whole set on boot for capture.

Implements the `plat_*` interface for the Commodore 64.

> Parent context: [`/CLAUDE.md`](../../CLAUDE.md). Networking model:
> [`src/net/CLAUDE.md`](../net/CLAUDE.md).

## Hardware notes

- **CPU:** MOS 6510 @ ~1.02 MHz; 64K RAM with bank-switched ROM/IO.
- **VIC-II:** hardware **sprites** (great for the 14 pieces + cursor), character and
  bitmap modes, smooth hardware scrolling, raster interrupts.
- **SID:** excellent 3-voice synthesizer — the best sound of the three platforms;
  worth nice dice/move/capture/win audio.
- **CIA** chips: joystick/keyboard, timers.
- Generally the most capable of the three for arcade-style presentation.

## FujiNet (online — `make c64 ONLINE=1`)

> **Shipped as its own download.** `make c64-online` (= `make c64 ONLINE=1`) emits
> **`build/c64/ur-online.prg`** — a distinct name so it coexists with the local
> `ur.prg`. `make release` builds both, and the itch **c64** channel carries both
> (the local default keeps the custom-charset showcase; `-online` adds FujiNet). So
> the C64 now ships a FujiNet-capable binary alongside the local one.

FujiNet for the C64 attaches via the **IEC** (serial bus). The `N:` device API and
the Ur wire protocol are identical to the Atari/Adam, so `online_game()` is a direct
port of the Atari's: `network_init` → `network_open(N:TCP://host:1234/, RW)` → send
`ur_proto_join(name)`, then the server-authoritative loop — render each STATE
snapshot, send ROLL/MOVE intents, poll with `read_state()`. Plus the AppKey **profile**
(creator `0x5552`='UR', name/wins/host) shared with the Atari/Adam, **lobby host
pickup** (creator `0x0001`, appkey `6`), and a `/top` **leaderboard** over `N:HTTP`.

- Built with `make c64 ONLINE=1`: `c64.mk` downloads `fujinet-c64-<ver>.lib` and adds
  `-DUR_ONLINE`. Frame timing uses the KERNAL jiffy ($A2), which keeps ticking under
  the sprite multiplexer (band 0 chains to the KERNAL IRQ).
- **Memory:** fujinet-lib adds ~8K (the program ends ~`$7A60`). That no longer
  matters for the board: both builds draw it from VIC bank 3 (screen `$C000`,
  charset `$F000`), clear of the program.
- **cc65 2.18 shim:** the prebuilt lib needs `c_sp`/`__bzero`/`__oserror` symbol
  aliases on an old cc65; `common.mk` auto-enables `src/atari/csp_compat.s` (plain
  6502, shared with the Atari) via `CSP_COMPAT`.
- **Tested:** builds, boots to the lobby menu, local play renders the big board,
  and the Online option fails the connection **gracefully** in VICE (no FujiNet:
  `network_open` → "Connect failed"). Full cross-play needs **FujiNet(-PC) + the Ur
  server**, same as the Atari. Neither build runs a raster IRQ any more.

## Build & run (target)

- `cc65 -t c64`, `ld65`, then package as `.prg` or a `.d64` image (e.g. `c1541`).
- Run/test in **VICE** (`x64sc`); network test with FujiNet-PC or real hardware.

## When you start this port

1. Confirm the `plat_*` interface still fits.
2. Lean into VIC-II sprites and SID — this platform can look and sound the best.
3. Reuse the exact same networking protocol and codec — no protocol changes.
