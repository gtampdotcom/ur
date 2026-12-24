; src/nabu/nabu_hw.asm -- the NABU PC's keyboard and HCCA receive loop, for the
; FujiNet Game System clients (5 Card Stud, Texas Hold'em, Blackjack, Fujitzee,
; Fujirkle). C calls answer in L (H = 0).
;
; The keyboard: our own interrupt handler (the IM 2 table's keyboard entry,
; z88dk's: I * 256 + 4) puts every code the keyboard sends (keys, arrow
; key-ups, joystick prefixes 80h-83h and joystick bytes A0h-BFh) into a
; 16-code queue that input.c reads. The keyboard's 8251 holds only a code or
; two: while interrupts are off (a RetroNET request, rn.c) codes are taken by
; polling it from the receive loop, so none is lost.
;
; The HCCA: port 80h; the AY-3-8910's I/O port A (register 14) is the
; interrupt mask (80h: receive, 40h: send) and port B (register 15) the
; status: with the mask set, bit 0 set = the event (a byte waits / the
; transmitter is free).

        SECTION code_user

        PUBLIC  _kb_install, _kb_get, _kb_poll

_kb_install:
        di
        ld      a,i
        ld      h,a
        ld      l,4
        ld      de,kb_isr
        ld      (hl),e
        inc     hl
        ld      (hl),d
        ei
        ret

kb_isr:
        push    af
        push    de
        push    hl
        call    kb_take
        pop     hl
        pop     de
        pop     af
        ei
        ret

; void kb_poll(void): with interrupts off, take a code if one waits (keeps BC, DE, HL)
_kb_poll:
        in      a,($91)                 ; the keyboard 8251's status: bit 1 = a code waits
        and     2
        ret     z
        push    de
        push    hl
        call    kb_take
        pop     hl
        pop     de
        ret

; the 8251's code into the queue (dropped if full); changes AF, DE, HL
kb_take:
        in      a,($90)
        ld      d,a
        ld      a,(kbq_w)
        ld      e,a
        inc     a
        and     15
        ld      hl,kbq_r
        cp      (hl)
        ret     z
        ld      (kbq_w),a
        ld      hl,kbq
        ld      a,e
        add     a,l
        ld      l,a
        adc     a,h
        sub     l
        ld      h,a
        ld      (hl),d
        ret

; uint8_t kb_get(void): the next code, 0 if none
_kb_get:
        ld      a,(kbq_r)
        ld      hl,kbq_w
        cp      (hl)
        jr      z,kbg_none
        ld      e,a
        inc     a
        and     15
        ld      (kbq_r),a
        ld      hl,kbq
        ld      d,0
        add     hl,de
        ld      l,(hl)
        ld      h,0
        ret
kbg_none:
        ld      hl,0
        ret

; uint16_t rn_rx(void): with interrupts off (rn.c), read a reply from the HCCA.
; Arguments in rn_dst, rn_n, rn_first, rn_pre (globals: no calling convention
; to depend on). IX is kept (sdcc's frame pointer), the alternate set isn't. rn_pre 0: rn_n bytes into rn_dst. rn_pre 1 or 2: first a
; length (a byte, or 2 bytes low first) into rn_len, then that many bytes in
; the same loop (a byte comes every ~90 us: no time for another C call), the
; first rn_n of them into rn_dst, the rest dropped. The first byte may take up
; to rn_first x 65536 polls (~80 T-states each: ~1.4 s a unit; the adapter
; may be fetching a URL), each next up to one unit. Returns the bytes stored
; in rn_dst (rn_got = how many came in all, -1 for a length that never came).
        PUBLIC  _rn_rx, _rn_dst, _rn_n, _rn_first, _rn_pre, _rn_len, _rn_hi
_rn_rx:
        push    ix                      ; (sdcc's frame pointer: kept)
        ld      a,14
        out     ($41),a
        ld      a,$80
        out     ($40),a                 ; the mask: receive
        ld      a,15
        out     ($41),a                 ; the latch at port B: we poll it
        ld      ix,(_rn_first)
        ld      a,ixh
        or      ixl
        jr      nz,rx_u
        inc     ix
rx_u:
        ld      hl,0
        ld      (_rn_len),hl
        ld      a,(_rn_pre)
        or      a
        jr      z,rx_body
        ; ---- the length: a byte or two
        call    rx_byte
        jr      c,rx_fail
        ld      (_rn_len),a
        ld      a,(_rn_pre)
        cp      1
        jr      z,rx_lend
        call    rx_byte
        jr      c,rx_fail
        ld      (_rn_len+1),a
        ld      a,(_rn_pre)
        cp      4
        jr      nz,rx_lend
        call    rx_byte                 ; (4: an int32: its top half into rn_hi)
        jr      c,rx_fail
        ld      (_rn_hi),a
        call    rx_byte
        jr      c,rx_fail
        ld      (_rn_hi+1),a
        ld      hl,(_rn_hi)
        ld      a,h
        or      l
        jr      z,rx_lend
        ld      hl,0                    ; (negative: nothing follows)
        ld      (_rn_len),hl
rx_lend:
        ld      de,(_rn_len)            ; DE = to come
        jr      rx_go
rx_body:
        ld      de,(_rn_n)
        ld      (_rn_len),de
rx_go:
        ld      hl,(_rn_dst)
        ld      bc,(_rn_n)              ; BC' = room left in rn_dst
        exx
rx_loop:
        exx
        ld      a,d
        or      e
        jr      z,rx_end
        exx
        call    rx_byte
        exx
        jr      c,rx_end                ; timed out
        dec     de
        ld      (rx_t),a
        ld      a,b
        or      c
        jr      z,rx_drop               ; no room: dropped
        ld      a,(rx_t)
        ld      (hl),a
        inc     hl
        dec     bc
rx_drop:
        exx
        jr      rx_loop
rx_end:                                 ; (main set) HL = past the last stored
        ld      bc,(_rn_dst)
        or      a
        sbc     hl,bc                   ; stored
        push    hl
        ld      hl,(_rn_len)
        or      a
        sbc     hl,de
        ld      (rx_got),hl
        pop     hl
        jr      rx_out
rx_fail:
        ld      hl,$FFFF
        ld      (rx_got),hl
        ld      hl,0
rx_out:
        ld      a,14
        out     ($41),a                 ; (the latch back at register 14)
        pop     ix
        ret

; one byte into A, carry clear; carry set: timed out (IX units, then 1 for the next).
; Changes AF, BC, IX (the alternate set's BC/DE/HL are the caller's).
rx_byte:
        ld      bc,0
rxb_poll:
        in      a,($40)
        and     1
        jr      nz,rxb_got
        in      a,($91)                 ; a keyboard code waiting? (interrupts are off)
        and     2
        call    nz,_kb_poll
        dec     bc
        ld      a,b
        or      c
        jr      nz,rxb_poll
        dec     ix
        ld      a,ixh
        or      ixl
        jr      nz,rxb_poll
        ld      ix,1
        scf
        ret
rxb_got:
        ld      ix,1                    ; each next: one unit
        in      a,($80)
        or      a                       ; (carry clear)
        ret

        PUBLIC  _rn_got
_rn_got:
rx_got:         defw    0
        SECTION bss_user
kbq:            defs    16
kbq_r:          defs    1
kbq_w:          defs    1
_rn_dst:        defs    2
_rn_n:          defs    2
_rn_first:      defs    2
_rn_pre:        defs    1
_rn_len:        defs    2
_rn_hi:         defs    2
rx_t:           defs    1
