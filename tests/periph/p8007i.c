/* ============================================================
 * YSD9000_poc  tests/periph/p8007i.c
 * Version : 0.1.0
 * Date    : 2026-11-28
 * History :
 *   0.1.0  2026-11-28  Initial release.
 * ============================================================ */
/* YSD8007 NPU GEMV16 (docs/YSD8007.md 0.5): INT16 elements, 4 to a local word.  Directed checks against a C reference (small values: the sums fit 32 bits;
 * Q15 products, rounding, ReLU, saturation, bias, OUT32, the masked tail of the last word, CYCLES, the errors), then random full-range data (48 bit sums)
 * through many runs: the program prints a hash of everything it reads back; the simulator and the RTL must print the same line (tests/run_tests.sh). */
#include "pcheck.h"

static unsigned lfsr = 0xACE1u;
static unsigned rnd(void) { lfsr = (lfsr >> 1) ^ (unsigned)(-(int)(lfsr & 1u) & 0xB400u); return lfsr; }
static unsigned hash = 0x1234u, runs, errs;
static void mix(unsigned v) { hash = (hash * 31u) ^ v ^ (hash >> 11); }
static void put16(unsigned a, int v) { NPU_ADDR = a; NPU_DATAB = (unsigned char)v; NPU_DATAB = (unsigned char)(v >> 8); }
static int get16(unsigned a) { NPU_ADDR = a; { unsigned lo = NPU_DATAB; unsigned hi = NPU_DATAB; return (int)((hi << 8) | lo); } }
static long get32(unsigned a) { NPU_ADDR = a; { unsigned lo = NPU_DATAW; unsigned hi = NPU_DATAW; return ((long)(int)hi << 16) | lo; } }
static void run(unsigned char c) { NPU_CMD = c; while (NPU_STATUS & NPU_BUSY) ; }
static void setup(unsigned a, unsigned x, unsigned y, unsigned m, unsigned n, unsigned sh, unsigned fl)
{
    NPU_A_BASE = a; NPU_X_BASE = x; NPU_Y_BASE = y; NPU_ROWS = m; NPU_COLS = n; NPU_SHIFT = sh; NPU_FLAGS = fl;
}
/* the reference: one row of an M x N product of small values, the same requantisation (32 bits are enough here) */
static int ref16(const int *a, const int *x, unsigned n, long bias, unsigned sh, unsigned relu)
{
    long acc = bias; unsigned j; long v;
    for (j = 0; j < n; j++) acc += (long)a[j] * x[j];
    v = acc;
    if (sh) v = (acc + (1L << (sh - 1))) >> sh;
    if (relu && v < 0) v = 0;
    return v > 32767L ? 32767 : v < -32768L ? -32768 : (int)v;
}

