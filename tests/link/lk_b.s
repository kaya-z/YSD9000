; ============================================================
; YSD9000_poc  tests/link/lk_b.s
; Version : 0.1.0
; Date    : 2026-10-03
; History :
;   0.1.0  2026-10-03  Initial release.
; ============================================================
        .text
        .global _bfunc
_bfunc: add   r0, r0
        mov   r1, [_shared]
        add   r0, r1
        ret
        .bss
        .comm _shared, 2, 2
        .data
        .global _init_shared
