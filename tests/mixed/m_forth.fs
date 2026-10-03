\ ============================================================
\ YSD9000_poc  tests/mixed/m_forth.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\ ============================================================
\ Forth module providing a C-callable routine through a raw assembler block
ASM:
        .text
        .global _forth_double
_forth_double:
        mov   r0, [sp+2]
        add   r0, r0
        ret
;ASM
CODE fnop  nop
           next
END-CODE
