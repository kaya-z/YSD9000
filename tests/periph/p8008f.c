/* ============================================================
 * YSD9000_poc  tests/periph/p8008f.c
 * Version : 0.1.0
 * Date    : 2026-11-29
 * History :
 *   0.1.0  2026-11-29  Initial release.
 * ============================================================ */
/* YSD8008 GPU stage 4 (docs/YSD8008.md 1.0): the command queue (QUEUE, FD7A).  With the queue on, a command written while the GPU is busy waits (8 at most) with the values of
 * the registers at that moment; the registers can be written at once for the next command.  Checks: when the queue can be switched on, the order and the values of the queued
 * commands (the registers changed after the CMD, the surface DRAW), the full queue of 4 (ERR, the command is dropped), BLIT while busy (ERR), ABORT, PEEK while busy, the queue off again; then the same random
 * commands with the queue (surface 0) and without (surface 1): the windows of the two surfaces must be the same, and the hash of the window is printed (simulator = RTL). */
#include "pcheck.h"

#define WW 64
#define WH 40

static unsigned lfsr = 0xACE1u;
static unsigned rnd(void) { lfsr = (lfsr >> 1) ^ (unsigned)(-(int)(lfsr & 1u) & 0xB400u); return lfsr; }

static void waitidle(void) { while (GPU_STATUS & GPU_BUSY) ; }
static void run(unsigned char c) { GPU_CMD = c; waitidle(); }
static void waddr(long a) { GPU_WADDR_L = (unsigned)(a & 0xFFFF); GPU_WADDR_H = (unsigned char)((a >> 16) & 1); }
static unsigned char pix(int s, int x, int y) { GPU_DRAW = s; waddr((long)y * 320 + x); run(GPU_PEEK); return GPU_PDATA; }
static void cls(unsigned s, unsigned c) { GPU_DRAW = s; GPU_COLOR = c; run(GPU_CLS); }
static void fillregs(int x0, int y0, int x1, int y1, unsigned c) { GPU_X0 = x0; GPU_Y0 = y0; GPU_X1 = x1; GPU_Y1 = y1; GPU_COLOR = c; }
static void clearflags(void) { GPU_STATUS = GPU_DONE | GPU_ERR; }
static unsigned qcount(void) { return (GPU_QUEUE >> 8) & 15; }

