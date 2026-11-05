#!/bin/sh
# ============================================================
# YSD9000_poc  fpga/sim/cmp_trace.sh
# Version : 0.1.0
# Date    : 2026-10-12
# History :
#   0.1.0  2026-10-12  Initial release.
# ============================================================
# Run an image on the C simulator and on the CPU RTL (Verilator, fpga/sim) and compare the instruction traces
# (PC, R0-R15, NZVC before every instruction) line by line.
#   usage: cmp_trace.sh image.hex [MAXINSNS]      (MAXINSNS: compare only the first N instructions; the timer interrupt of
#                                                  the simulator comes at another instruction than the RTL's, so a test that
#                                                  waits for it can only be compared up to that point)
HEX=$1; N=${2:-100000}
ROOT=/export/nas/archives/YSD9000/poc
T=$ROOT/build/fpga_study/trace_str2; mkdir -p $T
B=$(basename $HEX .hex)
$ROOT/fpga/study/strinsn/ysd-sim-str -q -t -c 4000000 $HEX 2> $T/$B.sim.raw > /dev/null < /dev/null
awk '/^ *[0-9]+ [KU] [0-9A-F]+:/ { pc=$3; sub(":","",pc); i=index($0,"|"); rest=substr($0,i+2); split(rest,f," "); printf "%s", pc; for(k=1;k<=17;k++) printf " %s", f[k]; printf "\n" }' $T/$B.sim.raw | head -$N > $T/$B.sim.trace
timeout 120 $ROOT/build/fpga_study/cpu_str2/Vysd9000_cpu -c $((N * 60)) -t $HEX 2> /dev/null | grep -E '^[0-9A-F]{4} ' | head -$N > $T/$B.rtl.trace
A=$(wc -l < $T/$B.sim.trace); R=$(wc -l < $T/$B.rtl.trace)
M=$A; [ $R -lt $M ] && M=$R
head -$M $T/$B.sim.trace > $T/$B.a; head -$M $T/$B.rtl.trace > $T/$B.b
if cmp -s $T/$B.a $T/$B.b; then echo "$B: RTL and simulator traces identical ($M instructions)"; exit 0; fi
echo "$B: traces differ; first difference:"; diff $T/$B.a $T/$B.b | head -4
exit 1
