#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  tests/periph/switch_check.py
# Version : 0.1.0
# Date    : 2026-11-30
# History :
#   0.1.0  2026-11-30  Initial release.
# ============================================================
"""switch_check.py TMDS: the TMDS symbols that the RTL testbench recorded from the start (tb_ps -tmdsall FILE N) while tests/periph/p8008r.c ran: the surface 0 is shown, SHOW = 1,
and as soon as FLIP is 0 the surface 0 is cleared.  Every frame of the picture must be exactly the surface 0 or exactly the surface 1, first the surface 0, then the surface 1 (a frame
that is neither means that the screen still read the surface that was being cleared).  Frames are decoded at a grid of pixels.  Exit code 0 when all is right."""
import sys
import numpy as np

CTRL = {0b1101010100, 0b0010101011, 0b0101010100, 0b1010101011}

def decode(q):                                  # TMDS data symbols (array of 10 bit values) -> 8 bit values
    q = q.astype(np.int64)
    inv = (q >> 9) & 1
    b = np.where(inv[:, None] == 1, 1 - ((q[:, None] >> np.arange(8)) & 1), (q[:, None] >> np.arange(8)) & 1)
    xor = (q >> 8) & 1
    out = np.zeros(len(q), dtype=np.int64)
    d = b
    cur = d[:, 0].copy()
    out += cur
    for i in range(1, 8):
        v = np.where(xor == 1, d[:, i] ^ d[:, i - 1], 1 - (d[:, i] ^ d[:, i - 1]))
        out += v << i
    return out

def pal(i):                                     # the palette after the configuration (3-3-2)
    r, g, b = i >> 5, (i >> 2) & 7, i & 3
    return ((r << 5) | (r << 2) | (r >> 1), (g << 5) | (g << 2) | (g >> 1), (b << 6) | (b << 4) | (b << 2) | b)

def surface(bg, rects):                         # a 320 x 240 picture of palette indices
    p = np.full((240, 320), bg, dtype=np.int64)
    for (x0, y0, x1, y1, c) in rects: p[y0:y1 + 1, x0:x1 + 1] = c
    return p

def main():
    raw = np.fromfile(sys.argv[1], dtype='<u2')
    n = len(raw) // 3
    sym = raw[:n * 3].reshape(n, 3).astype(np.int64)        # blue, green, red
    isdata = ~np.isin(sym[:, 0], list(CTRL))
    # the frames: a run of 45 lines without data ends where a frame starts
    starts = []; run = 0
    for i in range(1, n):
        if isdata[i]:
            if run >= 45 * 800 and not isdata[i - 1]: starts.append(i)
            run = 0
        else: run += 1
    s0 = surface(0x20, [(40, 40, 279, 110, 0xE0)])
    s1 = surface(0x40, [(40, 40, 279, 199, 0x1C), (100, 100, 199, 139, 0xFC)])
    lines = list(range(0, 480, 6)); xs = list(range(0, 640, 8))
    kinds = []
    for f in starts:
        if f + 480 * 800 > n: continue
        idx = np.array([f + l * 800 + x for l in lines for x in xs])
        r = decode(sym[idx, 2]); g = decode(sym[idx, 1]); b = decode(sym[idx, 0])
        got = np.stack([r, g, b], axis=1)
        def same(p):
            want = np.array([pal(int(p[l // 2, x // 2])) for l in lines for x in xs])
            return bool((got == want).all())
        kinds.append('S0' if same(s0) else 'S1' if same(s1) else 'other')
    print('switch_check: frames', ' '.join(kinds))
    # the picture frames: from the first S0 on, only S0 and then S1
    if 'S0' not in kinds or 'S1' not in kinds:
        print('switch_check: FAIL (the surfaces 0 and 1 were not both shown)'); return 1
    seq = kinds[kinds.index('S0'):]
    seen1 = False
    for k in seq:
        if k == 'S1': seen1 = True
        elif k == 'other' or (k == 'S0' and seen1):
            print('switch_check: FAIL (a frame that is neither the surface 0 nor the surface 1, or the surface 0 again)'); return 1
    print('switch_check: PASS')
    return 0

sys.exit(main())
