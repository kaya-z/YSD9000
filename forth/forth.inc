; ============================================================
; YSD9000_poc  forth/forth.inc
; Version : 0.1.0
; Date    : 2026-10-03
; History :
;   0.1.0  2026-10-03  Initial release.
; ============================================================
; ysd-forth assembler prelude: register conventions of the YSD9000 Forth virtual machine
;   sp = data stack (hardware SP)   rp = return stack   ip = instruction pointer
;   w  = scratch/word pointer       tos = cached top of the data stack
        .reg ip,  r13
        .reg rp,  r14
        .reg w,   r12
        .reg tos, r11
        .macro next
        jmp   [ip]+
        .endm
