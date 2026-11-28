#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  tests/periph/gfx_check.py
# Version : 0.1.0
# Date    : 2026-11-28
# History :
#   0.1.0  2026-11-28  Initial release.
# ============================================================
"""gfx_check.py GFX TMDS: decode the TMDS symbols that the RTL testbench recorded (tb_ps -screen F -tmds FILE: two frames, 3 x 16 bit per pixel clock: blue, green, red)
the way a DVI monitor does, and compare the 640 x 480 picture with the 320 x 240 picture of the simulator (ysd-sim -gfx FILE: the header, 256 palette entries, 240 lines of
320 pixels), shown doubled.  Exit code 0 when every pixel is the same."""
import sys

def decode_data(q):
    b = [(q >> i) & 1 for i in range(10)]
    if b[9]:
        b = [1 - x for x in b[:8]] + b[8:]
    d = b[:8]
    out = [d[0]]
    for i in range(1, 8):
        out.append((d[i] ^ d[i - 1]) if b[8] else 1 - (d[i] ^ d[i - 1]))
    return sum(out[i] << i for i in range(8))

CTRL = {0b1101010100, 0b0010101011, 0b0101010100, 0b1010101011}

def main():
    g = open(sys.argv[1]).read().split('\n')
    mode = g[0].split()
    if mode[1] != '1':
        print('gfx_check: the program did not switch the picture on (mode %s)' % mode[1]); return 1
    pal = [tuple(int(g[1 + i][2 * k:2 * k + 2], 16) for k in range(3)) for i in range(256)]       # (r, g, b)
    pic = [[int(g[257 + y][2 * x:2 * x + 2], 16) for x in range(320)] for y in range(240)]
    raw = open(sys.argv[2], 'rb').read()
    n = len(raw) // 6
    sym = [[int.from_bytes(raw[6 * i + 2 * k:6 * i + 2 * k + 2], 'little') for k in range(3)] for i in range(n)]
    isdata = [s[0] not in CTRL for s in sym]
    first = None; run = 0
    for i in range(1, n):
        if isdata[i]:
            if run >= 45 * 800 and not isdata[i - 1]:
                first = i; break
            run = 0
        else:
            run += 1
    if first is None or first + 480 * 800 > n:
        print('gfx_check: no complete frame found'); return 1
    bad = 0
    for line in range(480):
        base = first + line * 800
        for x in range(640):
            b, gg, r = sym[base + x]
            rgb = (decode_data(r), decode_data(gg), decode_data(b))
            want = pal[pic[line // 2][x // 2]]
            if rgb != want:
                bad += 1
                if bad < 10: print('FAIL line %d x %d: %s, want %s (pixel %d)' % (line, x, rgb, want, pic[line // 2][x // 2]))
    print('gfx_check: %s (frame starts at %d)' % ('PASS' if not bad else '%d wrong pixels' % bad, first))
    return 1 if bad else 0

sys.exit(main())
