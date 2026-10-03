; ============================================================
; YSD9000_poc  tests/mixed/m_asm.s
; Version : 0.1.0
; Date    : 2026-10-03
; History :
;   0.1.0  2026-10-03  Initial release.
; ============================================================
        .text
        .global _asm_triple
_asm_triple:                        ; int asm_triple(int x): C ABI, argument at [sp+2]
        mov   r0, [sp+2]
        mov   r1, r0
        add   r0, r1
        add   r0, r1
        ret
        .global _asm_calls_c
        .extern _c_square
_asm_calls_c:
        mov   r0, [sp+2]
        push  r0                    ; push the argument for the C callee
        call  _c_square
        add   sp, #2
        inc   r0
        ret
