#!/bin/sh
# ============================================================
# YSD9000_poc  tests/run_tests.sh
# Version : 0.1.0
# Date    : 2026-10-03
# History :
#   0.1.0  2026-10-03  Initial release.
#   0.1.0  2026-10-03  File system / SD exec tests.
#   0.1.0  2026-10-03  Added overrun, power-on-fill tests; OS input uses -F -R.
#   0.1.0  2026-10-03  YSD8003 / SD boot / ROMFS fallback tests.
#   0.1.0  2026-10-03  Line-rate UART receive tests.
#   0.1.0  2026-10-03  Boot banner checks.
#   0.1.0  2026-10-04  Process server tests.
#   0.1.0  2026-10-04  Memory server tests.
#   0.1.0  2026-10-04  Shared memory tests.
#   0.1.0  2026-10-04  (mmtest covers sbrk shrink and heap trimming).
#   0.1.0  2026-10-04  /rom tests.
#   0.1.0  2026-10-04  UART FIFO tests; legacy tests use -fifo none.
#   0.1.0  2026-12-24  FPGA tests: make kanji.hex and p8005k.mem before the SDRAM screen tests use them.
#   0.1.0  2026-12-26  Pascal programs on SORA.
#   0.1.0  2026-12-26  ysd-mkromfs: archive size check (fits, too large).
# ============================================================
# YSD9000_poc regression suite.  Run from the project root:  sh tests/run_tests.sh   (or: make test)
SIM="bin/ysd-sim -q"
pass=0; fail=0; failed=""
ok()   { pass=$((pass+1)); printf "  PASS  %s\n" "$1"; }
bad()  { fail=$((fail+1)); failed="$failed $1"; printf "  FAIL  %s\n" "$1"; [ -n "$2" ] && printf "%s\n" "$2" | head -12 | sed 's/^/        /'; }

echo "== toolchain build"
make -s -j4 all >/dev/null 2>build/make.err || { echo "build failed"; cat build/make.err; exit 1; }

echo "== version consistency"
VER=$(sed -n 's/.*YSD_VERSION  *"\(.*\)".*/\1/p' src/common/version.h | head -1)
nov=$(grep -rL "Version : $VER" --include=*.c --include=*.h --include=*.s --include=*.fs --include=*.inc --include=*.ld --include=*.sh --include=Makefile bench forth lib os src tests Makefile | grep -v 'src/common/version.h')
[ -z "$nov" ] && ok "all sources carry header Version : $VER" || bad "source header version != $VER" "$nov"
for t in as ld sim cc forth ar objdump mkromfs mkdisk; do
    bin/ysd-$t -V 2>&1 | grep -q "^ysd-$t $VER " && ok "ysd-$t -V" || bad "ysd-$t -V"
done
for d in README.md docs/*.md; do
    grep -q '^## 変更履歴' $d && ok "change history: $d" || bad "change history missing: $d"
done

echo "== assembler / simulator"
bin/ysd-as -g -o build/isa_test.o tests/asm/isa_test.s && bin/ysd-ld -T os/ld/isatest.ld -o build/isa_test -m build/isa_test.map build/isa_test.o
printf 'Q' > build/q.txt
out=$($SIM -R 600000 -c 9000000 -i build/q.txt build/isa_test.hex 2>&1)
[ "$out" = "PASS" ] && ok "isa_test (ALU, modes, MMU, traps, timer/UART IRQ)" || bad "isa_test" "$out"
bin/ysd-as -o build/enc.o tests/asm/enc.s && bin/ysd-objdump build/enc.o | sed -n '/section 0/,/section 1/p' > build/enc.out
cmp -s build/enc.out tests/asm/enc.expected && ok "assembler encodings" || bad "assembler encodings" "$(diff build/enc.out tests/asm/enc.expected | head)"
out=$(sh tests/link/run.sh 2>&1); [ "$out" = "link test OK" ] && ok "linker (objects, archive, COMMON, weak)" || bad "linker" "$out"

out=$(B=build/rxo; mkdir -p $B; printf 'AB' > $B/ab.txt; bin/ysd-as -o $B/rx.o tests/asm/rx_overrun.s && bin/ysd-ld -T os/ld/bare.ld -o $B/rx $B/rx.o build/lib/crt0_bare.o && $SIM -fifo none -P 4167 -i $B/ab.txt $B/rx.hex 2>&1)
[ "$out" = "A" ] && ok "legacy single-byte UART (-fifo none): the late character is dropped (v0.4 rx_accept rule)" || bad "UART RX overrun" "$out"
out=$($SIM -fifo none -F -P 4167 -i build/rxo/ab.txt build/rxo/rx.hex 2>&1)
[ "$out" = "AB" ] && ok "UART RX with testbench flow control (-F) is lossless" || bad "UART RX -F" "$out"
out=$(bin/ysd-sim -fifo none -P 4167 -i build/rxo/ab.txt build/rxo/rx.hex 2>&1 | grep -c 'RX overruns.*: 1')
[ "$out" = "1" ] && ok "simulator reports the overrun count" || bad "overrun report" "$out"

echo "== C compiler (-O0 / -O1 / -O2 pipeline)"
for lvl in 0 1 2; do
    B=build/o$lvl
    make -s BUILD=$B OPT=-O$lvl libs >/dev/null 2>&1
    for t in tests/c/t_*.c; do
        n=$(basename $t .c)
        if make -s BUILD=$B OPT=-O$lvl $B/$n.hex >/dev/null 2>$B/$n.err; then
            out=$($SIM -c 200000000 $B/$n.hex 2>&1)
            [ "$out" = "PASS" ] && ok "$n -O$lvl" || bad "$n -O$lvl" "$out"
        else bad "$n -O$lvl (compile)" "$(head -5 $B/$n.err)"; fi
    done
done
# what -O2 is for: the code it generates has the shapes that make it fast (the sources are small, the checks are on the assembly)
B=build/o2shape; mkdir -p $B
cat > $B/s.c <<'EOS'
int a[100]; char b[100]; int g, h;
int idx(int i) { return a[i]; }
int mul3(int x) { return x * 3; }
int mul100(int x) { return x * 100; }
void cp(char *d, char *s) { while ((*d++ = *s++)) ; }
int sumg(int x) { return x - g; }
static int sq(int x) { return x * x + 1; }
int use_sq(int y) { return sq(y) + sq(3); }
int hoist(int n, int k) { int s = 0, i; for (i = 0; i < n; i++) s += k * 9 + g; return s; }
EOS
bin/ysd-cc -O2 -S -I lib/include $B/s.c -o $B/s2.s && bin/ysd-cc -O1 -S -I lib/include $B/s.c -o $B/s1.s
fn() { awk -v f="^$1:" '$0 ~ f {p=1; next} p && /^\t\.(text|comm|data)/ {exit} p' $2; }
fn _idx $B/s2.s | grep -q '\[r[0-9]*+_a\]' && ok "-O2: a[i] is one access [Rindex+_a]" || bad "-O2 a[i]" "$(fn _idx $B/s2.s)"
! fn _mul3 $B/s2.s | grep -q 'mul ' && fn _mul3 $B/s2.s | grep -q 'shl' && ok "-O2: x*3 is a shift and a subtract, no MUL" || bad "-O2 x*3" "$(fn _mul3 $B/s2.s)"
! fn _mul100 $B/s2.s | grep -q 'mul ' && ok "-O2: x*100 has no MUL" || bad "-O2 x*100" "$(fn _mul100 $B/s2.s)"
fn _cp $B/s2.s | grep -q '\]+' && ok "-O2: *d++ = *s++ uses the post-increment mode" || bad "-O2 post-increment" "$(fn _cp $B/s2.s)"
fn _sumg $B/s2.s | grep -q 'sub r[0-9]*,\[_g\]' && ok "-O2: a global as the right operand is a memory operand (sub r,[_g])" || bad "-O2 memory operand" "$(fn _sumg $B/s2.s)"
! grep -q '^_sq:' $B/s2.s && ! fn _use_sq $B/s2.s | grep -q 'call' && ok "-O2: the small static function is inlined and not emitted" || bad "-O2 inline" "$(fn _use_sq $B/s2.s)"
printf 'static int f(int a) { return a + 1; }\nstatic int (*volatile p)(int) = f;\nint main(void) { return p(2); }\n' > $B/sref.c; bin/ysd-cc -O2 -S $B/sref.c -o $B/sref.s && grep -q '^_f:' $B/sref.s && ok "-O2: a static function that only initialised data refers to is emitted" || bad "-O2 static function in initialised data" "$(cat $B/sref.s)"
grep -q '^_sq:' $B/s1.s && ok "-O1: the same function is a real function" || bad "-O1 sq" ""
n=$(fn _hoist $B/s2.s | sed -n '/^\.LF[0-9_]*:/,/blt\|bne\|bgt/p' | grep -c 'mul\|shl #3\|\[_g\]'); [ "$n" = "0" ] && ok "-O2: the invariant k*9 and the load of g are outside the loop" || bad "-O2 loop invariants" "$(fn _hoist $B/s2.s)"
out=$(B=build/mixed; mkdir -p $B; bin/ysd-cc -c -I lib/include tests/mixed/m_main.c -o $B/main.o && bin/ysd-as -o $B/asm.o tests/mixed/m_asm.s && bin/ysd-forth -c -I forth -o $B/forth.o tests/mixed/m_forth.fs && bin/ysd-ld -T os/ld/bare.ld -o $B/mixed $B/main.o $B/asm.o $B/forth.o build/lib/crt0_bare.o build/lib/libbare.a build/lib/libc.a && $SIM $B/mixed.hex 2>&1)
[ "$out" = "asm=42 forth=42 callback=50" ] && ok "mixed C + asm + Forth objects" || bad "mixed-language link" "$out"

out=$(B=build/kc; mkdir -p $B; bin/ysd-cc -c -O1 tests/kc/kc.c -o $B/kc.o && bin/ysd-ld -T tests/kc/kc.ld -o $B/kc -m $B/kc.map $B/kc.o && $SIM -c 30000000 $B/kc.hex 2>&1)
[ "$out" = "PASS" ] && ok "freestanding kernel written only in C (MMU, user mode, traps, IRQ preemption, faults)" || bad "C-only kernel" "$out"
echo "== power-on state independence (-I: RAM, registers and page maps start non-zero)"
for pat in A5 5A FF; do
    out=$($SIM -I $pat -R 600000 -c 9000000 -i build/q.txt build/isa_test.hex 2>&1); [ "$out" = "PASS" ] && ok "isa_test with -I $pat" || bad "isa_test -I $pat" "$out"
    out=$($SIM -I $pat -c 30000000 build/kc/kc.hex 2>&1); [ "$out" = "PASS" ] && ok "C-only kernel with -I $pat" || bad "kc -I $pat" "$out"
    out=$($SIM -I $pat -c 200000000 build/o1/t_struct.hex 2>&1); [ "$out" = "PASS" ] && ok "t_struct with -I $pat" || bad "t_struct -I $pat" "$out"
done
echo "== Dhrystone 2.1 (bare metal)"
make -s build/dhrystone.hex >/dev/null 2>&1
out=$($SIM -c 300000000 build/dhrystone.hex 2>&1); rc=$?
if [ $rc -eq 0 ] && echo "$out" | grep -q "Dhrystones per Second"; then ok "dhrystone: results validated"; echo "$out" | grep -E "Dhrystones per Second|DMIPS" | sed 's/^/        /'; else bad "dhrystone" "$out"; fi
out=$(bin/ysd-sim -c 300000000 build/dhrystone.hex 2>&1 >/dev/null | grep "Dhrystones/second")
echo "$out" | grep -q "Dhrystones/second" && ok "simulator Dhrystone report (YSD8002 SW_START/STOP)" || bad "simulator report" "$out"

echo "== Forth cross compiler"
make -s build/f_hello.hex >/dev/null 2>&1
out=$($SIM build/f_hello.hex 2>&1)
exp="Hello from Forth on YSD9000_poc!
6 7 * = 42 
fib(15) = 610 
squares: 0 1 4 9 16 25 36 49 64 81 
hex ffff = -1 
-1000/7 = -142 rem -6 
100000/7 via um/mod: 14285 5 
depth=0 "
[ "$out" = "$exp" ] && ok "forth: core words, loops, um/mod" || bad "forth hello" "$out"
make -s build/f_leave.hex >/dev/null 2>&1
out=$($SIM build/f_leave.hex 2>&1); [ "$(echo "$out" | head -1)" = "hel" ] && ok "forth: leave" || bad "forth leave" "$out"
mkdir -p build/fopt; ref=; why=
for o in 0 1 2; do
    bin/ysd-forth -O$o -I forth -o build/fopt/opt$o.s tests/forth/opt.fs && bin/ysd-as -I forth -o build/fopt/opt$o.o build/fopt/opt$o.s \
        && make -s build/forth/boot_bare.o build/forth/docol.o && bin/ysd-ld -T os/ld/bare.ld -o build/fopt/opt$o build/forth/boot_bare.o build/forth/docol.o build/fopt/opt$o.o || why="$why build-O$o"
    out=$($SIM build/fopt/opt$o.hex 2>&1); [ $o = 0 ] && ref=$out
    [ "$out" = "$ref" ] || why="$why O$o-differs"
done
echo "$ref" | grep -q '^depth=0' || why="$why depth"
[ "$(echo "$ref" | head -1)" = "1007 993 993 3 3 60000 -19 -6 " ] || why="$why O0-values"
for w in $(sed -n 's/^CODE \((~[^ ]*\) .*/\1/p' forth/prims.fs | sed 's/(/_lp/;s/~/_7e/;s/)/_rp/;s/+/_pl/g;s/@/_at/;s/!/_st/;s/=/_eq/;s/\*/_ml/'); do
    grep -q "\.word w_$w," build/fopt/opt1.s || grep -q "\.word w_$w\$" build/fopt/opt1.s || why="$why unused:$w"; done
grep -q '_7e' build/fopt/opt0.s && grep '\.word w_.*_7e' build/fopt/opt0.s | grep -q . && why="$why O0-combines"
[ -z "$why" ] && ok "forth: the optimiser (-O0, -O1, -O2 give the same results; every combined word is used)" || bad "forth optimiser:$why" "$ref
$out"

