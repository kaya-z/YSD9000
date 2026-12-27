; ============================================================
; YSD9000_poc  os/user/pasrt_tab.s
; Version : 0.1.0
; Date    : 2026-12-26
; History :
;   0.1.0  2026-12-26  Initial release.
; ============================================================
; Run time of pc (docs/PASC.md): the place where the program is entered, and a table that makes the linker take the routines
; that the code of pc may call (tools/mkpasrt.py reads their addresses from the map).
        .text
        .global _mk_main
_mk_main:                       ; main() (os/user/pas_main.c) calls it; pc writes the address of the program in the second word
        .word 0xA001, 0         ; jmp #imm16
        .section .rodata
        .word _pr_ws, _pr_wc, _pr_wb, _pr_wl, _pr_wi, _pr_nl, _pr_abs, _pr_absl, _pr_halt, _pr_eof, _pr_eoln, _pr_rc, _pr_rl
        .word _pr_ri, _pr_rnl, _pr_new, _pr_dispose, ___mulsi3, ___divsi3, ___modsi3
