#!/bin/sh
# ============================================================
# YSD9000_poc  fpga/hwtest/gpu.sh
# Version : 0.1.0
# Date    : 2026-11-28
# History :
#   0.1.0  2026-11-28  Initial release.
# ============================================================
# The YSD8008 GPU tests as "kernels" for the boot loader, like npu.sh: p8008 (stage 1: registers, PIXEL / LINE / FILL / CLS / PEEK / POKE, clipping, two surfaces,
# SHOW / FLIP, palette, BUSY, ABORT, errors), p8008b (stage 2: HSPAN / BLIT / BLITK, expected line "p8008b hash 36234 runs 40") and p8008v (draws the picture and
# shows it: look at the HDMI monitor, compare with build/hwtest/p8008v.gfx.png if you have it).  Images: build/hwtest/p8008.img etc.
#   sh fpga/hwtest/gpu.sh --build-only      build the images and run them in the simulator
#   sh fpga/hwtest/gpu.sh                   ... and run them on the board over the UART (YSD_PORT, YSD_RESET: see runimg.py)
# p8008c (stage 2.5: BLIT by words, random operations in a small area; expected line "p8008c hash 42058").
# p8008d (stage 3: TRI, a filled triangle, the pixels whose centre is inside, compared with the CPU's own reference; expected lines "p8008d bad 0", "p8008d tiling 0 of 15" and "p8008d hash 58972").
# p8008e (stage 3: TRIA, anti-aliased triangles, compared with the CPU's own computation; expected lines "p8008e bad 0" and "p8008e hash 13098").
# p8008f (stage 4: the command queue; expected lines "p8008f bad 0" and "p8008f hash 1188").
# p8008n (LINEA, anti-aliased lines, compared with the CPU's own computation; expected lines "p8008n bad 0" and "p8008n hash 40548").
# p8008w (the registers through the alias FED40-FED7F, the window SORA maps for F_GPU: ID, FILL, PEEK; expected line "p8008w alias id 32776 features 511 px 119 17").
# p8008l (stage 5: LIST, the commands of a list in the RAM; expected lines "p8008l bad 0" and "p8008l hash 56050").
# p8008h (TRI and TRIA side by side, one after the other: look at the edges; the frames of 600 large TRIA are printed).
# p8008g (TRI: 600 large triangles, then a picture of coloured triangles on the screen: look at it; the frames are printed).
# p8008s (the picture is shown while 3000 full-screen BLITs load the SDRAM: look at the screen for 30 s; expected "frames 1800").
# The answers are "p8008: PASS", the p8008b line with "p8008b: PASS" and, for p8008v, the picture on the screen; the CPU stops (LED5) when a test is over.
set -e
cd "$(dirname "$0")/../.."
D=build/hwtest
mkdir -p $D
make -s build/os/kernel.hex build/lib/libc.a >/dev/null
bin/ysd-as -o $D/hwstart.o fpga/hwtest/hwstart.s
head -c 512 /dev/zero > $D/tiny.rom
for t in p8008 p8008b p8008c p8008d p8008e p8008f p8008g p8008h p8008l p8008w p8008n p8008s p8008v; do
    bin/ysd-cc -c -O2 -I lib/include -I tests/periph tests/periph/$t.c -o $D/$t.o
    bin/ysd-ld -T os/ld/kernel.ld -o $D/$t.k -m $D/$t.map $D/hwstart.o $D/$t.o build/lib/libc.a
    bin/ysd-ld -T os/ld/kernel.ld -f bin -o $D/${t}b $D/hwstart.o $D/$t.o build/lib/libc.a
    bin/ysd-mkdisk -o $D/$t.img -k $D/${t}b.bin -m $D/$t.map -r $D/tiny.rom -b 0x30 >/dev/null
    echo "simulator: $(bin/ysd-sim -q -F -R 3000000 -S $D/$t.img build/os/kernel.hex 2>&1 | grep -E "PASS|FAIL" | tr '\n' ' ')"
done
[ "$1" = "--build-only" ] && exit 0
for t in p8008 p8008b p8008c p8008d p8008e p8008f p8008g p8008h p8008l p8008w p8008n p8008s p8008v; do
    echo "== $t on the board"
    python3 fpga/hwtest/runimg.py $D/$t.img 120
done
