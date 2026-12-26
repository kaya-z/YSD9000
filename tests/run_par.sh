#!/bin/bash
# ============================================================
# YSD9000_poc  tests/run_par.sh
# Version : 0.1.0
# Date    : 2026-11-28
# History :
#   0.1.0  2026-11-28  Initial release.
#   0.1.0  2026-12-26  build/fpga/kanji.hex is made by the preparing piece (jNN_0): with an empty build/ a piece read it before it was written.
#   0.1.0  2026-12-26  Sections that use the kernel or the card image wait for the SD section (with an empty build/ they ran before it was made).
# ============================================================
# The regression suite of tests/run_tests.sh, run in parallel.  Run from the project root:  bash tests/run_par.sh   (or: make test-par)
#   JOBS=8 bash tests/run_par.sh      the number of parallel jobs (default: the number of CPUs)
# It does not copy the tests: it cuts tests/run_tests.sh at its  echo "== ..."  lines into sections (the MK09 section also into its
# four test programs), builds the toolchain once, runs the pieces at the same time (each with its log in build/par/) and prints the
# logs in the order of the sections, then the same summary as run_tests.sh.
# A section must not use a variable of an earlier section, and two sections must not write the same file.
D=build/par
mkdir -p $D; rm -f $D/j* $D/head.sh
JOBS=${JOBS:-$(nproc 2>/dev/null || echo 4)}
awk '/^echo "== /{exit} {print}' tests/run_tests.sh > $D/head.sh          # the counters, ok and bad
# j01 = toolchain build; jNN = a section; the body of the MK09 section is cut before each of its test programs: jNN_1 ... jNN_4
awk -v d=$D '
# pass 1 (first file): which sections set B (the output directory they use); a section that does not belongs to the one before it
NR == FNR { if ($0 ~ /^echo "== /) { n++; setsb[n] = 0 } else if (n > 0 && $0 ~ /^[ ]*B=/) setsb[n] = 1; next }
/^echo "== / { m++; mk = ($0 ~ /MK09 microkernel/); sub_ = 0
    if (mk || $0 ~ /FPGA:/ || m == 1 || setsb[m] || m == 2) { n2++; f = sprintf("%s/j%02d.sh", d, n2); print > f } else print >> f
    next }
m == 0 { next }
/^echo$/ || /^echo "passed: / || /^\[ \$fail -eq 0 \]/ || /^exit 0$/ { next }
mk && /^else$/ { mk = 0; f = sprintf("%s/j%02d_x.sh", d, n2); next }
mk && /^if make mk09/ { next }
mk && /^    (out=\$\(python3 mk09\/tests\/|gcc -O1 -o build\/sfp_test)/ { sub_++; f = sprintf("%s/j%02d_%d.sh", d, n2, sub_) }
mk { sub(/^    /, "") }
{ print >> f }
' tests/run_tests.sh tests/run_tests.sh
rm -f $D/j*_x.sh
# the FPGA section is one long chain of runs of the Verilator models: cut it into pieces at its comment lines.  jNN_0 builds the models
# and the .mem files (the others wait for it); each piece defines rv / rs and computes outs / outr (the simulator and the RTL result of p8007r) again.
fpn=$(grep -l 'FPGA:' $D/j??.sh | head -1)
awk -v pre=${fpn%.sh} '
function out(k) { return sprintf("%s_%d.sh", pre, k) }
NR == FNR { if ($0 ~ /^    rv\(\) \{/) rvl = $0; if ($0 ~ /^    rs\(\) \{/) rsl = $0; if ($0 ~ /^    outsi=/) outsil = "    outsi=$(bin/ysd-sim -q build/p8007i.hex 2>&1 | grep \"^p8007i hash\")"; if ($0 ~ /^    outs=\$\(bin\/ysd-sim -q build\/p8007r.hex/) outl = $0; next }
FNR == 1 { k = 1; f = out(1) }
FNR == 1 || /^if command -v verilator/ { gsub(/make -C fpga\/sim all/, "make -j8 -C fpga/sim all"); print >> (pre "_0.sh"); next }
/^    mkdir -p build\/periph$/ || /^    for t in p8001 p8002 / || /^    python3 -c .*kanji\.hex/ { print >> (pre "_0.sh"); next }
/^(else|fi)$/ || /SKIP  FPGA tests/ { next }
/# the RAM path of the Tang Nano 20K|# the HDMI screen on the SDRAM path|soc_sdh\/Vysd_soc|# the board test of the Tang Nano 20K|# the NPU tests as kernels|make build\/p8005.hex|if \[ -n "\$FPGA_LONG" \]/ { k++; f = out(k) }
{ if (!(f in seen)) { seen[f] = 1; print "if :; then" > f; print rvl > f; print rsl > f; if (k > 1) { print outl > f; print outsil > f } }   # (rvl, rsl, outl are defined by then: they come before the first cut)
  print >> f }
END { for (i = 1; i <= k; i++) print "fi" >> out(i) }
' $fpn $fpn
sed -i 's#python3 fpga/scripts/hex2mem.py build/p8005k\?.hex build/periph/p8005k\?.mem#true#' ${fpn%.sh}_[1-9]*.sh
{ echo 'make build/p8005.hex >/dev/null 2>&1; for t in p8005 p8005k; do python3 fpga/scripts/hex2mem.py build/$t.hex build/periph/$t.mem; done'; echo 'fi'; } >> ${fpn%.sh}_0.sh
rm -f $fpn
mkn=$(grep -l 'MK09 microkernel' $D/j??.sh | head -1)
wrap() { { cat $D/head.sh; cat $1; echo; echo 'echo "@@ $pass $fail$failed"'; } > $1.run; sh $1.run > ${1%.sh}.log 2>&1; }
wrap $D/j01.sh
grep -q '^build failed' $D/j01.log && { cat $D/j01.log; exit 1; }
chain_mk() {                                                                    # the MK09 section: build once, then its programs at the same time
    { cat $D/head.sh; cat $mkn; echo 'make mk09 >build/mk09.make.log 2>&1 || bad "mk09: build" "$(tail -5 build/mk09.make.log)"'; echo 'echo "@@ $pass $fail$failed"'; } > $mkn.run
    sh $mkn.run > ${mkn%.sh}.log 2>&1
    grep -q 'FAIL' ${mkn%.sh}.log && return
    for p in ${mkn%.sh}_[0-9].sh; do wrap $p & done
    wait
}
chain_fp() {                                                                    # the FPGA section: prep (models, .mem files), then its pieces at the same time
    wrap ${fpn%.sh}_0.sh
    grep -q 'FAIL' ${fpn%.sh}_0.log && return
    while ! grep -aq '^@@ ' $sdlog 2>/dev/null; do sleep 1; done          # (they use the images and the reference screens that the SD section makes in build/: wait for all of it)
    for p in $(grep -l 'ysd-sim -q -gfx' ${fpn%.sh}_[1-9]*.sh); do wrap $p; done      # (the pieces that make a reference picture with the simulator go first: the piece that checks the RTL against it must not run before)
    for p in $(grep -L 'ysd-sim -q -gfx' ${fpn%.sh}_[1-9]*.sh); do wrap $p & done
    wait
}
ls $D/j??.sh | grep -v 'j01.sh' | grep -v "$mkn" > $D/list.txt
# the long ones first
sdlog=$(grep -l 'B=build/sd' $D/j??.sh | head -1); sdlog=${sdlog%.sh}.log
sdjob=$(grep -l 'B=build/sd' $D/j??.sh | head -1)
prevjob=$(ls $D/j??.sh | sort | grep -B1 -x "$sdjob" | head -1)
order=$( { echo MK; echo FP; grep -l 'B=build/sd' $D/j??.sh; cat $D/list.txt; } | awk '!s[$0]++' )
for f in $order; do
    while [ "$(jobs -r | wc -l)" -ge "$JOBS" ]; do sleep 0.3; done
    if [ "$f" = MK ]; then chain_mk &
    elif [ "$f" = FP ]; then chain_fp &
    elif [ "$f" = "$sdjob" ]; then ( while ! grep -aq '^@@ ' ${prevjob%.sh}.log 2>/dev/null; do sleep 1; done; wrap $f ) &    # (it uses the files that the section before it makes in build/, e.g. os_in.txt)
    elif [ "$f" != "$prevjob" ] && grep -q 'build/sd/\|build/os/kernel\|build/disk\.img' $f; then ( while ! grep -aq '^@@ ' $sdlog 2>/dev/null; do sleep 1; done; wrap $f ) &    # (it uses files that the SD section makes: build/sd/ e.g. rate1.txt, the kernel, the card image)
    else wrap $f & fi
done
wait
pass=0; fail=0; failed=""
for l in $(ls $D/j*.log | sort -V); do
    grep -a -v '^@@ ' $l
    r=$(grep -a '^@@ ' $l | tail -1)
    [ -n "$r" ] || { echo "  FAIL  $l: did not finish"; fail=$((fail+1)); failed="$failed $l"; continue; }
    pass=$((pass+$(echo "$r" | cut -d' ' -f2))); fail=$((fail+$(echo "$r" | cut -d' ' -f3))); failed="$failed$(echo "$r" | cut -d' ' -f4-)"
done
echo
echo "passed: $pass   failed: $fail"
[ $fail -eq 0 ] || { echo "FAILED:$failed"; exit 1; }
exit 0
