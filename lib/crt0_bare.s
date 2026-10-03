; ============================================================
; YSD9000_poc  lib/crt0_bare.s
; Version : 0.1.0
; Date    : 2026-10-03
; History :
;   0.1.0  2026-10-03  Initial release.
; ============================================================
; bare-metal startup: runs from the boot ROM window (MMU off), no OS.
        .section .vectors, "x"
        .word __reset
        .rept 31
        .word __unhandled
        .endr
        .word _isr_irq0                 ; 32  timer (YSD8002)  -- weak default, override with a C interrupt function
        .word _isr_irq1                 ; 33  interrupt controller (YSD8004)
        .rept 30
        .word __unhandled
        .endr
        .weak _isr_irq0
        .weak _isr_irq1

        .text
        .global __reset
__reset:
        mov   sp,#__stack_top
        mov   r1,#__data_load           ; ROM image of .data (boot-window address)
        mov   r2,#__data_start
        mov   r3,#__data_end
1:      cmp   r2,r3
        bhs   2f
        mov   r0,[r1]+
        st    r0,[r2]+
        bra   1b
2:      mov   r2,#__bss_start
        mov   r3,#__bss_end
        clr   r0
3:      cmp   r2,r3
        bhs   4f
        st    r0,[r2]+
        bra   3b
4:      call  _main
        stb   r0,[0xFF00]               ; simulator exit(code)
        halt
__unhandled:
_isr_irq0:
_isr_irq1:
        mov   r0,#255
        stb   r0,[0xFF00]
        halt
