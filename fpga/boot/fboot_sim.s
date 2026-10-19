; ============================================================
; YSD9000_poc  fpga/boot/fboot_sim.s
; Version : 0.1.0
; Date    : 2026-10-19
; History :
;   0.1.0  2026-10-19  Initial release.
; ============================================================
; The boot ROM of the Verilator models (fpga/sim): fboot.s without the memory test (the test takes about a minute of simulated time).
        .equ  NOMEMTEST, 1
        .include "fboot.s"
