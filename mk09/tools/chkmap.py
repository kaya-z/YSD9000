#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""chkmap.py NAME MAPFILE IMAGE_PAGES REGION_PAGES MINSTACK - does a module fit its slot?  Prints one line."""
import re, sys

name, mapf, imgn, regn, minstack = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4]), int(sys.argv[5])
sec = {}
for line in open(mapf, encoding='utf-8'):
    m = re.match(r'# section (\S+)\s+vma=([0-9A-Fa-f]+)\s+lma=([0-9A-Fa-f]+)\s+size=(\d+)', line)
    if m:
        sec[m.group(1)] = (int(m.group(2), 16), int(m.group(4)))
base = sec['.text'][0] if '.text' in sec else 0
if '.vectors' in sec:
    base = sec['.vectors'][0]
init = max(sec[s][0] + sec[s][1] for s in sec if s != '.bss') - base
end = max(sec[s][0] + sec[s][1] for s in sec) - base
ok = init <= imgn * 4096 and end + minstack <= regn * 4096
print('%-7s image %5d of %5d bytes, bss end %5d of %5d (stack room %5d)%s' % (name, init, imgn * 4096, end, regn * 4096, regn * 4096 - end, '' if ok else '   ** DOES NOT FIT **'))
sys.exit(0 if ok else 1)
