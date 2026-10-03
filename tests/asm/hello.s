; ============================================================
; YSD9000_poc  tests/asm/hello.s
; Version : 0.1.0
; Date    : 2026-10-03
; History :
;   0.1.0  2026-10-03  Initial release.
; ============================================================
; bare-metal "hello" through YSD8001 (polling)
        .section .vectors, "x"
        .word _start            ; vector 0 = RESET
        .rept 63
        .word fault
        .endr

        .text
        .global _start
_start: mov   sp, #0xC000
        mov   r1, #msg
next:   ldb   r0, [r1]+
        tst   r0, r0
        jeq   done
wait:   mov   r2, [0xFC84]      ; UART_STAT
        and   r2, #1            ; TX_READY
        jeq   wait
        stb   r0, [0xFC80]      ; UART_TX
        jmp   next
done:   mov   r0, #0
        stb   r0, [0xFF00]      ; simulator exit
        halt
fault:  mov   r0, #1
        stb   r0, [0xFF00]
        halt
        .rodata
msg:    .asciz "Hello, YSD9000_poc!\n"
