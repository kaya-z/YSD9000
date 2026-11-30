/* ============================================================
 * YSD9000_poc  tests/periph/p8008r.c
 * Version : 0.1.0
 * Date    : 2026-11-30
 * History :
 *   0.1.0  2026-11-30  Initial release.
 * ============================================================ */
/* YSD8008 GPU: the switch of the surface (SHOW) and the screen.  The surface 0 is shown; then SHOW = 1; as soon as FLIP goes to 0 (the surface 1 must be shown from this frame
 * on) the old surface (0) is cleared at once.  A clear is faster than the screen: if the screen still read the old surface in that frame (the surface of a frame was taken before the
 * register SHOW had changed), the upper part of the picture would be gone.  The testbench records the TMDS symbols from the start (-tmdsall) and tests/periph/switch_check.py checks that
 * every frame is exactly the surface 0 or exactly the surface 1 (first the surface 0, then the surface 1). */
#include "pcheck.h"

static void run(unsigned char c) { GPU_CMD = c; while (GPU_STATUS & GPU_BUSY) ; }
static void cls(unsigned c) { GPU_COLOR = c; run(GPU_CLS); }
static void fill(int x0, int y0, int x1, int y1, unsigned c) { GPU_X0 = x0; GPU_Y0 = y0; GPU_X1 = x1; GPU_Y1 = y1; GPU_COLOR = c; run(GPU_FILL); }
static void waitframes(unsigned n)
{
    unsigned f0 = GPU_FRAME; long t = 0;
    while ((unsigned)(GPU_FRAME - f0) < n && t < 3000000L) t++;
}
int main(void)
{
    long t = 0;
    CHECK(GPU_ID == 0x8008);
    GPU_DRAW = 0; cls(0x20); fill(40, 40, 279, 110, 0xE0);                         /* the surface 0: a band in the upper half */
    GPU_DRAW = 1; cls(0x40); fill(40, 40, 279, 199, 0x1C); fill(100, 100, 199, 139, 0xFC);          /* the surface 1 */
    GPU_SHOW = 0; GPU_MODE = 1;
    waitframes(4);
    GPU_SHOW = 1;
    while ((GPU_STATUS & GPU_FLIP) && t < 3000000L) t++;                          /* the surface 1 is shown from this frame on */
    CHECK((GPU_STATUS & GPU_FLIP) == 0);
    GPU_DRAW = 0; cls(0x00);                                                        /* at once: the old surface is cleared */
    waitframes(4);
    finish("p8008r");
    return 0;
}
