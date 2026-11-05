#!/bin/sh
# ============================================================
# YSD9000_poc  fpga/study/strinsn/build_study.sh (a copy of fpga/scripts/build.sh for the study: STUDY_NAME names the build directory build/fpga_study/NAME, CPU_V is the CPU source)
# Version : 0.1.0
# Date    : 2026-10-12
# History :
#   0.1.0  2026-10-25  NOFEAT=1.
#   0.1.0  2026-10-12  Initial release.
#   0.1.0  2026-10-19  The YSD8005 kanji files, the PSRAM arbiter.
# ============================================================
# Build the bitstream for the Tang Nano 9K with the Gowin IDE (command line).
#   fpga/scripts/build.sh [IDE_DIR]
# The boot ROM image is build/fpga/kernel_fpga.hex (`make build/fpga/kernel_fpga.hex`: the SORA kernel with the UART-boot loader).
# Result: build/fpga/tn9k/impl/pnr/ysd9000_tn9k.fs  (SD_WRITE_EN=0, read only: build/fpga/tn9k_ro/impl/pnr/ysd9000_tn9k_ro.fs; CPU_FAST=1: ..._fast)     program it with:  openFPGALoader -b tangnano9k FILE
set -e
HERE=/export/nas/archives/YSD9000/poc/fpga
ROOT=/export/nas/archives/YSD9000/poc
IDE=${1:-${GOWIN_IDE:-/usr/local/IDE}}
# SD_WRITE_EN=1 (the default): the YSD8003A, it writes to the card -- the normal build, for the flash.
# SD_WRITE_EN=0: the read-only YSD8003 (build/fpga/tn9k_ro/...): it cannot change the card in the slot.
# CPU_FAST=0 (the default): the CPU clock of the specification, 4 MHz (build/fpga/tn9k...).
# CPU_FAST=1: 33.75 MHz (build/fpga/tn9k..._fast/..., its own boot ROM: build/fpga33/kernel_fpga.hex).
SUF=; WEN=1; FAST=0; KDIR=fpga; SDC=tn9k.sdc
if [ "${SD_WRITE_EN:-1}" = 0 ]; then SUF=_ro; WEN=0; fi
if [ "${CPU_FAST:-0}" = 1 ]; then SUF=${SUF}_fast; FAST=1; KDIR=fpga33; SDC=tn9k_fast.sdc; fi
# NOFEAT=1: without the RAM read-ahead / posted write and the CPU prefetch (to find out which one a problem on the board comes from): build/fpga/tn9k_nf/...
CFGX=
if [ "${NOFEAT:-0}" = 1 ]; then SUF=${SUF}_nf; CFGX="\`define RAM_SEQ_EN 1'b0\n\`define CPU_PF_EN 1'b0\n"; fi
B=$ROOT/build/fpga_study/${STUDY_NAME:-ref}$SUF
mkdir -p "$B"
printf "\`define SD_WRITE_EN 1'b$WEN\n\`define CPU_FAST 1'b$FAST\n$CFGX" > "$B/tn9k_cfg.vh"
python3 "$HERE/scripts/hex2mem.py" "$ROOT/build/$KDIR/kernel_fpga.hex" "$B/bootrom.mem" --fold
# the tool reads only the last file of a kind: the pin constraints and the timing constraints of all parts go into one file each
cat "$HERE/constraints/tn9k.cst" "$HERE/constraints/ysd8005.cst" > "$B/pins.cst"
cat "$HERE/constraints/$SDC" "$HERE/constraints/ysd8005.sdc" > "$B/timing.sdc"
cp "$HERE/rtl/ysd8005_font.hex" "$B/ysd8005_font.hex"
cp "$HERE/rtl/ysd8005_kanji.vh" "$B/ysd8005_kanji.vh"          # `include d by the kanji modules          # read by $readmemh from the working directory
cat > "$B/build.tcl" <<EOF
set_device -name GW1NR-9C GW1NR-LV9QN88PC6/I5
add_file -type verilog $HERE/rtl/tn9k_top.v
add_file -type verilog $HERE/rtl/tn9k_pll.v
add_file -type verilog $HERE/rtl/psram_if.v
add_file -type verilog $HERE/rtl/ysd_soc.v
add_file -type verilog ${CPU_V:-$HERE/rtl/ysd9000_cpu.v}
add_file -type verilog $HERE/rtl/ysd8001.v
add_file -type verilog $HERE/rtl/ysd8002.v
add_file -type verilog $HERE/rtl/ysd8004.v
add_file -type verilog $HERE/rtl/ysd8003.v
add_file -type verilog $HERE/rtl/ysd8003_spi.v
add_file -type verilog $HERE/rtl/ysd8005.v
add_file -type verilog $HERE/rtl/ysd8005_term.v
add_file -type verilog $HERE/rtl/ysd8005_video.v
add_file -type verilog $HERE/rtl/ysd8005_tmds.v
add_file -type verilog $HERE/rtl/ysd8005_phy.v
add_file -type verilog $HERE/rtl/ysd8005_decode.v
add_file -type verilog $HERE/rtl/ysd8005_glyph.v
add_file -type verilog $HERE/rtl/ysd8005_xfer.v
add_file -type verilog $HERE/rtl/ysd8005_loader.v
add_file -type verilog $HERE/rtl/ysd_psram_arb.v
add_file -type verilog $HERE/vendor/psram/psram_controller.v
add_file -type cst $B/pins.cst
add_file -type sdc $B/timing.sdc
set_option -include_path "$B"
set_option -top_module tn9k_top
set_option -verilog_std sysv2017
set_option -output_base_name ysd9000_tn9k$SUF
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
EOF
cd "$B"
# the ROM image is read by \$readmemh from the working directory
env -u DISPLAY QT_QPA_PLATFORM=offscreen "$IDE/bin/gw_sh" build.tcl 2>&1 | tee build.log | grep -v "^qt\." | grep -E 'ERROR|WARN.*(latch|multi)|Resource|LUT|Fmax|Timing|Total' | head -40
ls -l "$B/impl/pnr/"*.fs
