; ============================================================
; YSD9000_poc  lib/crt0_os.s
; Version : 0.1.0
; Date    : 2026-10-03
; History :
;   0.1.0  2026-10-03  Initial release.
; ============================================================
; C program start-up under SORA: the kernel maps text/data/bss/stack and starts us at _start with sp = 0xF000
        .text
        .global _start
_start:
        call  _main
        st    r0,-[sp]
        call  _exit
1:      bra   1b
