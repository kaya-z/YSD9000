#!/bin/sh
# ============================================================
# YSD9000_poc  fpga/scripts/build20k_test.sh
# Version : 0.1.1
# Date    : 2026-11-28
# History :
#   0.2.0  2026-11-28  CPU_MHZ (default 4: SDRAM 72 MHz; 33: 67.5 MHz).
#   0.1.1  2026-11-28  No SD pins in the constraints (this design does not use them).
#   0.1.0  2026-11-28  Initial release.
# ============================================================
# Build the board test of the Tang Nano 20K (fpga/rtl/tn20k_memtest.v: LEDs, UART, SDRAM; no CPU) once for every phase of the SDRAM clock pin:
#   fpga/scripts/build20k_test.sh [IDE_DIR]          (PHASES="0000 0100" to build some; the default is all four: 0, 90, 180, 270 degrees)
# Result: build/fpga/tn20k_test_PPPP/impl/pnr/ysd9000_tn20k_test_PPPP.fs  (PPPP = the PSDA code).  Load one with:  openFPGALoader -c ft2232 FILE   (see docs/FPGA20K.md)
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
ROOT=$(cd "$HERE/.." && pwd)
IDE=${1:-${GOWIN_IDE:-/usr/local/IDE}}
for P in ${PHASES:-0000 0100 1000 1100}; do
B=$ROOT/build/fpga/tn20k_test_$P
mkdir -p "$B"
printf "\`define SD_WRITE_EN 1'b1\n\`define SDRAM_PSDA 4'b$P\n" > "$B/tn20k_cfg.vh"
[ "${CPU_MHZ:-4}" != 4 ] && printf "\`define CPU_FAST 1'b1\n" >> "$B/tn20k_cfg.vh"
grep -v "sd_\|\"s1\"" "$HERE/constraints/tn20k.cst" > "$B/pins.cst"      # (the SD pins are not in this design)
if [ "${CPU_MHZ:-4}" = 4 ]; then cp "$HERE/constraints/tn20k_4m.sdc" "$B/timing.sdc"; else cp "$HERE/constraints/tn20k.sdc" "$B/timing.sdc"; fi
cat > "$B/build.tcl" <<TCL
set_device -name GW2AR-18C GW2AR-LV18QN88C8/I7
add_file -type verilog $HERE/rtl/tn20k_test_top.v
add_file -type verilog $HERE/rtl/tn20k_pll.v
add_file -type verilog $HERE/rtl/tn20k_memtest.v
add_file -type verilog $HERE/rtl/sdram_ctl.v
add_file -type cst $B/pins.cst
add_file -type sdc $B/timing.sdc
set_option -include_path "$B"
set_option -top_module tn20k_test_top
set_option -verilog_std sysv2017
set_option -output_base_name ysd9000_tn20k_test_$P
set_option -use_sspi_as_gpio 1
set_option -use_mspi_as_gpio 1
set_option -use_ready_as_gpio 1
set_option -use_done_as_gpio 1
set_option -use_cpu_as_gpio 1
set_option -place_option 1
run all
exit
TCL
( cd "$B" && env -u DISPLAY QT_QPA_PLATFORM=offscreen "$IDE/bin/gw_sh" build.tcl 2>&1 | tee build.log | grep -v "^qt\." | grep -E 'ERROR|Resource|Total' | head -10 )
ls -l "$B/impl/pnr/"*.fs
done
