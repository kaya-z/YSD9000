#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  fpga/sim/lcd_text_check.py
# Version : 0.2.0
# Date    : 2026-12-13
# History :
#   0.2.0  2026-12-13  Kanji: the program name is an argument (p8005 ASCII, p8009k kanji); wide characters (2 cells) are compared with the glyphs of the kanji image (fpga/data/kanji.bin); the cursor cell may be inverted.
#   0.1.0  2026-12-13  Initial release: checks the text screen of the LCD build (ysd8009_txt.v) in the SoC simulation.
# ============================================================
# usage: python3 fpga/sim/lcd_text_check.py [p8005|p8009k]        (from the project root; needs `make -C fpga/sim soc_lcd` and build/periph/NAME.mem)
# Runs the program on the SoC with the panel model (p8005: ASCII text on the UART, its HDMI register tests fail on the LCD build, as there is no such screen; p8009k: UTF-8 text with kanji)
# and compares the pixels of the last frame with the 8 x 16 font and the 16 x 16 glyphs of the kanji image: every cell of the 40 x 15 screen must be the glyph of the character that the program
# sent (white on black; a lit pixel is any non-black one).  The cell of the cursor may be the exact inverse of its glyph (the cursor blinks).  A character that has no glyph in the image is a box (the glyph 107).
# Prints "lcd_text_check PASS" or the first mismatches.
import subprocess, sys, os, tempfile, re
name = sys.argv[1] if len(sys.argv) > 1 else 'p8005'
root = os.getcwd()
exe = os.path.join(root, 'build/fpga/soc_lcd/Vysd_soc')
rom = os.path.join(root, 'build/periph/%s.mem' % name)
font = [int(x, 16) for x in open(os.path.join(root, 'fpga/rtl/ysd8005_font.hex')).read().split()]
kj = open(os.path.join(root, 'fpga/data/kanji.bin'), 'rb').read()
KJ_DIR, KJ_PAGES, KJ_GLYPH, KJ_GETA = 0x100, 0x300, 0x10000, 107
def u16(o): return kj[o] | (kj[o + 1] << 8)
def glyph_of(ch):                                              # the glyph number of a Unicode character, or the box
    u = ord(ch); pg = u16(KJ_DIR + 2 * (u >> 8))
    if pg == 0xFFFF: return KJ_GETA
    g = u16(KJ_PAGES + pg * 512 + 2 * (u & 255))
    return KJ_GETA if g == 0xFFFF else g
with tempfile.TemporaryDirectory() as d:
    ppm = os.path.join(d, 'f.ppm')
    out = subprocess.run([exe, '+rom=' + rom, '-R', '2', '-X', '4000000', '+lcdfile=' + ppm], capture_output=True, timeout=900)
    data = open(ppm, 'rb').read()
m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+255\s', data)
w, h = int(m.group(1)), int(m.group(2)); px = data[m.end():]
assert (w, h) == (320, 240), (w, h)
# the text the program sent: the UART text in stdout, without the lines of the panel model; rebuild the screen like the terminal does
raw = re.sub(rb'LCD frame \d+ \(commands \d+\)\n', b'', out.stdout)
raw = re.sub(rb'tb_ps: .*\n', b'', raw)
text = raw.decode('utf-8', errors='replace')
text = re.sub(r'\x1b\[2J|\x1b\[H', '', text)                  # (clear screen, home: the screen starts empty)
cells = [[(' ', None)] * 40 for _ in range(15)]                # (character, glyph number of a wide character or None)
r = c = 0; wrap = False
def newline():
    global r
    r += 1
    if r >= 15:
        cells.pop(0); cells.append([(' ', None)] * 40); r = 14
for ch in text:
    if ch == '\n': newline(); wrap = False
    elif ch == '\r': c = 0; wrap = False
    elif ord(ch) >= 32:
        wide = ord(ch) >= 0x100 and not (0xFF61 <= ord(ch) <= 0xFF9F)          # (Latin-1 and half width katakana are narrow glyphs of the 8 x 16 font)
        if wrap or (wide and c == 39): c = 0; newline(); wrap = False
        if wide:
            g = glyph_of(ch); cells[r][c] = (ch, ('L', g)); cells[r][c + 1] = (ch, ('R', g)); c += 2
        else:
            cells[r][c] = (ch, None); c += 1
        if c >= 40: c = 39; wrap = True
bad = 0
inv = []                                                       # the cells that are the exact inverse of the glyph (the cursor)
shown = 0
for r in range(15):
    for c in range(40):
        ch, wd = cells[r][c]
        if ch != ' ': shown += 1
        diff = 0
        for y in range(16):
            if wd is None: byte = font[ord(ch) * 16 + y] if ord(ch) < 256 else 0
            else: byte = kj[KJ_GLYPH + wd[1] * 32 + y * 2 + (0 if wd[0] == 'L' else 1)]
            for x in range(8):
                i = ((r * 16 + y) * 320 + c * 8 + x) * 3
                lit = any(px[i:i + 3])
                if lit != bool((byte >> (7 - x)) & 1): diff += 1
        if diff == 128: inv.append((r, c))
        elif diff:
            bad += diff
            if bad <= 5 + diff: print('mismatch at row %d col %d char %r: %d pixels' % (r, c, ch, diff))
if len(inv) > 1: bad += 128 * (len(inv) - 1); print('more than one inverted cell:', inv)
wides = sum(1 for row in cells for ch, wd in row if wd is not None and wd[0] == 'L')
print('lcd_text_check', name, 'PASS' if bad == 0 and shown > 0 else 'FAIL', '(%d characters on the screen, %d wide, %d pixel mismatches)' % (shown, wides, bad))
sys.exit(0 if bad == 0 and shown > 0 else 1)
