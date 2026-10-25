#!/bin/sh
# ============================================================
# YSD9000_poc  fpga/hwtest/run.sh
# Version : 0.1.0
# Date    : 2026-10-25
# History :
#   0.1.0  2026-10-25  Initial release.
# ============================================================
# Run the BRAM test on the board (the SD card must be out of the slot; the board is reset and booted over the UART; the serial port must be free):
#   sh fpga/hwtest/run.sh
set -e
cd "$(dirname "$0")/../.."
D=build/hwtest
mkdir -p $D
bin/ysd-as -o $D/bramtest.o fpga/hwtest/bramtest.s
bin/ysd-ld -T os/ld/kernel.ld -o $D/bramtest -m $D/bramtest.map $D/bramtest.o
bin/ysd-ld -T os/ld/kernel.ld -f bin -o $D/bramtestb $D/bramtest.o
head -c 512 /dev/zero > $D/tiny.rom
bin/ysd-mkdisk -o $D/bramtest.img -k $D/bramtestb.bin -m $D/bramtest.map -r $D/tiny.rom -b 0x30 >/dev/null
python3 fpga/hwtest/runimg.py $D/bramtest.img 30
