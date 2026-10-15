#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  fpga/scripts/hex2mem.py
# Version : 0.1.0
# Date    : 2026-10-12
# History :
#   0.1.0  2026-10-12  Initial release.
# ============================================================
"""hex2mem.py image.hex out.mem [BASE [WORDS]]: take the bytes of an Intel HEX image (20-bit addresses) that lie in
BASE.. (default F0000, 16384 words = the 32 KB boot ROM) and write them as 16-bit little-endian words for $readmemh."""
import sys
def main():
    hexf, out = sys.argv[1], sys.argv[2]
    base = int(sys.argv[3], 16) if len(sys.argv) > 3 else 0xF0000
    words = int(sys.argv[4]) if len(sys.argv) > 4 else 16384
    mem = bytearray(words * 2)
    upper = 0
    for line in open(hexf):
        line = line.strip()
        if not line.startswith(':'):
            continue
        n = int(line[1:3], 16); addr = int(line[3:7], 16); t = int(line[7:9], 16)
        data = bytes.fromhex(line[9:9 + 2 * n])
        if t == 0:
            for i, b in enumerate(data):
                pa = (upper + addr + i) & 0xFFFFF
                if base <= pa < base + len(mem):
                    mem[pa - base] = b
        elif t == 4:
            upper = int(line[9:13], 16) << 16
        elif t == 2:
            upper = int(line[9:13], 16) << 4
        elif t == 1:
            break
    with open(out, 'w') as f:
        for i in range(words):
            f.write('%02X%02X\n' % (mem[2 * i + 1], mem[2 * i]))
main()
