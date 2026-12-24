# Roadmap

Phased plan from scaffold to a released, cross-platform networked game. Order
follows the target priority **Atari → Adam → C64 → Apple II** (see
[`CLAUDE.md`](CLAUDE.md)). Each phase should leave the project in a working,
committable state.

## Phase 0 — Scaffolding ✅ (in progress / mostly done)
- [x] Project docs (root + per-subsystem `CLAUDE.md`), rules & protocol seeds.
- [x] Repo, license (GPLv3), README.
- [x] Build system skeleton (`Makefile` + `makefiles/`), host-test target.
- [x] Dev environment (Dockerfile + devcontainer) and `docs/development.md`.
- [x] CI (GitHub Actions) building the image + all targets.
- [ ] Architecture/design docs reviewed and agreed.

## Phase 1 — Toolchain bring-up ("hello, FujiNet")
- [x] Minimal Atari `cc65` program (`src/atari/main.c`) reading the FujiNet adapter
      config via `fujinet-lib`; compiles + links in CI. **Run `build/atari/ur.xex` in
      Altirra (with FujiNet-PC) to confirm it boots and reaches the device.**
- [x] `make deps` / the atari target download the pinned `fujinet-lib` release library.
- [x] `N:` TCP open/write/read echo against FujiNet-PC (`src/atari/main.c` +
      `tools/echo-server.py`); compiles in CI. **Run the echo server + FujiNet-PC +
      Altirra to confirm the round-trip.**
- [x] Minimal Adam `z88dk` build (`src/adam/main.c`) reading the FujiNet adapter
      config; compiles + links in CI. **Run it in MAME (`adam`) / ADAMEm to confirm.**

## Phase 2 — Portable core (`src/common`)
- [x] Verify the exact board path & rosette indices against sources (see [`docs/rules.md`](docs/rules.md)).
- [x] Board model + path positions; piece/game-state structs (`ur_state`).
- [x] Dice (RNG + binary-tetrahedral roll), move generation/validation.
- [x] Rules: capture, rosette (extra roll + safety), exact bear-off, win.
- [x] Host unit tests (`make test`) + core compiles on both toolchains (`make core-check`).
- [x] AI opponent — positional heuristic (`ur_ai_pick`), host-tested incl. an
      AI-vs-AI self-play game. (Expectimax lookahead is a future upgrade.)
- [x] Protocol codec (encode/decode) per [`docs/protocol.md`](docs/protocol.md) —
      `src/common/proto.{h,c}`, host-tested (round-trip). (See Phase 4.)

## Phase 3 — Atari single-player
- [x] Atari board / piece / dice rendering + input (conio text UI) in
      `src/atari/main.c`; compiles in CI. **Run `build/atari/ur.xex` in Altirra.**
- [x] Local hot-seat 2-player (roll, choose move, capture, rosette extra roll, win).
- [x] Single-player vs AI — selectable from the Atari title menu (you are Light,
      computer plays Dark).
- [x] Graphics + sound: POKEY effects; custom-charset drawn board; ANTIC mode-4
      per-side colour (Light=white, Dark=green, rosette=orange, cells=blue); PMG
      highlight cursor with joystick selection; title/menu screen.
- [x] Visual polish: carved beveled tiles + gold flower rosettes, DLI living-tablet
      board sheen, round two-tone **PMG** token pieces, piece glide + capture
      fly-back animation, and a dice tumble. (Atari is the visual reference for the
      other ports — see [`docs/visual-design.md`](docs/visual-design.md).)
- [x] Lift the game loop into a shared controller behind `plat.h`. **Done for ALL
      ports.** `src/common/ur_game.c` owns the turn loop and drives it through the
      real `plat.h` interface (`plat_draw` / `plat_wait` / `plat_choose_move` /
      `plat_roll` / `plat_animate` / `plat_sfx_result` / `plat_seed`); each port
      shrank to implementing those + its menu, and deleted its own
      human_turn/computer_turn/play_local. The four FujiNet ports keep their separate
      `online_game` loop (not part of this contract). The controller is opt-in per
      port (`$(UR_GAME_SRC)`). Verified playing via the controller on NES, SMS,
      **Atari**, and ColecoVision; all 10 targets build, `make test` + `make
      core-check` pass.

