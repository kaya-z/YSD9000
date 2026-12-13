/* ============================================================
 * YSD9000_poc  tests/periph/p8009k.c
 * Version : 0.1.0
 * Date    : 2026-12-13
 * History :
 *   0.1.0  2026-12-13  Initial release.
 * ============================================================ */
/* The kanji of the text screen of the LCD build (docs/YSD8009.md, ysd8009_txt.v): the program only sends UTF-8 text to the UART (the screen follows the UART's bytes);
 * fpga/sim/lcd_text_check.py compares the last frame of the panel model with the glyphs of the kanji image.  Rows: ASCII + kanji + kana + full width, a row of kanji,
 * a row that begins with ASCII, a kanji at an odd column, a glyph the image does not have (a box).  CR LF between the rows (the LCD's terminal is the same as the HDMI one). */
#include "pcheck.h"

int main(void)
{
    dbg("\033[2J\033[H");
    dbg("ABC \xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E \xE3\x81\x82\xE3\x82\xA2\xEF\xBC\x81 ok\r\n");
    dbg("\xE6\xBC\xA2\xE5\xAD\x97\xE8\xA1\xA8\xE7\xA4\xBA\xE3\x81\xAE\xE8\xA9\xA6\xE9\xA8\x93\xE3\x81\xA7\xE3\x81\x99\r\n");
    dbg("x\xE6\x97\xA5y\xE6\x9C\xACz\xE8\xAA\x9E.\r\n");
    dbg("\xE9\xAC\xB1 box \xE6\x97\xA5\r\n");
    dbg("The quick brown fox jumps over\r\n");
    dbg("\xE3\x83\x86\xE3\x82\xB9\xE3\x83\x88\xEF\xBC\x91\xEF\xBC\x92\xEF\xBC\x93\r\n");
    finish("p8009k");
    return 0;
}
