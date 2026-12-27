; YSD9000_poc  tests/asm/hello_sora.s  Version : 0.1.0  Date : 2026-12-27
; A program for "as" on SORA (docs/ASM.md): print a text with SYS_DEBUG (16), end with SYS_EXIT (6).
        .equ  SYS_EXIT, 6
        .equ  SYS_DEBUG, 16
        .text
        .global _start
_start: mov   r8,#msg
1:      ldb   r9,[r8]+
        tst   r9
        beq   2f
        mov   r0,#SYS_DEBUG
        mov   r1,r9
        trap  #0
        bra   1b
2:      mov   r0,#SYS_EXIT
        mov   r1,#0
        trap  #0
3:      bra   3b
        .rodata
msg:    .asciz "Hello from as\n"
