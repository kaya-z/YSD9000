/* ============================================================
 * YSD9000_poc  tests/periph/p8008v.c
 * Version : 0.1.0
 * Date    : 2026-11-28
 * History :
 *   0.1.0  2026-11-28  Initial release.
 * ============================================================ */
/* YSD8008 GPU picture (docs/YSD8008.md): draws a picture on surface 1 (surface 0 gets another one), sets two palette entries, shows surface 1 (SHOW at the start of a frame)
 * and switches the picture on (MODE = 1).  The picture on the screen is compared with the simulator's (ysd-sim -gfx FILE): tests/periph/gfx_check.py decodes the TMDS symbols of
 * the RTL.  The program ends when the picture is on; the testbench goes on running and records two frames. */
#include "pcheck.h"

static void run(unsigned char c) { GPU_CMD = c; while (GPU_STATUS & GPU_BUSY) ; }
static void cls(unsigned c) { GPU_COLOR = c; run(GPU_CLS); }
static void draw(unsigned char cmd, int x0, int y0, int x1, int y1, unsigned c)
{
    GPU_X0 = x0; GPU_Y0 = y0; GPU_X1 = x1; GPU_Y1 = y1; GPU_COLOR = c; run(cmd);
}
static void setpal(unsigned char i, unsigned char r, unsigned char g, unsigned char b)
{
    GPU_PIDX = i; GPU_PDAT = r; GPU_PDAT = g; GPU_PDAT = b;
}
static void waitframes(unsigned n)
{
    unsigned f0 = GPU_FRAME; long t = 0;
    while ((unsigned)(GPU_FRAME - f0) < n && t < 3000000L) t++;
    CHECK((unsigned)(GPU_FRAME - f0) >= n);
}

int main(void)
{
    int i;
    CHECK(GPU_ID == 0x8008);
    GPU_DRAW = 0; cls(0x03); draw(GPU_FILL, 0, 0, 319, 119, 0xFF);             /* surface 0: not shown */
    GPU_DRAW = 1; cls(0x25);
    setpal(200, 255, 0, 128); setpal(201, 0, 255, 0); CHECK(GPU_PIDX == 202);
    draw(GPU_FILL, 10, 10, 100, 60, 200);
    draw(GPU_FILL, 300, 200, 319, 239, 201);
    draw(GPU_FILL, 3, 100, 12, 103, 0x6D);                                    /* not aligned to the words of the SDRAM */
    draw(GPU_FILL, 150, 90, 150, 150, 0xFC);                                  /* one column */
    for (i = 0; i < 320; i += 20) draw(GPU_LINE, 160, 120, i, 0, (unsigned)(0x1C + i));
    for (i = 0; i < 240; i += 24) draw(GPU_LINE, 160, 120, 319, i, 0xE0);
    draw(GPU_LINE, 0, 239, 319, 239, 0xFF); draw(GPU_LINE, 0, 0, 0, 239, 0xFF);
    draw(GPU_LINE, -50, 300, 350, -60, 0x1F);                                  /* through the picture, clipped */
    draw(GPU_PIXEL, 319, 0, 0, 0, 0x92);
    GPU_SHOW = 1;
    { long t = 0; while ((GPU_STATUS & GPU_FLIP) && t < 3000000L) t++; CHECK((GPU_STATUS & GPU_FLIP) == 0); }
    GPU_MODE = 1;
    waitframes(3);                                                             /* (the picture is read from the SDRAM line by line: the first full frame follows) */
    finish("p8008v");
    return 0;
}
