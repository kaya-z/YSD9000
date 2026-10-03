#!/bin/sh
# ============================================================
# YSD9000_poc  tests/run_tests.sh
# Version : 0.1.0
# Date    : 2026-10-03
# History :
#   0.1.0  2026-10-03  Initial release.
#   0.1.0  2026-10-03  Added overrun, power-on-fill tests; OS input uses -F -R.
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
for t in as ld sim cc forth ar objdump mkromfs; do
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

out=$(B=build/rxo; mkdir -p $B; printf 'AB' > $B/ab.txt; bin/ysd-as -o $B/rx.o tests/asm/rx_overrun.s && bin/ysd-ld -T os/ld/bare.ld -o $B/rx $B/rx.o build/lib/crt0_bare.o && $SIM -P 4167 -i $B/ab.txt $B/rx.hex 2>&1)
[ "$out" = "A" ] && ok "UART RX overrun drops the late character (RTL rx_accept rule)" || bad "UART RX overrun" "$out"
out=$($SIM -F -P 4167 -i build/rxo/ab.txt build/rxo/rx.hex 2>&1)
[ "$out" = "AB" ] && ok "UART RX with testbench flow control (-F) is lossless" || bad "UART RX -F" "$out"
out=$(bin/ysd-sim -P 4167 -i build/rxo/ab.txt build/rxo/rx.hex 2>&1 | grep -c 'RX overruns.*: 1')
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

echo "== YMK microkernel (Forth) + user mode C/Forth programs"
make -s build/os/kernel.hex build/rom.bin >/dev/null 2>build/make.err || { bad "OS build" "$(cat build/make.err)"; }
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
out=$(bin/ysd-sim -q -F -R 700000 -P 20000 -L 0x80000:build/rom.bin -i build/os_in.txt -c 1500000000 build/os/kernel.hex 2>&1)
chk() { echo "$out" | grep -q "$2" && ok "os: $1" || bad "os: $1" "$out"; }
chk "kernel boots, shell runs Forth" "^3  ok"
chk "user-defined words (compile in user mode)" "^25  ok"
chk "recursion in resident compiler" "^5040  ok"
chk "ROMFS program list" "3 hello"
chk "C program in user mode via console server IPC" "Hello from a C program in user mode"
chk "C program: malloc/sbrk + compute (sieve)" "sieve: 1899 primes"
chk "IPC stress (server + 2 clients, preemption)" "SRV: done after 301 requests"

for pat in A5 5A; do
    outf=$(bin/ysd-sim -q -I $pat -F -R 700000 -P 20000 -L 0x80000:build/rom.bin -i build/os_in.txt -c 1500000000 build/os/kernel.hex 2>&1)
    echo "$outf" | grep -q "SRV: done after 301 requests" && echo "$outf" | grep -q "sieve: 1899 primes" && ok "os: boots and runs with -I $pat" || bad "os -I $pat" "$outf"
done
echo
echo "passed: $pass   failed: $fail"
[ $fail -eq 0 ] || { echo "FAILED:$failed"; exit 1; }
exit 0
