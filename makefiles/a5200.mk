# Atari 5200 — 6502, cc65 (-t atari5200). Offline cartridge ROM; ONLINE=1 adds FujiNet.
# UNIFIED with the A8: builds the SAME src/atari sources with -DUR_A5200, which
# strips FujiNet/online/keyboard and swaps the OS-dependent bits for direct
# hardware (POKEY $E800, GTIA colour shadows $0C-$10, a custom 40-col display +
# conio in a5200scr.c, 5200 controller input). The carved board, charset, POKEY
# sound + the Hurrian Hymn are shared verbatim. No dli.s (DLI is a no-op for now),
# no fujinet-lib. Output: build/a5200/ur.a52.  $(CL65) comes from atari.mk.
A5200_OUT     := $(BUILD_DIR)/a5200
# 32K cart ($8000): the shared renderer + cprintf/vsprintf + joy driver overflow 16K.
A5200_FLAGS   := -t atari5200 -DUR_A5200 --asm-define UR_A5200 -Osir -I$(SRC_DIR)/atari \
                 $(COMMON_INC) -Wl -D,__CARTSIZE__=0x8000
A5200_SOURCES := $(COMMON_SOURCES) $(UR_GAME_SRC) $(wildcard $(SRC_DIR)/atari/*.c)
A5200_SOURCES += $(SRC_DIR)/atari/dli.s   # board-sheen DLI (UR_A5200: GTIA at $C000)

# ONLINE=1: the FujiNet-cartridge build (-DUR_A5200_NET) -> ur-fujinet.a52. Links
# fujinet-lib's atari5200 target (first shipped in v5.1.1, newer than the A8's pin)
# with its linker config: ROM $4000-$BFFF around the cart's mailbox at
# $B000-$B7FF. tools/atari5200-romstamp.py then writes the "FUJI" claim at $BFE0
# and rejects code that would break the cart's bus contract (stores into the
# cart window, page-crossing reads of the hotspot pages, RMW, JMP ($xxFF)).
A5200_FNLIB_VERSION ?= 5.1.1
A5200_FNLIB_DIR := $(LIB_DIR)/fujinet-lib/atari5200
A5200_FNLIB     := $(A5200_FNLIB_DIR)/fujinet-atari5200-$(A5200_FNLIB_VERSION).lib
A5200_FNLIB_URL := https://github.com/FujiNetWIFI/fujinet-lib/releases/download/v$(A5200_FNLIB_VERSION)/fujinet-lib-atari5200-$(A5200_FNLIB_VERSION).zip

A5200_NET_SOURCES := $(A5200_SOURCES)
ifeq ($(CSP_COMPAT),1)   # old cc65: c_sp + the ldptr helpers fujinet-lib 5.1 calls
A5200_NET_SOURCES += $(SRC_DIR)/atari/csp_compat.s $(SRC_DIR)/atari/ldptr_compat.s
endif

.PHONY: a5200
ifeq ($(ONLINE),1)
a5200: $(A5200_FNLIB) | $(A5200_OUT) ## Build the Atari 5200 cartridge ROM (ONLINE=1: FujiNet cart)
	$(CL65) -t atari5200 -DUR_A5200 -DUR_A5200_NET --asm-define UR_A5200 -Osir \
	    -I$(SRC_DIR)/atari $(COMMON_INC) -I$(A5200_FNLIB_DIR) \
	    -C $(SRC_DIR)/atari/a5200-fujinet.cfg -m $(A5200_OUT)/ur-fujinet.map \
	    -o $(A5200_OUT)/ur-fujinet.a52 $(A5200_NET_SOURCES) $(A5200_FNLIB)
	python3 -I tools/atari5200-romstamp.py --stamp --map $(A5200_OUT)/ur-fujinet.map $(A5200_OUT)/ur-fujinet.a52
	@echo "[a5200] built $(A5200_OUT)/ur-fujinet.a52 — FujiNet 5200 cartridge build"
else
a5200: | $(A5200_OUT) ## Build the Atari 5200 cartridge ROM (unified src/atari, -DUR_A5200)
	$(CL65) $(A5200_FLAGS) -o $(A5200_OUT)/ur.a52 $(A5200_SOURCES)
	@echo "[a5200] built $(A5200_OUT)/ur.a52 — run in MAME (a5200) / atari800 -5200"
endif

$(A5200_FNLIB):
	mkdir -p $(A5200_FNLIB_DIR)
	curl -fsSL $(A5200_FNLIB_URL) -o $(A5200_FNLIB_DIR)/fujinet-lib.zip
	cd $(A5200_FNLIB_DIR) && unzip -o -q fujinet-lib.zip

$(A5200_OUT):
	mkdir -p $@
