/* ============================================================
 * YSD9000_poc  tests/periph/p8008w.c
 * Version : 0.1.0
 * Date    : 2026-11-30
 * History :
 *   0.1.0  2026-11-30  Initial release.
 * ============================================================ */
/* YSD8008 GPU window for programs (SORA F_GPU, docs/YSD8008.md 7): the registers are also at FED40-FED7F (the frame FE, the page that SORA maps for a program with F_GPU or
 * F_NPU).  The page F (logical F000-FFFF) is mapped to the frame FE instead of the I/O frame FF: the GPU registers at the same logical addresses FD40-FD7F are then the alias.
 * The ID, the features, a FILL and a PEEK through the alias; then the page F is mapped back (the serial port is in the I/O frame) and the results are checked. */
#include "pcheck.h"

static void map_page_f(unsigned frame_attr)                /* page F -> a frame (0xC0FF: the I/O frame, 0xC0FE: the frame FE) */
{
    __asm__ volatile (
        "mov r3,#0x1F\n mov r4,%0\n mapw r3,r4\n" : : "r"(frame_attr) : "r3", "r4", "memory");
}
int main(void)
{
    unsigned id, feat, px0, px1; unsigned char a, b;
    GPU_DRAW = 0;                                           /* (the I/O frame: the registers at FFD40) */
    GPU_COLOR = 0x11; GPU_CMD = GPU_CLS; while (GPU_STATUS & GPU_BUSY) ;
    map_page_f(0xC0FE);                                      /* the alias */
    id = GPU_ID; feat = GPU_FEATURES;
    GPU_DRAW = 0; GPU_X0 = 10; GPU_Y0 = 10; GPU_X1 = 19; GPU_Y1 = 14; GPU_COLOR = 0x77; GPU_CMD = GPU_FILL; while (GPU_STATUS & GPU_BUSY) ;
    GPU_WADDR_L = 12 * 320 + 15; GPU_WADDR_H = 0; GPU_CMD = GPU_PEEK; while (GPU_STATUS & GPU_BUSY) ; a = GPU_PDATA;
    GPU_WADDR_L = 12 * 320 + 25; GPU_WADDR_H = 0; GPU_CMD = GPU_PEEK; while (GPU_STATUS & GPU_BUSY) ; b = GPU_PDATA;
    map_page_f(0xC0FF);                                      /* the I/O frame again */
    px0 = a; px1 = b;
    CHECK(id == 0x8008);
    CHECK((feat & 255) == 255);
    CHECK(px0 == 0x77 && px1 == 0x11);
    dbg("p8008w alias id "); dbgn(id); dbg(" features "); dbgn(feat); dbg(" px "); dbgn(px0); dbg(" "); dbgn(px1); dbg("\n");
    finish("p8008w");
    return 0;
}
