#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mkmx.py - make an MX executable from the output of ysd-ld.

    mkmx.py PROG.bin PROG.map OUT.mx [--stack N]

PROG.bin starts at the load address with the 16 byte header (reserved by lib/crt0app.s); this fills the header in:
'MK' version flags load entry reserved bss stack (16 bit fields big endian, see crt0app.s)."""
import re, struct, sys

binf, mapf, out = sys.argv[1:4]
stack = 1024
if '--stack' in sys.argv:
    stack = int(sys.argv[sys.argv.index('--stack') + 1])
data = bytearray(open(binf, 'rb').read())
bss = 0
entry = None
load = None
for line in open(mapf, encoding='utf-8'):
    m = re.match(r'# section (\S+)\s+vma=([0-9A-Fa-f]+)\s+lma=([0-9A-Fa-f]+)\s+size=(\d+)', line)
    if m:
        if m.group(1) == '.bss':
            bss = int(m.group(4))
        if m.group(1) == '.text':
            load = int(m.group(2), 16)
        continue
    m = re.match(r'([0-9A-Fa-f]+) \w _start$', line.strip())
    if m:
        entry = int(m.group(1), 16)
if entry is None or load is None:
    sys.exit('mkmx: no _start or .text in ' + mapf)
if entry != load + 16:
    sys.exit('mkmx: _start is not behind the header (crt0app.o must come first)')
data[0:2] = b'MK'
data[2] = 1
data[3] = 0
data[4:6] = struct.pack('>H', load)
data[6:8] = struct.pack('>H', entry)
data[8:10] = b'\0\0'
data[10:12] = struct.pack('>H', bss)
data[12:14] = struct.pack('>H', stack)
data[14:16] = b'\0\0'
open(out, 'wb').write(data)
