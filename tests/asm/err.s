; YSD9000_poc  tests/asm/err.s  Version : 0.1.0  Date : 2026-12-27 : "as" names the errors and writes no program
        .text
_start: movx  r1,#2
        mov   r1,#nothing
        ret