## Phase 4 — Networking + game server
- [x] Wire protocol — `src/common/proto.{h,c}` + `docs/protocol.md`, host-tested.
- [x] Game server — `server/` (Go), server-authoritative; rules + protocol + tests in CI.
- [x] **Online end-to-end test (no FujiNet)** — `make test-online`
      (`tools/test-online.sh` + `tools/ur-netclient.c`): builds the Go server and a
      host client that speaks the **real** `proto.c`/`ur.c` codec+rules over TCP, then
      two clients play a full server-authoritative game (asserts a clean winner with
      7 home, and that the C core agrees with the server on every legal move). Runs in
      CI. Since FujiNet is a transparent `N:TCP` pipe, this covers the protocol +
      mediation; only the FujiNet **device transport** still needs FujiNet-PC.
- [x] **Online 2-player on Atari — proven end-to-end over FujiNet-PC.** Two real
      `ur.xex` clients, each via its own FujiNet-PC (`atari800 -netsio` ⇄ FujiNet-PC ⇄
      `N:TCP://localhost:1234` ⇄ the Go server), were paired by the server into a
      two-human game (server logged both JOINs + `game start`; both Atari boards
      mirrored the same server-arbitrated turn). Single-Atari-vs-server-AI also
      verified (FujiNet-PC `NetworkProtocolTCP::read(21)` = the STATE over real TCP).
      Setup + gotchas (run-fujinet, cold-reset stagger; Fujisan does it turnkey) in
      [`docs/protocol.md`] / the project memory. The FujiNet device transport is now
      covered; protocol/mediation also covered headless by `make test-online`.
- [x] FGS Lobby registration in the server (`server/lobby.go`, opt-in via
      `UR_LOBBY=1`; POSTs the `GameServer` JSON, heartbeat + player-count updates).
- [ ] Real discoverability: the server now advertises + serves **all four**
      platform clients (`atari`/`adam`/`c64`/`apple2` in `clients[]`, opt-in per
      `UR_CLIENT_<PLAT>`; one shared `UR_APPKEY`). Remaining (external): host the
      client binaries at the advertised URLs, and the per-platform lobby-client app
      that lists games and launches ours.

## Phase 5 — Coleco Adam port
- [x] `plat_*` for Adam (TMS9928A video, SN76489 sound, EOS keyboard over AdamNet)
      — local hot-seat + vs-AI, builds `build/adam/ur.ddp` (MAME `adam`).
- [x] Shared core compiles unchanged under z88dk.
- [x] **FujiNet online** (`online_game`, same `N:TCP` protocol/server as the Atari);
      builds + boots, fails the network gracefully under MAME (no FujiNet emulation).
- [x] **Carved Graphics-II board** — beveled lapis cells + shaped gold rosette
      flowers (custom Mode-II patterns), two-tone token sprites, + the Finkel credit.
- [x] **ColecoVision cartridge** (`make coleco` → `build/coleco/ur.rom`): the same
      Adam layer with controller (keypad + FIRE) input, online/EOS/AdamNet stripped;
      fits the CV's 1 KB RAM. Verified in MAME (`coleco`).
- [x] **Controller input on the Adam too** — `get_key()` polls the ColecoVision
      controller (`joystick(3)`: keypad digits + FIRE) *and* the keyboard
      (non-blocking EOS poll) each loop, so the Adam is playable with a joystick,
      sidestepping the laggy emulated EOS keyboard. Verified in MAME (`adam`).
- [ ] **Adam ↔ Atari cross-play** end-to-end (needs FujiNet + the server, real hw).