echo "== SORA microkernel (Forth) + user mode C/Forth programs"
make -s build/os/kernel.hex build/rom.bin >/dev/null 2>build/make.err || { bad "OS build" "$(cat build/make.err)"; }
# ysd-mkromfs: an archive that does not fit is an error (program ROM: 256 KB; -b 0x30: RAM up to 0xAFFFF, 512 KB)
mkdir -p build/romchk
python3 -c "for n in (0xF000, 0xE000): open('build/romchk/t%X.yxe' % n, 'wb').write(b'YX' + bytes(4) + n.to_bytes(2, 'little') + bytes(8) + bytes(n))"
F=build/romchk/tF000.yxe; E=build/romchk/tE000.yxe; rm -f build/romchk/*.bin
bin/ysd-mkromfs -o build/romchk/fit.bin a=$F b=$F c=$F d=$E 2>/dev/null && [ "$(wc -c < build/romchk/fit.bin)" = "262144" ] && ok "mkromfs: a 256 KB program ROM fits" || bad "mkromfs exact fit" ""
out=$(bin/ysd-mkromfs -o build/romchk/over.bin a=$F b=$F c=$F d=$F 2>&1); [ $? -ne 0 ] && [ ! -e build/romchk/over.bin ] && echo "$out" | grep -q 'too large' && ok "mkromfs: over 256 KB is an error" || bad "mkromfs overflow" "$out"
bin/ysd-mkromfs -b 0x30 -o build/romchk/ram.bin a=$F b=$F c=$F d=$F 2>/dev/null && ok "mkromfs -b 0x30: a RAM archive may be larger than 256 KB" || bad "mkromfs RAM archive" ""
out=$(bin/ysd-mkromfs -b 0x90 -o build/romchk/ramover.bin a=$F b=$F 2>&1); [ $? -ne 0 ] && ok "mkromfs -b 0x90: past the end of RAM is an error" || bad "mkromfs RAM overflow" "$out"
cat > build/os_in.txt <<'EOT'
1 2 + .
: sq dup * ;
5 sq .
: fact dup 1 > if dup 1- recurse * then ;
7 fact .
progs
run hello
run sieve
run ipcdrv
shutdown
EOT
out=$(bin/ysd-sim -q -F -R 700000 -P 20000 -L 0xB0000:build/rom.bin -i build/os_in.txt -c 1500000000 build/os/kernel.hex 2>&1)
chk() { echo "$out" | grep -q "$2" && ok "os: $1" || bad "os: $1" "$out"; }
chk "boot banner: logo, version, mode, memory, server status" "SORA microkernel 0\.[0-9]*\.[0-9]*"
chk "boot banner: memory line" "memory    : 704 KB RAM, [0-9]* KB free"
chk "boot banner: server status lines" "\[ ok \] file system server (YFS)"
chk "kernel boots, shell runs Forth" "3  ok"
chk "user-defined words (compile in user mode)" "25  ok"
chk "recursion in resident compiler" "5040  ok"
chk "ROMFS program list" "3 hello"
chk "C program in user mode via console server IPC" "Hello from a C program in user mode"
chk "C program: malloc/sbrk + compute (sieve)" "sieve: 1899 primes"
chk "IPC stress (server + 2 clients, preemption)" "SRV: done after 301 requests"

for pat in A5 5A; do
    outf=$(bin/ysd-sim -q -I $pat -F -R 700000 -P 20000 -L 0xB0000:build/rom.bin -i build/os_in.txt -c 1500000000 build/os/kernel.hex 2>&1)
    echo "$outf" | grep -q "SRV: done after 301 requests" && echo "$outf" | grep -q "sieve: 1899 primes" && ok "os: boots and runs with -I $pat" || bad "os -I $pat" "$outf"
done

echo "== YSD8003 storage controller and SD boot (DOS mode / ROMFS fallback)"
B=build/sd; mkdir -p $B
bin/ysd-mkdisk -o $B/pat8.img -p 8 && bin/ysd-mkdisk -o $B/zero.img -z 64
make -s build/t_sd.hex >/dev/null 2>&1
out=$(bin/ysd-sim -q -S $B/pat8.img build/t_sd.hex 2>&1); [ "$out" = "PASS" ] && ok "YSD8003 with a card: reads, BUSY latch, wait-state, errors, IRQ pulse" || bad "t_sd with card" "$out"
out=$(bin/ysd-sim -q -I A5 -S $B/pat8.img build/t_sd.hex 2>&1); [ "$out" = "PASS" ] && ok "YSD8003 with a card, -I A5" || bad "t_sd -I A5" "$out"
# peripheral conformance (docs/PERIPHERALS.md, "仕様との適合確認"): the same programs run on the simulator here and on the RTL below
make build/p8001.hex build/p8002.hex build/p8003.hex build/p8004.hex build/p8007.hex build/p8007r.hex build/p8007d.hex build/p8007s.hex build/p8007i.hex build/p8008.hex build/p8008b.hex build/p8008c.hex build/p8008d.hex build/p8008e.hex build/p8008f.hex build/p8008l.hex build/p8008w.hex build/p8008n.hex build/p8008r.hex build/p8008v.hex build/p8f00.hex >/dev/null 2>&1
printf 'ABCDEFGHIJKLMNOPQRST' > $B/in20.txt
out=$(bin/ysd-sim -q -R 20000 -i $B/in20.txt build/p8001.hex 2>&1); echo "$out" | grep -q "^p8001: PASS" && ok "conformance YSD8001 (sim): reset state, FIFOs, W2C pop, last value, interrupt levels" || bad "p8001 (sim)" "$out"
out=$(bin/ysd-sim -q build/p8002.hex 2>&1); echo "$out" | grep -q "^p8002: PASS" && ok "conformance YSD8002 (sim): TCR, PERIOD, CYCLE latch, SW_*, AND enable, ACK" || bad "p8002 (sim)" "$out"
out=$(bin/ysd-sim -q -S $B/pat8.img build/p8003.hex 2>&1); echo "$out" | grep -q "^p8003: PASS" && ok "conformance YSD8003 (sim): registers, BUF_PTR, BUSY latch, STAT, IRQ pulse" || bad "p8003 (sim)" "$out"
out=$(bin/ysd-sim -q build/p8004.hex 2>&1); echo "$out" | grep -q "^p8004: PASS" && ok "conformance YSD8004 (sim): reset, W2C, mask at latch, upper bytes, IRQ1" || bad "p8004 (sim)" "$out"
out=$(bin/ysd-sim -q build/p8007.hex 2>&1); echo "$out" | grep -q "^p8007: PASS" && ok "conformance YSD8007 NPU (sim): ID, memory window, GEMV (rounding, saturation, ReLU, bias, OUT32), ARGMAX, RELU, timing, errors, BUSY, ABORT" || bad "p8007 (sim)" "$out"
out=$(bin/ysd-sim -q build/p8007d.hex 2>&1); echo "$out" | grep -q "^p8007d: PASS" && ok "conformance YSD8007 NPU DMA (sim): DMA_IN / DMA_OUT (alignment, lengths, neighbours untouched, a GEMV fed by DMA, BUSY, the checks, the CPU using the RAM meanwhile)" || bad "p8007d (sim)" "$out"
out=$(bin/ysd-sim -q -c 200000000 build/p8007s.hex 2>&1); echo "$out" | grep -q "^p8007s: PASS" && ok "conformance YSD8007 NPU DMA_IN stream (sim): random transfers, the top of the RAM, ABORT then a new transfer, commands in a row, the CPU using the RAM meanwhile" || bad "p8007s (sim)" "$out"
out=$(bin/ysd-sim -q build/p8008.hex 2>&1); echo "$out" | grep -q "^p8008: PASS" && ok "conformance YSD8008 GPU (sim): ID, window, CLS, PIXEL, LINE (clipping, all octants), FILL, two surfaces, SHOW / FLIP, palette index, BUSY, errors" || bad "p8008 (sim)" "$out"
out=$(bin/ysd-sim -q build/p8007i.hex 2>&1); echo "$out" | grep -q "^p8007i: PASS" && ok "conformance YSD8007 NPU GEMV16 (sim): INT16 elements, Q15, rounding, ReLU, saturation, bias, OUT32, the masked tail, CYCLES, errors; random 48 bit sums ($(echo "$out" | grep "^p8007i hash"))" || bad "p8007i (sim)" "$out"
out=$(bin/ysd-sim -q build/p8008b.hex 2>&1); echo "$out" | grep -q "^p8008b: PASS" && ok "conformance YSD8008 GPU stage 2 (sim): HSPAN, BLIT, BLITK (colour key) from a surface and from the RAM, clipping, overlapping copies, errors; random operations ($(echo "$out" | grep "^p8008b hash"))" || bad "p8008b (sim)" "$out"
out=$(bin/ysd-sim -q build/p8008c.hex 2>&1); echo "$out" | grep -q "^p8008c: PASS" && ok "conformance YSD8008 GPU stage 2.5 (sim): BLIT and BLITK, many random operations in a small area (all alignments, overlapping copies on a surface, from the RAM, colour key) ($(echo "$out" | grep "^p8008c hash"))" || bad "p8008c (sim)" "$out"
out=$(bin/ysd-sim -q build/p8008d.hex 2>&1); echo "$out" | grep -q "^p8008d: PASS" && ok "conformance YSD8008 GPU stage 3 (sim): TRI, a filled triangle, compared pixel by pixel with the CPU's own walk of the three edges (clipped, far off the picture, degenerate; $(echo "$out" | grep "^p8008d hash"))" || bad "p8008d (sim)" "$out"
out=$(bin/ysd-sim -q build/p8008e.hex 2>&1); echo "$out" | grep -q "^p8008e: PASS" && ok "conformance YSD8008 GPU stage 3 (sim): TRIA, a triangle with anti-aliased edges (four sub-rows, 16 levels), compared pixel by pixel with the CPU's own computation ($(echo "$out" | grep "^p8008e hash"))" || bad "p8008e (sim)" "$out"
out=$(bin/ysd-sim -q build/p8008f.hex 2>&1); echo "$out" | grep -q "^p8008f: PASS" && ok "conformance YSD8008 GPU stage 4 (sim): the command queue (the order and the values of the waiting commands, full, ABORT, PEEK while busy, the same random commands with and without the queue; $(echo "$out" | grep "^p8008f hash"))" || bad "p8008f (sim)" "$out"
out=$(bin/ysd-sim -q build/p8008l.hex 2>&1); echo "$out" | grep -q "^p8008l: PASS" && ok "conformance YSD8008 GPU stage 5 (sim): LIST, the commands of a list in the RAM (the same result as the registers, the count, the end mark, skipped commands, the surface of a record, the end of the RAM, LIST while busy; $(echo "$out" | grep "^p8008l hash"))" || bad "p8008l (sim)" "$out"
out=$(bin/ysd-sim -q build/p8008w.hex 2>&1); echo "$out" | grep -q "^p8008w: PASS" && ok "YSD8008 GPU window for programs (sim): the registers also at FED40-FED7F (the frame FE, the page SORA maps for F_GPU): ID, FILL, PEEK through the alias" || bad "p8008w (sim)" "$out"
out=$(bin/ysd-sim -q build/p8008n.hex 2>&1); echo "$out" | grep -q "^p8008n: PASS" && ok "conformance YSD8008 GPU LINEA (sim): a line with anti-aliased edges (Wu, 16 levels), compared pixel by pixel with the CPU's own computation, the same picture for both directions ($(echo "$out" | grep "^p8008n hash"))" || bad "p8008n (sim)" "$out"
out=$(bin/ysd-sim -q build/p8007r.hex 2>&1); echo "$out" | grep -q "^p8007r: PASS" && echo "$out" | grep -q " errors 0" && ok "YSD8007 NPU (sim): random data, $(echo "$out" | sed -n 's/.* runs \([0-9]*\) .*/\1/p') GEMV / ARGMAX / RELU runs (sizes, shifts, flags, odd output addresses, garbage in the padding)" || bad "p8007r (sim)" "$out"
out=$(bin/ysd-sim -q build/p8f00.hex 2>&1); echo "$out" | grep -q "^p8f00: PASS" && ok "conformance YSD8F00 RESET (sim): the reset waits for the UART, resets the CPU, the cycle counter and the peripherals, keeps RAM" || bad "p8f00 (sim)" "$out"
# YSD8005 HDMI text display (docs/YSD8005.md): registers and the terminal; the screen is written to a file
make build/p8005.hex >/dev/null 2>&1
bin/ysd-sim -q -screen build/p8005.sim.scr build/p8005.hex >/dev/null 2>&1; rc=$?
python3 - build/p8005.sim.scr <<'PY' && [ $rc = 0 ] && ok "YSD8005 (sim): registers, scroll, ESC sequences, colours, wrap, erase, insert/delete lines, regions, UART copy" || bad "p8005 (sim)" "rc=$rc"
import sys
t = open(sys.argv[1]).read().split('\n')
row = lambda r: ''.join(chr(int(t[r][i:i+4], 16)) for i in range(0, 320, 4)).rstrip()
ok = row(0).startswith('TOP.') and row(2).startswith('TAB:    X       Y') and row(3) == 'BS:aXY' and row(4).startswith('RED GREEN BLUEBG plain') \
    and row(7).startswith('abcdefghijklmnopqrstuvwxyz') and row(8) == 'cdefg' and row(22).startswith('UART TEXT') and row(17) == 'INS' \
    and int(t[25 + 4][0:2], 16) == 0x01 and int(t[25 + 4][8:10], 16) == 0x0A and t[50] == 'cursor 23 0'
sys.exit(0 if ok else 1)
PY
# YSD8005 kanji: the decoder (UTF-8 / EUC-JP / Shift_JIS / raw) and the wide characters
make build/p8005k.hex >/dev/null 2>&1
out=$(bin/ysd-sim -q -kanji fpga/data/kanji.bin -screen build/p8005k.sim.scr build/p8005k.hex 2>&1)
echo "$out" | grep -q "^p8005k: PASS" && python3 tests/periph/kanji_check.py build/p8005k.sim.scr >$B/kcheck.txt 2>&1 && ok "YSD8005 (sim): kanji: UTF-8, EUC-JP, Shift_JIS, raw; boxes, broken sequences, wide characters at the line end, overwriting a half" || bad "p8005k (sim)" "$out $(cat $B/kcheck.txt)"
# YSD8003A (docs/YSD8003A.md): block write, SD_ERRCODE, SD_ID
make build/t_sd8003a.hex build/t_sd8003a_f.hex >/dev/null 2>&1
out=$(bin/ysd-sim -q -sd 8003a -S $B/pat8.img build/t_sd8003a.hex 2>&1); [ "$out" = "PASS" ] && ok "YSD8003A: block write and read back, WRITE_SETUP used up by one EXEC, BUSY latch, errors, IRQ pulse" || bad "t_sd8003a" "$out"
out=$(bin/ysd-sim -q -sd 8003a -I A5 -S $B/pat8.img build/t_sd8003a.hex 2>&1); [ "$out" = "PASS" ] && ok "YSD8003A, -I A5" || bad "t_sd8003a -I A5" "$out"
out=$(bin/ysd-sim -q -sd 8003a -sdro -S $B/pat8.img build/t_sd8003a.hex 2>&1); [ "$out" = "PASS" ] && ok "YSD8003A: write protected card (SD_ID bit1): write -> ERROR code 8, reads work" || bad "t_sd8003a -sdro" "$out"
out=$(bin/ysd-sim -q -S $B/pat8.img build/t_sd8003a.hex 2>&1); [ "$out" = "PASS" ] && ok "YSD8003 (default model): SD_ID and SD_ERRCODE read 0, no write" || bad "t_sd8003a on 8003" "$out"
make build/t_sd8003a_p.hex build/t_sd8003a_sc.hex >/dev/null 2>&1
out=$(bin/ysd-sim -q -sd 8003a -S $B/pat8.img build/t_sd8003a_p.hex 2>&1); [ "$out" = "PASS" ] && ok "YSD8003A: a pended write stays a write when READ_SETUP is written after the EXEC (WRITE_SETUP taken at the EXEC)" || bad "t_sd8003a_p" "$out"
out=$(bin/ysd-sim -q -sd 8003a -sdsc -S $B/pat8.img build/t_sd8003a_sc.hex 2>&1); [ "$out" = "PASS" ] && ok "YSD8003A: a byte addressed SDSC card: INIT error (SD_ERRCODE 1), no write is possible" || bad "t_sd8003a_sc 8003A" "$out"
bin/ysd-mkdisk -o $B/pat2048.img -p 2048
make build/t_sd8003a_c.hex >/dev/null 2>&1
out=$(bin/ysd-sim -q -sd 8003a -S $B/pat2048.img build/t_sd8003a_c.hex 2>&1); [ "$out" = "PASS" ] && ok "YSD8003A: SD_DISK is the card size, a write to LBA >= SD_DISK ends in ERROR code 2 (the last block works)" || bad "t_sd8003a_c" "$out"
out=$(bin/ysd-sim -q -S $B/pat2048.img build/t_sd8003a_c.hex 2>&1); [ "$out" = "PASS" ] && ok "YSD8003: t_sd8003a_c does nothing (no writes)" || bad "t_sd8003a_c on 8003" "$out"
make build/t_sd8003a_w.hex >/dev/null 2>&1
out=$(bin/ysd-sim -q -sd 8003a -S $B/pat8.img build/t_sd8003a_w.hex 2>&1); [ "$out" = "PASS" ] && ok "YSD8003A: the word port SD_DATAW (FCB6): a block read with words = with bytes, BUF_PTR + 2 (also odd, and at the end), a block written with words reads back the same" || bad "t_sd8003a_w (sim)" "$out"
out=$(bin/ysd-sim -q -I A5 -sd 8003a -S $B/pat8.img build/t_sd8003a_w.hex 2>&1); [ "$out" = "PASS" ] && ok "YSD8003A: the word port, -I A5" || bad "t_sd8003a_w -I A5" "$out"
out=$(bin/ysd-sim -q -S $B/pat8.img build/t_sd8003a_w.hex 2>&1); [ "$out" = "PASS" ] && ok "YSD8003: t_sd8003a_w does nothing (no word port: SD_ID bit2 = 0)" || bad "t_sd8003a_w (YSD8003)" "$out"
out=$(bin/ysd-sim -q -sd 8003a -nowp -S $B/pat8.img build/t_sd8003a_w.hex 2>&1); [ "$out" = "PASS" ] && ok "YSD8003A -nowp (the 9K build): t_sd8003a_w does nothing (SD_ID bit2 = 0)" || bad "t_sd8003a_w (-nowp)" "$out"
for c in 5 6 7; do
    out=$(bin/ysd-sim -q -sd 8003a -sdbad 6:$c -S $B/pat8.img build/t_sd8003a_f.hex 2>&1 | tr '\n' ' ')
    want="code=$c clocks=short PASS "; [ $c = 7 ] && want="code=7 clocks=long PASS "
    [ "$out" = "$want" ] && ok "YSD8003A: card fault $c on a write -> ERROR code $c, the card stays usable" || bad "t_sd8003a_f $c" "$out"