int main(void)
{
    static const int A[2][5] = { { 100, -200, 300, -400, 500 }, { -7, 8, -9, 10, -11 } };
    static const int X[5] = { 1000, 2000, -3000, 4000, 5000 };
    unsigned i, j, f, n, m;
    int ok;
    CHECK(NPU_ID == 0x8007);
    CHECK((NPU_FEATURES & 3) == 3);
    /* ---- 2 x 5: G16 = 2 words per row (the tail of the second word is garbage that must not count) */
    for (i = 0; i < 2; i++) { for (j = 0; j < 8; j++) put16(0x0000 + 16 * i + 2 * j, j < 5 ? A[i][j] : 0x7FFF); }
    for (j = 0; j < 8; j++) put16(0x0100 + 2 * j, j < 5 ? X[j] : 0x7FFF);
    setup(0x0000, 0x0100, 0x0200, 2, 5, 0, 0);
    run(NPU_GEMV16);
    CHECK((NPU_STATUS & 7) == NPU_DONE);
    CHECK(NPU_CYCLES == 3 + 2 * (2 + 8 + 2));                    /* 3 + ROWS * (G16 + 8 + W), G16 = 2, W = 2 */
    CHECK(get16(0x0200) == -32768);                              /* 100*1000 - 200*2000 - 300*3000 - 400*4000 + 500*5000 = -300000: saturates */
    NPU_STATUS = 7;
    {
        int a0[5], x0[5];
        for (j = 0; j < 5; j++) { a0[j] = A[0][j]; x0[j] = X[j]; }
        CHECK(get16(0x0200) == ref16(a0, x0, 5, 0, 0, 0));
    }
    /* ---- shift with rounding, ReLU, bias */
    {
        int a0[5], a1[5], x0[5], y0, y1;
        for (j = 0; j < 5; j++) { a0[j] = A[0][j]; a1[j] = A[1][j]; x0[j] = X[j]; }
        NPU_SHIFT = 6; run(NPU_GEMV16);
        y0 = ref16(a0, x0, 5, 0, 6, 0); y1 = ref16(a1, x0, 5, 0, 6, 0);
        CHECK(get16(0x0200) == y0); CHECK(get16(0x0202) == y1);
        NPU_STATUS = 7;
        NPU_SHIFT = 6; NPU_FLAGS = NPU_F_RELU; run(NPU_GEMV16);
        y0 = ref16(a0, x0, 5, 0, 6, 1); y1 = ref16(a1, x0, 5, 0, 6, 1);
        CHECK(get16(0x0200) == y0); CHECK(get16(0x0202) == y1);
        NPU_STATUS = 7;
        put16(0x0300, 1000); put16(0x0302, 0); put16(0x0304, -2000); put16(0x0306, -1);        /* the biases (INT32) */
        NPU_B_BASE = 0x0300; NPU_SHIFT = 3; NPU_FLAGS = NPU_F_BIAS; run(NPU_GEMV16);
        y0 = ref16(a0, x0, 5, 1000L, 3, 0); y1 = ref16(a1, x0, 5, -2000L, 3, 0);
        CHECK(get16(0x0200) == y0); CHECK(get16(0x0202) == y1);
        NPU_STATUS = 7;
    }
    /* ---- Q15: 0.5 * 0.5 = 0.25 (0x4000 * 0x4000 >> 15 = 0x2000); the saturation of the extremes */
    put16(0x0000, 0x4000); put16(0x0100, 0x4000);
    setup(0x0000, 0x0100, 0x0200, 1, 1, 15, 0); run(NPU_GEMV16);
    CHECK(get16(0x0200) == 0x2000);
    put16(0x0000, -32768); put16(0x0100, -32768);                /* (-1) * (-1) = 1.0 = 0x8000: saturates to 0x7FFF */
    run(NPU_GEMV16);
    CHECK(get16(0x0200) == 0x7FFF);
    put16(0x0000, -32768); put16(0x0100, 32767);
    run(NPU_GEMV16);
    CHECK(get16(0x0200) == -32767);                              /* (-32768 * 32767 + 16384) >> 15 = floor(-32766.5) = -32767 */
    NPU_STATUS = 7;
    /* ---- OUT32: the accumulator (with the bias) as it is */
    put16(0x0000, 30000); put16(0x0100, 30000);                  /* 9e8 fits 32 bits */
    NPU_SHIFT = 5; NPU_FLAGS = NPU_F_OUT32; setup(0x0000, 0x0100, 0x0200, 1, 1, 5, NPU_F_OUT32); run(NPU_GEMV16);
    CHECK(get32(0x0200) == 900000000L);
    CHECK(NPU_CYCLES == 3 + (1 + 8 + 4));
    NPU_STATUS = 7;
    /* ---- the errors: nothing is written, DONE and ERR */
    put16(0x0200, 0x1234);
    setup(0x0004, 0x0100, 0x0200, 1, 1, 0, 0); run(NPU_GEMV16);                         /* A is not on an 8 byte boundary */
    CHECK((NPU_STATUS & 7) == (NPU_DONE | NPU_ERR)); CHECK(get16(0x0200) == 0x1234); CHECK(NPU_CYCLES == 0);
    NPU_STATUS = 7;
    setup(0x0000, 0x0100, 0x0200, 1, 0, 0, 0); run(NPU_GEMV16); CHECK((NPU_STATUS & 7) == (NPU_DONE | NPU_ERR)); NPU_STATUS = 7;      /* COLS = 0 */
    setup(0x0000, 0x0100, 0x7FFF, 2, 1, 0, 0); run(NPU_GEMV16); CHECK((NPU_STATUS & 7) == (NPU_DONE | NPU_ERR)); NPU_STATUS = 7;      /* Y beyond the memory (2 x 2 bytes) */
    setup(0x0000, 0x0100, 0x7FFC, 2, 1, 0, 0); run(NPU_GEMV16); CHECK((NPU_STATUS & 7) == NPU_DONE); NPU_STATUS = 7;               /* exactly to the end */
    run(7); CHECK((NPU_STATUS & 7) == (NPU_DONE | NPU_ERR)); NPU_STATUS = 7;                                                  /* 7 is not a command */
    run(NPU_GEMV);                                                                                                           /* the INT8 GEMV still works */
    CHECK((NPU_STATUS & 7) == NPU_DONE); NPU_STATUS = 7;

    /* ---- random full-range data: 48 bit sums; the hash of what is read back */
    for (n = 1; n <= 41; n += 5)
        for (m = 1; m <= 3; m++)
            for (f = 0; f < 8; f++) {
                unsigned sh = (rnd() & 1) ? 0 : (rnd() % 32), g = (n + 3) / 4, k;
                for (k = 0; k < m * g * 4; k++) put16(0x0000 + 2 * k, (int)rnd());
                for (k = 0; k < g * 4; k++) put16(0x2000 + 2 * k, (int)rnd());
                for (k = 0; k < 2 * m; k++) put16(0x3000 + 2 * k, (int)rnd());
                setup(0x0000, 0x2000, 0x4001 + (rnd() & 1) * 2, m, n, sh, f & 7);
                NPU_B_BASE = 0x3000;
                run(NPU_GEMV16);
                mix(NPU_STATUS); mix(NPU_CYCLES); runs++;
                if (NPU_STATUS & NPU_ERR) errs++;
                NPU_STATUS = 7;
                for (k = 0; k < ((f & 4) ? 4u : 2u) * m; k += 2) mix((unsigned)get16(NPU_Y_BASE + k));
            }
    dbg("p8007i hash "); dbgn(hash); dbg(" runs "); dbgn(runs); dbg(" errors "); dbgn(errs); dbg("\n");
    finish("p8007i");
    return 0;
}
