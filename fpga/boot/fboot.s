; ============================================================
; YSD9000_poc  fpga/boot/fboot.s
; Version : 0.2.0
; Date    : 2026-10-12
; History :
;   0.1.0  2026-10-12  Initial release.
;   0.2.0  2026-10-17  the ROM holds the loader only (vector table here); it stops instead of starting a kernel from the ROM.
; ============================================================
; The boot loader of the FPGA build: os/hal/sdboot.s with the UART boot enabled.
        .equ  UARTBOOT, 1
        .include "fclk.s"              ; UART_WAIT: the length of the wait for an image on the UART (written by fpga/fpga.mk for the clock of the build)
; the boot ROM of the board holds the loader only: the vector table (every vector restarts the loader) and the loader
        .section .vectors, "x"
        .rept 64
        .word __reset
        .endr
        .include "sdboot.s"
