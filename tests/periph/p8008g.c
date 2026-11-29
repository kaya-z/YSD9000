/* ============================================================
 * YSD9000_poc  tests/periph/p8008g.c
 * Version : 0.1.0
 * Date    : 2026-11-29
 * History :
 *   0.1.0  2026-11-29  Initial release.
 * ============================================================ */
/* YSD8008 GPU on the board: a picture of filled triangles (TRI) on the HDMI screen (look at it: the triangles are filled without holes, the edges are straight and the
 * triangles that share a corner meet there), after 600 large triangles drawn one after the other (a grey triangle on the screen for a while) whose frames are printed. */
#include "pcheck.h"
static void run(unsigned char c) { GPU_CMD = c; while (GPU_STATUS & GPU_BUSY) ; }
static void tri(int x0, int y0, int x1, int y1, int x2, int y2, unsigned c)
{
    GPU_X0 = x0; GPU_Y0 = y0; GPU_X1 = x1; GPU_Y1 = y1; GPU_X2 = x2; GPU_Y2 = y2; GPU_COLOR = c; run(GPU_TRI);
}
int main(void)
{
    unsigned i, f0, f1;
    GPU_DRAW = 0; GPU_COLOR = 0x25; run(GPU_CLS);
    GPU_SHOW = 0; GPU_MODE = 1;
    f0 = GPU_FRAME;
    for (i = 0; i < 600; i++) tri(10, 10, 310, 20, 160, 230, 0x92);       /* a large triangle (about 33,000 pixels) 600 times */
    f1 = GPU_FRAME;
    GPU_COLOR = 0x25; run(GPU_CLS);
    tri(10, 10, 150, 20, 70, 100, 0xE0);                   /* red */
    tri(160, 8, 310, 60, 200, 110, 0x1C);                  /* green */
    tri(20, 230, 60, 130, 150, 215, 0x03);                 /* blue */
    tri(170, 235, 250, 120, 315, 225, 0xFC);               /* yellow */
    tri(100, 120, 220, 140, 150, 200, 0xFF);               /* white, in the middle */
    tri(-30, 200, 30, 150, 40, 260, 0xE3);                 /* magenta, clipped at the left and the bottom */
    tri(300, -20, 360, 40, 330, 30, 0x1F);                 /* cyan, clipped at the top and the right */
    dbg("frames "); dbgn(f1 - f0); dbg("\n");
    finish("p8008g");
    return 0;
}
