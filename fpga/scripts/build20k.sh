#!/bin/sh
# ============================================================
# YSD9000_poc  fpga/scripts/build20k.sh
# Version : 0.4.1
# Date    : 2026-12-13
# History :
#   0.4.1  2026-12-13  ysd8009_txt.v (the text screen of the LCD build) is added to the sources.
#   0.4.0  2026-12-08  LCD=1: the SPI panel (ILI9341, docs/YSD8009.md) in place of the HDMI screen (build/fpga/tn20k_lcd; pins fpga/constraints/tn20k_lcd.cst; LCD_MADCTL=hex byte: the orientation, default 28).
#   0.2.2  2026-11-28  The HDMI pairs are true LVDS (the TLVDS option is gone).
#   0.3.0  2026-11-28  CPU_MHZ: 4 (default: the clock of the specification, SDRAM 72 MHz / 18) or 33 (33.75 MHz, SDRAM 67.5 MHz: build/fpga/tn20k_f...).
#   0.2.1  2026-11-28  SDRAM_PSDA defaults to 1010 (225 degrees), the middle of the error free range measured on the board.
#   0.2.0  2026-11-28  TLVDS=1: true LVDS outputs for the HDMI pairs (build/fpga/tn20k_tl).
#   0.2.0  2026-11-28  The HDMI screen (default); HDMI=0: the stage 1 machine (build/fpga/tn20k_nh).
#   0.1.0  2026-11-28  Initial release.
# ============================================================
# Build the bitstream for the Tang Nano 20K with the Gowin IDE (command line): the 33.75 MHz machine with the NPU, the RAM in the SDRAM of the package.
#   fpga/scripts/build20k.sh [IDE_DIR]
# The boot ROM image is build/fpga/kernel_fpga.hex (4 MHz) or build/fpga33/kernel_fpga.hex (CPU_MHZ=33): `make build/fpga/kernel_fpga.hex`: the SORA kernel with the UART-boot loader.
# CPU_MHZ=4 (default) | 33: the CPU clock (4 MHz = 72 MHz / 18 as the specification and the Tang Nano 9K; 33 = 33.75 MHz, suffix _f).
# Result: build/fpga/tn20k/impl/pnr/ysd9000_tn20k.fs (the kanji image: openFPGALoader -b tangnano20k --external-flash -f --verify -o 1048576 fpga/data/kanji.bin, after the bitstream with -f)      program it with:  openFPGALoader -c ft2232 FILE (docs/FPGA20K.md 4.1)
# SDRAM_OPEN=0: the SDRAM controller of the HDMI build without open rows (build/fpga/tn20k_c0..., for comparing the speed).
# DBG=1: a debug build (build/fpga/tn20k_dbg...): the UART line prints "PC=XXXX F=XXXX" 4 times a second (the CPU's PC, flags) instead of the console (ysd_dbgtx.v).
# HDMI=0: without the screen (the SoC's RAM port straight on the SDRAM; build/fpga/tn20k_nh/impl/pnr/ysd9000_tn20k_nh.fs).
# SDRAM_PSDA (1010 default = 225 degrees: the middle of the range 112.5 - 337.5 degrees that is error free on the board (docs/FPGA20K.md 4.2); 16 values, 22.5 degrees per step): the phase of the SDRAM clock pin against the controller clock (22.5 degrees per step of the PLL's PSDA).
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
ROOT=$(cd "$HERE/.." && pwd)
IDE=${1:-${GOWIN_IDE:-/usr/local/IDE}}
SUF=; HD=1
DB=0
LC=0
if [ "${HDMI:-1}" = 0 ]; then SUF=_nh; HD=0; fi
if [ "${LCD:-0}" = 1 ]; then SUF=_lcd; HD=0; LC=1; fi        # the panel instead of the HDMI screen (exclusive)
if [ "${DBG:-0}" = 1 ]; then SUF=${SUF}_dbg; DB=1; fi
if [ "${SDRAM_OPEN:-1}" = 0 ]; then SUF=${SUF}_c0; fi
FAST=0; ROMD=fpga
if [ "${CPU_MHZ:-4}" != 4 ]; then SUF=${SUF}_f; FAST=1; ROMD=fpga33; fi
B=$ROOT/build/fpga/tn20k$SUF
mkdir -p "$B"
printf "\`define SD_WRITE_EN 1'b1\n\`define SDRAM_PSDA 4'b${SDRAM_PSDA:-1010}\n\`define SDRAM_OPEN 1'b${SDRAM_OPEN:-1}\n\`define CPU_FAST 1'b$FAST\n" > "$B/tn20k_cfg.vh"
[ $HD = 1 ] && printf "\`define TN20K_HDMI\n" >> "$B/tn20k_cfg.vh"
[ $LC = 1 ] && printf "\`define TN20K_LCD\n\`define LCD_MADCTL 8'h${LCD_MADCTL:-28}\n" >> "$B/tn20k_cfg.vh"
[ $DB = 1 ] && printf "\`define TN20K_DBG\n" >> "$B/tn20k_cfg.vh"
python3 "$HERE/scripts/hex2mem.py" "$ROOT/build/$ROMD/kernel_fpga.hex" "$B/bootrom.mem" --fold
if [ $HD = 1 ]; then cat "$HERE/constraints/tn20k.cst" "$HERE/constraints/tn20k_hdmi.cst" > "$B/pins.cst"; elif [ $LC = 1 ]; then cat "$HERE/constraints/tn20k.cst" "$HERE/constraints/tn20k_lcd.cst" > "$B/pins.cst"; else cp "$HERE/constraints/tn20k.cst" "$B/pins.cst"; fi
SDC=tn20k.sdc; [ $FAST = 0 ] && SDC=tn20k_4m.sdc
if [ $HD = 1 ]; then cat "$HERE/constraints/$SDC" "$HERE/constraints/ysd8005.sdc" > "$B/timing.sdc"; else cp "$HERE/constraints/$SDC" "$B/timing.sdc"; fi
cp "$HERE/rtl/ysd8005_font.hex" "$B/ysd8005_font.hex"
cp "$HERE/rtl/ysd8005_kanji.vh" "$B/ysd8005_kanji.vh"
cat > "$B/build.tcl" <<TCL
set_device -name GW2AR-18C GW2AR-LV18QN88C8/I7
add_file -type verilog $HERE/rtl/tn20k_top.v
add_file -type verilog $HERE/rtl/tn20k_pll.v
add_file -type verilog $HERE/rtl/sdram_if.v
add_file -type verilog $HERE/rtl/ysd_dbgtx.v
add_file -type verilog $HERE/rtl/sdram_ctl.v
add_file -type verilog $HERE/rtl/psram_if.v
add_file -type verilog $HERE/rtl/ysd_sdram_arb.v
add_file -type verilog $HERE/rtl/ysd8008.v
add_file -type verilog $HERE/rtl/ysd8008_scan.v
add_file -type verilog $HERE/rtl/ysd8009_lcd.v
add_file -type verilog $HERE/rtl/ysd8009_txt.v
add_file -type verilog $HERE/rtl/ysd8005_phy.v
add_file -type verilog $HERE/rtl/ysd8005_loader.v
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
set_option -output_base_name ysd9000_tn20k$SUF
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