int main(void)
{
    int x, y, ok; unsigned n, k, hsh = 0x4321u, bad;
    CHECK(GPU_ID == 0x8008);
    CHECK((GPU_FEATURES & 64) == 64);
    CHECK(GPU_QUEUE == 0);

    /* ---- the queue on and off (only while idle) */
    GPU_QUEUE = GPU_QEN; CHECK((GPU_QUEUE & 1) == 1 && qcount() == 0);
    GPU_QUEUE = 0; CHECK((GPU_QUEUE & 1) == 0);
    GPU_QUEUE = GPU_QEN;
    cls(0, 0x10); cls(1, 0x20);

    /* ---- the order and the values: a long command, then three small ones with the registers changed after each CMD */
    GPU_DRAW = 0; GPU_COLOR = 0x30; GPU_CMD = GPU_CLS;               /* runs for a while */
    CHECK((GPU_STATUS & GPU_BUSY) != 0);
    fillregs(5, 5, 14, 9, 0x41); GPU_CMD = GPU_FILL; CHECK(qcount() == 1);        /* waits */
    fillregs(8, 7, 20, 12, 0x42); GPU_CMD = GPU_FILL;                              /* over the first one */
    GPU_DRAW = 1; fillregs(30, 30, 40, 35, 0x43); GPU_CMD = GPU_FILL;              /* the other surface */
    GPU_DRAW = 0; fillregs(0, 0, 0, 0, 0x99);                                      /* changed after the CMD: no effect on the queued ones */
    CHECK(qcount() >= 1);
    waitidle(); CHECK(qcount() == 0);
    CHECK((GPU_STATUS & GPU_ERR) == 0); clearflags();
    CHECK(pix(0, 0, 0) == 0x30 && pix(0, 5, 5) == 0x41 && pix(0, 7, 6) == 0x41 && pix(0, 14, 9) == 0x42 && pix(0, 8, 7) == 0x42 && pix(0, 20, 12) == 0x42 && pix(0, 21, 13) == 0x30);     /* (the second over the first) */
    CHECK(pix(1, 30, 30) == 0x43 && pix(1, 40, 35) == 0x43 && pix(1, 0, 0) == 0x20 && pix(0, 30, 30) == 0x30);

    /* ---- the queue is full: 4 wait, the 5th is dropped with ERR */
    GPU_DRAW = 0; GPU_COLOR = 0x50; GPU_CMD = GPU_CLS;
    for (k = 0; k < 4; k++) { fillregs(k * 4, 20, k * 4 + 3, 20, 0x60 + k); GPU_CMD = GPU_HSPAN; }
    CHECK(qcount() >= 3);
    GPU_COLOR = 0x77; GPU_CMD = GPU_HSPAN;                                         /* one too many */
    CHECK((GPU_STATUS & GPU_ERR) != 0 || qcount() < 4);                            /* (if the first command is over, there was room) */
    waitidle(); clearflags();
    ok = 1; for (k = 0; k < 4; k++) if (pix(0, k * 4, 20) != 0x60 + k && pix(0, k * 4, 20) != 0x77) ok = 0;
    CHECK(ok);

    /* ---- ABORT empties the queue */
    cls(0, 0x10);
    GPU_COLOR = 0x50; GPU_CMD = GPU_CLS;
    fillregs(1, 1, 5, 5, 0x66); GPU_CMD = GPU_FILL; GPU_CMD = GPU_FILL;
    GPU_CTRL = 1;                                                                  /* ABORT */
    waitidle(); CHECK(qcount() == 0); clearflags();
    CHECK(pix(0, 1, 1) == 0x10 || pix(0, 1, 1) == 0x50);                           /* the queued FILLs did not run */
    CHECK(pix(0, 3, 3) != 0x66);

    /* ---- PEEK and BLIT while busy are an error (they need an idle GPU) */
    GPU_COLOR = 0x50; GPU_CMD = GPU_CLS;
    GPU_CMD = GPU_PEEK; CHECK((GPU_STATUS & GPU_ERR) != 0); clearflags();
    GPU_SRC = 0; GPU_W = 4; GPU_H = 4; GPU_X0 = 0; GPU_Y0 = 0; GPU_CMD = GPU_BLIT; CHECK((GPU_STATUS & GPU_ERR) != 0);
    waitidle(); clearflags();

    /* ---- the queue off again while idle: a command while busy is an error as before */
    GPU_QUEUE = 0; CHECK((GPU_QUEUE & 1) == 0);
    GPU_COLOR = 0x50; GPU_CMD = GPU_CLS; CHECK((GPU_STATUS & GPU_BUSY) != 0);
    GPU_CMD = GPU_CLS; CHECK((GPU_STATUS & GPU_ERR) != 0);
    waitidle(); clearflags();

    /* ---- the same random commands with the queue (surface 0) and without (surface 1): the same windows */
    for (n = 0; n < 2; n++) {                                                      /* n = 0: the queue, n = 1: no queue */
        unsigned s = n;
        GPU_QUEUE = n == 0 ? GPU_QEN : 0;
        cls(s, 0x11);
        lfsr = 0xBEEFu;
        for (k = 0; k < 60; k++) {
            unsigned op = rnd() % 7; int dx = (int)(rnd() % 90) - 12, dy = (int)(rnd() % 50) - 8, w = rnd() % 30, h = rnd() % 15;
            if (n == 0) { if (op >= 5) waitidle(); else while (GPU_QUEUE & GPU_QFULL) ; }          /* BLIT needs an idle GPU */
            GPU_DRAW = s; GPU_COLOR = 1 + (rnd() % 250);
            if (op == 0) { GPU_X0 = dx; GPU_Y0 = dy; GPU_X1 = dx + w; GPU_Y1 = dy + h; GPU_CMD = GPU_LINE; }
            else if (op == 1) { fillregs(dx, dy, dx + w, dy + h, 1 + (rnd() % 250)); GPU_CMD = GPU_FILL; }
            else if (op == 2) { GPU_X0 = dx; GPU_X1 = dx + w; GPU_Y0 = dy; GPU_CMD = GPU_HSPAN; }
            else if (op == 3) { GPU_X0 = dx; GPU_Y0 = dy; GPU_X1 = dx + w; GPU_Y1 = dy + 3; GPU_X2 = dx + 5; GPU_Y2 = dy + h; GPU_CMD = GPU_TRI; }
            else if (op == 4) { GPU_X0 = dx; GPU_Y0 = dy; GPU_X1 = dx + w; GPU_Y1 = dy + 3; GPU_X2 = dx + 5; GPU_Y2 = dy + h; GPU_RAMP = 100; GPU_CMD = GPU_TRIA; }
            else { GPU_SRC = s; GPU_SX = (int)(rnd() % 60) - 5; GPU_SY = (int)(rnd() % 30) - 5; GPU_W = w; GPU_H = h; GPU_X0 = dx; GPU_Y0 = dy; GPU_CMD = op == 5 ? GPU_BLIT : GPU_BLITK; }
            if (n == 1) waitidle();
        }
        waitidle(); CHECK(qcount() == 0); CHECK((GPU_STATUS & GPU_ERR) == 0); clearflags();
    }
    GPU_QUEUE = 0;
    bad = 0;
    for (y = 0; y < WH; y++) for (x = 0; x < WW; x++) {
        unsigned char a = pix(0, x, y), b = pix(1, x, y);
        if (a != b) bad++;
        hsh = (hsh * 31u) ^ a ^ (hsh >> 11);
    }
    dbg("p8008f bad "); dbgn(bad); dbg("\n");
    CHECK(bad == 0);
    dbg("p8008f hash "); dbgn(hsh); dbg("\n");
    finish("p8008f");
    return 0;
}