done
cp $B/pat8.img $B/w.img
bin/ysd-sim -q -sd 8003a -S $B/w.img build/t_sd8003a.hex >/dev/null 2>&1
cmp -s $B/w.img $B/pat8.img && ok "YSD8003A: without -sdw the image file is not changed" || bad "8003a: image changed without -sdw" ""
bin/ysd-sim -q -sd 8003a -sdw -S $B/w.img build/t_sd8003a.hex >/dev/null 2>&1
[ "$(cmp -l $B/w.img $B/pat8.img | awk '{print int(($1-1)/512)}' | sort -nu | tr '\n' ' ')" = "3 5 6 7 " ] && ok "YSD8003A: -sdw writes the changed sectors (3 5 6 7) to the image file" || bad "8003a: -sdw" ""
make -s build/disk.img >/dev/null 2>build/make.err || bad "disk image build" "$(cat build/make.err)"
cat > $B/in_short.txt <<'EOT'
progs
run hello
shutdown
EOT
mode() { bin/ysd-sim -q -F -R $2 -P 20000 $3 -i $B/in_short.txt -c 3000000000 build/os/kernel.hex 2>&1; }
# DOS mode: the whole OS test script, with NO program ROM loaded (-L): programs come from the SD image in RAM
out=$(bin/ysd-sim -q -F -R 9000000 -P 20000 -S build/disk.img -i build/os_in.txt -c 3000000000 build/os/kernel.hex 2>&1)
dchk() { echo "$out" | grep -q "$2" && ok "dos: $1" || bad "dos: $1" "$out"; }
dchk "boot loader finds the OS on the SD card" "SD card : OS found, loading (DOS mode)"
dchk "kernel reports DOS mode" "boot mode : DOS  (OS and programs loaded from the SD card)"
dchk "shell runs Forth" "3  ok"
dchk "ROMFS program list comes from the SD image" "3 hello"
dchk "C program from SD (no program ROM present)" "Hello from a C program in user mode"
dchk "C program: malloc/sbrk + compute (sieve)" "sieve: 1899 primes"
dchk "IPC stress (server + 2 clients, preemption)" "SRV: done after 301 requests"
for pat in A5 5A; do
    outf=$(bin/ysd-sim -q -I $pat -F -R 9000000 -P 20000 -S build/disk.img -i build/os_in.txt -c 3000000000 build/os/kernel.hex 2>&1)
    echo "$outf" | grep -q "SRV: done after 301 requests" && ok "dos: boots and runs with -I $pat" || bad "dos -I $pat" "$outf"
done
# jwp (the Japanese word processor, from the card: /bin/jwp, the SKK dictionary /skk/skk.dic): type a line, convert かんじ to 漢字, save, read the file back
if [ -f build/jwp/skk_utf8.dic ]; then
    cp build/disk.img $B/jwp.img
    printf '1 2 + .\nrun jwp\nHello SORA\nKanji \r\027/j.txt\r\021cat /j.txt\nshutdown\n' > $B/jwp_in.txt
    outj=$(timeout 1500 bin/ysd-sim -q -F -R 14000000 -P 20000 -sd 8003a -S $B/jwp.img -i $B/jwp_in.txt -c 12000000000 build/os/kernel.hex 2>&1 | tr -d '\r' | sed 's/\x1b\[[0-9;]*[a-zA-Z]//g')
    echo "$outj" | grep -q "^Hello SORA漢字$" && ok "dos: jwp (from the card): editing, SKK conversion with the dictionary on the card (かんじ -> 漢字), saving a file, cat" || bad "dos: jwp" "$(echo "$outj" | tail -c 600)"
fi
# basic (the BASIC of MK09 on SORA, a ROM program): ^C breaks a running program, SAVE / LOAD on the card, a program from /bas
cp build/disk.img $B/basic.img
printf '1 2 + .\nrun basic\n10 GOTO 10\nRUN\n\003PRINT 5\nSAVE "/t.bas"\nNEW\nLOAD "/t.bas"\nLIST\nLOAD "/bas/primes.bas"\nRUN\nBYE\nshutdown\n' > $B/basic_in.txt
outb=$(timeout 900 bin/ysd-sim -q -F -R 14000000 -P 20000 -sd 8003a -S $B/basic.img -i $B/basic_in.txt -c 8000000000 build/os/kernel.hex 2>&1 | tr -d '\r')
echo "$outb" | grep -q "^7000 bytes free" && echo "$outb" | grep -q "?Break in 10" && echo "$outb" | grep -q "^ 5 $" && echo "$outb" | grep -q "^10 GOTO 10$" && echo "$outb" | grep -q " 83  89  97 " && ok "dos: basic (1 page stack, 7000 bytes of program): ^C break, SAVE / LOAD / LIST on the card, /bas/primes.bas" || bad "dos: basic" "$(echo "$outb" | tail -c 700)"
# ROMFS fallbacks (program ROM loaded as usual): no card / blank card / bad header / corrupt kernel / corrupt programs / truncated card
fb() { out=$(bin/ysd-sim -q -F -R 1500000 -P 20000 $2 -L 0xB0000:build/rom.bin -i $B/in_short.txt -c 3000000000 build/os/kernel.hex 2>&1)
       echo "$out" | grep -q "$3" && echo "$out" | grep -q "boot mode : ROMFS" && echo "$out" | grep -q "Hello from a C program in user mode" && ok "romfs fallback: $1" || bad "romfs fallback: $1" "$out"; }
fb "no SD card" "" "SD card : not present, ROMFS mode"
fb "blank card (no OS)" "-S $B/zero.img" "SD card : no OS found, ROMFS mode"
fb "card with data but no OS" "-S $B/pat8.img" "SD card : no OS found, ROMFS mode"
cp build/disk.img $B/badhdr.img;  printf '\377' | dd of=$B/badhdr.img  bs=1 seek=40 conv=notrunc 2>/dev/null
fb "invalid OS header (checksum)" "-S $B/badhdr.img" "SD card : invalid OS header, ROMFS mode"
cp build/disk.img $B/badkern.img; printf '\377\377' | dd of=$B/badkern.img bs=1 seek=$((512+100)) conv=notrunc 2>/dev/null
fb "corrupt kernel image (word-sum)" "-S $B/badkern.img" "SD card : OS image corrupt, ROMFS mode"
cp build/disk.img $B/badprog.img; printf '\377\377' | dd of=$B/badprog.img bs=1 seek=$((512*29+9000)) conv=notrunc 2>/dev/null
fb "corrupt program archive (word-sum)" "-S $B/badprog.img" "SD card : OS image corrupt, ROMFS mode"
head -c $((512*100)) build/disk.img > $B/trunc.img
fb "truncated card (read beyond the end)" "-S $B/trunc.img" "SD card : OS image corrupt, ROMFS mode"

echo "== SD card file system: sdrv + fs servers (YFS), SYS_EXEC from the card"
make -s build/disk.img build/data.img >/dev/null 2>build/make.err || bad "card images build" "$(cat build/make.err)"
cat > $B/fs_in.txt <<'EOT'
ls
ls /bin
cat /etc/motd
run sdhello
run hello
run hello
run sdhello
run /bin/sieve
run fstest
ps
shutdown
EOT
fsrun() { bin/ysd-sim -q -F -P 20000 $1 -i $B/fs_in.txt -c 4000000000 build/os/kernel.hex 2>&1; }
fschk() { echo "$out" | grep -q "$3" && ok "$1: $2" || bad "$1: $2" "$out"; }
for mode in dos romfs; do
    if [ $mode = dos ]; then out=$(fsrun "-R 12000000 -S build/disk.img"); else out=$(fsrun "-R 900000 -L 0xB0000:build/rom.bin -S build/data.img"); fi
    fschk $mode "ls lists the root directory" "^etc  <dir>"
    fschk $mode "ls /bin" "^sdhello "
    fschk $mode "cat a file of the card" "^SORA SD card: hello from /etc/motd"
    fschk $mode "application started from the card" "Hello from an application stored on the SD card"
    fschk $mode "C program from the card by path (sieve)" "sieve: 1899 primes"
    fschk $mode "fstest: stat/read/readdir/exec/validation checks" "fstest: PASS"
    fschk $mode "program from the card runs without privileges" "sdpriv: privileges denied, ok"
    [ "$(echo "$out" | grep -c 'Hello from an application stored on the SD card')" -ge 3 ] && ok "$mode: card programs can be started repeatedly (frames are returned)" || bad "$mode: repeated start" "$out"
done
out=$(fsrun "-R 12000000 -I A5 -S build/disk.img"); fschk dos "file system with -I A5" "fstest: PASS"
# no card / a card without a YFS volume / broken executables
out=$(bin/ysd-sim -q -F -R 900000 -P 20000 -L 0xB0000:build/rom.bin -i $B/fs_in.txt -c 3000000000 build/os/kernel.hex 2>&1)
fschk nocard "ls reports an I/O error" "I/O error (no card?)"
fschk nocard "run of a card program fails cleanly" "no such program"
fschk nocard "ROM programs still run" "Hello from a C program in user mode"
out=$(bin/ysd-sim -q -F -R 900000 -P 20000 -L 0xB0000:build/rom.bin -S $B/pat8.img -i $B/fs_in.txt -c 3000000000 build/os/kernel.hex 2>&1)
fschk noyfs "ls reports no file system" "no YFS file system"
head -c 100 build/uc/sdhello.yxe > $B/trunc.yxe
bin/ysd-mkdisk -o $B/bad.img -a /bin/trunc=$B/trunc.yxe -a /bin/text=tests/sd/motd.txt -a /bin/sdnop=build/uc/sdnop.yxe
printf 'run /bin/trunc\nrun /bin/text\nrun /bin/sdnop\nrun /bin/none\nls /bin\nshutdown\n' > $B/bad_in.txt
out=$(bin/ysd-sim -q -F -R 900000 -P 20000 -L 0xB0000:build/rom.bin -S $B/bad.img -i $B/bad_in.txt -c 3000000000 build/os/kernel.hex 2>&1)
[ "$(echo "$out" | grep -c 'no such program')" = "1" ] && [ "$(echo "$out" | grep -c 'cannot start program')" = "2" ] && echo "$out" | grep -q "^sdnop " && ok "truncated / text executables are rejected by the kernel, a missing one by the process server; the system keeps running" || bad "bad executables" "$out"

echo "== memory-cycle timing (ysd-sim -mem, docs/MEMTIMING.md)"
mkdir -p build/mem
bin/ysd-as -o build/mem/mtime.o tests/mem/mtime.s && bin/ysd-ld -T os/ld/bare.ld -o build/mem/mtime build/mem/mtime.o build/lib/crt0_bare.o
bin/ysd-cc -c -O2 -DRUNS=100 -I lib/include bench/dhrystone.c -o build/mem/d100.o && bin/ysd-ld -T os/ld/bare.ld -o build/mem/d100 build/lib/crt0_bare.o build/mem/d100.o build/lib/libbare.a build/lib/libc.a
bin/ysd-sim -q build/mem/mtime.hex > build/mem/mtime.isa.txt 2>&1
bin/ysd-sim -q -mem fpga/timing/tn9k.tim build/mem/mtime.hex > build/mem/mtime.tn9k.txt 2>&1
python3 - build/mem/mtime.tn9k.txt tests/mem/mtime_rtl.expected build/mem/mtime.isa.txt <<'PY' && ok "ysd-sim -mem fpga/timing/tn9k.tim: the micro benchmark (40 loops: every region and kind of bus cycle, branches, calls, push/pop, multiply, divide, ...) is within 2 clocks of the RTL with the board's PSRAM path" || bad "memory timing: micro benchmark" "$(paste build/mem/mtime.tn9k.txt tests/mem/mtime_rtl.expected | head -50)"
import re, sys
def rd(f):
    d = {}
    for l in open(f):
        m = re.match(r'(\d+) ([0-9A-F]{4})', l)
        if m: d[int(m.group(1))] = int(m.group(2), 16)
    return d
m, r, i = rd(sys.argv[1]), rd(sys.argv[2]), rd(sys.argv[3])
bad = [t for t in r if t not in m or abs(((m[t] - r[t] + 32768) % 65536) - 32768) > 2]            # (the counter has 16 bits)
sys.exit(1 if bad or len(m) != len(r) or i == m else 0)                                           # (and the ISA model, without -mem, gives other numbers)
PY
out=$(bin/ysd-sim -B 59 -mem fpga/timing/tn9k.tim build/mem/d100.hex 2>&1 | grep "^Measured")
echo "$out" | grep -q "^Measured: $(cat tests/mem/dhry100_rtl.expected) clocks" && ok "ysd-sim -mem: 100 runs of Dhrystone take the clocks the RTL takes ($(cat tests/mem/dhry100_rtl.expected))" || bad "memory timing: Dhrystone" "$out"
bin/ysd-sim -q -mem fpga/timing/tn20k.tim build/mem/mtime.hex > build/mem/mtime.tn20k.txt 2>&1
python3 - build/mem/mtime.tn20k.txt tests/mem/mtime_rtl20k.expected <<'PY' && ok "ysd-sim -mem fpga/timing/tn20k.tim: the micro benchmark is within 1% of the RTL with the SDRAM path of the Tang Nano 20K (with the prefetch)" || bad "memory timing 20K: micro benchmark" "$(paste build/mem/mtime.tn20k.txt tests/mem/mtime_rtl20k.expected | head -50)"
import re, sys
def rd(f):
    return {int(m.group(1)): int(m.group(2), 16) for m in (re.match(r'(\d+) ([0-9A-F]{4})', l) for l in open(f)) if m}
