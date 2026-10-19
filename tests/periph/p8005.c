/* ============================================================
 * YSD9000_poc  tests/periph/p8005.c
 * Version : 0.1.0
 * Date    : 2026-10-17
 * History :
 *   0.1.0  2026-10-17  Initial release.
 * ============================================================ */
/* YSD8005 HDMI text display (docs/YSD8005.md): registers, the terminal (control characters, ESC sequences, colours, scrolling) and the
 * copy of the UART transmit stream.  The program leaves a screen; `ysd-sim -screen` and the RTL testbench write it to a file, and
 * tests/periph/screen_check.py compares the two and checks the text.  Exit code 0 when the registers are right. */
#include "pcheck.h"

#define H_DATA   U8(0xFCC0)
#define H_STAT   U8(0xFCC2)
#define H_CTRL   U8(0xFCC4)
#define H_COLS   U8(0xFCC6)
#define H_ROWS   U8(0xFCC7)

static void hput(unsigned char c) { while (H_STAT & 1) ; H_DATA = c; }
static void hs(const char *s) { while (*s) hput((unsigned char)*s++); }

int main(void)
{
    int i;
    /* ---- registers: reset values; the upper bytes read 0; DATA reads 0; STATUS ignores writes */
    CHECK(H_CTRL == 0x03);
    CHECK(H_COLS == 80 && H_ROWS == 25);
    CHECK(U16(0xFCC2) <= 7);
    CHECK(H_STAT & 2);                                          /* LOCKED */
    CHECK(!(H_STAT & 4));                                       /* KANJI: no kanji image in this run */
    CHECK(U8(0xFCC1) == 0 && U8(0xFCC3) == 0 && U8(0xFCC5) == 0);
    CHECK(H_DATA == 0);
    H_STAT = 0xFF;
    H_COLS = 5;
    CHECK(H_COLS == 80 && (H_STAT & 2));
    H_CTRL = 0xFF;                                              /* only the two defined bits are kept */
    CHECK(H_CTRL == 0x03);
    H_CTRL = 0x02;                                              /* MIRROR off for the tests below (the UART text would end up on the screen) */
    CHECK(H_CTRL == 0x02);
    /* ---- scrolling: 30 lines on a 25 line screen */
    hput(0x0c);
    for (i = 0; i < 30; i++) { hput('L'); hput((unsigned char)('0' + i / 10)); hput((unsigned char)('0' + i % 10)); hs("\r\n"); }
    hs("\033[5;5Hjunk\033c");                                   /* ESC c: reset the terminal and clear the screen */
    /* ---- plain text, TAB, BS, CR, LF */
    hs("Hello, YSD8005\r\n");
    hs("TAB:\tX\tY\r\n");
    hs("BS:abc\b\bXY\r\n");
    hs("\033[31mRED \033[1;32mGREEN \033[44;37mBLUEBG\033[0m plain\r\n");
    hs("\033[7mREV\033[27m \033[91mBRIGHT\033[39m \033[0mdone\r\n");
    /* ---- cursor movement: H f A B C D, limits */
    hs("\033[10;20HAT(10,20)");
    hs("\033[3A^up3");
    hs("\033[2B..down2");
    hs("\033[5C>>");
    hs("\033[3D<<");
    hs("\033[200;200H#");                                       /* beyond the corner: the last cell */
    hs("\033[99A\033[99DTL");                                   /* beyond the corner the other way: the first cell */
    /* ---- wrap: a line of 85 characters wraps when the next one comes */
    hs("\033[7;1H");
    for (i = 0; i < 85; i++) hput((unsigned char)('a' + i % 26));
    /* ---- erase: K J */
    hs("\033[12;1HXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX\033[12;10H\033[K");
    hs("\033[13;1H0123456789\033[13;5H\033[1K");
    hs("\033[14;1HLINE14\033[2K\033[14;3Hmid");
    hs("\033[15;1HJ-test row 15 stays\033[22;1HTO BE ERASED\033[22;4H\033[J");
    /* ---- insert / delete lines */
    hs("\033[16;1Hr16\r\nr17\r\nr18\r\nr19\033[17;1H\033[LINS\033[19;1H\033[M");
    /* ---- save / restore (CSI s u, ESC 7 8) */
    hs("\033[1;70H\033[s\033[24;1H\033[uS\033[1;75H\0337\033[24;40H\0338Z");
    /* ---- scroll region: only rows 20..24 move */
    hs("\033[20;24r\033[24;1Hreg24\n\n\nafter3");
    hs("\033[r");                                               /* full screen again (cursor home) */
    hs("\033M");                                                /* reverse index at the top: the screen scrolls down */
    hs("\033[1;1HTOP");
    hs("\033%G.");                                              /* ESC % takes the next byte */
    /* ---- the UART stream is copied to the screen (MIRROR) */
    hs("\033[23;1H");
    H_CTRL = 0x03;
    for (i = 0; i < 20 && 0; i++) ;
    { const char *m = "UART TEXT\r\n"; while (*m) { while (!(UART_STAT & 1)) ; UART_TX = (unsigned char)*m++; } }
    wait_clk(300000L);                                          /* the characters leave the UART and cross to the screen */
    while (H_STAT & 1) ;
    SIM_EXIT = (unsigned char)(fails != 0);
    for (;;) ;
}
