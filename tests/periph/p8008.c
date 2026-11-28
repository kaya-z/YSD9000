/* ============================================================
 * YSD9000_poc  tests/periph/p8008.c
 * Version : 0.1.0
 * Date    : 2026-11-28
 * History :
 *   0.1.0  2026-11-28  Initial release.
 * ============================================================ */
/* YSD8008 GPU (docs/YSD8008.md 0.1): ID, the window, CLS, PIXEL, LINE (horizontal, vertical, diagonal, steep, reversed, clipped), FILL (swapped corners,
 * clipped), two surfaces, SHOW / FLIP, the palette index, BUSY (parameters and window closed), the errors.  No timing is compared (the RTL depends
 * on the SDRAM). */
#include "pcheck.h"

static void waddr(long a) { GPU_WADDR_L = (unsigned)(a & 0xFFFF); GPU_WADDR_H = (unsigned char)((a >> 16) & 1); }
static void run(unsigned char c) { GPU_CMD = c; while (GPU_STATUS & GPU_BUSY) ; }
static unsigned char rdpx(void) { run(GPU_PEEK); return GPU_PDATA; }            /* the pixel at WADDR, WADDR++ */
static void wrpx(unsigned char v) { GPU_PDATA = v; run(GPU_POKE); }
static unsigned char pix(int x, int y) { waddr((long)y * 320 + x); return rdpx(); }
static void cls(unsigned c) { GPU_COLOR = c; run(GPU_CLS); }
static void draw(unsigned char cmd, int x0, int y0, int x1, int y1, unsigned c)
{
    GPU_X0 = x0; GPU_Y0 = y0; GPU_X1 = x1; GPU_Y1 = y1; GPU_COLOR = c; run(cmd);
}
/* the number of pixels of colour c in the rectangle x0..x1, y0..y1 */
static unsigned count(int x0, int y0, int x1, int y1, unsigned char c)
{
    unsigned n = 0; int x, y;
    for (y = y0; y <= y1; y++) { waddr((long)y * 320 + x0); for (x = x0; x <= x1; x++) if (rdpx() == c) n++; }
    return n;
}

