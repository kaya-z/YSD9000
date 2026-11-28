/* ============================================================
 * YSD9000_poc  tests/periph/p8007r.c
 * Version : 0.1.0
 * Date    : 2026-11-28
 * History :
 *   0.1.0  2026-11-28  Initial release.
 * ============================================================ */
/* YSD8007 NPU: random data through many GEMV / ARGMAX / RELU runs (sizes, shifts, flags, odd output addresses, garbage in the row padding and in the
 * x tail).  The program prints a hash of everything it reads back (results, the memory around them, STATUS, CYCLES): the simulator and the RTL must
 * print the same line (tests/run_tests.sh compares them). */
#include "pcheck.h"

static unsigned lfsr = 0xACE1u;
static unsigned rnd(void) { lfsr = (lfsr >> 1) ^ (unsigned)(-(int)(lfsr & 1u) & 0xB400u); return lfsr; }
static unsigned hash = 0x1234u, runs, errs;
static void mix(unsigned v) { hash = (hash * 31u) ^ v ^ (hash >> 11); }
static void fill(unsigned a, unsigned n) { NPU_ADDR = a; while (n--) NPU_DATAB = (unsigned char)rnd(); }
static void fillv(unsigned a, unsigned n, unsigned char v) { NPU_ADDR = a; while (n--) NPU_DATAB = v; }
static void absorb(unsigned a, unsigned n) { NPU_ADDR = a; while (n--) mix(NPU_DATAB); }
static void go(unsigned char c)
{
    NPU_CMD = c;
    while (NPU_STATUS & NPU_BUSY) ;
    mix(NPU_STATUS); mix(NPU_CYCLES); mix(NPU_RESULT); mix((unsigned)NPU_RESMAX);
    if (NPU_STATUS & NPU_ERR) errs++;
    NPU_STATUS = 7;
    runs++;
}

int main(void)
{
    static const unsigned ns[6] = { 1, 7, 8, 9, 23, 64 };
    static const unsigned ms[3] = { 1, 2, 3 };
    static const unsigned sh[3] = { 0, 3, 9 };
    unsigned i, j, f, s, k;
    for (i = 0; i < 6; i++)
        for (j = 0; j < 3; j++)
            for (f = 0; f < 8; f++)
                for (s = 0; s < 3; s++) {
                    unsigned n = ns[i], m = ms[j], cp = (n + 7) & ~7u;
                    unsigned yb = 0x2000 + ((rnd() & 7) | ((f & 4) ? 0 : 0));
                    fill(0x0000, 8 * 3 * 8 + 8);                          /* A, with garbage in the padding */
                    fill(0x1000, 72);                                     /* x, with garbage after COLS */
                    fill(0x3000, 16);                                     /* bias */
                    fillv(0x2000, 40, 0xA5);
                    NPU_A_BASE = 0; NPU_X_BASE = 0x1000; NPU_Y_BASE = yb; NPU_B_BASE = 0x3000;
                    NPU_ROWS = m; NPU_COLS = n; NPU_SHIFT = sh[s]; NPU_FLAGS = f;
                    (void)cp;
                    go(NPU_GEMV);
                    absorb(0x2000, 40);
                }
    for (i = 0; i < 6; i++)
        for (k = 0; k < 3; k++) {
            unsigned n = ns[i];
            fill(0x1000, 72);
            if (k == 1) fillv(0x1000, n, 0x80);                           /* all equal (and the minimum) */
            NPU_X_BASE = 0x1000; NPU_COLS = n; NPU_Y_BASE = 0x2000 + 8 * k;
            fillv(0x2000, 80, 0xA5);
            go(NPU_ARGMAX);
            NPU_X_BASE = 0x1000;
            go(NPU_RELU_CMD);
            absorb(0x2000, 80);
            absorb(0x1000, 72);
        }
    dbg("p8007r hash "); dbgn(hash); dbg(" runs "); dbgn(runs); dbg(" errors "); dbgn(errs); dbg("\n");
    finish("p8007r");
    return 0;
}