m, r = rd(sys.argv[1]), rd(sys.argv[2])
bad = [t for t in r if t not in m or abs(((m[t] - r[t] + 32768) % 65536) - 32768) > max(2, r[t] // 100)]       # (SDRAM: the phase of the refresh)
sys.exit(1 if bad or len(r) != 40 or len(m) != len(r) else 0)
PY
out=$(bin/ysd-sim -B 59 -mem fpga/timing/tn20k.tim build/mem/d100.hex 2>&1 | grep "^Measured")
echo "$out" | grep -q "^Measured: $(cat tests/mem/dhry100_rtl20k.expected) clocks" && ok "ysd-sim -mem tn20k.tim: 100 runs of Dhrystone take the clocks the RTL takes ($(cat tests/mem/dhry100_rtl20k.expected))" || bad "memory timing 20K: Dhrystone" "$out"
out=$(bin/ysd-sim -B 59 build/mem/d100.hex 2>&1 | grep "^Measured")
echo "$out" | grep -q "^Measured: 248423 clocks" && ok "ysd-sim without -mem: the ISA model as before (Dhrystone 100 runs: 248423 clocks; 250523 before -O2 MUL in the destination register; 252316 before the allocator of ysd-cc spilled by cost; 267416 before TSTZ)" || bad "memory timing: ISA model" "$out"
printf 'rom.read = 3\nbogus.key = 1\n' > build/mem/bad.tim
bin/ysd-sim -q -mem build/mem/bad.tim build/mem/mtime.hex >build/mem/bad.out 2>&1; rc=$?
[ $rc = 2 ] && grep -q "unknown parameter 'bogus.key'" build/mem/bad.out && ok "ysd-sim -mem: an unknown parameter is refused" || bad "memory timing: bad file" "rc=$rc $(cat build/mem/bad.out)"

echo "== YFS version 2: writing files and directories (fs server + sdrv BLK_WRITE, YSD8003A in the simulator)"
python3 tests/yfs_check.py build/disk.img >$B/ycheck.txt 2>&1 && ok "mkdisk: the OS disk's YFS volume is consistent (bitmap, extents)" || bad "yfs_check build/disk.img" "$(cat $B/ycheck.txt)"
python3 tests/yfs_check.py build/data.img >$B/ycheck.txt 2>&1 && ok "mkdisk: the data card's YFS volume is consistent" || bad "yfs_check build/data.img" "$(cat $B/ycheck.txt)"
printf 'run /bin/fswtest\nshutdown\n' > $B/fsw_in.txt
wr() { bin/ysd-sim -q -F -P 20000 -i $B/fsw_in.txt -c 8000000000 "$@" build/os/kernel.hex 2>&1; }
out=$(wr -R 12000000 -S build/disk.img)
echo "$out" | grep -q "fswtest: PASS (read only" && ok "yfs: the YSD8003 (no write) refuses every change with FS_EROFS and the volume is readable" || bad "yfs read only (YSD8003)" "$out"
bin/ysd-mkdisk -o $B/v1.img -f 0 -a /etc/motd=tests/sd/motd.txt -a /bin/fswtest=build/uc/fswtest.yxe 2>/dev/null
out=$(wr -R 900000 -L 0xB0000:build/rom.bin -sd 8003a -S $B/v1.img)
echo "$out" | grep -q "fswtest: PASS (read only" && ok "yfs: a version 1 volume (mkdisk -f 0) is read only on a YSD8003A too" || bad "yfs version 1 volume" "$out"
cp build/disk.img $B/yw.img
out=$(wr -R 12000000 -sd 8003a -sdw -S $B/yw.img)
echo "$out" | grep -q "fswtest: PASS ([0-9]* checks" && ok "yfs: fswtest (create, write, append, move/grow, truncate, directories, rename, unlink, full card, free space returned)" || bad "yfs fswtest (dos)" "$out"
printf 'run osbench\r' > $B/osb_in.txt
out=$(bin/ysd-sim -q -F -P 20000 -sd 8003a -i $B/osb_in.txt -R 12000000 -c 400000000 -S build/disk.img build/os/kernel.hex 2>&1 | tr -d "\r")
echo "$out" | grep -q "^osbench: OK" && echo "$out" | grep -q "^proc.run" && ! echo "$out" | grep -qE "ERROR|n/a" && ok "osbench on SORA: all tests ran with the right results" || bad "osbench on SORA" "$out"
printf 'run xcptest\r' > $B/xcp_in.txt
out=$(bin/ysd-sim -q -F -P 20000 -sd 8003a -i $B/xcp_in.txt -R 12000000 -c 900000000 -S build/disk.img build/os/kernel.hex 2>&1 | tr -d "\r")
echo "$out" | grep -q "xcptest: PASS" && ok "SORA: xcptest (GETDATA / PUTDATA: lengths, odd addresses, page borders, errors, untouched heap pages)" || bad "xcptest" "$out"
python3 tests/yfs_check.py $B/yw.img --expect '/keep=kept\n' --expect '/keepdir/a=A' >$B/ycheck.txt 2>&1 && ok "yfs: the image written by fswtest is consistent (bitmap = extents) and has the files that were left" || bad "yfs_check after fswtest" "$(cat $B/ycheck.txt)"
cp build/data.img $B/yw2.img
out=$(wr -R 900000 -L 0xB0000:build/rom.bin -sd 8003a -sdw -S $B/yw2.img)
echo "$out" | grep -q "fswtest: PASS ([0-9]* checks" && ok "yfs: fswtest on the data card (ROMFS mode)" || bad "yfs fswtest (romfs)" "$out"
python3 tests/yfs_check.py $B/yw2.img --expect '/keep=kept\n' >$B/ycheck.txt 2>&1 && ok "yfs: the data card is consistent after fswtest" || bad "yfs_check data card" "$(cat $B/ycheck.txt)"
cp build/disk.img $B/yw3.img
out=$(wr -R 12000000 -I A5 -sd 8003a -sdw -S $B/yw3.img)
echo "$out" | grep -q "fswtest: PASS ([0-9]* checks" && ok "yfs: fswtest with -I A5" || bad "yfs fswtest -I A5" "$out"
# the shell: cd / pwd / mkdir / write / append / cat / cp / mv / rm / rmdir / df, relative paths, a second boot sees the files
cat > $B/ysh_in.txt <<'EOT'
pwd
cd bin
pwd
cd ..
cat etc/motd
cd /nosuch
cd /etc/motd
mkdir work
cd work
write a.txt hello from the SORA shell
append a.txt second line
cat a.txt
mkdir sub
cp a.txt sub
cp a.txt ../b.txt
mv ../b.txt sub/c.txt
ls sub
cd sub/..
pwd
rm sub
rmdir sub
rm sub/a.txt
rm sub/c.txt
ls sub
mkdir keep
write keep/note.txt kept across the restart
write /top.txt a file in the root
run /bin/sdhello
cd /bin
run sdhello
cd /
df
shutdown
EOT
cp build/disk.img $B/ysh.img
out=$(bin/ysd-sim -q -F -P 60000 -sd 8003a -sdw -S $B/ysh.img -i $B/ysh_in.txt -R 12000000 -c 30000000000 build/os/kernel.hex 2>&1 | tr -d "\r")
n=0; for pat in "^sora> pwd" "^/bin$" "^SORA SD card: hello from /etc/motd" "no such file or directory" "not a directory" "^hello from the SORA shell" "^second line" "^a.txt 38" "^c.txt 38" "^/work$" "is a directory (use rmdir)" "directory not empty" "Hello from an application stored on the SD card" "writable YFS v2"; do
    echo "$out" | grep -q "$pat" || { n=$((n+1)); echo "    missing: $pat"; }
done
[ $n = 0 ] && ok "yfs: shell session (relative paths, mkdir, write, append, cp, mv, rm, rmdir, run from the current directory, df)" || bad "yfs shell session" "$(echo "$out" | tail -40)"
python3 tests/yfs_check.py $B/ysh.img --expect '/top.txt=a file in the root\n' --expect '/work/keep/note.txt=kept across the restart\n' --expect '/work/a.txt=hello from the SORA shell\nsecond line\n' >$B/ycheck.txt 2>&1 && ok "yfs: the files written from the shell are on the card and the volume is consistent" || bad "yfs_check after the shell session" "$(cat $B/ycheck.txt)"
printf 'cat /top.txt\ncat /work/keep/note.txt\nls /work\nshutdown\n' > $B/ysh2_in.txt
out=$(bin/ysd-sim -q -F -P 20000 -sd 8003a -S $B/ysh.img -i $B/ysh2_in.txt -R 12000000 -c 8000000000 build/os/kernel.hex 2>&1 | tr -d "\r")
echo "$out" | grep -q "^a file in the root" && echo "$out" | grep -q "^kept across the restart" && echo "$out" | grep -q "^a.txt 38" && ok "yfs: after a restart the files are read back from the card" || bad "yfs restart" "$out"
printf 'mkdir x\nwrite /y.txt z\nrm /etc/motd\ndf\nls /\nshutdown\n' > $B/ysh3_in.txt
out=$(bin/ysd-sim -q -F -P 20000 -sd 8003a -sdro -S build/disk.img -i $B/ysh3_in.txt -R 12000000 -c 8000000000 build/os/kernel.hex 2>&1 | tr -d "\r")
[ "$(echo "$out" | grep -c 'read only (this card cannot be written)')" = "3" ] && echo "$out" | grep -q "read only YFS v2" && ! echo "$out" | grep -q "^y.txt" && ok "yfs: a write protected card: mkdir / write / rm are refused, df says read only" || bad "yfs write protected" "$out"

echo "== UART receive at the 9600 baud line rate (no testbench flow control): the kernel fast path and the RX ring"
printf 'help\nps\n1 2 + .\n: sq dup * ;\n5 sq .\n' > $B/rate1.txt
printf 'run hello\n1 2 + .\n7 8 * .\nrun sieve\nprogs\nshutdown\n' > $B/rate2.txt
{ printf '1 2 + . 3 4 + . 5 6 + . 7 8 + . 9 10 + . 11 12 + . 13 14 + . 15 16 + . 17 18 + . 19 20 + . 21 22 + . 23 24 + . '; printf '25 26 + . 27 28 + . 29 30 + . 31 32 + . 33 34 + . 35 36 + . 37 38 + . 39 40 + . 41 42 + . 43 44 + .\n'; } > $B/rate3.txt
lr() { bin/ysd-sim -R $2 -P 4167 $3 -i $4 -c 1500000000 build/os/kernel.hex 2>&1; }
rchk() { echo "$out" | grep -q "$3" && ok "$1: $2" || bad "$1: $2" "$out"; }
for mode in romfs dos; do
    if [ $mode = romfs ]; then M="-L 0xB0000:build/rom.bin"; R=20000000; else M="-S build/disk.img"; R=30000000; fi
    out=$(lr x $R "$M" $B/rate1.txt)
    rchk $mode "help at line rate" "^commands: ps"
    rchk $mode "ps at line rate" "^tid state prio parent program"
    rchk $mode "Forth definitions at line rate" "25  ok"
    [ "$(echo "$out" | grep -c 'RX overruns')" = 0 ] && ok "$mode: no UART overrun (typed-ahead lines)" || bad "$mode: overrun" "$out"
    out=$(lr x $R "$M" $B/rate3.txt)
    rchk $mode "a 190-character line pasted at line rate" "43 44 + . *\|3 7 11 15"
    [ "$(echo "$out" | grep -c 'RX overruns')" = 0 ] && ok "$mode: no overrun on a long pasted line" || bad "$mode: overrun (long line)" "$out"
    out=$(lr x $R "$M" $B/rate2.txt)
    rchk $mode "input typed ahead while a program starts and runs" "3  ok"
    rchk $mode "second typed-ahead line" "^56  ok"
    rchk $mode "program after typed-ahead input" "sieve: 1899 primes"
    [ "$(echo "$out" | grep -c 'RX overruns')" = 0 ] && ok "$mode: no overrun while programs are loaded" || bad "$mode: overrun (programs)" "$out"
done
out=$(lr x 20000000 "-I A5 -L 0xB0000:build/rom.bin" $B/rate1.txt); rchk romfs "help at line rate with -I A5" "^commands: ps"

echo "== process server (pm): names, policy, wait / exit codes, kill, process list"
cat > $B/pm_in.txt <<'EOT'
run sdexit
run nosuch
run pmtest
ps
shutdown
EOT
for mode in dos romfs; do
    if [ $mode = dos ]; then out=$(bin/ysd-sim -q -F -R 35000000 -P 20000 -S build/disk.img -i $B/pm_in.txt -c 4000000000 build/os/kernel.hex 2>&1)
    else out=$(bin/ysd-sim -q -F -R 900000 -P 20000 -L 0xB0000:build/rom.bin -S build/data.img -i $B/pm_in.txt -c 4000000000 build/os/kernel.hex 2>&1); fi
    echo "$out" | grep -q "pmtest: PASS" && ok "$mode: pmtest (spawn, run, wait, exit codes, kill, list, errors, policy)" || bad "$mode: pmtest" "$out"
    echo "$out" | grep -q "no such program (try: progs, ls /bin)" && ok "$mode: shell run reports an unknown program" || bad "$mode: unknown program" "$out"
    echo "$out" | tr -d "\r" | grep -q "^[0-9]*  [a-z]* *[0-9]*  [0-9]*  pm$" && echo "$out" | tr -d "\r" | grep -q "console$" && ok "$mode: ps lists names and parents from the process server" || bad "$mode: ps rows" "$out"
done

echo "== memory server (mm): demand paging, quotas, statistics"
cat > $B/mm_in.txt <<'EOT'
free
run mmtest
free
shutdown
EOT
for mode in dos romfs; do
    if [ $mode = dos ]; then out=$(bin/ysd-sim -q -F -R 35000000 -P 20000 -S build/disk.img -i $B/mm_in.txt -c 4000000000 build/os/kernel.hex 2>&1)
    else out=$(bin/ysd-sim -q -F -R 900000 -P 20000 -L 0xB0000:build/rom.bin -S build/data.img -i $B/mm_in.txt -c 4000000000 build/os/kernel.hex 2>&1); fi
    echo "$out" | grep -q "mmtest: PASS" && ok "$mode: mmtest (lazy heap, zero fill, quota kill, frames returned, kernel prefault, privileges)" || bad "$mode: mmtest" "$out"
    echo "$out" | tr -d "\r" | grep -q "^memory: 704 KB total, [0-9]* KB free, [0-9]* KB reserved" && echo "$out" | tr -d "\r" | grep -q " mm$" && ok "$mode: free shows the system totals and per-task usage" || bad "$mode: free" "$out"
    echo "$out" | grep -q "\[ ok \] memory server (pager)" && ok "$mode: boot status line for the memory server" || bad "$mode: mm status line" "$out"
done
out=$(bin/ysd-sim -q -I A5 -F -R 35000000 -P 20000 -S build/disk.img -i $B/mm_in.txt -c 4000000000 build/os/kernel.hex 2>&1)
echo "$out" | grep -q "mmtest: PASS" && ok "dos: memory server with -I A5" || bad "dos: mmtest -I A5" "$out"

echo "== shared memory (mm segments): attach, read-only mappings, deferred removal, frames returned"
printf 'run shmtest\nshutdown\n' > $B/shm_in.txt
for mode in dos romfs; do
    if [ $mode = dos ]; then out=$(bin/ysd-sim -q -F -R 35000000 -P 20000 -S build/disk.img -i $B/shm_in.txt -c 4000000000 build/os/kernel.hex 2>&1)
    else out=$(bin/ysd-sim -q -F -R 900000 -P 20000 -L 0xB0000:build/rom.bin -S build/data.img -i $B/shm_in.txt -c 4000000000 build/os/kernel.hex 2>&1); fi
    echo "$out" | grep -q "shmtest: PASS" && ok "$mode: shmtest (two processes share frames, read-only mapping, sbrk limit, removal, no leak, privileges)" || bad "$mode: shmtest" "$out"
done

echo "== ROM program list served by the file system server (/rom): works without a card"
printf 'progs\nls /rom\nrun /rom/hello\nshutdown\n' > $B/rom_in.txt
for mode in dos romfs nocard; do
    case $mode in
      dos) out=$(bin/ysd-sim -q -F -R 35000000 -P 20000 -S build/disk.img -i $B/rom_in.txt -c 4000000000 build/os/kernel.hex 2>&1);;
      romfs) out=$(bin/ysd-sim -q -F -R 900000 -P 20000 -L 0xB0000:build/rom.bin -S build/data.img -i $B/rom_in.txt -c 4000000000 build/os/kernel.hex 2>&1);;
      nocard) out=$(bin/ysd-sim -q -F -R 900000 -P 20000 -L 0xB0000:build/rom.bin -i $B/rom_in.txt -c 4000000000 build/os/kernel.hex 2>&1);;
    esac
    echo "$out" | grep -q "^3 hello" && echo "$out" | grep -q "^12 pm" && ok "$mode: progs lists the archive (ids and names) through /rom" || bad "$mode: progs" "$out"
    echo "$out" | grep -q "^hello [0-9]*" && echo "$out" | grep -q "^shmtest " && ok "$mode: ls /rom" || bad "$mode: ls /rom" "$out"
    echo "$out" | grep -q "Hello from a C program in user mode" && ok "$mode: run /rom/hello (the file system server starts a ROM program)" || bad "$mode: run /rom/hello" "$out"
done

