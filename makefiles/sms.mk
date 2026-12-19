# Sega Master System — Z80, built with z88dk (+sms). Offline cartridge ROM (no
# FujiNet). The SMS native display is VDP Mode 4 (a 4bpp tilemap). Plain conio
# text did NOT show up (the earlier scaffold black-screened: the classic console
# defaults to an invisible ink). We render with z88dk's classic <sms.h> Mode-4 VDP
# API instead (load_palette / load_tiles / set_bkg_map / read_joypad1 — all in the
# installed sms_clib; the devkitSMS SMSlib proper and the newlib sms.lib are NOT
# packaged here, only sccz80 + sms_clib). Default clib (-clib=default) links
# sms_clib and the Mode-4 CRT; we just fix the palette + enable the display in C.
# Output: build/sms/ur.sms. Uses $(ZCC) + exported ZCCCFG from adam.mk.
SMS_OUT     := $(BUILD_DIR)/sms
# Title pictures (art/title -> tools/title-art.py -> src/sms/title.h for the SMS,
# title_gg.h for the Game Gear): each build shows its picture when the header
# exists, else the plain text title. The picture data is title.asm/title_gg.asm
# in section BANK_02, so the ROM grows past 32 KB into a mapped bank 2.
SMS_TITLE   := $(wildcard $(SRC_DIR)/sms/title.h)
GG_TITLE    := $(wildcard $(SRC_DIR)/sms/title_gg.h)
SMS_FLAGS   := +sms -DUR_SMS $(if $(SMS_TITLE),-DUR_SMS_TITLE) -I$(SRC_DIR)/sms $(COMMON_INC)
SMS_SOURCES := $(COMMON_SOURCES) $(UR_GAME_SRC) $(wildcard $(SRC_DIR)/sms/*.c)

.PHONY: sms
sms: | $(SMS_OUT) ## Build the Sega Master System ROM (z88dk +sms, SMSlib)
	$(ZCC) $(SMS_FLAGS) $(SMS_SOURCES) $(if $(SMS_TITLE),$(SRC_DIR)/sms/title.asm) -o $(SMS_OUT)/ur -create-app
	@[ $$(stat -c %s $(SMS_OUT)/ur.sms) -le 32768 ] || truncate -s 64K $(SMS_OUT)/ur.sms  # banked: pad to a standard size
	@echo "[sms] built $(SMS_OUT)/ur.sms — run in MAME (sms driver) / Emulicious"

# Game Gear: same SMS-family VDP + code, but only a 160x144 (20x18-tile) centre
# window is visible, so -DUR_GG selects a compacted layout (src/sms/main.c).
.PHONY: gamegear
gamegear: | $(SMS_OUT) ## Build the Game Gear ROM (same code, gamegear subtype)
	$(ZCC) $(SMS_FLAGS) -subtype=gamegear -DUR_GG $(if $(GG_TITLE),-DUR_GG_TITLE) $(SMS_SOURCES) $(if $(GG_TITLE),$(SRC_DIR)/sms/title_gg.asm) -o $(SMS_OUT)/ur-gg -create-app
	@[ $$(stat -c %s $(SMS_OUT)/ur-gg.gg) -le 32768 ] || truncate -s 64K $(SMS_OUT)/ur-gg.gg  # banked: pad to a standard size
	@echo "[gamegear] built $(SMS_OUT)/ur-gg.gg — run in MAME (gamegear driver)"

$(SMS_OUT):
	mkdir -p $@
