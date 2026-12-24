; SPDX-License-Identifier: GPL-3.0-or-later
;
; Old-cc65 shim for fujinet-lib >= 5.1 (the 5200 FujiNet build): current cc65
; (2025-07) added the runtime helpers ldptr10sp / ldptr1ysp and the library's
; code calls them; cc65 <= 2.19 lacks them. Same code as cc65's
; libsrc/runtime/ldptr1sp.s (load ptr1 from an offset in the C stack; callers
; rely on Y = offset-1 on return). Linked only with CSP_COMPAT=1, next to
; csp_compat.s; leave it off on a current cc65, which already exports these.

        .export         ldptr10sp, ldptr1ysp
        .importzp       sp, ptr1

ldptr10sp:
        ldy     #1
ldptr1ysp:
        lda     (sp),y          ; high byte
        sta     ptr1+1
        dey
        lda     (sp),y          ; low byte
        sta     ptr1
        rts
