#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mkimage.py - the boot image: the kernel (K_PAGES pages) followed by the images of TTY, DISK, FS, PM, MM (<name>_IMGN pages each).

    mkimage.py -o boot.img --map build/memmap.gen.mk kernel.bin tty.bin disk.bin fs.bin pm.bin"""
import re, sys

args = sys.argv[1:]
out = args[args.index('-o') + 1]
mk = args[args.index('--map') + 1]
files = [a for i, a in enumerate(args) if a not in ('-o', '--map') and (i == 0 or args[i - 1] not in ('-o', '--map'))]
v = {}
for line in open(mk):
    m = re.match(r'(\w+) = (\d+)', line)
    if m:
        v[m.group(1)] = int(m.group(2))
sizes = [v['K_PAGES'], v['TTY_IMGN'], v['DISK_IMGN'], v['FS_IMGN'], v['PM_IMGN'], v['MM_IMGN']]
names = ['kernel', 'tty', 'disk', 'fs', 'pm', 'mm']
img = bytearray()
for f, n, nm in zip(files, sizes, names):
    d = open(f, 'rb').read()
    if len(d) > n * 4096:
        sys.exit('mkimage: %s (%d bytes) does not fit %d pages' % (nm, len(d), n))
    img += d.ljust(n * 4096, b'\0')
open(out, 'wb').write(img)
print('boot image: %d bytes (%d sectors)' % (len(img), len(img) // 512))
