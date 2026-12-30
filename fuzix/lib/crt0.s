; SPDX-License-Identifier: MIT
; ============================================================
; YSD9000_poc  fuzix/lib/crt0.s
; Version : 0.1.0
; Date    : 2026-10-09
; History :
;   0.1.0  2026-10-09  Initial release (FUZIX port).
; ============================================================
; C start-up for FUZIX programs.  The 16-byte FUZIX header is added in front of the linked image by ysd-mkfuzixbin
; (the program is loaded at 0100 and starts at 0110).  The kernel leaves  [sp]=argc  [sp+2]=argv  [sp+4]=environment.
        .text
        .global _start
        .global _environ
_start:
        mov   r2,sp
        add   r2,#4
        st    r2,[_environ]
        mov   r3,[sp+2]
        st    r3,[___argv]
        call  ___stdio_init_vars
        mov   r0,[sp]                    ; argc
        mov   r1,[sp+2]                  ; argv
        mov   r2,[_environ]              ; envp
        sub   sp,#6
        st    r0,[sp]
        st    r1,[sp+2]
        st    r2,[sp+4]
        call  _main
        st    r0,[sp]
        call  _exit
1:      bra   1b

        .data
_environ:
        .word 0