echo "== YSD8001 16-stage FIFOs (design v1.4.1 section 15): RX/TX FIFO, POP on W2C, level interrupt, TX_READY = not full"
B=build/uart; mkdir -p $B
printf 'ABCDEFGHIJKLMNOPQRST' > $B/in20.txt
bin/ysd-cc -c -O1 -I lib/include tests/uart/t_uartfifo.c -o $B/t.o && bin/ysd-ld -T os/ld/bare.ld -o $B/t $B/t.o build/lib/crt0_bare.o build/lib/libbare.a build/lib/libc.a
bin/ysd-sim -q -P 4170 -i $B/in20.txt $B/t.hex > $B/stdout.txt 2> $B/stderr.txt
grep -q "t_uartfifo: PASS" $B/stderr.txt && ok "FIFO register behaviour: 16 entries, order, POP, empty W2C, last value, level IRQ, TX_READY" || bad "FIFO behaviour" "$(cat $B/stderr.txt)"
[ "$(cat $B/stdout.txt)" = "abcdefghijklmnopqZ" ] && ok "TX FIFO: 17 of 40 back-to-back writes are sent (1 in the serializer + 16 queued), the rest dropped; order kept" || bad "TX FIFO stream" "$(cat $B/stdout.txt)"
bin/ysd-sim -P 4170 -i $B/in20.txt $B/t.hex 2>&1 >/dev/null | grep -q "RX overruns.*FIFO was full): 4" && ok "simulator reports the 4 bytes dropped by the full RX FIFO" || bad "FIFO overrun report" "$(bin/ysd-sim -P 4170 -i $B/in20.txt $B/t.hex 2>&1 >/dev/null)"
bin/ysd-sim -q -fifo none -P 4170 -i $B/in20.txt $B/t.hex 2>&1 >/dev/null | grep -q "FAIL" && ok "the same program fails on the single-byte UART (positive control)" || bad "positive control" ""
out=$(bin/ysd-sim -fifo none -R 20000000 -P 4167 -c 60000000 -L 0xB0000:build/rom.bin -i build/sd/rate1.txt build/os/kernel.hex 2>&1)
echo "$out" | grep -q "^commands: ps" && [ "$(echo "$out" | grep -c 'RX overruns')" = 0 ] && ok "OS on the single-byte UART (-fifo none): line-rate input still works (kernel fast path)" || bad "OS with -fifo none" "$out"
echo "== FUZIX on the YSD9000_poc (needs the FUZIX sources: make fuzix-src)"
if [ -f build/fuzix-src/.fetched ] && make fuzix-image >build/fuzix.make.log 2>&1; then
    B=build/fuzix
    fz() { bin/ysd-sim -q -S $B/fuzix.img -i "$1" -R 40000000 -c ${2:-600000000} build/os/kernel.hex 2>&1; }
    printf 'root\necho hello world\ncat /etc/motd\necho test > /tmp/x\ncat /tmp/x\nls /\necho piped | cat\nls /bin | wc\nps\nhalt\n' > $B/t1.txt
    out=$(fz $B/t1.txt)
    echo "$out" | grep -q "^FUZIX version" && echo "$out" | grep -q "Mounting root fs (root_dev=0, ro): OK" && ok "fuzix: kernel boots from the SD card and mounts the RAM-disk root" || bad "fuzix: boot" "$out"
    echo "$out" | grep -q "/ is read-write" && ok "fuzix: init remounts the root read-write" || bad "fuzix: remount" "$out"
    echo "$out" | grep -q "^# hello world" && echo "$out" | grep -q "Welcome to FUZIX" && echo "$out" | grep -q "# test" && ok "fuzix: V7 shell: echo, cat, redirection into the RAM disk" || bad "fuzix: shell" "$out"
    echo "$out" | grep -q "^ *1 *tty1 00:00:0[0-9] /init" && echo "$out" | grep -q "^ *[0-9]* *tty1 00:00:0[0-9] ps" && ok "fuzix: ps shows the process names and sane times (the library proc.h matches the kernel p_tab)" || bad "fuzix: ps" "$out"
    out55=$(bin/ysd-sim -q -I 55 -S $B/fuzix.img -i $B/t1.txt -R 40000000 -c 600000000 build/os/kernel.hex 2>&1)
    echo "$out55" | grep -q "^# hello world" && ! echo "$out55" | grep -q "KERNEL FAULT" && ok "fuzix: boots and runs with the RAM filled with 55 (the board's RAM holds garbage at power-up; udata must be cleared)" || bad "fuzix: RAM fill" "$out55"
    echo "$out" | grep -q "^# piped" && ok "fuzix: pipe between two processes" || bad "fuzix: pipe" "$out"
    printf 'root\nforktest\nhalt\n' > $B/t2.txt
    out=$(fz $B/t2.txt)
    echo "$out" | grep -q "child 1 exited with 10" && echo "$out" | grep -q "child 1 exited with 12" && echo "$out" | grep -q "pipe: through the pipe" && echo "$out" | grep -q "forktest done" && ok "fuzix: fork, wait, exit codes, pipe, malloc" || bad "fuzix: forktest" "$out"
    printf 'root\nsigtest\nhalt\n' > $B/t3.txt
    out=$(fz $B/t3.txt 800000000)
    echo "$out" | grep -q "handler ran, signal 10" && echo "$out" | grep -q "alarm: 14" && echo "$out" | grep -q "child killed, status 9" && ok "fuzix: signal handler, alarm, SIGKILL of a spinning child (pre-emption)" || bad "fuzix: sigtest (handlers)" "$out"
    echo "$out" | grep -q "child faulted, status b" && echo "$out" | grep -q "child divided by zero, status 8" && echo "$out" | grep -q "sigtest done" && ok "fuzix: page fault -> SIGSEGV, divide by zero -> SIGFPE" || bad "fuzix: sigtest (faults)" "$out"
    printf 'root\nsleep 100\n\003echo after-ctrl-c\nhalt\n' > $B/t4.txt
    out=$(fz $B/t4.txt)
    echo "$out" | grep -q "after-ctrl-c" && ok "fuzix: Ctrl-C interrupts a running command" || bad "fuzix: ctrl-c" "$out"
    # login: getty asks for the name, login checks /etc/passwd (a wrong name is refused, a user with an empty password logs in as himself, ^D ends the session and init starts getty again)
    printf 'root\recho bob::100:100:bob:/tmp:/bin/sh >> /etc/passwd\r\004nosuchuser\rpw\rbob\rpwd\rps\r\004root\rhalt\r' > $B/t13.txt
    out=$(bin/ysd-sim -q -S $B/fuzix.img -i $B/t13.txt -R 40000000 -c 900000000 build/os/kernel.hex 2>&1 | tr -d "\r")
    [ "$(echo "$out" | grep -c "Welcome to Fuzix$")" -ge 3 ] && echo "$out" | grep -q "Login incorrect" && echo "$out" | grep -q "init: the session ended, restarting" && echo "$out" | grep -q "^\$ /tmp" && echo "$out" | grep -q "^\$ *PID *TTY" && ok "fuzix: getty / login: the issue and the prompt, a wrong name is refused, a user logs in (his home, his prompt), ^D ends the session and getty starts again" || bad "fuzix: login" "$(echo "$out" | tail -30)"
    # the SD card as /dev/hd1 (mounted on /mnt by init): read only on the YSD8003, read/write on the YSD8003A (docs/FUZIX.md)
    printf 'root\rcat /mnt/doc/README\recho x > /mnt/f.txt\rhalt\r' > $B/t5.txt
    out=$(fz $B/t5.txt)
    echo "$out" | grep -q "hd1: SD card, 2M from sector 2048, read only" && echo "$out" | grep -q "init: /mnt is the SD card (read only)" && echo "$out" | grep -q "file system of the SD card" && echo "$out" | grep -q "cannot create" && ok "fuzix: /dev/hd1 on the YSD8003: the SD file system mounts read only, files can be read, not created" || bad "fuzix: sd read only" "$out"
    printf 'root\recho AAAA > /f1\recho BBBB > /f2\rmkdir /d\rcp /etc/motd /d/m\rcat /f1 /f2\rcat /d/m\rhalt\r' > $B/t6.txt
    out=$(fz $B/t6.txt)
    echo "$out" | grep -q "# AAAA" && echo "$out" | grep -q "^BBBB" && echo "$out" | grep -q "# Welcome to FUZIX" && ! echo "$out" | grep -q "cannot\|bad disk inode\|corrupt" && ok "fuzix: several files, a directory and a copy on the RAM disk (kernel bss stays below C000)" || bad "fuzix: file creation" "$out"
    cp $B/fuzix.img $B/w.img
    printf 'root\recho hello > /mnt/f.txt\rmkdir /mnt/d\rcp /mnt/doc/README /mnt/d/r2\rcat /mnt/f.txt\rsync\rhalt\r' > $B/t7.txt
    out=$(bin/ysd-sim -q -sd 8003a -sdw -S $B/w.img -i $B/t7.txt -R 40000000 -c 800000000 build/os/kernel.hex 2>&1)
    echo "$out" | grep -q "init: /mnt is the SD card (read-write)" && echo "$out" | grep -q "# hello" && ok "fuzix: /dev/hd1 on the YSD8003A: files and a directory are created on the card" || bad "fuzix: sd write" "$out"
    printf 'root\rcat /mnt/f.txt\rcat /mnt/d/r2\rhalt\r' > $B/t8.txt
    out=$(bin/ysd-sim -q -sd 8003a -S $B/w.img -i $B/t8.txt -R 40000000 -c 800000000 build/os/kernel.hex 2>&1)
    echo "$out" | tr -d "\r" | grep -q "hello$" && echo "$out" | grep -q "file system of the SD card" && ok "fuzix: the files written to the card are there after a restart (fsck cleans the file system first)" || bad "fuzix: sd read back" "$out"
    cp $B/fuzix.img $B/w2.img
    printf 'root\recho bye > /mnt/s.txt\rshutdown\r' > $B/t10.txt
    # reboot: the system resets itself (YSD8F00 RESET) and boots again; padding lines keep the input going until the second boot is at its prompt
    { printf 'root\nreboot\n'; yes '' | head -n 3000; printf 'root\nls /bin\nhalt\n'; } > $B/t12.txt
    out=$(bin/ysd-sim -q -P 40000 -S $B/fuzix.img -i $B/t12.txt -R 40000000 -c 500000000 build/os/kernel.hex 2>&1 | tr -d "\r")
    [ "$(echo "$out" | grep -c "^FUZIX version")" = "2" ] && echo "$out" | grep -q "Halted\." && ok "fuzix: reboot resets the system, it boots again and works (ls, halt)" || bad "fuzix: reboot" "$(echo "$out" | tail -8)"
    out=$(bin/ysd-sim -q -sd 8003a -sdw -S $B/w2.img -i $B/t10.txt -R 40000000 -c 800000000 build/os/kernel.hex 2>&1)
    echo "$out" | grep -q "Halted\." && ok "fuzix: shutdown (also halt) unmounts the card and stops the machine" || bad "fuzix: shutdown" "$out"
    printf 'root\rcat /mnt/s.txt\rhalt\r' > $B/t11.txt
    out=$(bin/ysd-sim -q -sd 8003a -S $B/w2.img -i $B/t11.txt -R 40000000 -c 800000000 build/os/kernel.hex 2>&1)
    echo "$out" | tr -d "\r" | grep -q "bye$" && ! echo "$out" | grep -q "not cleanly unmounted" && ok "fuzix: after shutdown the card is clean (no fsck) and the file is there" || bad "fuzix: shutdown clean" "$out"
    out=$(bin/ysd-sim -q -sd 8003a -sdro -S $B/w.img -i $B/t5.txt -R 40000000 -c 800000000 build/os/kernel.hex 2>&1)
    echo "$out" | grep -q "init: /mnt is the SD card (read only)" && ok "fuzix: a write protected card is mounted read only" || bad "fuzix: sd write protected" "$out"
    # a card that is not a FUZIX file system (here: the superblock of the FUZIX area is zero) is left alone, even by the writing controller
    cp $B/fuzix.img $B/foreign.img; dd if=/dev/zero of=$B/foreign.img bs=512 seek=2049 count=1 conv=notrunc 2>/dev/null; cp $B/foreign.img $B/foreign0.img
    printf 'root\rls /mnt\rhalt\r' > $B/t9.txt
    out=$(bin/ysd-sim -q -sd 8003a -sdw -S $B/foreign.img -i $B/t9.txt -R 40000000 -c 800000000 build/os/kernel.hex 2>&1)
    echo "$out" | grep -q "init: the SD card has no FUZIX file system (left alone)" && cmp -s $B/foreign.img $B/foreign0.img && ok "fuzix: a card without a FUZIX file system is not fsck-ed or changed by the writing controller" || bad "fuzix: foreign card" "$out"
else
    echo "  SKIP  FUZIX tests (run 'make fuzix-src' first; see docs/FUZIX.md)"
fi
echo "== reboot: the system resets itself (YSD8F00 RESET)"
B=build/reboot; mkdir -p $B
{ printf 'reboot\n'; yes '' | head -n 1500; printf 'ps\nshutdown\n'; } > $B/ymk.txt
out=$(bin/ysd-sim -q -P 40000 -S build/disk.img -i $B/ymk.txt -R 35000000 -c 900000000 build/os/kernel.hex 2>&1 | tr -d "\r")
[ "$(echo "$out" | grep -c "SORA microkernel")" = "2" ] && [ "$(echo "$out" | grep -c "boot ROM")" = "2" ] && ok "sora: the reboot command resets the system, the loader and the kernel start again" || bad "sora: reboot" "$(echo "$out" | tail -6)"
echo "== Pascal programs on SORA, compiled on the PC (docs/PASCAL.md section 8: mk09/dev/pas1, inl, cg built for the PC; build/pas)"
B=build/pas; mkdir -p $B          # (run_par.sh: after the section that makes the card images in build/sd/)
make -s $B/disk.img >/dev/null 2>$B/make.err || bad "pascal: build" "$(cat $B/make.err)"
grep -q "a program in Pascal for SORA" os/user/hip.pas && LC_ALL=C grep -aq "Pascal on SORA" build/disk.img && ok "pascal: the sample /bin/hip is on the SD card image" || bad "pascal: hip on build/disk.img"
# the keys of a terminal: Enter is CR
{ printf 'run hip\nrun t_basic\nrun t_nest\nrun t_proc\nrun t_read\n'; cat tests/pas/t_read.in; printf 'run t_read\n1X\b2 3\nab\n4\n5\n6\n7\nrun t_read\n1 2\n\003run t_read\n\004ps\nshutdown\n'; } | tr '\n' '\r' > $B/in.txt
bin/ysd-sim -q -F -R 12000000 -P 20000 -sd 8003a -S $B/disk.img -i $B/in.txt -c 4000000000 build/os/kernel.hex 2>&1 | tr -d '\r\000' > $B/out.txt
pasrun() { awk -v p="$1" -v k="$2" '/^sora> /{ on = ($0 == "sora> run " p && ++n == k); next } on && $0 != " ok"' $B/out.txt; }      # the output of the k-th "run <program>"
pasrun hip 1 > $B/hip.got
printf 'Pascal on SORA\n   2   3   5   7  11  13  17  19  23  29\n10 primes up to 30\nfib(15) = 610\n' | cmp -s - $B/hip.got && ok "sora: hip, the sample in Pascal, runs from the card" || bad "sora: hip" "$(cat $B/hip.got)"
for t in t_basic t_nest t_proc; do
    pasrun $t 1 > $B/$t.got; cmp -s tests/pas/$t.out $B/$t.got && ok "sora: Pascal $t writes tests/pas/$t.out" || bad "sora: Pascal $t" "$(diff tests/pas/$t.out $B/$t.got)"
