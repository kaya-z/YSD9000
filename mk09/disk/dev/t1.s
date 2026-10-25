; t1.s - a small test for the assembler on MK09
        .text
        .global _start
_start: mov   r0,#msg
        mov   r1,#5
loop:   ldb   r2,[r0]+
        add   r3,r2
        dec   r1
        jne   loop
        call  sub1
        halt
sub1:   mov   r0,#0x1234
        ret
        .data
msg:    .asciz "hello"
        .word  _start, loop
        .bss
buf:    .space 16
