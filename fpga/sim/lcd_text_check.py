#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  fpga/sim/lcd_text_check.py
# Version : 0.1.0
# Date    : 2026-12-13
# History :
#   0.1.0  2026-12-13  Initial release: checks the text screen of the LCD build (ysd8009_txt.v) in the SoC simulation.
# ============================================================
# usage: python3 fpga/sim/lcd_text_check.py        (from the project root; needs `make -C fpga/sim soc_lcd` and build/periph/p8005.mem)
# Runs p8005 on the SoC with the panel model (the program prints "UART TEXT" to the UART at the end of its output; the HDMI register tests of it fail on the LCD build, as there is no
# such screen: only the UART text is looked at) and compares the pixels of the last frame with the 8 x 16 font: every cell of the 40 x 15 screen must be the glyph of the character
# that the program sent (white on black; a lit pixel is any non-black one).  Prints "lcd_text_check PASS" or the first mismatches.
import subprocess, sys, os, tempfile, re
root = os.getcwd()
exe = os.path.join(root, 'build/fpga/soc_lcd/Vysd_soc')
rom = os.path.join(root, 'build/periph/p8005.mem')
font = [int(x, 16) for x in open(os.path.join(root, 'fpga/rtl/ysd8005_font.hex')).read().split()]
with tempfile.TemporaryDirectory() as d:
    ppm = os.path.join(d, 'f.ppm')
    out = subprocess.run([exe, '+rom=' + rom, '-R', '2', '-X', '3500000', '+lcdfile=' + ppm], capture_output=True, text=True, timeout=600)
    data = open(ppm, 'rb').read()
m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+255\s', data)
w, h = int(m.group(1)), int(m.group(2)); px = data[m.end():]
assert (w, h) == (320, 240), (w, h)
# the text the program sent: the UART lines in stdout (CR LF are not sent by the program: the terminal follows LF as "down", CR as "column 0"); rebuild the screen like the terminal does
text = out.stdout.split('LCD frame')[0]
cells = [[' '] * 40 for _ in range(15)]
r = c = 0; wrap = False
for ch in text:
    if ch == '\n': r += 1; wrap = False
    elif ch == '\r': c = 0; wrap = False
    elif ord(ch) >= 32:
        if wrap: c = 0; r += 1; wrap = False
        if r >= 15: cells = cells[1:] + [[' '] * 40]; r = 14
        cells[r][c] = ch
        if c == 39: wrap = True
        else: c += 1
bad = 0
for r in range(15):
    for c in range(40):
        g = ord(cells[r][c])
        for y in range(16):
            for x in range(8):
                i = ((r * 16 + y) * 320 + c * 8 + x) * 3
                lit = any(px[i:i + 3])
                want = (font[g * 16 + y] >> (7 - x)) & 1
                if lit != bool(want):
                    bad += 1
                    if bad <= 5: print('mismatch at row %d col %d char %r line %d bit %d: lit %d want %d' % (r, c, cells[r][c], y, x, lit, want))
shown = sum(1 for row in cells for ch in row if ch != ' ')
print('lcd_text_check', 'PASS' if bad == 0 and shown > 0 else 'FAIL', '(%d characters on the screen, %d pixel mismatches)' % (shown, bad))
sys.exit(0 if bad == 0 and shown > 0 else 1)
