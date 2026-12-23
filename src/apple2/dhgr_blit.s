; SPDX-License-Identifier: GPL-3.0-or-later
; ---------------------------------------------------------------------------
; DHGR auxiliary-memory blits.
;
; Writing DHGR page-2 aux ($4000-$5FFF aux bank) needs RAMWRT, which reroutes ALL
; of $0200-$BFFF writes to aux — including cc65's C stack.  So this is asm: while
; RAMWRT is on it touches ONLY registers, the hardware stack, and the intended aux
; target (via self-modified absolute,Y stores, so no zero-page pointer needed).
;
; dh_fill blits a whole RECTANGLE of aux in one call: RAMWRT is toggled once (not
; per scanline) and each scanline's base address comes from the precomputed row
; tables (_rlo/_rhi), so there's no per-scanline JSR or 16-bit multiply.  C sets
; the globals, then calls dh_fill().
; ---------------------------------------------------------------------------

.export _dh_fill, _dh_mirror
.export _dh_pack, _dp_src, _dp_w, _dp_sh, _dp_from, _dp_to, _dp_grp
.export _dh_putrow, _dp_odd
.export _dh_dst, _dh_b0, _dh_b1, _dh_n, _dh_y0, _dh_y1, _dh_col
.import _rlo, _rhi              ; 192-entry DHGR row base tables (lo/hi)
.importzp ptr1, ptr2, tmp1, tmp2 ; cc65 scratch ZP (clobberable across calls)

RAMWRTON  = $C005       ; writes -> AUX
RAMWRTOFF = $C004       ; writes -> MAIN

.bss
_dh_dst:  .res 2        ; (dh_mirror) source/dest address
_dh_b0:   .res 1        ; byte for even column offsets
_dh_b1:   .res 1        ; byte for odd column offsets
_dh_n:    .res 1        ; byte count per scanline (<= 40)
_dh_y0:   .res 1        ; first scanline
_dh_y1:   .res 1        ; last scanline (inclusive)
_dh_col:  .res 1        ; starting aux column
_dp_src:  .res 2        ; (dh_pack) packed source row, 2 px per byte, hi nibble first
_dp_w:    .res 1        ; pixels in the row
_dp_sh:   .res 1        ; dot offset of the first pixel within its byte group (0..6)
_dp_from: .res 1        ; nibble to recolour ...
_dp_to:   .res 1        ; ... to this
_dp_grp:  .res 12       ; out: the row's 7-bit byte groups
_dp_odd:  .res 1        ; (dh_putrow) 1 if the first group is a MAIN group
dp_i:     .res 1
dp_nb:    .res 1        ; dots pending in dp_acc (0..6)
dp_acc:   .res 1

.code

; void dh_fill(void) — fill aux rows _dh_y0.._dh_y1, columns _dh_col..+_dh_n-1,
; alternating _dh_b0/_dh_b1 per column. RAMWRT on once for the whole rectangle.
_dh_fill:
        sta RAMWRTON
        ldx _dh_y0
yloop:
        lda _rlo,x              ; ptr1 = row_base(x) + dh_col  (ZP write, unaffected
        clc                     ;   by RAMWRT — self-modifying code WOULD go to aux)
        adc _dh_col
        sta ptr1
        lda _rhi,x
        adc #$00
        sta ptr1+1
        ldy #$00
xloop:
        cpy _dh_n
        bcs xdone
        tya
        and #$01
        beq useb0
        lda _dh_b1
        jmp put
useb0:
        lda _dh_b0
put:
        sta (ptr1),y           ; write AUX at base+y
        iny
        bne xloop
xdone:
        cpx _dh_y1
        beq done
        inx
        jmp yloop
done:
        sta RAMWRTOFF
        rts

; void dh_mirror(void) — copy _dh_n bytes at _dh_dst from MAIN to AUX. Used to
; mirror a page-2 text row into aux so 40-col text shows double-wide in 80-col.
_dh_mirror:
        lda _dh_dst
        sta rd+1
        sta wr+1
        lda _dh_dst+1
        sta rd+2
        sta wr+2
        sta RAMWRTON
        ldy #$00
mloop:
        cpy _dh_n
        bcs mdone
rd:     lda $FFFF,y             ; read MAIN
wr:     sta $FFFF,y             ; write AUX
        iny
        bne mloop
mdone:
        sta RAMWRTOFF
        rts

; unsigned char dh_pack(void) — pack one glyph row (_dp_w 4-bit pixels from
; _dp_src) into 7-bit DHGR byte groups at _dp_grp, the first pixel starting
; _dp_sh dots into its group (the dots before it stay 0 = black). Returns the
; group count. Pixel v at dot offset nb contributes shl_lo/shr7[nb*16+v]: the
; part that fits this group and the carry into the next.
.segment "DHCODE"
_dh_pack:
        lda _dp_src
        sta ptr2
        lda _dp_src+1
        sta ptr2+1
        lda #$00
        sta dp_acc
        sta dp_i
        lda _dp_sh
        sta dp_nb
        ldx #$00                ; groups emitted
ploop:
        lda dp_i
        cmp _dp_w
        bcs pdone
        lsr a                   ; byte = i/2, carry = i odd
        tay
        lda (ptr2),y
        bcs lownib
        lsr a
        lsr a
        lsr a
        lsr a
        jmp gotnib
lownib:
        and #$0F
gotnib:
        cmp _dp_from
        bne nosw
        lda _dp_to
nosw:
        sta tmp1
        lda dp_nb
        asl a
        asl a
        asl a
        asl a
        ora tmp1
        tay                     ; y = nb*16 + v
        lda shl_lo,y
        ora dp_acc
        sta dp_acc
        lda dp_nb
        cmp #$03
        bcc noemit
        lda dp_acc              ; group full: emit 7 dots, carry the rest
        and #$7F
        sta _dp_grp,x
        inx
        lda shr7,y
        sta dp_acc
        lda dp_nb
        sbc #$03                ; carry set from cmp
        sta dp_nb
        jmp pnext
noemit:
        adc #$04                ; carry clear from cmp
        sta dp_nb
pnext:
        inc dp_i
        jmp ploop
pdone:
        lda dp_nb
        beq pfin
        lda dp_acc
        sta _dp_grp,x
        inx
pfin:
        txa
        ldx #$00
        rts

; void dh_putrow(void) — write the _dh_n groups in _dp_grp to one scanline:
; _dh_dst = row base + first main column. Group i is index j = _dp_odd + i:
; column j/2, AUX when j is even (aux comes first in each column pair), MAIN when
; odd. RAMWRT is flipped around each aux store only; everything written while it
; is on is the target itself (counters live in X and ZP).
_dh_putrow:
        lda _dh_dst
        sta ptr1
        lda _dh_dst+1
        sta ptr1+1
        lda _dp_odd
        sta tmp2                ; j
        ldx #$00                ; i
rloop:
        cpx _dh_n
        bcs rdone
        lda tmp2
        lsr a                   ; y = j/2, carry = j odd (MAIN)
        tay
        lda _dp_grp,x
        bcs rmain
        sta RAMWRTON
        sta (ptr1),y            ; AUX
        sta RAMWRTOFF
        jmp rnext
rmain:
        sta (ptr1),y            ; MAIN
rnext:
        inc tmp2
        inx
        jmp rloop
rdone:
        rts

shl_lo:
.repeat 7, nb
.repeat 16, v
        .byte <(v << nb)
.endrep
.endrep
shr7:
.repeat 7, nb
.repeat 16, v
        .byte (v << nb) >> 7
.endrep
.endrep
