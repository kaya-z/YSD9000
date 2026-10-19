#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  tests/periph/hdmi_check.py
# Version : 0.1.0
# Date    : 2026-10-17
# History :
#   0.1.0  2026-10-17  Initial release.
#   0.2.0  2026-10-19  Screen cells are 4 hex digits (kanji halves: 1xxx left, 2xxx right); the optional KANJI image gives the glyph lines of the kanji.
# ============================================================
"""hdmi_check.py SCREEN TMDS FONT [KANJI]: decode the TMDS symbols that the RTL testbench recorded (two frames, 3 x 16 bit per pixel clock: blue,
green, red) the way a DVI monitor does, and check against the screen file (tb_soc -screen) and the font: the picture is 800 x 525
clocks with the syncs of 640x480@60 (negative), the control symbols are the legal ones, the data symbols decode to the colours and
glyphs of the 80 x 25 cells (the 16 colours of the terminal, the font ROM), and the DC balance of every channel stays bounded.
Exit code 0 when all hold."""
import sys

def decode_data(q):
    """10 bit symbol -> 8 bit pixel byte (DVI 1.0 TMDS)"""
    b = [(q >> i) & 1 for i in range(10)]          # b[0] is the first bit
    if b[9]:
        b = [1 - x for x in b[:8]] + b[8:]
    d = b[:8]
    out = [d[0]]
    for i in range(1, 8):
        out.append((d[i] ^ d[i - 1]) if b[8] else 1 - (d[i] ^ d[i - 1]))
    return sum(out[i] << i for i in range(8))

CTRL = {0b1101010100: 0, 0b0010101011: 1, 0b0101010100: 2, 0b1010101011: 3}

def palette(k):
    on = 0xFF if k & 8 else 0xAA
    off = 0x55 if k & 8 else 0x00
    return ((on if k & 1 else off), (on if k & 2 else off), (on if k & 4 else off))   # R G B

def main():
    scr = open(sys.argv[1]).read().split('\n')
    ch = [[int(scr[r][4 * c:4 * c + 4], 16) for c in range(80)] for r in range(25)]
    at = [[int(scr[25 + r][2 * c:2 * c + 2], 16) for c in range(80)] for r in range(25)]
    cur = scr[50].split()
    kanji = open(sys.argv[4], 'rb').read() if len(sys.argv) > 4 else None       # the kanji image: KJ_GLYPH = 0x10000, 32 bytes a glyph (left byte, right byte per line)
    crow, ccol = int(cur[1]), int(cur[2])
    font = bytes.fromhex(''.join(l.strip() for l in open(sys.argv[3])))
    raw = open(sys.argv[2], 'rb').read()
    n = len(raw) // 6
    sym = [[int.from_bytes(raw[6 * i + 2 * k:6 * i + 2 * k + 2], 'little') for k in range(3)] for i in range(n)]
    bad = 0
    def fail(m):
        nonlocal bad
        bad += 1
        if bad < 12: print('FAIL', m)
    # find the start of a frame: the first pixel after a vertical sync pulse ends is awkward; use hsync/vsync from the blue control symbols
    ctl = []
    for i, (b, g, r) in enumerate(sym):
        if b in CTRL: ctl.append((i, CTRL[b]))
    # first pixel of the active area of a line = the first data symbol after a control run; find a line start from a hsync end
    # sequence per line: 640 data, 16 front porch (c=11), 96 sync (c=10 or 00), 48 back porch (11)
    isdata = [s[0] not in CTRL for s in sym]
    # frame start: look for the first data symbol that follows >= 40 control symbols after a vsync-active line; simply: find i0 with isdata[i0] and not isdata[i0-1]
    # and the preceding control run lasting 48+? ... then align on the vertical blank (lines with no data)
    # lines of data are 800 apart; the first data symbol of the first active line is preceded by at least 480*? control-only lines.
    first = None
    i = 1
    run = 0
    while i < n:
        if isdata[i]:
            if run >= 45 * 800 // 1 and not isdata[i - 1]:       # preceded by the whole vertical blanking (45 lines x 800)
                first = i; break
            run = 0
        else:
            run += 1
        i += 1
    if first is None:
        fail('no frame start (45 blank lines followed by data) found'); print('1 failure'); return 1
    # timing: per line 800 clocks; the data part 640, hsync low for 96 at 656..751; vsync low lines 490, 491 (relative to the frame start line 0 = first active line)
    for line in range(525):
        base = first + line * 800
        if base + 800 > n: break
        for x in range(800):
            b = sym[base + x][0]
            vis = line < 480 and x < 640
            if vis:
                if b in CTRL: fail('line %d x %d: control symbol in the picture' % (line, x)); break
            else:
                if b not in CTRL: fail('line %d x %d: data symbol in the blanking' % (line, x)); break
                c = CTRL[b]
                hs = 0 if 656 <= x < 752 else 1
                vs = 0 if 490 <= line < 492 else 1
                if c != (hs | (vs << 1)): fail('line %d x %d: sync %d, want hs=%d vs=%d' % (line, x, c, hs, vs)); break
    # the picture: the text area is rows 0..24 of 16 lines from line 40 (Y0 = (480 - 400) / 2)
    Y0 = 40
    bg_cols = 0
    for line in range(480):
        base = first + line * 800
        if base + 640 > n: break
        for x in range(640):
            b, g, r = sym[base + x]
            rgb = (decode_data(r), decode_data(g), decode_data(b))
            r0 = (line - Y0) // 16
            if 0 <= line - Y0 < 400:
                c = x // 8
                fl = (line - Y0) % 16
                a = at[r0][c]
                code = ch[r0][c]
                if code >> 12 and kanji:                          # a half of a kanji: the glyph lines of the kanji image (box when there is no image: not checked)
                    g = 0x10000 + (code & 0xfff) * 32 + fl * 2 + (1 if code >> 12 == 2 else 0)
                    pix = (kanji[g] >> (7 - (x % 8))) & 1
                elif code >> 12: continue
                else: pix = (font[code * 16 + fl] >> (7 - (x % 8))) & 1
                if r0 == crow and c == ccol: continue            # the cursor block blinks: not compared
                want = palette(a & 15) if pix else palette(a >> 4)
            else:
                want = (0, 0, 0)
            if rgb != want:
                fail('pixel line %d x %d: %s, want %s' % (line, x, rgb, want)); break
    # DC balance of the data symbols: the encoder restarts its disparity after a control symbol, and within the 640 pixels of a line the running
    # disparity stays small (the control symbols of the syncs are not balanced by definition; they are not counted)
    for k in range(3):
        d = 0; mx = 0
        for i in range(first, min(n, first + 525 * 800)):
            q = sym[i][k]
            if q in CTRL: d = 0; continue
            d += 2 * bin(q).count('1') - 10
            mx = max(mx, abs(d))
        if mx > 20: fail('channel %d: the disparity of the data symbols reaches %d' % (k, mx))
    print('hdmi_check: %s (%d clocks decoded, frame starts at %d)' % ('PASS' if not bad else '%d failures' % bad, n, first))
    return 1 if bad else 0

sys.exit(main())
