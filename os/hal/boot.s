; ============================================================
; YSD9000_poc  os/hal/boot.s
; Version : 0.1.0
; Date    : 2026-10-03
; History :
;   0.1.0  2026-10-03  Initial release.
; ============================================================
; kernel cold start (boot window, MMU off): stacks, .data copy, .bss clear, then the Forth word `main`
        .include "forth.inc"
        .text
        .global __reset
__reset:
        mov   sp,#__stack_top
        mov   rp,#__rstack_top
        mov   r1,#__data_load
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
4:      clr   tos
        mov   ip,#cold
        next
        .align 2
cold:   .word w_main, w_bye
