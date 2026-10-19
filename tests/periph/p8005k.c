/* ============================================================
 * YSD9000_poc  tests/periph/p8005k.c
 * Version : 0.1.0
 * Date    : 2026-10-19
 * History :
 *   0.1.0  2026-10-19  Initial release.
 * ============================================================ */
/* YSD8005 HDMI text display, kanji (docs/YSD8005.md): the character decoder (UTF-8 by default; ESC % E / S / G / @ select EUC-JP, Shift_JIS, UTF-8, raw) and the
 * wide characters of the terminal (two cells; wrapping at the last column; overwriting one half).  The program leaves a screen;
 * `ysd-sim -kanji ... -screen` and the RTL testbench (`-K ...`) write it to a file, tests/periph/kanji_check.py compares the cells with the expected ones. */
#include "pcheck.h"

#define H_DATA   U8(0xFCC0)
#define H_STAT   U8(0xFCC2)
#define H_CTRL   U8(0xFCC4)

static void hput(unsigned char c) { while (H_STAT & 1) ; H_DATA = c; }
static void hs(const char *s) { while (*s) hput((unsigned char)*s++); }

int main(void)
{
    int i;
    CHECK(H_STAT & 4);                                          /* KANJI: the kanji image is in the PSRAM (the testbench has it from the start) */
    H_CTRL = 0x02;                                              /* MIRROR off */
    hput(0x0c);
    /* row 0: UTF-8 (the reset set): ASCII, kanji, hiragana, katakana, fullwidth, half-width katakana (one cell), Latin-1 (one cell) */
    hs("A\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E \xE3\x81\x82\xE3\x82\xA2\xEF\xBC\x81 \xEF\xBD\xB1 \xC3\xA9.\r\n");
    /* row 1: no glyph: a level 2 kanji and a 4 byte sequence give a box; broken sequences give "?" and the next byte is read again */
    hs("\xE9\xAC\xB1\xF0\x9F\x98\x80 \xE3\x41 \xC3\x41 \x80 \xC3\xA9\r\n");
    /* row 2: EUC-JP (ESC % E): two byte kanji, half-width katakana (8E xx), JIS X 0212 (8F xx yy: a box), ASCII */
    hs("\033%E\xB4\xC1\xBB\xFA \x8E\xB1 \x8F\xB0\xA1 end\r\n");
    /* row 3: Shift_JIS (ESC % S) */
    hs("\033%S\x8A\xBF\x8E\x9A \xB1 \x82\xA0 end\r\n");
    /* row 4: back to UTF-8 (ESC % G) */
    hs("\033%G\xE6\x97\xA5 ok\r\n");
    /* row 5: raw (ESC % @): the bytes are glyphs of the 8x16 font */
    hs("\033%@\xB1\xE9 raw\r\n\033%G");
    /* row 6: a kanji that does not fit at the end of the line moves to the next one: 79 columns, then a kanji */
    for (i = 0; i < 79; i++) hput('x');
    hs("\xE6\x97\xA5");
    hs("\r\n");
    /* row 8: overwriting one half: a kanji at columns 10-11, then 'z' at column 11 (the left half goes) and 'y' at column 10 over another (its right half goes) */
    hs("\033[9;11H\xE6\x9C\xAC\033[9;12Hz\033[9;31H\xE8\xAA\x9E\033[9;31Hy\033[9;51H\xE6\x97\xA5\033[9;50H\xE6\x9C\xAC");
    /* row 9: colour and a kanji, backspace over half of one */
    hs("\033[10;1H\033[31m\xE6\x97\xA5\033[44;37m\xE6\x9C\xAC\033[0m\b\bq");
    /* a kanji inside an escape sequence aborts it; the text after it is plain */
    hs("\033[12;1H\033[1\xE6\x97\xA5" "m abc");
    finish("p8005k");
    return 0;
}