## Phase 6 — Commodore 64 port
- [x] Local play (colour conio board, hot-seat + vs-AI) — builds `ur.prg`, runs in VICE.
- [x] SID sound (roll/capture/rosette/score/win) — verified via VICE audio capture.
- [x] Custom charset: round disc tokens + shaped (8-point) rosettes + lane dots, on
      a vertical board. Kept as the `make c64 CHARSET=1` fallback build.
- [x] **VIC-II multicolor sprite tokens (the colour showcase)** — genuine two-tone
      pieces (bone body + brown pip for Light, the inverse for Dark, like a real
      Ur set) on the traditional **horizontal 3×8 board**. A raster-interrupt
      **sprite multiplexer** (`src/c64/mux.s`) reuses the 8 hardware sprites across
      the 3 rows (8 × 3 = 24 token slots; a row holds ≤ 8 pieces). This is the
      default `make c64` build. **Verified in VICE; raster timing wants a real-
      hardware check** (band separation is a generous 56 lines, so margins are wide).
- [x] **FujiNet online** (`make c64 ONLINE=1`) — links the c64 `fujinet-lib`, same
      `N:TCP` wire protocol + server as the Atari/Adam: lobby/profile menu (set
      name/host, leaderboard), appkey profile + lobby host pickup. Online builds use
      the ROM charset (board cells as colour tiles) since fujinet-lib fills VIC bank
      0; the multicolor sprite tokens remain. **Builds + boots + fails the network
      gracefully in VICE; full cross-play needs FujiNet(-PC) + the Ur server.**

