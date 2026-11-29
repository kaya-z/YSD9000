/* ============================================================
 * YSD9000_poc  tests/periph/p8007d.c
 * Version : 0.1.0
 * Date    : 2026-11-28
 * History :
 *   0.1.0  2026-11-28  Initial release.
 * ============================================================ */
/* YSD8007 NPU DMA (docs/YSD8007.md 0.4): DMA_IN (RAM -> local memory), DMA_OUT (local -> RAM), a GEMV fed by DMA, the checks (ERR), BUSY, the
 * registers.  The clock counts of the DMA depend on the RAM (they are not compared).  The RAM address is physical (this program runs with the
 * MMU off: the logical address of a variable is its physical address). */
#include "pcheck.h"

/* the kernel map (as the boot ROM's setup_map): pages 0-7 ROM (RX), 8-B boot RAM (RW), F I/O, and the page D = the RAM frame 0x10 (physical 10000-10FFF); the MMU on */
static void map_ram(void)
{
    __asm__ volatile (
        "mfsr r0,mmuctl\n and r0,#1\n jne 4f\n"                  /* (as a kernel image of the boot loader the MMU is on and the map is the loader's: only page D is added) */
        "clr r2\n"
        "1: mov r3,r2\n or r3,#16\n mov r4,r2\n add r4,#0xF0\n cmp r2,#8\n jhs 2f\n or r4,#0xA000\n bra 3f\n"
        "2: or r4,#0xC000\n"
        "3: mapw r3,r4\n inc r2\n cmp r2,#12\n jne 1b\n"
        "mov r3,#0x1F\n mov r4,#0xC0FF\n mapw r3,r4\n"
        "4: mov r3,#0x1D\n mov r4,#0xC010\n mapw r3,r4\n"
        "mov r0,#1\n mtsr mmuctl,r0\n" : : : "memory");
}
#define BUF ((unsigned char *)0xD000)
#define src (BUF)
#define dst (BUF + 0x400)
#define PHYS(p) ((unsigned)(p) & 0x0FFF)                               /* RAM address bits 15:0 of a buffer: the physical address is 0x10000 + this */
static void run(unsigned char c) { NPU_CMD = c; while (NPU_STATUS & NPU_BUSY) ; }
static void dma(unsigned char c, unsigned char *buf, unsigned loc, unsigned len)
{
    NPU_DMA_RAM_L = PHYS(buf); NPU_DMA_RAM_H = 1; NPU_DMA_LOC = loc; NPU_DMA_LEN = len; run(c);
}
static unsigned char lb(unsigned a) { NPU_ADDR = a; return (unsigned char)NPU_DATAB; }

