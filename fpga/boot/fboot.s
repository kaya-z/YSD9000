; ============================================================
; YSD9000_poc  fpga/boot/fboot.s
; Version : 0.1.0
; Date    : 2026-10-12
; History :
;   0.1.0  2026-10-12  Initial release.
; ============================================================
; The boot loader of the FPGA build: os/hal/sdboot.s with the UART boot enabled.
        .equ  UARTBOOT, 1
        .include "sdboot.s"
