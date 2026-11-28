#!/bin/sh
# ============================================================
# YSD9000_poc  fpga/hwtest/npu.sh
# Version : 0.1.0
# Date    : 2026-11-28
# History :
#   0.1.0  2026-11-28  Initial release.
# ============================================================
# The YSD8007 NPU tests (tests/periph/p8007.c: registers, GEMV / ARGMAX / RELU, clock counts, errors; p8007r.c: 468 random runs, expected line
# "p8007r hash 23781 runs 468 errors 0") as "kernels" for the boot loader, like bramtest.s: they are linked with os/ld/kernel.ld and fpga/hwtest/hwstart.s into
# an image (build/hwtest/p8007.img, p8007r.img) that is booted over the UART (the SD card must be out of the slot) or copied to the start of an SD card:
#   sh fpga/hwtest/npu.sh --build-only      build the images and run them in the simulator
#   sh fpga/hwtest/npu.sh                   ... and run them on the board over the UART (YSD_PORT, YSD_RESET: see runimg.py)
#   dd if=build/hwtest/p8007.img of=/dev/sdX bs=512 conv=fsync     (an SD card whose contents you do not need: the boot loader finds the image and runs the test)
# The answer is "p8007: PASS" and the p8007r line; the CPU stops (LED5) when the test is over.
set -e
cd "$(dirname "$0")/../.."
D=build/hwtest
mkdir -p $D
make -s build/os/kernel.hex build/lib/libc.a >/dev/null
bin/ysd-as -o $D/hwstart.o fpga/hwtest/hwstart.s
head -c 512 /dev/zero > $D/tiny.rom
for t in p8007 p8007r p8007d; do
    bin/ysd-cc -c -O2 -I lib/include -I tests/periph tests/periph/$t.c -o $D/$t.o
    bin/ysd-ld -T os/ld/kernel.ld -o $D/$t.k -m $D/$t.map $D/hwstart.o $D/$t.o build/lib/libc.a
    bin/ysd-ld -T os/ld/kernel.ld -f bin -o $D/${t}b $D/hwstart.o $D/$t.o build/lib/libc.a
    bin/ysd-mkdisk -o $D/$t.img -k $D/${t}b.bin -m $D/$t.map -r $D/tiny.rom -b 0x30 >/dev/null
    echo "simulator: $(bin/ysd-sim -q -F -R 3000000 -S $D/$t.img build/os/kernel.hex 2>&1 | grep -E "PASS|FAIL" | tr '\n' ' ')"
done
[ "$1" = "--build-only" ] && exit 0
for t in p8007 p8007r p8007d; do
    echo "== $t on the board"
    python3 fpga/hwtest/runimg.py $D/$t.img 120
done