done
# t_read: the lines typed are echoed: take them out in their order (each one must be there), the rest is the output
pasrun t_read 1 | awk 'NR == FNR { q[++n] = $0; next } h < n && $0 == q[h + 1] { h++; next } { print } END { if (h != n) print "no echo of: " q[h + 1] }' tests/pas/t_read.in - > $B/t_read.got
cmp -s tests/pas/t_read.out $B/t_read.got && ok "sora: Pascal t_read (input with Enter = CR, echo) writes tests/pas/t_read.out" || bad "sora: Pascal t_read" "$(diff tests/pas/t_read.out $B/t_read.got)"
pasrun t_read 2 | grep -q '^15$' && [ "$(pasrun t_read 3 | tail -1)" != "sum 0" ] && pasrun t_read 3 | grep -q '^3$' && [ "$(pasrun t_read 4 | tail -1)" = "sum 0" ] && [ "$(grep -c ' t_read$' $B/out.txt)" = 4 ] && grep -q "SORA: system halted" $B/out.txt && ok "sora: Pascal line input: backspace, ^C ends the program, ^D is the end of the input" || bad "sora: Pascal line input" "$(tail -40 $B/out.txt)"
make -s $B/t_err1.yxe >$B/err1.txt 2>&1; [ $? -ne 0 ] && grep -q "j is not declared" $B/err1.txt && [ ! -e $B/t_err1.yxe ] && ok "pascal: a program with errors stops make, the messages name them" || bad "pascal: t_err1" "$(cat $B/err1.txt)"

# the compiler on SORA itself (os/user/pc.c, docs/PASC.md): the sources are on the card in /c
PCT="hip t_basic t_nest t_proc t_more"
{ for t in $PCT t_read t_err1; do printf 'run pc\n/c/%s.pas\n' $t; done; for t in $PCT t_read; do printf 'run /c/%s\n' $t; done; cat tests/pas/t_read.in; printf 'run /c/t_err1\nshutdown\n'; } | tr '\n' '\r' > $B/pc.in
bin/ysd-sim -q -F -R 12000000 -P 20000 -sd 8003a -S $B/disk.img -i $B/pc.in -c 4000000000 build/os/kernel.hex 2>&1 | tr -d '\r\000' > $B/pc.txt
pcrun() { awk -v p="sora> run /c/$1" '/^sora> /{ on = ($0 == p); next } on && $0 != " ok"' $B/pc.txt; }
pcrun hip | cmp -s - $B/hip.got && ok "sora: pc compiles hip.pas on SORA, it runs" || bad "sora: pc hip" "$(cat $B/pc.txt | head -40)"
for t in t_basic t_nest t_proc t_more; do
    pcrun $t > $B/pc_$t.got; cmp -s tests/pas/$t.out $B/pc_$t.got && ok "sora: pc $t writes tests/pas/$t.out" || bad "sora: pc $t" "$(diff tests/pas/$t.out $B/pc_$t.got)"
done
pcrun t_read | awk 'NR == FNR { q[++n] = $0; next } h < n && $0 == q[h + 1] { h++; next } { print }' tests/pas/t_read.in - | cmp -s tests/pas/t_read.out - && ok "sora: pc t_read writes tests/pas/t_read.out" || bad "sora: pc t_read" "$(pcrun t_read)"
grep -q "^/c/t_err1.pas:4: error: j is not declared" $B/pc.txt && ! grep -q "^/c/t_err1: " $B/pc.txt && grep -q "SORA: system halted" $B/pc.txt && ok "sora: pc names the errors of t_err1 and writes no program" || bad "sora: pc t_err1" "$(grep -a error $B/pc.txt)"

# as, the assembler on SORA (os/user/as.c, docs/ASM.md): the same bytes as ysd-as + ysd-ld
make -s build/pas/host/as >/dev/null 2>>$B/make.err || bad "as: build" "$(cat $B/make.err)"
for t in hello_sora all; do
    cp tests/asm/$t.s $B/$t.s; build/pas/host/as $B/$t.s >/dev/null && bin/ysd-as -o $B/$t.o tests/asm/$t.s && bin/ysd-ld -T os/ld/user.ld -f yxe -o $B/$t.ref $B/$t.o && cmp -s $B/$t $B/$t.ref && ok "as (on the PC): $t.s is byte for byte what ysd-as and ysd-ld make" || bad "as: $t.s differs from ysd-as"
done
printf 'run as\n/c/hello_sora.s\nrun /c/hello_sora\nrun as\n/c/all.s\nrun as\n/c/err.s\nshutdown\n' | tr '\n' '\r' > $B/as.in
cp $B/disk.img $B/as.img
bin/ysd-sim -q -F -R 12000000 -P 20000 -sd 8003a -sdw -S $B/as.img -i $B/as.in -c 4000000000 build/os/kernel.hex 2>&1 | tr -d '\r\000' > $B/as.txt
grep -q "^Hello from as$" $B/as.txt && ok "sora: as assembles hello_sora.s on SORA, it runs" || bad "sora: as hello" "$(tail -30 $B/as.txt)"
python3 -c "import sys;i=open('$B/as.img','rb').read();r=open('$B/all.ref','rb').read();sys.exit(not all(r[k:k+512] in i for k in range(0,len(r),512)))" && grep -q "^/c/all: " $B/as.txt && ok "sora: all.s assembled on SORA is what ysd-as makes (every instruction and operand form)" || bad "sora: as all.s" "$(tail -30 $B/as.txt)"
grep -q "^/c/err.s:3: error: unknown instruction movx" $B/as.txt && ! grep -q "^/c/err: " $B/as.txt && grep -q "SORA: system halted" $B/as.txt && ok "sora: as names the error of err.s and writes no program" || bad "sora: as err.s" "$(grep -a error $B/as.txt)"

echo "== NPU digit demo (os/user/digits.c: the NPU window F_NPU, weights /data/digits.bin from tools/npu_digits.py)"
B=build/digits; mkdir -p $B
printf 'run /bin/digits\nn\n\nq\nshutdown\n' > $B/in.txt
out=$(bin/ysd-sim -q -F -P 20000 -R 12000000 -sd 8003a -S build/disk.img -i $B/in.txt -c 4000000000 build/os/kernel.hex 2>&1 | tr -d "\r\000" | sed 's/\x1b\[[0-9;]*[a-zA-Z]//g')
echo "$out" | grep -q "CPU も同じ答え" && echo "$out" | grep -q "3569" && echo "$out" | grep -q "digits: bye" && ok "sora: the digit demo runs from the card with the NPU window (F_NPU by its name), the NPU and the CPU give the same answer, the NPU takes 3569 clocks" || bad "sora: digits demo" "$(echo "$out" | tail -12)"
python3 -c "import sys; sys.stdout.write('run /bin/lm\\r' + '2' * 60 + 'q\\rshutdown\\r')" > $B/lm_in.txt
out=$(bin/ysd-sim -q -F -P 400000 -R 12000000 -sd 8003a -S build/disk.img -i $B/lm_in.txt -c 800000000 build/os/kernel.hex 2>&1 | tr -d "\r\000" | sed 's/\x1b\[[0-9;]*[a-zA-Z]//g')
echo "$out" | grep -q "6618" && echo "$out" | grep -q "lm: bye" && [ "$(echo "$out" | grep -ao '学習済み\|新作' | wc -l)" -ge 8 ] && ok "sora: the language model demo (/bin/lm) writes lines, the NPU takes 6618 clocks per character" || bad "sora: lm demo" "$(echo "$out" | tail -12)"
printf 'run /bin/ask\nソラとは何ですか\nNPUはCPUより速いですか\nレジスタ\nお腹が空きました\nq\ncat /data/askq.log\nshutdown\n' > $B/ask_in.txt
out=$(bin/ysd-sim -q -F -P 400000 -R 12000000 -sd 8003a -S build/disk.img -i $B/ask_in.txt -c 1200000000 build/os/kernel.hex 2>&1 | tr -d "\r\000" | sed 's/\x1b\[[0-9;]*[a-zA-Z]//g')
echo "$out" | LC_ALL=C grep -q "16ビットCPUで動く、小さなマイクロカーネルです。" && echo "$out" | LC_ALL=C grep -q "約1000倍速い" && echo "$out" | LC_ALL=C grep -q "もしかして:" && echo "$out" | LC_ALL=C grep -q "わかりません。ソラのことなら" && echo "$out" | LC_ALL=C grep -q "お腹が空きました.U" && echo "$out" | grep -q "ask: bye" && ok "sora: Sora answers questions (/bin/ask: the NPU classifies the question with the weights streamed from RAM frames by DMA, a sentence of /data/ask.bin is the answer, three candidates when not sure, a question out of scope is refused, the questions are logged)" || bad "sora: ask demo" "$(echo "$out" | tail -14)"
printf 'run /bin/seiyuu\n雨宮天さんとは誰ですか\nソラとは何ですか\nq\nrun /bin/ask\n雨宮天さんとは誰ですか\nソラとは何ですか\nq\nshutdown\n' > $B/sei_in.txt
out=$(bin/ysd-sim -q -F -P 400000 -R 12000000 -sd 8003a -S build/disk.img -i $B/sei_in.txt -c 5000000000 build/os/kernel.hex 2>&1 | tr -d "\r\000" | sed 's/\x1b\[[0-9;]*[a-zA-Z]//g')
echo "$out" | LC_ALL=C grep -q "ソラ  : 雨宮天さんは" && echo "$out" | LC_ALL=C grep -q "わかりません。声優(雨宮天、井澤詩織、大原さやか)のことなら" && echo "$out" | LC_ALL=C grep -q "ソラ  : 16ビットCPUで動く" && echo "$out" | LC_ALL=C grep -q "わかりません。ソラのことなら" && [ "$(echo "$out" | grep -c 'ask: bye')" = 2 ] && ok "sora: /bin/seiyuu answers the questions about the voice actors and refuses the project, /bin/ask refuses the voice actors (the same program, two networks)" || bad "sora: seiyuu demo" "$(echo "$out" | tail -14)"
echo "== GPU demo (os/user/cube.c: the GPU window F_GPU: the registers at FED40-FED7F; a turning cube with the wire frame and with faces)"
B=build/cube; mkdir -p $B
printf 'run /bin/cube\nshutdown\n' > $B/in.txt         # (cube reads keys: it takes the shutdown typed ahead, the simulator stops at the cycle limit)
out=$(bin/ysd-sim -q -F -P 20000 -R 12000000 -sd 8003a -S build/disk.img -i $B/in.txt -c 400000000 build/os/kernel.hex 2>&1 | tr -d "\r\000" | sed 's/\x1b\[[0-9;]*[a-zA-Z]//g')
echo "$out" | grep -q "cube: ok" && echo "$out" | grep -q "cube: bye" && ok "sora: the cube demo runs from the card with the GPU window (F_GPU by its name): the wire frame and the faces are drawn through the command queue, double buffered ($(echo "$out" | grep "wire frame [0-9]* frames" | sed 's/cube: //'))" || bad "sora: cube demo" "$out"
echo "== MK09 microkernel on the YSD9000_poc (mk09/, docs/MK09.md)"
if make mk09 >build/mk09.make.log 2>&1; then
    out=$(python3 mk09/tests/mk09_test.py 2>&1)
    echo "$out" | grep -q '^FAIL' && bad "mk09 tests" "$(echo "$out" | grep -A8 '^FAIL' | head -40)" || ok "mk09: $(echo "$out" | tail -1) (boot from SD, servers, FAT16 shell commands, grep, fstest, faults, ^C, background programs & kill mem, Dhrystone)"
    gcc -O1 -o build/sfp_test mk09/tests/sfp_test.c -lm 2>/dev/null && out=$(build/sfp_test | tail -1) && echo "$out" | grep -qi "ok\|pass\|0 bad\|0 fail" && ok "BASIC soft floating point (mk09/apps/basic/sfp.h) against the float of the PC: $out" || bad "sfp_test (host)" "${out:-did not build}"
    out=$(python3 mk09/tests/dev_host_test.py 2>&1)
    echo "$out" | grep -q '^FAIL' && bad "mk09 development tools (host)" "$(echo "$out" | grep -A8 '^FAIL' | head -40)" || ok "mk09 development tools: $(echo "$out" | tail -1) (as, ld, ar of mk09/dev built for the PC write the same objects, archives, images and maps as the cross tools: 46 assembly files, 13 links, errors)"
    out=$(python3 mk09/tests/jwp_test.py 2>&1)
    echo "$out" | grep -q '^FAIL' && bad "jwp tests" "$(echo "$out" | grep -A8 '^FAIL' | head -40)" || ok "mk09 jwp: $(echo "$out" | tail -1) (the Japanese word processor: editing, wrapping, kinsoku, search, SKK conversion; screen checked through a terminal emulator)"
else
    bad "mk09: build" "$(tail -5 build/mk09.make.log)"
