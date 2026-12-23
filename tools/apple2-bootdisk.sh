#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Build a bootable ProDOS disk for the Apple II Ur build.
#
# cc65 Apple II programs run *under* an OS, and we can't ship Apple's copyrighted
# ProDOS. So this takes a ProDOS disk you already have (which supplies the PRODOS
# kernel + a real boot block), copies it, removes every *.SYSTEM launcher so ours
# is the only one ProDOS auto-runs, and adds UR.SYSTEM (the $2000 image).
#
# Usage:  AC=path/to/AppleCommander.jar \
#         tools/apple2-bootdisk.sh <prodos-disk.(dsk|po)> <ur.system> <out.po>
# Or via: make apple2-bootdisk PRODOS_DISK="/path/to/ProDOS.dsk"
#
# Run it on the ENHANCED //e (ProDOS 2.x needs it):
#   mame apple2ee -flop1 <out.po>
set -euo pipefail

SRC="${1:?need a source ProDOS disk (.dsk/.po) — it supplies the PRODOS kernel}"
SYS="${2:?need the ur.system image (the stripped \$2000 binary)}"
OUT="${3:?need an output disk path (e.g. build/apple2/ur-boot.po)}"
AC="${AC:-}"
[ -n "$AC" ] || { echo "set AC=path/to/AppleCommander.jar"; exit 1; }
ac() { java -jar "$AC" "$@"; }

[ -f "$SRC" ] || { echo "no such disk: $SRC"; exit 1; }
[ -f "$SYS" ] || { echo "no such image: $SYS (run 'make apple2' first)"; exit 1; }

# AppleCommander picks the disk's sector order from the file extension, so the
# output must keep the SOURCE's extension (e.g. a ProDOS filesystem in DOS order is
# .dsk/.do, not .po). MAME auto-detects either when booting.
ext="${SRC##*.}"
OUT="${OUT%.*}.${ext}"

cp -f "$SRC" "$OUT"

# Delete every SYS file whose name ends in .SYSTEM (the launchers) so ProDOS runs
# ours. PRODOS itself is type SYS but is named just "PRODOS" (the kernel) — kept.
ac -l "$OUT" | awk '$2=="SYS" && $1 ~ /\.SYSTEM$/ {print $1}' | while read -r f; do
    echo "  removing launcher: $f"
    ac -d "$OUT" "$f" || true
done

# Optional title splash (TITLE_SYS / TITLE_PIC, from makefiles/apple2.mk): added
# BEFORE UR.SYSTEM so it takes the first free directory entry and ProDOS boots it;
# it shows UR.PIC, then loads and runs UR.SYSTEM itself.
# The game goes on before the 16 KB picture, so a small disk that can't hold
# both still boots: without UR.PIC the loader just runs the game.
title=
if [ -n "${TITLE_SYS:-}" ] && [ -f "$TITLE_SYS" ] && [ -n "${TITLE_PIC:-}" ] && [ -f "$TITLE_PIC" ]; then
    title=1
    ac -p "$OUT" TITLE.SYSTEM sys 0x2000 < "$TITLE_SYS"
fi
ac -p "$OUT" UR.SYSTEM sys 0x2000 < "$SYS"
if [ -n "$title" ] && ! ac -p "$OUT" UR.PIC bin 0x4000 < "$TITLE_PIC"; then
    echo "  WARNING: no room for UR.PIC (the title picture) on this disk; it boots"
    echo "  straight into the game. Use a ProDOS disk with ~17 KB more free space."
fi

echo "=== $OUT ==="
ac -l "$OUT"
echo "boot it on the enhanced //e:  mame apple2ee -flop1 $OUT"
