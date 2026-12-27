#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# YSD9000_poc  tools/mkpasrt.py   Version : 0.1.0   Date : 2026-12-26
# History :  0.1.0  2026-12-26  Initial release.
"""Make /lib/pasrt.bin (the run time of the Pascal compiler pc, docs/PASC.md) from the YXE file and the map that ysd-ld wrote.
    mkpasrt.py run.yxe run.map pasrt.bin
Format (16 bit words, little endian): 'PR', version, n, entry, text size, data file size, data memory size, offset of the jmp operand of
_mk_main in the text, n addresses (the order of NAMES: the same as the enum R_ of os/user/pc.c), the text, the data."""
import re, struct, sys

VERSION = 1
NAMES = ('_pr_ws _pr_wc _pr_wb _pr_wl _pr_wi _pr_nl _pr_abs _pr_absl _pr_halt _pr_eof _pr_eoln _pr_rc _pr_rl _pr_ri _pr_rnl '
         '_pr_new _pr_dispose ___mulsi3 ___divsi3 ___modsi3').split()


def main(yxe, mapf, out):
    img = open(yxe, 'rb').read()
    magic, entry, tvma, tsize, dvma, dfile, dmem, stack = struct.unpack('<8H', img[:16])
    assert magic == 0x5859 and tvma == 0x1000 and dvma == 0xA000
    sym = {}
    for line in open(mapf):
        m = re.match(r'([0-9A-F]{4}) \w (\S+)$', line.strip())
        if m:
            sym[m.group(2)] = int(m.group(1), 16)
    tsize += tsize & 1
    head = struct.pack('<8H', 0x5250, VERSION, len(NAMES), entry, tsize, dfile, dmem, sym['_mk_main'] + 2 - tvma)
    head += struct.pack('<%dH' % len(NAMES), *(sym[n] for n in NAMES))
    text = img[16:16 + tsize].ljust(tsize, b'\0')
    data = img[len(img) - dfile:] if dfile else b''
    open(out, 'wb').write(head + text + data)


if __name__ == '__main__':
    main(*sys.argv[1:])