fi
echo "== FPGA: the CPU RTL (fpga/rtl) against the C simulator, and the whole SoC booting the OS (Verilator)"
if command -v verilator >/dev/null 2>&1 && make build/fpga/bootrom.mem build/fpga/bootrom_sim.mem >build/fpga.make.log 2>&1 && make -C fpga/sim all soc soc_nh soc_full soc_baud soc_baud_nh soc_ps soc_ps0 soc_sdh4 soc_sd soc_sdf soc_sdh memtest >>build/fpga.make.log 2>&1; then
    for t in isa_test:674 t_arith t_asm t_ctrl t_inline t_long t_misc t_ptr t_regs t_static t_str t_struct t_vararg; do
        n=${t#*:}; [ "$n" = "$t" ] && n=300000; t=${t%%:*}
        make -s build/$t.hex >/dev/null 2>&1             # (a program that is new is not built by anything else)
        r=$(sh fpga/sim/cmp_trace.sh build/$t.hex $n 2>&1)
        echo "$r" | grep -q "traces identical" && ok "fpga: RTL = simulator, instruction trace of $t ($(echo "$r" | sed 's/.*(\([0-9]*\) instr.*/\1/') instructions)" || bad "fpga: trace $t" "$r"
    done
    mkdir -p build/periph
    # the kanji image for the model of the SPI flash (fpga/sim/spiflash_model.v: one hex byte per line), and the kanji test program for the SDRAM screen tests
    python3 -c "open('build/fpga/kanji.hex','w').write(''.join('%02x\\n' % b for b in open('fpga/data/kanji.bin','rb').read()))"
    python3 fpga/scripts/hex2mem.py build/p8005k.hex build/periph/p8005k.mem
    for t in p8001 p8002 p8003 p8004 p8007 p8007r p8007d p8007s p8007i p8008 p8008b p8008c p8008d p8008e p8008f p8008l p8008w p8008n p8008r p8008v p8f00; do python3 fpga/scripts/hex2mem.py build/$t.hex build/periph/$t.mem; done
    rv() { _t=$1; shift; timeout 300 build/fpga/soc_full/Vysd_soc +rom=build/periph/$_t.mem "$@" 2>&1; }
    out=$(rv p8001 -R 2000 -i build/sd/in20.txt); echo "$out" | grep -q "p8001: PASS" && ok "conformance YSD8001 (RTL): same program as the simulator" || bad "p8001 (RTL)" "$out"
    out=$(rv p8002); echo "$out" | grep -q "p8002: PASS" && ok "conformance YSD8002 (RTL)" || bad "p8002 (RTL)" "$out"
    out=$(rv p8003 -S build/sd/pat8.img); echo "$out" | grep -q "p8003: PASS" && ok "conformance YSD8003 (RTL)" || bad "p8003 (RTL)" "$out"
    for t in t_sd8003a_p t_sd8003a_sc; do python3 fpga/scripts/hex2mem.py build/$t.hex build/periph/$t.mem; done
    out=$(rv t_sd8003a_p -S build/sd/pat8.img); echo "$out" | grep -q "^PASS" && echo "$out" | grep -q "1 block writes" && ok "YSD8003A (RTL): a pended write stays a write when READ_SETUP is written after the EXEC" || bad "t_sd8003a_p (RTL)" "$out"
    out=$(rv t_sd8003a_sc -S build/sd/pat8.img -sdsc); echo "$out" | grep -q "^PASS" && echo "$out" | grep -q "sd_fail 1" && ok "YSD8003A (RTL): CMD58 with CCS = 0 (byte addressed SDSC card) fails the initialisation" || bad "t_sd8003a_sc (RTL)" "$out"
    python3 fpga/scripts/hex2mem.py build/t_sd8003a_c.hex build/periph/t_sd8003a_c.mem
    python3 fpga/scripts/hex2mem.py build/t_sd8003a_w.hex build/periph/t_sd8003a_w.mem
    out=$(rv t_sd8003a_w -S build/sd/pat8.img); echo "$out" | grep -q "^PASS" && ok "YSD8003A (RTL): the word port SD_DATAW (two buffer banks): the same checks as the simulator" || bad "t_sd8003a_w (RTL)" "$out"
    for m in 0 1; do
        out=$(rv t_sd8003a_c -S build/sd/pat2048.img -csd $m); echo "$out" | grep -q "^PASS" && ok "YSD8003A (RTL): the card size from the CSD (CMD9) = 2048, a write beyond it ends in code 2 (CSD reserved bits: -csd $m)" || bad "t_sd8003a_c (RTL, -csd $m)" "$out"
    done
    for m in 2 3 4; do
        out=$(rv t_sd8003a_sc -S build/sd/pat2048.img -csd $m); echo "$out" | grep -q "^PASS" && echo "$out" | grep -q "sd_fail 1" && ok "YSD8003A (RTL): a CSD that is not version 2.0 / no R1 / no token (-csd $m) fails the initialisation" || bad "t_sd8003a_sc (RTL, -csd $m)" "$out"
    done
    out=$(rv p8004); echo "$out" | grep -q "p8004: PASS" && ok "conformance YSD8004 (RTL)" || bad "p8004 (RTL)" "$out"
    out=$(rv p8007); echo "$out" | grep -q "p8007: PASS" && ok "conformance YSD8007 NPU (RTL): the same program as the simulator (registers, GEMV, ARGMAX, RELU, clock counts, errors)" || bad "p8007 (RTL)" "$out"
    outsi=$(bin/ysd-sim -q build/p8007i.hex 2>&1 | grep "^p8007i hash"); outri=$(rv p8007i); echo "$outri" | grep -q "p8007i: PASS" && [ "$outsi" = "$(echo "$outri" | grep "^p8007i hash")" ] && ok "conformance YSD8007 NPU GEMV16 (RTL): the same program, the same results and clock counts as the simulator ($outsi)" || bad "p8007i (RTL)" "sim: $outsi / rtl: $outri"
    out=$(rv p8007d); echo "$out" | grep -q "p8007d: PASS" && ok "conformance YSD8007 NPU DMA (RTL): the same program as the simulator (the DMA and the CPU share the RAM port)" || bad "p8007d (RTL)" "$out"
    out=$(rv p8007s); echo "$out" | grep -q "p8007s: PASS" && ok "conformance YSD8007 NPU DMA_IN (RTL, the word by word port): the same program as the simulator" || bad "p8007s (RTL)" "$out"
    outs=$(bin/ysd-sim -q build/p8007r.hex 2>&1 | grep "^p8007r hash"); outr=$(rv p8007r | grep "^p8007r hash")
    [ -n "$outs" ] && [ "$outs" = "$outr" ] && ok "YSD8007 NPU (RTL): random GEMV / ARGMAX / RELU runs give the same results, status and clock counts as the simulator ($outr)" || bad "p8007r (RTL) != sim" "sim: $outs / rtl: $outr"
    # the RAM path of the Tang Nano 20K (sdram_if.v against a model of the SDRAM that checks the protocol): the NPU tests, and the OS from the SD card
    rs() { _t=$1; shift; timeout 600 build/fpga/soc_sd/Vysd_soc +rom=build/periph/$_t.mem -R 2 "$@" 2>&1; }
    out=$(rs p8007); echo "$out" | grep -q "p8007: PASS" && ! echo "$out" | grep -q "SDRAM ERROR" && ok "Tang Nano 20K RAM path (sdram_if + SDRAM model, no protocol error): YSD8007 conformance" || bad "p8007 (SDRAM path)" "$out"
    out=$(rs p8007d); echo "$out" | grep -q "p8007d: PASS" && ! echo "$out" | grep -q "SDRAM ERROR" && ok "Tang Nano 20K RAM path (sdram_if + SDRAM model): YSD8007 DMA" || bad "p8007d (SDRAM path)" "$out"
    out=$(rs p8007r | grep "^p8007r hash"); [ -n "$outs" ] && [ "$out" = "$outr" ] && ok "Tang Nano 20K RAM path: the random NPU runs give the same hash as the simulator" || bad "p8007r (SDRAM path)" "$out"
    # the HDMI screen on the SDRAM path (psram_if + arbiter + sdram_ctl + the kanji loader from a model of the SPI flash): the kanji test program shows the same screen as the simulator
    out=$(timeout 800 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8005k.mem -R 2 -screen build/p8005k.sdh.scr 2>&1); cmp -s build/p8005k.sim.scr build/p8005k.sdh.scr && echo "$out" | grep -q "p8005k: PASS" && ! echo "$out" | grep -q "SDRAM ERROR" && ok "Tang Nano 20K HDMI: the kanji image goes from the flash model through the loader to the SDRAM, the screen (decoder, glyph engine reading the SDRAM) is the same as the simulator's, no protocol error" || bad "p8005k (SDRAM path) screen" "$out"
    out=$(timeout 800 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8007d.mem -R 2 2>&1); echo "$out" | grep -q "p8007d: PASS" && ! echo "$out" | grep -q "SDRAM ERROR" && ok "Tang Nano 20K HDMI: the NPU DMA through the arbiter and sdram_ctl while the screen reads the SDRAM" || bad "p8007d (SDRAM path with the screen)" "$out"
    out=$(timeout 800 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8007d.mem -R 18 2>&1); echo "$out" | grep -q "p8007d: PASS" && ! echo "$out" | grep -q "SDRAM ERROR" && ok "Tang Nano 20K, the 4 MHz clock (SDRAM clock 18 x the CPU clock): the NPU DMA through the arbiter and sdram_ctl" || bad "p8007d (SDRAM path, 4 MHz)" "$out"
    out=$(timeout 1500 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8007s.mem -R 2 2>&1); echo "$out" | grep -q "p8007s: PASS" && ! echo "$out" | grep -q "SDRAM ERROR" && ok "Tang Nano 20K HDMI: the NPU DMA_IN as a stream (psram_if STREAM) while the screen reads the SDRAM" || bad "p8007s (SDRAM path with the screen)" "$out"
    out=$(timeout 1500 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8007s.mem -R 18 2>&1); echo "$out" | grep -q "p8007s: PASS" && ! echo "$out" | grep -q "SDRAM ERROR" && ok "Tang Nano 20K, the 4 MHz clock: the NPU DMA_IN as a stream" || bad "p8007s (SDRAM path, 4 MHz)" "$out"
    out=$(timeout 800 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8005k.mem -R 18 -screen build/p8005k.sdh18.scr 2>&1); cmp -s build/p8005k.sim.scr build/p8005k.sdh18.scr && echo "$out" | grep -q "p8005k: PASS" && ! echo "$out" | grep -q "SDRAM ERROR" && ok "Tang Nano 20K, the 4 MHz clock: the kanji screen on the SDRAM is the same as in the simulator" || bad "p8005k (SDRAM path, 4 MHz)" "$out"
    out=$(timeout 800 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8007r.mem -R 2 2>&1 | grep "^p8007r hash"); [ "$out" = "$outr" ] && ok "Tang Nano 20K HDMI: the random NPU runs give the same hash while the screen reads the SDRAM" || bad "p8007r (SDRAM path with the screen)" "$out"
    out=$(timeout 800 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8007i.mem -R 2 2>&1); echo "$out" | grep -q "p8007i: PASS" && [ "$(echo "$out" | grep "^p8007i hash")" = "$outsi" ] && ! echo "$out" | grep -q "SDRAM ERROR" && ok "Tang Nano 20K HDMI: GEMV16 gives the simulator's hash while the screen reads the SDRAM" || bad "p8007i (SDRAM path with the screen)" "$out"
    outsb=$(bin/ysd-sim -q build/p8008b.hex 2>&1 | grep "^p8008b hash"); out=$(timeout 1500 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8008b.mem -R 2 2>&1); echo "$out" | grep -q "p8008b: PASS" && [ "$(echo "$out" | grep "^p8008b hash")" = "$outsb" ] && ! echo "$out" | grep -q "SDRAM ERROR" && ok "Tang Nano 20K HDMI: the YSD8008 GPU stage 2 (HSPAN, BLIT, BLITK from a surface and from the RAM; overlapping copies; random operations) gives the simulator's hash through the arbiter ($outsb)" || bad "p8008b (SDRAM path with the screen)" "$out sim: $outsb"
    outsc=$(bin/ysd-sim -q build/p8008c.hex 2>&1 | grep "^p8008c hash"); out=$(timeout 1500 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8008c.mem -R 2 2>&1); echo "$out" | grep -q "p8008c: PASS" && [ "$(echo "$out" | grep "^p8008c hash")" = "$outsc" ] && ! echo "$out" | grep -q "SDRAM ERROR" && ok "Tang Nano 20K HDMI: the YSD8008 GPU copies by words (BLIT, BLITK: every alignment, overlapping copies, from the RAM) and gives the simulator's hash, which copies a pixel at a time ($outsc)" || bad "p8008c (SDRAM path with the screen)" "$out sim: $outsc"
    outsd=$(bin/ysd-sim -q build/p8008d.hex 2>&1 | grep "^p8008d hash"); out=$(timeout 1500 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8008d.mem -R 2 2>&1); echo "$out" | grep -q "p8008d: PASS" && [ "$(echo "$out" | grep "^p8008d hash")" = "$outsd" ] && ! echo "$out" | grep -q "SDRAM ERROR" && ok "Tang Nano 20K HDMI: the YSD8008 GPU TRI (the edges of LINE, the rows filled by words; clipped, far off the picture) is the CPU's reference pixel by pixel and gives the simulator's hash ($outsd)" || bad "p8008d (SDRAM path with the screen)" "$out sim: $outsd"
    outse=$(bin/ysd-sim -q build/p8008e.hex 2>&1 | grep "^p8008e hash"); out=$(timeout 1500 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8008e.mem -R 2 2>&1); echo "$out" | grep -q "p8008e: PASS" && [ "$(echo "$out" | grep "^p8008e hash")" = "$outse" ] && ! echo "$out" | grep -q "SDRAM ERROR" && ok "Tang Nano 20K HDMI: the YSD8008 GPU TRIA (anti-aliased edges: pixels by the covered part of four sub-rows, the inside by words) is the CPU's computation pixel by pixel and gives the simulator's hash ($outse)" || bad "p8008e (SDRAM path with the screen)" "$out sim: $outse"
    outsf=$(bin/ysd-sim -q build/p8008f.hex 2>&1 | grep "^p8008f hash"); out=$(timeout 1500 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8008f.mem -R 2 2>&1); echo "$out" | grep -q "p8008f: PASS" && [ "$(echo "$out" | grep "^p8008f hash")" = "$outsf" ] && ! echo "$out" | grep -q "SDRAM ERROR" && ok "Tang Nano 20K HDMI: the YSD8008 GPU command queue (8 waiting commands with the values of the registers; full; ABORT) works and gives the simulator's hash ($outsf)" || bad "p8008f (SDRAM path with the screen)" "$out sim: $outsf"
    outsl=$(bin/ysd-sim -q build/p8008l.hex 2>&1 | grep "^p8008l hash"); out=$(timeout 1500 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8008l.mem -R 2 2>&1); echo "$out" | grep -q "p8008l: PASS" && [ "$(echo "$out" | grep "^p8008l hash")" = "$outsl" ] && ! echo "$out" | grep -q "SDRAM ERROR" && ok "Tang Nano 20K HDMI: the YSD8008 GPU LIST (the engine reads the commands from the RAM; the end of the RAM) works and gives the simulator's hash ($outsl)" || bad "p8008l (SDRAM path with the screen)" "$out sim: $outsl"
    out=$(timeout 1500 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8008w.mem -R 2 2>&1); echo "$out" | grep -q "p8008w: PASS" && ok "Tang Nano 20K HDMI: the YSD8008 registers are also at FED40-FED7F (the frame FE: the page SORA maps for F_GPU): ID, FILL, PEEK through the alias" || bad "p8008w (RTL, the alias)" "$out"
    outsn=$(bin/ysd-sim -q build/p8008n.hex 2>&1 | grep "^p8008n hash"); out=$(timeout 1500 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8008n.mem -R 2 2>&1); echo "$out" | grep -q "p8008n: PASS" && [ "$(echo "$out" | grep "^p8008n hash")" = "$outsn" ] && ! echo "$out" | grep -q "SDRAM ERROR" && ok "Tang Nano 20K HDMI: the YSD8008 GPU LINEA (anti-aliased lines: two pixels for every step of the major axis) is the CPU's computation pixel by pixel and gives the simulator's hash ($outsn)" || bad "p8008n (SDRAM path with the screen)" "$out sim: $outsn"
    out=$(timeout 1500 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8008r.mem -R 2 -screen build/p8008r.scr -tmdsall build/p8008r.tmds 24 2>&1); echo "$out" | grep -q "p8008r: PASS" && out2=$(python3 tests/periph/switch_check.py build/p8008r.tmds 2>&1) && echo "$out2" | grep -q "switch_check: PASS" && ok "Tang Nano 20K HDMI: the switch of the surface (SHOW) and the screen: when FLIP is 0 the new surface is shown from that frame on, so clearing the old one at once leaves every frame whole ($(echo "$out2" | head -1 | sed 's/switch_check: frames //' | tr -s ' ' | sed 's/other //g'))" || bad "p8008r (the switch of the surface)" "$out $out2"; rm -f build/p8008r.tmds
    out=$(timeout 800 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8008.mem -R 2 2>&1); echo "$out" | grep -q "p8008: PASS" && ! echo "$out" | grep -q "SDRAM ERROR" && ok "Tang Nano 20K HDMI: the YSD8008 GPU conformance (the same program as the simulator) through the arbiter and sdram_ctl (wide accesses, no protocol error)" || bad "p8008 (SDRAM path with the screen)" "$out"
    bin/ysd-sim -q -gfx build/p8008v.gfx build/p8008v.hex >/dev/null 2>&1
    out=$(timeout 1500 build/fpga/soc_sdh/Vysd_soc +rom=build/periph/p8008v.mem -R 2 -screen build/p8008v.rtl.scr -tmds build/p8008v.tmds 2>&1); echo "$out" | grep -q "p8008v: PASS" && ! echo "$out" | grep -q "SDRAM ERROR" && out2=$(python3 tests/periph/gfx_check.py build/p8008v.gfx build/p8008v.tmds 2>&1) && echo "$out2" | grep -q "gfx_check: PASS" && ok "Tang Nano 20K HDMI: the picture of the YSD8008 (two surfaces, SHOW at a frame start, palette, clipped lines, partial words) decoded from the TMDS symbols is the simulator's picture, pixel for pixel" || bad "p8008v (picture)" "$out $out2"
    # the board test of the Tang Nano 20K (tn20k_memtest.v: LEDs, UART, SDRAM) on the SDRAM model: it passes, and it finds a wrong DQ line (DQ10 flipped on every read)
    out=$(timeout 300 build/fpga/memtest/Vmemtest_sim -c 3000000 2>&1); n=$(echo "$out" | grep -c "^SDRAM TEST cyc=[0-9A-F]* err=0000 "); echo "$out" | grep -q "protocol errors 0" && echo "$out" | grep -q "seen 3F" && [ "$n" -ge 3 ] && ! echo "$out" | grep "^SDRAM TEST" | grep -qv "err=0000" && ok "Tang Nano 20K board test (SDRAM model): all LEDs lit in turn, $n UART lines, no error over complete cycles, no protocol error" || bad "memtest (clean)" "$out"
    out=$(timeout 300 build/fpga/memtest/Vmemtest_sim -c 3000000 -F 2>&1); echo "$out" | grep -q "^SDRAM TEST cyc=[0-9A-F]* err=[0-9A-F]*[1-9A-F][0-9A-F]* first=000000 exp=A55A got=A15A" && echo "$out" | grep -q "protocol errors 0" && ok "Tang Nano 20K board test (SDRAM model): a wrong DQ line is found and reported (first error, expected / read word)" || bad "memtest (fault)" "$out"
    # the NPU tests as kernels for the UART boot / the SD card (fpga/hwtest/npu.sh): the images boot through the real loader on the RTL with the SDRAM model
    sh fpga/hwtest/npu.sh --build-only >build/hwtest.log 2>&1; grep -q "simulator: p8007: PASS" build/hwtest.log && grep -q "simulator: p8007r: PASS" build/hwtest.log && ok "NPU board tests (fpga/hwtest/npu.sh): the images p8007 and p8007r boot in the simulator and pass" || bad "npu.sh" "$(cat build/hwtest.log)"
    out=$(timeout 300 build/fpga/soc_sdf/Vysd_soc -S build/hwtest/p8007.img -R 2 -b 60 -c 20000000 2>&1); echo "$out" | grep -q "^p8007: PASS" && ok "NPU board test p8007 as a kernel image: boots through the boot loader on the RTL (SDRAM model) and passes" || bad "p8007.img (RTL)" "$out"
    out=$(timeout 600 build/fpga/soc_sdf/Vysd_soc -S build/hwtest/p8007r.img -R 2 -b 60 -c 80000000 2>&1 | grep "^p8007r hash"); [ "$out" = "$outr" ] && ok "NPU board test p8007r as a kernel image: the same hash on the RTL as in the simulator ($out)" || bad "p8007r.img (RTL)" "$out"
    out=$(timeout 900 build/fpga/soc_sdf/Vysd_soc -S build/disk.img -R 2 -b 60 -c 100000000 2>&1)
    echo "$out" | grep -q "^sora> " && echo "$out" | grep -q "704 KB RAM" && ! echo "$out" | grep -q "SDRAM ERROR" && ok "Tang Nano 20K RAM path: SORA boots from the SD card image to the shell with its RAM in the SDRAM model (all of the 512 KB, refresh, no protocol error)" || bad "SDRAM path boot" "$(echo "$out" | tail -5)"
    out=$(rv p8f00); echo "$out" | grep -q "p8f00: PASS" && ok "conformance YSD8F00 RESET (RTL)" || bad "p8f00 (RTL)" "$out"
    make build/p8005.hex >/dev/null 2>&1; python3 fpga/scripts/hex2mem.py build/p8005.hex build/periph/p8005.mem
    out=$(rv p8005 -screen build/p8005.rtl.scr -tmds build/p8005.tmds); cmp -s build/p8005.sim.scr build/p8005.rtl.scr && ok "YSD8005 (RTL): the screen (characters, attributes, cursor) is the same as the simulator's" || bad "p8005 (RTL) screen" "$out"
    out=$(rv p8005k -K fpga/data/kanji.bin -screen build/p8005k.rtl.scr -tmds build/p8005k.tmds); cmp -s build/p8005k.sim.scr build/p8005k.rtl.scr && ok "YSD8005 (RTL): the screen with kanji (decoder, wide characters) is the same as the simulator's" || bad "p8005k (RTL) screen" "$out"
    out=$(python3 tests/periph/hdmi_check.py build/p8005k.rtl.scr build/p8005k.tmds fpga/rtl/ysd8005_font.hex fpga/data/kanji.bin 2>&1); echo "$out" | grep -q "hdmi_check: PASS" && ok "YSD8005 (RTL): the TMDS symbols show the kanji glyphs of the image (glyph engine, line buffer) in the right cells" || bad "hdmi_check kanji" "$out"
    out=$(python3 tests/periph/hdmi_check.py build/p8005.rtl.scr build/p8005.tmds fpga/rtl/ysd8005_font.hex 2>&1); echo "$out" | grep -q "hdmi_check: PASS" && ok "YSD8005 (RTL): the TMDS symbols decode to the 640x480 picture of the screen, syncs and DC balance right" || bad "hdmi_check" "$out"
    out=$(timeout 600 build/fpga/soc_nh/Vysd_soc -S build/disk.img -c 100000000 2>&1)
    echo "$out" | grep -q "SD card : OS found" && echo "$out" | grep -q "\[ ok \] shell" && echo "$out" | grep -q "^sora> " && echo "$out" | grep -q "os_run 1, sd_fail 0, sd_ok 1" && ok "fpga: SoC (RTL) boots SORA from the SD card image to the shell (LED signals: card ready, OS started)" || bad "fpga: SoC boot" "$out"
    if [ -n "$FPGA_LONG" ]; then
        python3 fpga/scripts/hex2mem.py build/fpga/kernel_fpga_sim.hex build/fpga/bootrom_fpga.mem --fold 2>/dev/null
        python3 fpga/scripts/uartboot.py build/disk.img --make-input build/fpga/uartimg.bin
        out=$(timeout 900 build/fpga/soc_nh/Vysd_soc +rom=build/fpga/bootrom_fpga.mem -i build/fpga/uartimg.bin -A -R 20000000 -c 500000000 2>&1)
        echo "$out" | grep -q "UART boot" && echo "$out" | grep -q "SORA shell" && ok "fpga: UART boot of the SD card image" || bad "fpga: UART boot" "$out"
        # YSD8003A in the RTL (CMD24): MK09 writes files through its DISK server; the card model (-W) keeps them; a second boot reads them
        # (-P 2300: one character per 115200 baud character time; the receiver interrupt of MK09 keeps up with that, not with the 600 clocks of the plain testbench)
        B=build/fpga/mk09; mkdir -p $B; cp mk09/build/mk09.img $B/card.img
        printf 'echo hi >/w.txt\rcp /w.txt /w2.txt\rshutdown\r' > $B/in1.txt; printf 'ls /\rcat /w2.txt\rshutdown\r' > $B/in2.txt
        out=$(timeout 900 build/fpga/soc_nh/Vysd_soc -S $B/card.img -W -P 2300 -i $B/in1.txt -R 150000000 -c 500000000 2>&1)
        echo "$out" | grep -q "exit code 0, [1-9][0-9]* block writes" && ok "fpga: YSD8003A (RTL): MK09 writes files to the card (CMD24, data response, busy)" || bad "fpga: MK09 writes" "$out"
        out=$(timeout 900 build/fpga/soc_nh/Vysd_soc -S $B/card.img -P 2300 -i $B/in2.txt -R 150000000 -c 500000000 2>&1)
        echo "$out" | grep -q "W2.TXT" && echo "$out" | grep -q "^hi" && ok "fpga: YSD8003A (RTL): the files are on the card after a restart" || bad "fpga: MK09 read back" "$out"
        # MK09 at the real character rate (9600 baud at 4 MHz): 16 commands pasted at once.  The receiver interrupt must empty the FIFO
        # while the kernel works (page copies, program loads), and it must not enter the kernel for every character.
        python3 -c "print(('echo abcdefghijklmnopqrstuvwx\\r'*16)+'shutdown\\r',end='')" > $B/in16.txt
        cp mk09/build/mk09.img $B/card16.img
        out=$(timeout 1500 build/fpga/soc_baud_nh/Vysd_soc -l 3 -b 417 -g 0 -S $B/card16.img -i $B/in16.txt -R 110000000 -c 330000000 2>&1)
        n=$(echo "$out" | tr -d "\r" | grep -c "abcdefghijklmnopqrstuvwx")
        [ "$n" -ge 32 ] && echo "$out" | grep -q "exit port" && ok "fpga: MK09 (RTL, 9600 baud): 16 commands pasted at once all run (the receive ring in the kernel)" || bad "fpga: MK09 paste at 9600 baud" "lines with the text: $n of 32 $(echo "$out" | tail -c 300)"
        # the memory test of the boot ROM of the board (fpga/boot/fboot.s, MEMTEST): 3 passes over the 704 KB RAM, 33 ">" and " OK 704K"; a RAM cell with a stuck bit is found (NG @address)
        out=$(timeout 900 build/fpga/soc/Vysd_soc +rom=build/fpga/bootrom.mem -S build/disk.img -l 3 -c 100000000 -screen $B/mt.scr 2>&1 | tr -d "\r")
        echo "$out" | grep -q "^MEMORY CHECK >>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>> OK 704K$" && echo "$out" | grep -A1 "OK 704K" | tail -1 | grep -q "^$" && echo "$out" | grep -q "SD card : OS found" && ok "fpga: the boot ROM tests the RAM (MEMORY CHECK >>>>... OK 704K, a blank line) and goes on to load the OS" || bad "fpga: memory test" "$out"
        # on the HDMI screen the title is whole, the 33 > are green (colour 2), the rest is white, and nothing is shown twice
        python3 - $B/mt.scr <<'PY' && ok "fpga: the HDMI screen shows the memory check: the > in green, the other characters white, the title and the lines once" || bad "fpga: memory check on the screen" "$(head -c 300 $B/mt.scr)"
import sys
t = open(sys.argv[1]).read().split('\n')
row = lambda r: ''.join(chr(int(t[r][i:i+4], 16)) for i in range(0, 320, 4)).rstrip()
at = lambda r, c: int(t[25 + r][2 * c:2 * c + 2], 16)
r0 = 0 if row(0).startswith('YSD9000_poc') else 1                      # (the screen scrolls by a line when the boot output fills all 25 rows)
ok = row(r0) == 'YSD9000_poc boot ROM 1.2.0 (HDMI)' and row(r0 + 1) == 'MEMORY CHECK >>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>> OK 704K' and row(r0 + 2) == '' and row(r0 + 3).startswith('  SD card')
ok = ok and all(at(r0 + 1, c) == 2 for c in range(13, 46)) and all(at(r0 + 1, c) == 7 for c in list(range(0, 13)) + list(range(46, 54)))
sys.exit(0 if ok else 1)
PY
        out=$(timeout 900 build/fpga/soc_nh/Vysd_soc +rom=build/fpga/bootrom.mem -S build/disk.img -l 3 -X 0x12344 -c 100000000 2>&1 | tr -d "\r")
        echo "$out" | grep -q "^MEMORY CHECK >>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>> NG @12344$" && echo "$out" | grep -q "SD card : OS found" && ok "fpga: the memory test finds a RAM cell with a stuck bit (NG @12344) and the boot goes on" || bad "fpga: memory test (stuck bit)" "$out"
        # the board's PSRAM path in the RTL (fpga/sim soc_ps0: psram_if, arbiter, model of the PSRAM controller, PSRAM clock 18 x CPU clock; the CPU without its prefetch) gives the numbers that ysd-sim -mem is held to
        python3 fpga/scripts/hex2mem.py build/mem/mtime.hex build/mem/mtime.mem && python3 fpga/scripts/hex2mem.py build/mem/d100.hex build/mem/d100.mem
        timeout 900 build/fpga/soc_ps0/Vysd_soc +rom=build/mem/mtime.mem -c 14000000 > build/mem/mtime.rtl.txt 2>/dev/null
        cmp -s build/mem/mtime.rtl.txt tests/mem/mtime_rtl.expected && ok "fpga: soc_ps0 (the RTL with the PSRAM path of the board, no prefetch): the micro benchmark gives the numbers in tests/mem/mtime_rtl.expected" || bad "fpga: soc_ps micro benchmark" "$(diff build/mem/mtime.rtl.txt tests/mem/mtime_rtl.expected | head)"
        out=$(timeout 900 build/fpga/soc_ps0/Vysd_soc +rom=build/mem/d100.mem -c 5000000 2>/dev/null | grep "^Measured")
        echo "$out" | grep -q "^Measured: $(cat tests/mem/dhry100_rtl.expected) clocks" && ok "fpga: soc_ps0: 100 runs of Dhrystone take $(cat tests/mem/dhry100_rtl.expected) clocks" || bad "fpga: soc_ps0 Dhrystone" "$out"
        # the CPU with its prefetch of one word (the board's CPU): the numbers are held (tests/mem/*_pf.expected), and the estimate of ysd-sim (fpga/timing/study/prefetch.tim) is within 5% of the RTL
        timeout 900 build/fpga/soc_ps/Vysd_soc +rom=build/mem/mtime.mem -c 14000000 > build/mem/mtime.rtl_pf.txt 2>/dev/null
        cmp -s build/mem/mtime.rtl_pf.txt tests/mem/mtime_rtl_pf.expected && ok "fpga: soc_ps (the CPU with its prefetch): the micro benchmark gives the numbers in tests/mem/mtime_rtl_pf.expected" || bad "fpga: soc_ps micro benchmark (prefetch)" "$(diff build/mem/mtime.rtl_pf.txt tests/mem/mtime_rtl_pf.expected | head)"
        out=$(timeout 900 build/fpga/soc_ps/Vysd_soc +rom=build/mem/d100.mem -c 5000000 2>/dev/null | grep "^Measured")
        echo "$out" | grep -q "^Measured: $(cat tests/mem/dhry100_rtl_pf.expected) clocks" && ok "fpga: soc_ps: 100 runs of Dhrystone take $(cat tests/mem/dhry100_rtl_pf.expected) clocks with the prefetch" || bad "fpga: soc_ps Dhrystone (prefetch)" "$out"
        out=$(timeout 900 build/fpga/soc_sdh4/Vysd_soc +rom=build/mem/d100.mem -R 18 -c 5000000 2>/dev/null | grep "^Measured")
        echo "$out" | grep -q "^Measured: $(cat tests/mem/dhry100_rtl20k.expected) clocks" && ok "fpga: soc_sdh4 (the Tang Nano 20K at 4 MHz): 100 runs of Dhrystone take $(cat tests/mem/dhry100_rtl20k.expected) clocks" || bad "fpga: soc_sdh4 Dhrystone" "$out"
        est=$(bin/ysd-sim -B 59 -mem fpga/timing/study/prefetch.tim build/mem/d100.hex 2>&1 | sed -n 's/^Measured: \([0-9]*\) clocks.*/\1/p')
        python3 -c "import sys; e=int(sys.argv[1] or 0); r=int(open('tests/mem/dhry100_rtl_pf.expected').read()); sys.exit(0 if e and abs(e-r) <= r*0.05 else 1)" "$est" && ok "ysd-sim -mem study/prefetch.tim: Dhrystone $est clocks, within 5% of the RTL with the prefetch" || bad "prefetch estimate" "estimate $est, RTL $(cat tests/mem/dhry100_rtl_pf.expected)"
        # SORA writes to the card (YFS version 2: sdrv BLK_WRITE, fs server) through the RTL of the YSD8003A (CMD24); the image is checked on the host
        printf 'mkdir /t\nwrite /t/a.txt hello from RTL\ncat /t/a.txt\ndf\nshutdown\n' > $B/yrtl_in.txt
        cp build/disk.img $B/yrtl.img
        out=$(timeout 1500 build/fpga/soc_nh/Vysd_soc -S $B/yrtl.img -W -P 40000 -i $B/yrtl_in.txt -R 60000000 -c 400000000 2>&1 | tr -d "\r")
        echo "$out" | grep -q "^hello from RTL" && echo "$out" | grep -q "writable YFS v2" && echo "$out" | grep -q "exit code 0, [1-9][0-9]* block writes" && python3 tests/yfs_check.py $B/yrtl.img --expect '/t/a.txt=hello from RTL\n' >$B/ycheck.txt 2>&1 && ok "fpga: SORA writes a file to the card through the RTL (mkdir, write, cat, df); the image is consistent" || bad "fpga: SORA writes (RTL)" "$out $(cat $B/ycheck.txt)"
        cp mk09/build/mk09.img $B/card2.img; printf 'echo hi >/w.txt\rls /\rshutdown\r' > $B/in3.txt
        out=$(timeout 900 build/fpga/soc_nh/Vysd_soc -S $B/card2.img -W -bad 2113 -P 2300 -i $B/in3.txt -R 60000000 -c 400000000 2>&1)
        echo "$out" | grep -q "error 14" && ! echo "$out" | grep -q "W.TXT" && ok "fpga: YSD8003A (RTL): a write the card rejects (CRC error response) ends in ERROR, nothing is created" || bad "fpga: MK09 rejected write" "$out"
    fi
else
    echo "  SKIP  FPGA tests (verilator not found, or the models do not build: see build/fpga.make.log)"
fi
echo
echo "passed: $pass   failed: $fail"
[ $fail -eq 0 ] || { echo "FAILED:$failed"; exit 1; }
exit 0
