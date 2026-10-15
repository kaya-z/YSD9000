; SPDX-License-Identifier: MIT
; crt0.s - start of a system server (TTY, DISK, FS, PM): clear the bss, fill the unused stack with A5 (the stk
; program reports how much of it a server used), run main().  The kernel starts the task here with the stack set.
        .include "sysnum.inc"
        .text
        .global _start
_start:
        mov   r5,#___bss_start
        mov   r6,#___bss_end
        clr   r7
1:      cmp   r5,r6
        jhs   2f
        stb   r7,[r5]+
        bra   1b
2:      mov   r7,sp
        sub   r7,#32                     ; (the fill stops a little below the stack pointer)
        mov   r0,#0xA5
3:      cmp   r5,r7
        jhs   4f
        stb   r0,[r5]+
        bra   3b
4:      call  _mk_main
        mov   r1,#0
        mov   r0,#SYS_EXIT
        trap  #0
5:      bra   5b
