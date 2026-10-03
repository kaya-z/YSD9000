#!/bin/sh
# ============================================================
# YSD9000_poc  tests/link/run.sh
# Version : 0.1.0
# Date    : 2026-10-03
# History :
#   0.1.0  2026-10-03  Initial release.
# ============================================================
# separate compilation / archive / COMMON / weak symbol link test.  expected exit code: (20*2+5) + 1000 + 0 + 2 = 1047 & 0xFF
set -e
B=build/linktest; mkdir -p $B
bin/ysd-as -o $B/a.o tests/link/lk_a.s
bin/ysd-as -o $B/b.o tests/link/lk_b.s
bin/ysd-as -o $B/lib.o tests/link/lk_lib.s
bin/ysd-as -o $B/start.o tests/link/lk_start.s
bin/ysd-as -o $B/lib2.o tests/link/lk_lib2.s
bin/ysd-ar rc $B/lib.a $B/lib.o $B/lib2.o
bin/ysd-ld -T os/ld/bare.ld -e _start -o $B/prog -m $B/prog.map $B/start.o $B/a.o $B/b.o $B/lib.a
if grep -q does_not_exist $B/prog.map; then echo "archive member was linked although unused"; exit 1; fi
set +e
bin/ysd-sim -q $B/prog.hex
rc=$?
[ $rc -eq $((1047 & 255)) ] || { echo "link test: exit code $rc, expected $((1047 & 255))"; exit 1; }
echo "link test OK"
