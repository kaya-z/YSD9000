#!/bin/sh
# ============================================================
# YSD9000_poc  fpga/scripts/build20k.sh
# Version : 0.1.0
# Date    : 2026-11-28
# History :
#   0.1.0  2026-11-28  Initial release.
# ============================================================
# Build the bitstream for the Tang Nano 20K with the Gowin IDE (command line): the 33.75 MHz machine with the NPU, the RAM in the SDRAM of the package.
#   fpga/scripts/build20k.sh [IDE_DIR]
# The boot ROM image is build/fpga33/kernel_fpga.hex (`make build/fpga33/kernel_fpga.hex`: the SORA kernel with the UART-boot loader).
# Result: build/fpga/tn20k/impl/pnr/ysd9000_tn20k.fs      program it with:  openFPGALoader -b tangnano20k FILE
# SDRAM_PSDA (0000 default, 0100, 1000, 1100): the phase of the SDRAM clock pin against the controller clock (22.5 degrees per step of the PLL's PSDA).
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
ROOT=$(cd "$HERE/.." && pwd)
IDE=${1:-${GOWIN_IDE:-/usr/local/IDE}}
B=$ROOT/build/fpga/tn20k
mkdir -p "$B"
printf "\`define SD_WRITE_EN 1'b1\n\`define SDRAM_PSDA 4'b${SDRAM_PSDA:-0000}\n" > "$B/tn20k_cfg.vh"
python3 "$HERE/scripts/hex2mem.py" "$ROOT/build/fpga33/kernel_fpga.hex" "$B/bootrom.mem" --fold
cp "$HERE/constraints/tn20k.cst" "$B/pins.cst"
cp "$HERE/constraints/tn20k.sdc" "$B/timing.sdc"
cp "$HERE/rtl/ysd8005_font.hex" "$B/ysd8005_font.hex"
cp "$HERE/rtl/ysd8005_kanji.vh" "$B/ysd8005_kanji.vh"
cat > "$B/build.tcl" <<TCL
set_device -name GW2AR-18C GW2AR-LV18QN88C8/I7
add_file -type verilog $HERE/rtl/tn20k_top.v
add_file -type verilog $HERE/rtl/tn20k_pll.v
add_file -type verilog $HERE/rtl/sdram_if.v
add_file -type verilog $HERE/rtl/ysd_soc.v
add_file -type verilog $HERE/rtl/ysd9000_cpu.v
add_file -type verilog $HERE/rtl/ysd8001.v
add_file -type verilog $HERE/rtl/ysd8002.v
add_file -type verilog $HERE/rtl/ysd8004.v
add_file -type verilog $HERE/rtl/ysd8007.v
add_file -type verilog $HERE/rtl/ysd8003.v
add_file -type verilog $HERE/rtl/ysd8003_spi.v
add_file -type verilog $HERE/rtl/ysd8005.v
add_file -type verilog $HERE/rtl/ysd8005_term.v
add_file -type verilog $HERE/rtl/ysd8005_video.v
add_file -type verilog $HERE/rtl/ysd8005_tmds.v
add_file -type verilog $HERE/rtl/ysd8005_decode.v
add_file -type verilog $HERE/rtl/ysd8005_glyph.v
add_file -type verilog $HERE/rtl/ysd8005_xfer.v
add_file -type cst $B/pins.cst
add_file -type sdc $B/timing.sdc
set_option -include_path "$B"
set_option -top_module tn20k_top
set_option -verilog_std sysv2017
set_option -output_base_name ysd9000_tn20k
set_option -use_sspi_as_gpio 1
set_option -use_mspi_as_gpio 1
set_option -use_ready_as_gpio 1
set_option -use_done_as_gpio 1
set_option -use_cpu_as_gpio 1
set_option -rw_check_on_ram 1
set_option -place_option ${PNR_PLACE:-1}
set_option -route_option ${PNR_ROUTE:-0}
run all
exit
TCL
cd "$B"
env -u DISPLAY QT_QPA_PLATFORM=offscreen "$IDE/bin/gw_sh" build.tcl 2>&1 | tee build.log | grep -v "^qt\." | grep -E 'ERROR|WARN.*(latch|multi)|Resource|LUT|Fmax|Timing|Total' | head -40
ls -l "$B/impl/pnr/"*.fs
