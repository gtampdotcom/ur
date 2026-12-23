; SPDX-License-Identifier: GPL-3.0-or-later
;
; TITLE.SYSTEM — the Apple II title splash, run by ProDOS before the game.
;
; ProDOS boots the first *.SYSTEM file on the disk, so tools/apple2-bootdisk.sh
; puts this one ahead of UR.SYSTEM. On a 128K machine (enhanced //e, //c, IIgs:
; MACHID says so) it loads UR.PIC — a double-hi-res page-2 picture made by
; tools/apple2-title.py, AUX half then MAIN half — shows it full screen until a
; key or ~8 seconds, then puts the video back to 40-column text. Without 128K,
; or if UR.PIC is missing, it goes straight on. Either way it then loads and
; runs UR.SYSTEM at $2000, so all three builds (lo-res, DHGR, online) get the
; splash without any change to them; the game itself plays the hymn as before.
;
; Memory: this program at $2000 (overwritten by the game), the ProDOS file
; buffer at $0C00-$0FFF, and the little chain loader copied to $0300 (it has
; to live outside $2000 while UR.SYSTEM is read over us).
;
; Build: cl65 -t none --start-addr 0x2000 -o title.system title_loader.s

MLI      = $BF00
MACHID   = $BF98
KBD      = $C000
KBDSTRB  = $C010
AUXMOVE  = $C311
HOME     = $FC58         ; Monitor: clear the text window, cursor home
COUT     = $FDED         ; Monitor: print the character in A
A1L      = $3C           ; AUXMOVE: source start
A2L      = $3E           ;          source end (inclusive)
A4L      = $42           ;          destination
IOBUF    = $0C00         ; 1 KB ProDOS file buffer
STUB     = $0300         ; chain loader runs here
OP_OPEN  = $C8
OP_READ  = $CA
OP_CLOSE = $CC
OP_QUIT  = $65

.segment "CODE"

start:
        cld
        lda     MACHID
        and     #$30
        cmp     #$30            ; 128K?
        beq     @big
        jmp     chain           ; no aux memory -> no DHGR, straight on
@big:

        jsr     MLI             ; OPEN "UR.PIC"
        .byte   OP_OPEN
        .word   p_open
        bcc     @opened
        jmp     chain           ; no UR.PIC: straight on
@opened:
        lda     p_open+5
        sta     p_read+1
        sta     p_close+1

        jsr     read8k          ; AUX half -> main $4000 ...
        bcs     closech
        lda     #$00
        sta     A1L
        sta     A4L
        lda     #$40
        sta     A1L+1
        sta     A4L+1
        lda     #$FF
        sta     A2L
        lda     #$5F
        sta     A2L+1
        sta     $C00A           ; internal $C3 ROM (AUXMOVE lives there)
        sec                     ; ... main -> aux
        jsr     AUXMOVE
        jsr     read8k          ; MAIN half -> main $4000
        bcs     closech
        jsr     close

        sta     $C057           ; HIRES
        sta     $C05E           ; DHIRES on
        sta     $C00D           ; 80COL on (DHGR needs it)
        sta     $C000           ; 80STORE off: PAGE2 picks the displayed page
        sta     $C055           ; PAGE 2
        sta     $C052           ; full screen, no text lines
        sta     $C050           ; GRAPHICS
        bit     KBDSTRB

        lda     #25             ; ~25 x 0.32 s, or until a key
        sta     count
@w1:    ldx     #0
@w2:    ldy     #0
@w3:    dey
        bne     @w3
        lda     KBD
        bmi     @key
        dex
        bne     @w2
        dec     count
        bne     @w1
@key:   bit     KBDSTRB

        sta     $C051           ; TEXT
        sta     $C05F           ; DHIRES off
        sta     $C00C           ; 80COL off
        sta     $C054           ; PAGE 1
        jsr     HOME            ; clear the old boot banner off text page 1
        ldx     #0
@msg:   lda     loading,x       ; and say what the pause is
        beq     chain
        jsr     COUT
        inx
        bne     @msg

closech:
        jsr     close
chain:
        ldx     #stub_end - stub_start - 1
@cp:    lda     stub_start,x
        sta     STUB,x
        dex
        bpl     @cp
        jmp     STUB

read8k:
        jsr     MLI
        .byte   OP_READ
        .word   p_read
        rts

close:
        jsr     MLI
        .byte   OP_CLOSE
        .word   p_close
        rts

count:  .byte   0
p_open: .byte   3
        .word   picname
        .word   IOBUF
        .byte   0               ; ref_num (result)
p_read: .byte   4, 0
        .word   $4000           ; data buffer
        .word   $2000           ; 8 KB
        .word   0               ; transferred
p_close:
        .byte   1, 0
picname:
        .byte   6, "UR.PIC"
loading:                        ; high-bit ASCII for COUT, 0-terminated
        .byte   'L'|$80, 'O'|$80, 'A'|$80, 'D'|$80, 'I'|$80, 'N'|$80, 'G'|$80
        .byte   '.'|$80, '.'|$80, '.'|$80, 0

; ---- chain loader: copied to $0300, reads UR.SYSTEM to $2000 and runs it ----
stub_start:
        .org    STUB
        jsr     MLI
        .byte   OP_OPEN
        .word   s_open
        bcs     s_fail
        lda     s_open+5
        sta     s_read+1
        sta     s_close+1
        jsr     MLI
        .byte   OP_READ
        .word   s_read
        php
        jsr     MLI
        .byte   OP_CLOSE
        .word   s_close
        plp
        bcs     s_fail
        jmp     $2000
s_fail: jsr     MLI             ; no game file: back to ProDOS
        .byte   OP_QUIT
        .word   s_quit
s_open: .byte   3
        .word   s_name
        .word   IOBUF
        .byte   0
s_read: .byte   4, 0
        .word   $2000
        .word   $9F00           ; up to $BEFF; EOF ends it sooner
        .word   0
s_close:
        .byte   1, 0
s_quit: .byte   4, 0, 0, 0, 0, 0, 0
s_name: .byte   9, "UR.SYSTEM"
        .reloc
stub_end:
