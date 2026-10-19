#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  tests/periph/kanji_check.py
# Version : 0.1.0
# Date    : 2026-10-19
# History :
#   0.1.0  2026-10-19  Initial release.
# ============================================================
"""kanji_check.py SCREEN: the screen that p8005k.c leaves (ysd-sim -screen / tb_soc -screen, the kanji image in use) has the expected cells.
Exit code 0 when all hold."""
import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'fpga', 'scripts'))
import mkkanji

t = open(sys.argv[1]).read().split('\n')
cell = lambda r, c: int(t[r][4 * c:4 * c + 4], 16)
ui = mkkanji.unicode_index
GETA = mkkanji.GETA
def L(g): return 0x1000 | g
def R(g): return 0x2000 | g
def J(ku, ten): return mkkanji.glyph_index(ku, ten)
fails = 0
def want(r, c, cells, what):
    global fails
    got = [cell(r, c + i) for i in range(len(cells))]
    if got != cells:
        fails += 1
        print('FAIL row %d col %d (%s): %s, want %s' % (r, c, what, ['%04X' % x for x in got], ['%04X' % x for x in cells]))
def wide(g): return [L(g), R(g)]
def text(s): return [ord(x) for x in s]

# row 0
want(0, 0, text('A') + wide(ui(0x65e5)) + wide(ui(0x672c)) + wide(ui(0x8a9e)) + text(' ') + wide(ui(0x3042)) + wide(ui(0x30a2)) + wide(ui(0xff01)) + text(' ') + [0xb1] + text(' ') + [0xe9] + text('.'), 'UTF-8')
# row 1: box for a level 2 kanji and for 4 bytes; "?" for a broken sequence, the next byte read again
want(1, 0, wide(GETA) + wide(GETA) + text(' ?A ?A ') + [0xe9][:0] + text('?') + text(' ') + [0xe9], 'no glyph, broken sequences')
# row 2: EUC-JP
want(2, 0, wide(J(20, 33)) + wide(J(27, 90)) + text(' ') + [0xb1] + text(' ') + wide(GETA) + text(' end'), 'EUC-JP')
# row 3: Shift_JIS
want(3, 0, wide(J(20, 33)) + wide(J(27, 90)) + text(' ') + [0xb1] + text(' ') + wide(J(4, 2)) + text(' end'), 'Shift_JIS')
want(4, 0, wide(ui(0x65e5)) + text(' ok'), 'UTF-8 again')
want(5, 0, [0xb1, 0xe9] + text(' raw'), 'raw')
# row 6: 79 x then the kanji on the next line
want(6, 78, text('xx')[:1], 'wrap')
want(7, 0, wide(ui(0x65e5)), 'a kanji moves to the next line')
if cell(6, 79) != 0x20: fails += 1; print('FAIL row 6 col 79 is not blank: %04X' % cell(6, 79))
# row 8: overwriting halves
want(8, 10, [0x20, ord('z')], 'z over a right half')
want(8, 30, [ord('y'), 0x20], 'y over a left half')
want(8, 49, wide(ui(0x672c)) + [0x20], 'a kanji over the left half of another one: its right half goes')
# row 9
want(9, 0, wide(ui(0x65e5)) + [ord("q"), 0x20], "colour, BS: q over a left half, its right half goes")
want(11, 0, wide(ui(0x65e5)) + text('m abc'), 'a kanji aborts an escape sequence')
print('kanji_check: %s' % ('PASS' if not fails else '%d failures' % fails))
sys.exit(1 if fails else 0)
