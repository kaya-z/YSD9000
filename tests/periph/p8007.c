/* ============================================================
 * YSD9000_poc  tests/periph/p8007.c
 * Version : 0.1.0
 * Date    : 2026-11-28
 * History :
 *   0.1.0  2026-11-28  Initial release.
 * ============================================================ */
/* YSD8007 NPU against docs/YSD8007.md: ID, memory window (byte / word, auto-increment), GEMV (rounding, saturation, ReLU, bias, OUT32),
 * ARGMAX, RELU, timing (CYCLES, BUSY), errors, the BUSY window, ABORT. */
#include "pcheck.h"

static void wr(unsigned a, const signed char *p, unsigned n) { NPU_ADDR = a; while (n--) NPU_DATAB = (unsigned char)*p++; }
static signed char rd8(unsigned a) { NPU_ADDR = a; return (signed char)NPU_DATAB; }
static void run(unsigned char c) { NPU_CMD = c; while (NPU_STATUS & NPU_BUSY) ; }
static long rd32(unsigned a) { NPU_ADDR = a; unsigned lo = NPU_DATAW; unsigned hi = NPU_DATAW; return ((long)(int)hi << 16) | lo; }

int main(void)
{
    static const signed char A[6] = { 1, 2, 3, -4, 5, -6 };      /* 2 x 3 */
    static const signed char X[3] = { 10, -20, 30 };
    /* row 0: 10 - 40 + 90 = 60; row 1: -40 - 100 - 180 = -320 */
    int i;
    CHECK(NPU_ID == 0x8007);
    CHECK(NPU_MACS == 8 && NPU_MEMSZ == 0x80);
    CHECK(NPU_STATUS == 0 && NPU_CMD == 0 && NPU_ADDR == 0);
    /* ---- the memory window: byte auto-increment, word window, wrap, bit 15 */
    NPU_ADDR = 0x100; NPU_DATAB = 0x11; NPU_DATAB = 0x22;
    CHECK(NPU_ADDR == 0x102);
    NPU_ADDR = 0x100;
    CHECK(NPU_DATAW == 0x2211 && NPU_ADDR == 0x102);
    NPU_DATAW = 0xBEEF;                                          /* writes at 0x102, 0x103 */
    CHECK(NPU_ADDR == 0x104);
    NPU_ADDR = 0x102;
    CHECK(NPU_DATAB == 0xEF && NPU_DATAB == 0xBE);
    NPU_ADDR = 0xFFFF;
    CHECK(NPU_ADDR == 0x7FFF);
    NPU_DATAB = 0x5A;
    CHECK(NPU_ADDR == 0);
    /* ---- a word across a word boundary of the memory (the upper byte is the next byte) */
    NPU_ADDR = 0x107; NPU_DATAW = 0xABCD;
    CHECK(NPU_ADDR == 0x109);
    NPU_ADDR = 0x107; CHECK(NPU_DATAB == 0xCD && NPU_DATAB == 0xAB);
    NPU_ADDR = 0x107; CHECK(NPU_DATAW == 0xABCD);
    /* ---- parameter registers: masks */
    NPU_SHIFT = 0xFFFF; CHECK(NPU_SHIFT == 31);
    NPU_FLAGS = 0xFFFF; CHECK(NPU_FLAGS == 7);
    NPU_SHIFT = 0; NPU_FLAGS = 0;
    /* ---- GEMV: 2 x 3, no shift, saturation: 60 and -320 -> 60 and -128 */
    wr(0x0000, A, 3); wr(0x0008, A + 3, 3); wr(0x0100, X, 3);          /* the rows are padded to 8 bytes */
    NPU_A_BASE = 0; NPU_X_BASE = 0x100; NPU_Y_BASE = 0x200; NPU_ROWS = 2; NPU_COLS = 3;
    NPU_CMD = NPU_GEMV;                                          /* (8 clocks: BUSY is checked with a long command below) */
    while (NPU_STATUS & NPU_BUSY) ;
    CHECK((NPU_STATUS & 7) == NPU_DONE);
    CHECK(NPU_CYCLES == 3 + 2 * (1 + 8 + 1));                    /* 3 + ROWS * (G + 8 + W), G = 1, W = 1 */
    CHECK(rd8(0x200) == 60 && rd8(0x201) == -128);
    NPU_STATUS = NPU_DONE;
    CHECK(NPU_STATUS == 0);
    /* ---- shift with rounding and ReLU: 60 >> 3 = (60 + 4) >> 3 = 8; -320: (-320 + 4) >> 3 = -40 (arithmetic) / ReLU -> 0 */
    NPU_SHIFT = 3; run(NPU_GEMV);
    CHECK(rd8(0x200) == 8 && rd8(0x201) == -40);
    NPU_FLAGS = NPU_F_RELU; run(NPU_GEMV);
    CHECK(rd8(0x200) == 8 && rd8(0x201) == 0);
    /* ---- bias (INT32 at 0x300: 1000, -5) and OUT32 */
    NPU_ADDR = 0x300; NPU_DATAW = 1000; NPU_DATAW = 0; NPU_DATAW = (unsigned)-5; NPU_DATAW = 0xFFFF;
    NPU_B_BASE = 0x300; NPU_FLAGS = NPU_F_BIAS | NPU_F_OUT32; NPU_SHIFT = 0; run(NPU_GEMV);
    CHECK(rd32(0x200) == 1060L && rd32(0x204) == -325L && NPU_CYCLES == 3 + 2 * (1 + 8 + 4));      /* OUT32: W = 4 */
    NPU_FLAGS = NPU_F_BIAS; NPU_SHIFT = 4; run(NPU_GEMV);        /* 1060: (1060 + 8) >> 4 = 66 -> saturates at 127? no: 66 */
    CHECK(rd8(0x200) == 66 && rd8(0x201) == -20);                /* (-325 + 8) >> 4 = -20 (arithmetic shift of -317) */
    /* ---- timing: a longer GEMV (5 x 20: G = 3, 3 + 5 * (3 + 8 + 1) = 63 clocks) */
    NPU_ROWS = 5; NPU_COLS = 20; NPU_SHIFT = 0; NPU_FLAGS = 0; run(NPU_GEMV);
    CHECK(NPU_CYCLES == 63 && (NPU_STATUS & NPU_ERR) == 0);
    NPU_STATUS = 7;
    /* ---- ARGMAX: first maximum, negative values */
    { static const signed char V[5] = { -7, 9, 3, 9, -128 };
      wr(0x400, V, 5); NPU_X_BASE = 0x400; NPU_COLS = 5; run(NPU_ARGMAX);
      CHECK(NPU_RESULT == 1 && NPU_RESMAX == 9 && NPU_CYCLES == 8);
      static const signed char W[3] = { -5, -3, -9 };
      wr(0x400, W, 3); NPU_COLS = 3; run(NPU_ARGMAX);
      CHECK(NPU_RESULT == 1 && NPU_RESMAX == -3); }
    /* ---- RELU, in place and apart */
    { static const signed char V[4] = { -1, 2, -3, 4 };
      wr(0x500, V, 4); NPU_X_BASE = 0x500; NPU_Y_BASE = 0x500; NPU_COLS = 4; run(NPU_RELU_CMD);
      CHECK(rd8(0x500) == 0 && rd8(0x501) == 2 && rd8(0x502) == 0 && rd8(0x503) == 4 && NPU_CYCLES == 6); }
    NPU_STATUS = 7;
    /* ---- errors: nothing is written, DONE and ERR are set, no BUSY */
    wr(0x600, X, 3);
    NPU_Y_BASE = 0x600; NPU_X_BASE = 0x100; NPU_A_BASE = 0; NPU_ROWS = 0; NPU_COLS = 3; NPU_FLAGS = 0;
    NPU_CMD = NPU_GEMV;
    CHECK((NPU_STATUS & 7) == (NPU_DONE | NPU_ERR) && NPU_CYCLES == 0);
    CHECK(rd8(0x600) == 10);
    NPU_STATUS = 7;
    NPU_ROWS = 2; NPU_A_BASE = 0x7FF8; NPU_CMD = NPU_GEMV;          /* A runs out of the memory (2 rows of 8 bytes) */
    CHECK((NPU_STATUS & 7) == (NPU_DONE | NPU_ERR));
    NPU_STATUS = 7;
    NPU_A_BASE = 0x0001; NPU_CMD = NPU_GEMV;                     /* A is not on an 8 byte boundary */
    CHECK((NPU_STATUS & 7) == (NPU_DONE | NPU_ERR));
    NPU_STATUS = 7; NPU_A_BASE = 0;
    NPU_CMD = 9;                                                 /* no such command */
    CHECK((NPU_STATUS & 7) == (NPU_DONE | NPU_ERR) && NPU_CMD == 9);
    NPU_STATUS = 7;
    /* ---- a command while BUSY is an error and does not disturb the running one; ABORT clears BUSY */
    NPU_A_BASE = 0; NPU_ROWS = 40; NPU_COLS = 200; NPU_X_BASE = 0x100; NPU_Y_BASE = 0x700; NPU_CMD = NPU_GEMV;
    CHECK(NPU_STATUS & NPU_BUSY);
    NPU_ROWS = 1;                                                /* ignored while BUSY */
    CHECK(NPU_ROWS == 40);
    CHECK(NPU_ADDR == 0 && NPU_DATAB == 0);                      /* the window is closed while BUSY */
    NPU_CMD = NPU_ARGMAX;
    CHECK(NPU_STATUS & NPU_ERR);
    NPU_CTRL = 1;
    CHECK((NPU_STATUS & NPU_BUSY) == 0);
    NPU_STATUS = 7;
    /* ---- reset values of the registers other than those checked above are 0 (spot check after use is not defined): the window works again */
    NPU_ADDR = 0x10; NPU_DATAB = 0x77; NPU_ADDR = 0x10;
    CHECK(NPU_DATAB == 0x77);
    (void)i;
    finish("p8007");
    return 0;
}
