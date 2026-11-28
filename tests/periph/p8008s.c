/* ============================================================
 * YSD9000_poc  tests/periph/p8008s.c
 * Version : 0.1.0
 * Date    : 2026-11-29
 * History :
 *   0.1.0  2026-11-29  Initial release.
 * ============================================================ */
/* YSD8008 GPU on the board: the picture is shown while 3000 full-screen BLITs (surface 0 onto itself) load the SDRAM; the frames of the screen that passed are printed. */
#include "pcheck.h"
static void run(unsigned char c) { GPU_CMD = c; while (GPU_STATUS & GPU_BUSY) ; }
static void fill(int x0, int y0, int x1, int y1, unsigned c) { GPU_X0 = x0; GPU_Y0 = y0; GPU_X1 = x1; GPU_Y1 = y1; GPU_COLOR = c; run(GPU_FILL); }
int main(void)
{
    unsigned i, f0, f1;
    GPU_DRAW = 0; GPU_COLOR = 0x25; run(GPU_CLS);
    fill(10, 10, 100, 60, 0xE0); fill(300, 200, 319, 239, 0x1C); fill(150, 90, 152, 150, 0xFC);
    for (i = 0; i < 320; i += 20) { GPU_X0 = 160; GPU_Y0 = 120; GPU_X1 = i; GPU_Y1 = 0; GPU_COLOR = 0x1C + i; run(GPU_LINE); }
    GPU_SHOW = 0; GPU_MODE = 1;
    f0 = GPU_FRAME;
    for (i = 0; i < 3000; i++) {
        GPU_SRC = 0; GPU_SX = 0; GPU_SY = 0; GPU_W = 320; GPU_H = 240; GPU_X0 = 0; GPU_Y0 = 0; GPU_COLOR = 0; run(GPU_BLIT);
    }
    f1 = GPU_FRAME;
    dbg("frames "); dbgn(f1 - f0); dbg("\n");
    finish("p8008s");
    return 0;
}