int main(void)
{
    unsigned i;
    map_ram();
    CHECK((NPU_FEATURES & 1) == 1);                     /* (bit1: INT16, YSD8007 0.5) */
    NPU_DMA_RAM_L = 0x1234; NPU_DMA_RAM_H = 7; NPU_DMA_LOC = 0x4568; NPU_DMA_LEN = 0x0100;
    CHECK(NPU_DMA_RAM_L == 0x1234 && NPU_DMA_RAM_H == 7 && NPU_DMA_LOC == 0x4568 && NPU_DMA_LEN == 0x0100);
    NPU_DMA_RAM_L = 0; NPU_DMA_RAM_H = 0; NPU_DMA_LOC = 0; NPU_DMA_LEN = 0;
    for (i = 0; i < 300; i++) { src[i] = (unsigned char)(i * 7 + 3); dst[i] = 0xEE; }
    /* ---- DMA_IN: 100 bytes to the local address 0x102 (not 8 byte aligned), the neighbours are untouched */
    NPU_ADDR = 0x100; NPU_DATAB = 0xA1; NPU_DATAB = 0xA2;
    NPU_ADDR = 0x166; NPU_DATAB = 0xB1; NPU_DATAB = 0xB2;
    dma(NPU_DMA_IN, &src[10], 0x102, 100);
    CHECK((NPU_STATUS & 7) == NPU_DONE);
    NPU_STATUS = NPU_DONE;
    CHECK(lb(0x100) == 0xA1 && lb(0x101) == 0xA2);
    for (i = 0; i < 100; i++) if (lb(0x102 + i) != src[10 + i]) { CHECK(0); break; }
    CHECK(lb(0x166) == 0xB1 && lb(0x167) == 0xB2);
    /* ---- DMA_OUT: the same 100 bytes back to another place in the RAM, the neighbours are untouched */
    dma(NPU_DMA_OUT, &dst[50], 0x102, 100);
    CHECK((NPU_STATUS & 7) == NPU_DONE);
    NPU_STATUS = NPU_DONE;
    for (i = 0; i < 300; i++) {
        unsigned char e = (i >= 50 && i < 150) ? src[10 + (i - 50)] : 0xEE;
        if (dst[i] != e) { CHECK(0); break; }
    }
    CHECK(NPU_CYCLES != 0);
    /* ---- all the lane pairs: 16 words from the local address 0x200 (every position of a word in the 8 byte lanes) */
    dma(NPU_DMA_IN, &src[0], 0x200, 32);
    dma(NPU_DMA_OUT, &dst[100], 0x200, 32);
    for (i = 0; i < 32; i++) if (dst[100 + i] != src[i]) { CHECK(0); break; }
    /* ---- the shortest and the longest of this program: 2 bytes; 256 bytes */
    dma(NPU_DMA_IN, &src[20], 0x3FE, 2);
    CHECK(lb(0x3FE) == src[20] && lb(0x3FF) == src[21]);
    dma(NPU_DMA_IN, &src[0], 0x400, 256);
    dma(NPU_DMA_OUT, &dst[0], 0x400, 256);
    for (i = 0; i < 256; i++) if (dst[i] != src[i]) { CHECK(0); break; }
    /* ---- a GEMV fed by DMA: A (2 x 3, rows padded to 8 bytes) and x from the RAM, y back to the RAM */
    {
        unsigned char *m = BUF + 0x800, *y = BUF + 0x900;
        for (i = 0; i < 24; i++) m[i] = 0;
        m[0] = 1; m[1] = 2; m[2] = 3; m[8] = (unsigned char)-4; m[9] = 5; m[10] = (unsigned char)-6;     /* A */
        m[16] = 10; m[17] = (unsigned char)-20; m[18] = 30;                                                  /* x */
        dma(NPU_DMA_IN, m, 0x1000, 24);
        NPU_A_BASE = 0x1000; NPU_X_BASE = 0x1010; NPU_Y_BASE = 0x1100; NPU_ROWS = 2; NPU_COLS = 3; NPU_SHIFT = 0; NPU_FLAGS = 0;
        run(NPU_GEMV);
        CHECK((NPU_STATUS & 7) == NPU_DONE);
        NPU_STATUS = NPU_DONE;
        dma(NPU_DMA_OUT, y, 0x1100, 2);
        CHECK(y[0] == 60 && y[1] == 0x80);                         /* 60 and -320 saturated to -128 */
    }
    NPU_STATUS = 7;
    /* ---- BUSY: a long transfer is running right after the command; the parameters are closed while it runs */
    NPU_DMA_RAM_L = PHYS(&src[0]); NPU_DMA_RAM_H = 1; NPU_DMA_LOC = 0x2000; NPU_DMA_LEN = 256;
    NPU_CMD = NPU_DMA_IN;
    CHECK(NPU_STATUS & NPU_BUSY);
    NPU_DMA_LEN = 2;
    {                                                            /* the CPU uses the RAM while the DMA runs (RTL: the two share the RAM port): writes and reads of its own data are not disturbed */
        unsigned char *w = BUF + 0xA00; unsigned k = 0, bad = 0;
        while ((NPU_STATUS & NPU_BUSY) && k < 200) { w[k] = (unsigned char)(k * 3 + 1); if (k && w[k - 1] != (unsigned char)((k - 1) * 3 + 1)) bad++; k++; }
        CHECK(bad == 0);
        for (i = 0; i < k; i++) if (w[i] != (unsigned char)(i * 3 + 1)) { CHECK(0); break; }
    }
    while (NPU_STATUS & NPU_BUSY) ;
    CHECK(NPU_DMA_LEN == 256);
    for (i = 0; i < 256; i++) if (lb(0x2000 + i) != src[i]) { CHECK(0); break; }
    CHECK((NPU_STATUS & 7) == NPU_DONE);
    NPU_STATUS = 7;
    /* ---- the checks: ERR (no memory is changed, CYCLES = 0) */
    NPU_ADDR = 0x3000; NPU_DATAB = 0x5A;
    NPU_DMA_RAM_L = PHYS(&src[0]); NPU_DMA_RAM_H = 1; NPU_DMA_LOC = 0x3000; NPU_DMA_LEN = 0; run(NPU_DMA_IN);          /* length 0 */
    CHECK((NPU_STATUS & 7) == (NPU_DONE | NPU_ERR) && NPU_CYCLES == 0); NPU_STATUS = 7;
    NPU_DMA_LEN = 3; run(NPU_DMA_IN);                                                                                        /* odd length */
    CHECK((NPU_STATUS & 7) == (NPU_DONE | NPU_ERR)); NPU_STATUS = 7;
    NPU_DMA_LEN = 4; NPU_DMA_RAM_L = PHYS(&src[1]); run(NPU_DMA_IN);                                                     /* odd RAM address */
    CHECK((NPU_STATUS & 7) == (NPU_DONE | NPU_ERR)); NPU_STATUS = 7;
    NPU_DMA_RAM_L = PHYS(&src[0]); NPU_DMA_LOC = 0x3001; run(NPU_DMA_OUT);                                               /* odd local address */
    CHECK((NPU_STATUS & 7) == (NPU_DONE | NPU_ERR)); NPU_STATUS = 7;
    NPU_DMA_LOC = 0x7FFE; NPU_DMA_LEN = 4; run(NPU_DMA_IN);                                                                  /* beyond the local memory */
    CHECK((NPU_STATUS & 7) == (NPU_DONE | NPU_ERR)); NPU_STATUS = 7;
    NPU_DMA_LOC = 0; NPU_DMA_RAM_H = 0xA; NPU_DMA_RAM_L = 0xFFFE; NPU_DMA_LEN = 4; run(NPU_DMA_IN);                          /* beyond the RAM (704 KB) */
    CHECK((NPU_STATUS & 7) == (NPU_DONE | NPU_ERR)); NPU_STATUS = 7;
    NPU_DMA_RAM_H = 0x10; NPU_DMA_RAM_L = 0; NPU_DMA_LEN = 2; run(NPU_DMA_IN);                                               /* the RAM address has 20 bits */
    CHECK((NPU_STATUS & 7) == (NPU_DONE | NPU_ERR)); NPU_STATUS = 7;
    CHECK(lb(0x3000) == 0x5A);
    NPU_DMA_LOC = 0x4000; NPU_DMA_RAM_L = PHYS(&dst[200]); NPU_DMA_RAM_H = 1;
    run(NPU_DMA_OUT);                                                                                                        /* the last word of the local memory is valid */
    CHECK((NPU_STATUS & 7) == NPU_DONE); NPU_STATUS = 7;
    NPU_DMA_LOC = 0x7FFE; NPU_DMA_LEN = 2; run(NPU_DMA_OUT);
    CHECK((NPU_STATUS & 7) == NPU_DONE); NPU_STATUS = 7;
    finish("p8007d");
    return 0;
}
