; ============================================================
; YSD9000_poc  tests/link/lk_start.s
; Version : 0.1.0
; Date    : 2026-10-03
; History :
;   0.1.0  2026-10-03  Initial release.
; ============================================================
        .section .vectors, "x"
        .word _start
        .rept 63
        .word _start
        .endr
        .text
        .global _start
_start: mov   sp, #0xC000
        mov   r0, #5
        mov   [_shared], r0
        call  _main
        stb   r0, [0xFF00]
        halt
        .comm _shared, 2, 2