int main(void)
{
    int i, ok;
    unsigned n;
    CHECK(GPU_ID == 0x8008);
    CHECK((GPU_FEATURES & 3) == 3);
    CHECK((GPU_STATUS & 7) == 0);
    GPU_DRAW = 0;

    /* CLS and the window */
    cls(0x21);
    CHECK(pix(0, 0) == 0x21); CHECK(pix(319, 239) == 0x21); CHECK(pix(160, 120) == 0x21);
    waddr(76799L); CHECK(rdpx() == 0x21);
    CHECK(rdpx() == 0);                                  /* 76800: outside the surface reads 0 */
    waddr(76800L); wrpx(0x77); waddr(76800L); CHECK(rdpx() == 0);   /* ... and ignores writes */
    CHECK(GPU_WADDR_L == 11265U); CHECK(GPU_WADDR_H == 1);        /* (WADDR went on: 76800 -> 76801 = 65536 + 11265) */
    waddr(100L); wrpx(0x12); wrpx(0x34); wrpx(0x56); wrpx(0x78);
    waddr(100L); CHECK(rdpx() == 0x12); CHECK(rdpx() == 0x34); CHECK(rdpx() == 0x56); CHECK(rdpx() == 0x78);
    waddr(101L); CHECK(rdpx() == 0x34); CHECK(GPU_WADDR_L == 102);
    waddr(103L); CHECK(rdpx() == 0x78); CHECK(rdpx() == 0x21);   /* (the neighbours are untouched) */
    CHECK((GPU_STATUS & GPU_DONE) != 0); GPU_STATUS = GPU_DONE; CHECK((GPU_STATUS & GPU_DONE) == 0);

    /* PIXEL, clipped */
    cls(0);
    draw(GPU_PIXEL, 5, 7, 0, 0, 0x55);
    CHECK(pix(5, 7) == 0x55); CHECK(pix(4, 7) == 0); CHECK(pix(6, 7) == 0); CHECK(pix(5, 6) == 0); CHECK(pix(5, 8) == 0);
    draw(GPU_PIXEL, -1, 0, 0, 0, 0x66); draw(GPU_PIXEL, 320, 0, 0, 0, 0x66); draw(GPU_PIXEL, 0, 240, 0, 0, 0x66); draw(GPU_PIXEL, 0, -1, 0, 0, 0x66);
    CHECK((GPU_STATUS & GPU_ERR) == 0);
    CHECK(pix(0, 0) == 0); CHECK(pix(319, 0) == 0); CHECK(pix(0, 239) == 0); CHECK(pix(1, 0) == 0); CHECK(pix(318, 0) == 0);
    draw(GPU_PIXEL, 319, 239, 0, 0, 0x77); CHECK(pix(319, 239) == 0x77);

    /* LINE */
    cls(0);
    draw(GPU_LINE, 10, 20, 19, 20, 1);                     /* horizontal */
    CHECK(count(0, 20, 319, 20, 1) == 10); CHECK(pix(10, 20) == 1); CHECK(pix(19, 20) == 1); CHECK(pix(20, 20) == 0);
    draw(GPU_LINE, 40, 30, 40, 39, 2);                     /* vertical */
    CHECK(count(40, 0, 40, 239, 2) == 10); CHECK(pix(40, 30) == 2); CHECK(pix(40, 39) == 2);
    draw(GPU_LINE, 60, 60, 69, 69, 3);                     /* diagonal */
    ok = 1; for (i = 0; i < 10; i++) if (pix(60 + i, 60 + i) != 3) ok = 0;
    CHECK(ok); CHECK(count(55, 55, 75, 75, 3) == 10);
    draw(GPU_LINE, 69, 79, 60, 70, 4);                     /* diagonal, reversed */
    ok = 1; for (i = 0; i < 10; i++) if (pix(60 + i, 70 + i) != 4) ok = 0;
    CHECK(ok); CHECK(count(55, 65, 75, 85, 4) == 10);
    draw(GPU_LINE, 100, 100, 103, 109, 5);                 /* steep: one pixel in each line, the ends included */
    ok = 1; for (i = 100; i <= 109; i++) if (count(100, i, 103, i, 5) != 1) ok = 0;
    CHECK(ok); CHECK(pix(100, 100) == 5); CHECK(pix(103, 109) == 5); CHECK(count(95, 95, 108, 114, 5) == 10);
    draw(GPU_LINE, 120, 100, 129, 103, 6);                 /* flat: one pixel in each column */
    ok = 1; for (i = 120; i <= 129; i++) if (count(i, 100, i, 103, 6) != 1) ok = 0;
    CHECK(ok); CHECK(pix(120, 100) == 6); CHECK(pix(129, 103) == 6); CHECK(count(115, 95, 135, 108, 6) == 10);
    draw(GPU_LINE, -10, 5, 10, 5, 7);                      /* clipped at the left edge: x 0 .. 10 */
    CHECK(count(0, 5, 319, 5, 7) == 11); CHECK(pix(0, 5) == 7); CHECK(pix(10, 5) == 7);
    draw(GPU_LINE, 300, 235, 340, 245, 8);                 /* leaves at the right edge */
    CHECK(pix(300, 235) == 8); CHECK(count(290, 225, 319, 239, 8) > 10);
    draw(GPU_LINE, 150, 150, 150, 150, 9);                 /* a point */
    CHECK(pix(150, 150) == 9); CHECK(count(145, 145, 155, 155, 9) == 1);
    CHECK((GPU_STATUS & GPU_ERR) == 0);

    /* FILL */
    cls(0);
    draw(GPU_FILL, 109, 104, 100, 100, 0x30);              /* the corners the other way round */
    CHECK(count(100, 100, 109, 104, 0x30) == 50); CHECK(count(95, 95, 115, 110, 0x30) == 50);
    draw(GPU_FILL, -5, -5, 2, 2, 0x31);                     /* clipped: 0 .. 2 */
    CHECK(count(0, 0, 2, 2, 0x31) == 9); CHECK(count(0, 0, 10, 10, 0x31) == 9);
    draw(GPU_FILL, 318, 238, 400, 300, 0x32);
    CHECK(count(318, 238, 319, 239, 0x32) == 4); CHECK(count(310, 230, 319, 239, 0x32) == 4);
    draw(GPU_FILL, 320, 0, 330, 10, 0x33); draw(GPU_FILL, 0, 240, 10, 250, 0x33); draw(GPU_FILL, -20, -20, -1, -1, 0x33);
    CHECK(count(0, 0, 10, 10, 0x33) == 0); CHECK(count(310, 0, 319, 10, 0x33) == 0); CHECK(count(0, 230, 10, 239, 0x33) == 0);
    draw(GPU_FILL, 1, 50, 7, 50, 0x34);                     /* one line, not aligned to the words of the SDRAM */
    CHECK(count(0, 50, 319, 50, 0x34) == 7); CHECK(pix(0, 50) == 0); CHECK(pix(8, 50) == 0);
    draw(GPU_FILL, 3, 60, 12, 61, 0x35);
    CHECK(count(0, 60, 319, 61, 0x35) == 20); CHECK(pix(2, 60) == 0); CHECK(pix(13, 61) == 0);

    /* two surfaces */
    cls(0x40);
    GPU_DRAW = 1; CHECK(GPU_DRAW == 1);
    cls(0x41); draw(GPU_PIXEL, 3, 3, 0, 0, 0x42);
    CHECK(pix(3, 3) == 0x42); CHECK(pix(4, 3) == 0x41);
    GPU_DRAW = 0;
    CHECK(pix(3, 3) == 0x40); CHECK(pix(4, 3) == 0x40);

    /* SHOW / FLIP: the change comes at the start of the next frame */
    GPU_SHOW = 1;
    CHECK((GPU_STATUS & GPU_FLIP) != 0);
    CHECK(GPU_SHOW == 1);
    { long t = 0; while ((GPU_STATUS & GPU_FLIP) && t < 2000000L) t++; CHECK((GPU_STATUS & GPU_FLIP) == 0); }
    CHECK(GPU_SHOW == 1);
    { unsigned f0 = GPU_FRAME; long t = 0; while (GPU_FRAME == f0 && t < 2000000L) t++; CHECK(GPU_FRAME != f0); }
    GPU_SHOW = 0;
    { long t = 0; while ((GPU_STATUS & GPU_FLIP) && t < 2000000L) t++; CHECK((GPU_STATUS & GPU_FLIP) == 0); }
    CHECK(GPU_SHOW == 0);

    /* MODE and the palette index */
    GPU_MODE = 3; CHECK(GPU_MODE == 3); GPU_MODE = 0;
    GPU_PIDX = 5; GPU_PDAT = 1; GPU_PDAT = 2; CHECK(GPU_PIDX == 5); GPU_PDAT = 3; CHECK(GPU_PIDX == 6);
    GPU_PIDX = 255; GPU_PDAT = 0; GPU_PDAT = 0; GPU_PDAT = 0; CHECK(GPU_PIDX == 0);

    /* BUSY: the parameters and the window are closed; a command is an error */
    GPU_COLOR = 0x50; GPU_STATUS = GPU_DONE | GPU_ERR;
    GPU_CMD = GPU_CLS;
    CHECK((GPU_STATUS & GPU_BUSY) != 0);
    GPU_COLOR = 0x51; CHECK(GPU_COLOR == 0x50);            /* the write is ignored */
    GPU_X0 = 77; CHECK(GPU_X0 != 77);
    GPU_PDATA = 0x99; CHECK(GPU_PDATA == 0);               /* the window is closed: reads 0 */
    CHECK(GPU_WADDR_L == 0);
    GPU_CMD = GPU_CLS;                                     /* a command while BUSY: ERR, the running one goes on */
    CHECK((GPU_STATUS & GPU_ERR) != 0);
    while (GPU_STATUS & GPU_BUSY) ;
    CHECK(GPU_COLOR == 0x50);
    CHECK(pix(160, 120) == 0x50);
    GPU_STATUS = GPU_DONE | GPU_ERR;
    CHECK(pix(0, 0) == 0x50); CHECK(pix(319, 239) == 0x50);
    GPU_CMD = 10; CHECK((GPU_STATUS & GPU_ERR) != 0); CHECK((GPU_STATUS & GPU_BUSY) == 0);   /* an unknown command */
    GPU_STATUS = GPU_DONE | GPU_ERR; CHECK((GPU_STATUS & 7) == 0);
    GPU_CMD = 0; CHECK((GPU_STATUS & GPU_ERR) != 0); GPU_STATUS = GPU_DONE | GPU_ERR;

    /* ABORT: BUSY falls (soon), the surface may be half painted */
    GPU_STATUS = GPU_DONE | GPU_ERR;
    GPU_COLOR = 0x60; GPU_CMD = GPU_CLS; GPU_CTRL = 1;
    { long t = 0; while ((GPU_STATUS & GPU_BUSY) && t < 2000000L) t++; CHECK((GPU_STATUS & GPU_BUSY) == 0); }
    CHECK((GPU_STATUS & GPU_ERR) == 0);
    cls(0x61); CHECK(pix(0, 0) == 0x61); CHECK(pix(319, 239) == 0x61);        /* a command works after the abort */

    finish("p8008");
    return 0;
}
