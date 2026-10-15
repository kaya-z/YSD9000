#!/bin/sh
# ============================================================
# YSD9000_poc  fpga/scripts/area.sh
# Version : 0.1.0
# Date    : 2026-10-12
# History :
#   0.1.0  2026-10-12  Initial release.
# ============================================================
# Synthesis-only area figure of one module:  area.sh TOP file.v...   (Gowin synthesis, GW1NR-9)
HERE=$(cd "$(dirname "$0")/.." && pwd); ROOT=$(cd "$HERE/.." && pwd)
TOP=$1; shift
B=$ROOT/build/fpga/area_$TOP; mkdir -p $B
{ echo "set_device -name GW1NR-9C GW1NR-LV9QN88PC6/I5"
  for f in "$@"; do echo "add_file -type verilog $f"; done
  echo "set_option -top_module $TOP"; echo "set_option -verilog_std sysv2017"; echo "set_option -output_base_name $TOP"
  echo "run syn"; echo "exit"; } > $B/a.tcl
cd $B && env -u DISPLAY QT_QPA_PLATFORM=offscreen /usr/local/IDE/bin/gw_sh a.tcl > a.log 2>&1
grep -E 'ERROR' a.log | head -3
f=$(ls impl/gwsynthesis/*.log impl/gwsynthesis/*.rpt.txt 2>/dev/null | head -1)
grep -i -E 'LUT|ALU|REG|SSRAM|BSRAM|MULT' impl/gwsynthesis/*rpt.txt 2>/dev/null | head -20