## Phase 7 — Apple II port
- [x] Local play (monochrome 40-col conio text board: O=Light / X=Dark, inverse
      rosettes; hot-seat + vs-AI) + **1-bit speaker** sound (`src/apple2/sound.c`).
      `make apple2` → `ur.system` (ProDOS SYSTEM image) + `ur.po`; `make apple2-bootdisk
      PRODOS_DISK=...` (`tools/apple2-bootdisk.sh`) makes a self-booting disk.
      **Verified in MAME `apple2ee` booting ProDOS 8** — menu, board, vs-AI turn, and
      keyboard all work. (cc65 apple2 programs run under an OS; needs the *enhanced* //e.)
- [x] **Lo-res colour board** (default; `src/apple2/gr.{c,h}`): 16-colour GR,
      horizontal 3×8, lapis field + gold rosette tiles + grey lanes + two-tone tokens;
      MIXED mode with a 4-line text panel. Verified in MAME `apple2ee`.
- [x] **Double-hi-res colour board** (`make apple2 DHGR=1`; `src/apple2/dhgr.{c,h}`
      + `dhgr_blit.s` + `apple2-dhgr.cfg`): 140×192, 16 colours, page-2 bitmap via a
      RAMWRT asm aux-blit, clean SYSTEM boot, black-bordered cells (low fringing),
      narrow 80-col page-2 text panel. Playable + verified in MAME `apple2ee`.
      *(Round disc tokens; asm rectangle blit + row table for fast fills; dirty-cell
      redraw repaints only changed cells per turn; polish left: "brown" is olive.)*
- [x] **FujiNet online** (`make apple2 ONLINE=1`): links the apple2 `fujinet-lib`,
      same `N:TCP` wire protocol + server as the other ports (over the SmartPort bus);
      lobby/profile menu, appkey profile + lobby host pickup, leaderboard. Uses the
      lo-res board (DHGR+ONLINE don't fit). Builds + boots + fails the network
      gracefully in MAME; full cross-play needs FujiNet + the Ur server.
- [x] **Richer speaker sound** — added `sweep`/`noise`/`arp` 1-bit primitives
      (glissando move/capture/bear-off, LFSR dice rattle, arpeggiated rosette/win
      chords). En route, **fixed a cc65 bug that had silenced the whole port**: the
      `$C030` toggle was a cast-to-void volatile read, which the optimiser dropped —
      so the hymn + all SFX were mute. Now toggled via inline asm (`bit $C030`);
      verified by MAME `-wavwrite` (0.2 s of audio → 40 s). See
      [`src/apple2/CLAUDE.md`](src/apple2/CLAUDE.md).
- [x] **Mockingboard / AY-3-8910 sound** (`src/apple2/mockingboard.c`) — auto-detected
      at boot (6522 probe on slots 4/5, robust against false positives), falls back to
      the 1-bit speaker. The Hurrian Hymn plays as a melody + octave bass voice; SFX use
      AY tones/noise/envelope. One binary handles both. Phasor works in MB-compat mode.
      Included in lo-res + `ONLINE=1` builds (DHGR stays speaker-only — no room). Verified
      in MAME (`-sl4 mockingboard`): hymn melody at pitch on the AY, empty-slot rejected.

## Additional console & handheld ports (bonus)

Added after the original Atari→Apple II plan; each reuses the shared core + the
horizontal **Standard-of-Ur** look. All are **local-only** today. FujiNet
cartridges for several of these consoles appeared in 2026 — see
[FujiNet expansion](#fujinet-expansion-survey-2026-12) below.

- [x] **Sega Master System** (`make sms`; z88dk, VDP Mode 4 + SN76489) — the
      graphical showpiece: carved tile board, two-tone tokens, SFX + the Hurrian
      Hymn. Verified in MAME (`sms`).
- [x] **Game Gear** (`make gamegear`, `-DUR_GG`) — the SMS code with a compact
      20×18 layout for the smaller screen; shares the SMS sound.
- [x] **Game Boy / Game Boy Color** (`make gb`; z88dk gbz80) — ONE dual-mode cart:
      colour on GBC, four greys on DMG; carved board + two-tone tokens. Verified in
      MAME (`gameboy`/`gbcolor`).
- [x] **Atari 5200** (`make a5200`, `-DUR_A5200`) — the Atari layer carved into a
      5200 cartridge (controller-keypad input); POKEY sound + hardware RNG. Verified
      in atari800.
- [x] **NES / Famicom** (`make nes`; cc65) — custom CHR-tile board (gold rosette/eye,
      white quincunx, shell-white/carnelian tokens) via direct PPU; 2A03 APU sound
      (Hurrian Hymn + SFX); controller input. iNES NROM cart, verified in MAME (`nes`).

- [ ] **Game Boy Advance** (planned; `make gba`) — a fifth CPU family (ARM7TDMI),
      built with devkitARM or plain `arm-none-eabi-gcc`, run in mGBA. 240×160 with
      256-colour tile layers, so the layer can largely follow the Genesis one
      (picture title, sandstone play area, sprite tokens); Direct Sound / PSG for
      the hymn. Local-only, like the other consoles. (A GBA already runs the GB
      cart in its GBC mode, so this is about a native, higher-colour version.)

**Known gaps in these ports (tracked):**
- [x] **Game Boy / GBC sound** — done: GB APU player (Hurrian Hymn on channel 1 +
      noise/square SFX), `src/gb/sound.c`. Verified by recording in MAME.
- [x] **Game Boy entropy-seeded dice** — done: seeds from the DIV timer + the
      title-hymn/menu timing (replaced the fixed `0xA537`).
- [x] **SMS + Game Gear fixed-seed bug fixed** — done as part of the Phase-3
      controller refactor: `plat_seed()` (entropy folded from the menu's input timing
      in `wait_press`) replaced the fixed `0xA537`. The standardized hook means every
      converted port seeds the same way.
- [x] **Game Boy token glide animation** — done: `plat_animate` slides a four-sprite
      token quad cell-to-cell (4 px/frame, LY-paced), like the SMS; GBC gets a token
      sprite palette, DMG sets OBP0. See [`src/gb/CLAUDE.md`](src/gb/CLAUDE.md).

## 16-bit ports (68000)

The next era: the 68000 computers and consoles. The shared `src/common` core
compiles **unchanged** under GCC for the 68000 (verified) — a third CPU family after
the 6502 (cc65) and Z80 (z88dk).

- [x] **Atari ST — playable** (`make st`; `m68k-atari-mint-gcc` → `build/st/ur.prg`;
      Hatari/EmuTOS, MAME `st`). The carved Standard-of-Ur board drawn to the Shifter's
      planar low-res bitmap (gold rosettes/eyes/quincunx, two-tone disc tokens),
      hot-seat + vs-AI (Easy/Normal/Hard) via the shared `plat.h` controller, keyboard
      input, and **YM2149 sound** — the Hurrian Hymn (verified by recording: the
      F5-E5-D5-C5-B4 theme) + event SFX. The Atari leads the 16-bit era as it led the
      8-bit. See [`src/st/CLAUDE.md`](src/st/CLAUDE.md).
- [x] **Atari Falcon — truecolor edition** (`make st FALCON=1` → `ur-falcon.prg`;
      Hatari `--machine falcon`). A 320×200 **truecolor** (RGB565 chunky) build with
      **gradient-lit cell faces** — one `src/st/main.c`, `#ifdef UR_FALCON` swaps only
      the pixel format + palette; geometry/controller/sound/input all shared.
- [ ] **Atari STe / TT variants** (planned): STe 4096-colour palette; TT 256-colour;
      STe/Falcon DMA sound + the blitter.
- [x] **Sega Mega Drive / Genesis — playable** (`make genesis` → `build/genesis/ur.bin`;
      SGDK 2.11 + marsdev m68k-elf GCC). The SMS Standard-of-Ur showpiece on 16-bit
      hardware: carved board drawn once on plane B, transparent-cornered token tiles
      floating over the stonework on plane A, the mover gliding as a hardware sprite,
      green tinted destinations, rosette difficulty menu, and the Hurrian Hymn on the
      **same SN76489 PSG as the SMS** (FM upgrade queued). Verified in MAME (`genesis`)
      + Genesis Plus GX. See [`src/genesis/CLAUDE.md`](src/genesis/CLAUDE.md).
- [x] **Commodore Amiga — playable** (`make amiga` → `build/amiga/ur` hunk exe + a
      **self-booting `ur.adf`**; AmigaPorts m68k-amigaos-gcc + xdftool). The ST
      layer ported to its old rival: same 320×200 16-colour carved board + ziggurat
      title, but coloured from the Amiga's 4096 (the STe palette, ember dusk and
      all), KS1.3-safe OS calls (custom screen + VANILLAKEY + WaitTOF), and
      **Paula** singing the Hurrian Hymn through audio.device (FFT-verified).
      Verified end-to-end in MAME `a500`. See [`src/amiga/CLAUDE.md`](src/amiga/CLAUDE.md).
- [x] **MS-DOS / IBM PC — playable** (`make dos` → `build/dos/ur.exe`; **Open
      Watcom v2** `owcc -bdos`, small model — a ~24 KB real-mode MZ exe, and the
      **fourth CPU family**: x86 joins the 6502, Z80, 68000). VGA **mode 13h**
      (one byte/pixel — the friendliest framebuffer of any port) renders the ST
      board with the **TT build's 256-colour gradient ramps** (64-shade dusk sky,
      32-shade lit cell faces, sand ramp); the **PC speaker** (PIT ch2) plays the
      hymn (zero-crossing-verified: the B4–C5–D5–E5–F5 tetrachord) + SFX; ESC
      quits to DOS. Verified end-to-end in DOSBox.
      See [`src/dos/CLAUDE.md`](src/dos/CLAUDE.md).
- [x] **DOS FujiNet online — the FIFTH online platform.** The default `ur.exe`
      carries the full online lobby (Online / name / host / leaderboard, AppKey
      profile, lobby handoff) over the same `N:TCP` wire protocol. DOS talks to
      FujiNet through `FUJINET.SYS` (the fujinet-msdos RS-232 driver) via
      **software INT F5h**; `src/dos/urnet.c` drives the network device with the
      canonical field-descriptor contract (fujinet-lib 4.11.2's msdos bus layer
      predates it — appkeys still go through the lib). **Proven end-to-end
      against the live server** in a fully emulated rig — FujiNet-PC (RS232
      build, BoIP TCP) + DOSBox-X nullmodem + FreeDOS + FUJINET.SYS — with real
      JOIN/ROLL/MOVE/STATE round trips vs the server's AI fallback. Fails
      gracefully with no driver loaded. See [`src/dos/CLAUDE.md`](src/dos/CLAUDE.md).
- [ ] (later) Sharp X68000, Neo Geo — also 68000, drivers present in MAME.

## FujiNet expansion (survey 2026-12)

FujiNet added 19 platforms in 2026 (12 consoles, 7 computers). Status below is
from the FujiNet 2026 year-in-review and FutureVision stock notes (18–19 Dec
2026); "lib" means `fujinet-lib` already has a `bus/<platform>` target.

**Add online play to ports we already have:**
- [~] **Atari 5200** — FujiNet cart prototypes in testing, first production
      order Jan 2027; lib ✓ (`atari5200`, v5.1.1). **Built:** `make a5200
      ONLINE=1` → `ur-fujinet.a52` with the A8's online code, a stick/keypad
      name entry and a cart-presence check; passes fujinet-lib's romstamp.
      Still to do: test against a real FujiNet 5200 cart or FujiNet Go 5200.
- [ ] **ColecoVision** — cart in development (board hw#69); lib ✓ (`coleco`).
      Shares the Adam layer, which already has online play.
- [ ] **NES** — cart in development (hw#48); lib ✓ (`nes`). Needs a menu path
      and the lobby UI in the NES tile layer; ROM space is tight (NROM).
- [ ] **Sega Master System** — cart in development (hw#52); no lib target yet.
      Wait for `fujinet-lib` support. Game Gear: nothing announced.
- [ ] **MS-DOS ISA card** — new hardware, same `FUJINET.SYS`; our DOS build
      should work unchanged — re-test when the card ships.
- (No FujiNet announced for Game Boy, Genesis, Atari ST or Amiga hardware.)

**New ports (machines with FujiNet that we don't target):**
- [ ] **Tandy CoCo 1/2/3 + Dragon 32/64** — FujiNet **in stock**; lib ✓
      (`coco`). 6809, so a new CPU family and toolchain (CMOC). Top pick: the
      only shipping FujiNet platform we lack.
- [ ] **MSX** — prototype Fujiversal board; lib ✓ (`msx`). Z80 + TMS9918 +
      AY-3-8910: z88dk, and the board/title code can come from the Adam layer.
      Cheapest new port.
- [ ] **ZX Spectrum** — early bring-up (hw#85); lib ✓ (`zxspectrum`). Z80/z88dk;
      attribute-clash graphics.
- [ ] **Atari Lynx** — "complete, limited support"; lib ✓ (`lynx`). 65C02/cc65,
      160×102 16-colour; a handheld, like the GG layout.
- [ ] **Atari 7800** — in development (hw#51). 6502/cc65; no lib target yet.
- [ ] **Intellivision** — prototype boards on order, production ~Feb 2027.
      CP1610 CPU: no C compiler in our toolchain (would need IntyBASIC or asm).
- [ ] **Atari 2600** — carts ship ~end Jan 2027. 128 bytes RAM and a hand-timed
      display kernel; the shared C core won't fit, so it would be a separate
      asm game talking to the server. Low priority.
- [ ] **TRS-80 Model I, Heathkit H89, S-100** — lib ✓ (`trs80m1`, `h89`,
      `s100`). Z80 machines with text or block graphics; low priority.
- [ ] **VIC-20, Plus/4** — new lib targets via Commodore IEC; cc65 targets
      exist; could share much of the C64 layer.
- [ ] **Mac 68k** — FujiNet boots from floppy/HD20; 68000 GCC we already use.
- (Not pursued: Bally Astrocade, Emerson Arcadia 2001, Fairchild Channel F,
  Odyssey 2, RCA Studio II — very limited machines, no C toolchains to speak of.)

## Phase 8 — Polish & release
- [x] **Visual parity across platforms** — all 11 targets now share the horizontal
      Standard-of-Ur board (carved cells, gold rosette/eye, white quincunx, two-tone
      tokens), each rendered to its machine's strengths
      (see [`docs/future-enhancements.md`](docs/future-enhancements.md)).
- [ ] Asset pipeline (charsets, sprites/PM shapes, palettes, SFX/music).
- [x] **Title music — the Hurrian Hymn** (h.6, Ugarit c.1400 BCE, the oldest
      notated melody; Dumbrill/Levy reconstruction). One shared melody table
      (`src/common/music.{h,c}`: MIDI notes + eighth-note durations) with a per-
      platform player mapping it to each chip — POKEY (Atari), SID (C64), SN76489
      (Adam/ColecoVision), 1-bit speaker (Apple II). Plays once on the title/menu,
      skippable by any key/FIRE. **Verified by capturing emulator audio and
      extracting the pitch sequence** on Atari/C64/ColecoVision (exact melody, right
      octave + tempo ~110bpm); Adam shares the CV code; Apple II plays via the
      speaker (clean pitch capture inconclusive in-harness — verify on real hw).
- [x] **AI difficulty levels** — `ur_ai_pick(s, player, roll, level)` with
      `UR_AI_EASY` (random legal move), `UR_AI_NORMAL` (1-ply greedy positional eval),
      and `UR_AI_HARD` (greedy + capture/rosette/bear-off bonuses and a shared-lane
      capture-risk penalty). The shared controller asks `plat_pick_level()` at the
      start of each vs-AI game; every port implements the chooser (keyboard 1/2/3,
      or D-pad Up/Down + button on the console ports). Host-tested: Hard/Normal beat
      Easy by a clear margin (`test_ai_levels_strength`).
- [ ] More sound/music per chip (in-game underscore?); animation polish.
- [x] **Packaging + GitHub Releases** — `make release` builds all 11 targets and
      bundles each platform's image (`.xex` / `.a52` / `.prg` / `.system`+`.po` /
      `.ddp` / `.rom` / `.sms` / `.gg` / `.gb` / `.nes`) into `build/release/` with a
      MANIFEST, SHA256SUMS, README/LICENSE, and a zip (`tools/package-release.sh`).
      A tag push (`v*`) runs `.github/workflows/release.yml`, which builds in the dev
      image and attaches the artifacts to the Release. (Disk-image variants —
      `.atr`/`.d64` for the disk-preferring crowd — are an optional follow-up; the
      shipped images run directly in the standard emulators.)
- [~] **Distribution** (itch.io / AtariAge / FujiNet game listing). itch.io
      *downloadable* prep is ready: `make release` bundle now ships a player-facing
      `HOW-TO-PLAY.txt` (per-platform emulator + controls + credits), plus a page
      draft ([`docs/itch/itch-page.md`](docs/itch/itch-page.md)) and a butler push
      script ([`tools/itch-push.sh`](tools/itch-push.sh)). Remaining (needs the
      account): create the itch project + `butler login` + run the push. (An HTML5
      browser-play build is **deliberately out of scope** — the ports are for retro
      hardware/emulator players, and web versions of Ur already abound.)
- [x] **Online clients published** — the four FujiNet builds (`ur.xex`/`ur.ddp`/
      `ur.prg`/`ur.system`) are served live on thefnords.com (TNFS + HTTP), lobby
      registered (appkey 6). See the deploy procedure in the project memory.

---
*Track work as GitHub issues/milestones mapped to these phases.*
