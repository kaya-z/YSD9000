; ============================================================
; YSD9000_poc  tests/link/lk_a.s
; Version : 0.1.0
; Date    : 2026-10-03
; History :
;   0.1.0  2026-10-03  Initial release.
; ============================================================
; linker test: module A (global data, calls into module B and into an archive member)
        .text
        .global _main
        .extern _bfunc
        .extern _lib_func
        .extern _shared
        .weak   _optional
_main:  mov   r0, #20
        call  _bfunc            ; r0 = r0 * 2 + _shared
        push  r0
        call  _lib_func         ; r0 = 1000
        pop   r1
        add   r0, r1
        mov   r1, #_optional    ; weak undefined resolves to 0
        add   r0, r1
        mov   r1, [_table+2]
        add   r0, r1
        ret
        .rodata
        .global _table
_table: .word 1, 2, _bfunc
        .comm   _shared, 2, 2
