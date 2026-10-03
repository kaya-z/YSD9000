; ============================================================
; YSD9000_poc  forth/user_start.s
; Version : 0.1.0
; Date    : 2026-10-03
; History :
;   0.1.0  2026-10-03  Initial release.
; ============================================================
; start-up for Forth programs running in user mode (kernel sets sp = 0xF000 and maps the stack pages)
        .include "forth.inc"
        .text
        .global _start
_start:
        mov   rp,#__rstack_top
        clr   tos
        mov   ip,#cold
        next
        .align 2
cold:   .word w_main, w_exit_task
