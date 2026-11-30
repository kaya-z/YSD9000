/* ============================================================
 * YSD9000_poc  tests/periph/p8007s.c
 * Version : 0.1.0
 * Date    : 2026-12-01
 * History :
 *   0.1.0  2026-12-01  Initial release.
 * ============================================================ */
/* YSD8007 NPU DMA_IN as a stream (fpga/rtl/psram_if.v STREAM, ysd8007.v 0.3.2; docs/NPU_LLM.md 5.3): the data of random transfers (lengths, RAM and local addresses), the top of the
 * RAM (the last words below 704 KB), a transfer stopped by ABORT followed at once by another one (nothing of the old one may come into the new one), commands one after the other,
 * and the CPU working in the RAM while a long transfer runs.  The same program runs on the simulator and on the RTL; the clock counts are not compared.  Like p8007d it runs with the
 * MMU map of its own: the page D = the RAM frame 0x10 (physical 10000-10FFF) and the page C = the RAM frame 0xAF (physical AF000-AFFFF, the top of the RAM). */
#include "pcheck.h"

static void map_ram(void)
{
    __asm__ volatile (
        "mfsr r0,mmuctl\n and r0,#1\n jne 4f\n"
        "clr r2\n"
        "1: mov r3,r2\n or r3,#16\n mov r4,r2\n add r4,#0xF0\n cmp r2,#8\n jhs 2f\n or r4,#0xA000\n bra 3f\n"
        "2: or r4,#0xC000\n"
        "3: mapw r3,r4\n inc r2\n cmp r2,#12\n jne 1b\n"
        "mov r3,#0x1F\n mov r4,#0xC0FF\n mapw r3,r4\n"
        "4: mov r3,#0x1D\n mov r4,#0xC010\n mapw r3,r4\n"
        "mov r3,#0x1C\n mov r4,#0xC0AF\n mapw r3,r4\n"
        "mov r0,#1\n mtsr mmuctl,r0\n" : : : "memory");
}
#define BUF ((unsigned char *)0xD000)                         /* the RAM frame 0x10: 4096 bytes */
#define TOP ((unsigned char *)0xC000)                         /* the RAM frame 0xAF: the last 4096 bytes of the RAM */
#define PHYS(p) ((unsigned)(p) & 0x0FFF)
static void run(unsigned char c) { NPU_CMD = c; while (NPU_STATUS & NPU_BUSY) ; }
static void dma(unsigned char c, unsigned ramh, unsigned raml, unsigned loc, unsigned len)
{
    NPU_DMA_RAM_L = raml; NPU_DMA_RAM_H = ramh; NPU_DMA_LOC = loc; NPU_DMA_LEN = len; run(c);
    NPU_STATUS = 7;
}
static unsigned char lb(unsigned a) { NPU_ADDR = a; return (unsigned char)NPU_DATAB; }
static unsigned seed = 12345;
static unsigned rnd(void) { seed = seed * 25173u + 13849u; return seed >> 3; }

int main(void)
{
    unsigned i, k, n, len, off, loc, bad;
    map_ram();
    for (i = 0; i < 4096; i++) BUF[i] = (unsigned char)(i * 7 + (i >> 8) * 31 + 1);
    /* ---- random transfers: the words arrive in order at the right place, the bytes around are untouched */
    bad = 0;
    for (n = 0; n < 40; n++) {
        len = 2 * (1 + rnd() % 100);                          /* 2 .. 200 bytes */
        off = 2 * (rnd() % 1800);                             /* the RAM offset (even) */
        loc = 2 * (rnd() % 8000) + 8;                         /* the local address (even) */
        NPU_ADDR = loc - 2; NPU_DATAB = 0xC1; NPU_DATAB = 0xC2;
        NPU_ADDR = loc + len; NPU_DATAB = 0xD1; NPU_DATAB = 0xD2;
        dma(NPU_DMA_IN, 1, PHYS(BUF + off), loc, len);
        if (lb(loc - 2) != 0xC1 || lb(loc - 1) != 0xC2 || lb(loc + len) != 0xD1 || lb(loc + len + 1) != 0xD2) bad++;
        NPU_ADDR = loc;
        for (i = 0; i < len; i++) if ((unsigned char)NPU_DATAB != BUF[off + i]) { bad++; break; }
    }
    CHECK(bad == 0);
    /* ---- the top of the RAM: the last 64 bytes and the very last word (AFFFE) */
    for (i = 0; i < 4096; i++) TOP[i] = (unsigned char)(i * 5 + 9);
    dma(NPU_DMA_IN, 0xA, 0xFFC0, 0x100, 64);
    bad = 0; NPU_ADDR = 0x100;
    for (i = 0; i < 64; i++) if ((unsigned char)NPU_DATAB != TOP[4032 + i]) { bad++; break; }
    CHECK(bad == 0);
    dma(NPU_DMA_IN, 0xA, 0xFFFE, 0x200, 2);
    CHECK(lb(0x200) == TOP[4094] && lb(0x201) == TOP[4095]);
    /* ---- a transfer stopped by ABORT, and another one at once: the new one is exact (the loop changes the time between the command and the ABORT) */
    bad = 0;
    for (n = 0; n < 24; n++) {
        NPU_ADDR = 0x1000; for (i = 0; i < 64; i++) NPU_DATAB = 0xEE;
        NPU_DMA_RAM_L = PHYS(BUF); NPU_DMA_RAM_H = 1; NPU_DMA_LOC = 0x2000; NPU_DMA_LEN = 2048;
        NPU_CMD = NPU_DMA_IN;
        for (k = 0; k < n * 3; k++) __asm__ volatile ("nop");
        NPU_CTRL = 1;                                        /* ABORT */
        NPU_STATUS = 7;
        off = 2 * (rnd() % 1500);
        dma(NPU_DMA_IN, 1, PHYS(BUF + off), 0x1000, 64);
        NPU_ADDR = 0x1000;
        for (i = 0; i < 64; i++) if ((unsigned char)NPU_DATAB != BUF[off + i]) { bad++; break; }
    }
    CHECK(bad == 0);
    /* ---- commands one after the other (no wait between the end of one and the start of the next) */
    bad = 0;
    for (n = 0; n < 8; n++) {
        len = 2 * (n + 1);
        dma(NPU_DMA_IN, 1, PHYS(BUF + 100 * n), 0x300 + 0x40 * n, len);
    }
    for (n = 0; n < 8; n++) {
        NPU_ADDR = 0x300 + 0x40 * n;
        for (i = 0; i < 2 * (n + 1); i++) if ((unsigned char)NPU_DATAB != BUF[100 * n + i]) { bad++; break; }
    }
    CHECK(bad == 0);
    /* ---- the CPU writes and reads the RAM while a long transfer runs (the data of the CPU and of the transfer are both exact) */
    bad = 0;
    NPU_DMA_RAM_L = PHYS(BUF); NPU_DMA_RAM_H = 1; NPU_DMA_LOC = 0x4000; NPU_DMA_LEN = 2048;
    NPU_CMD = NPU_DMA_IN;
    k = 0;
    while ((NPU_STATUS & NPU_BUSY) && k < 4000) {
        TOP[k] = (unsigned char)(k * 3 + 1);
        if (TOP[k] != (unsigned char)(k * 3 + 1)) bad++;
        k++;
    }
    NPU_STATUS = 7;
    CHECK(bad == 0);
    for (i = 0; i < k; i++) if (TOP[i] != (unsigned char)(i * 3 + 1)) { bad++; break; }
    CHECK(bad == 0);
    NPU_ADDR = 0x4000;
    for (i = 0; i < 2048; i++) if ((unsigned char)NPU_DATAB != BUF[i]) { bad++; break; }
    CHECK(bad == 0);
    finish("p8007s");
    return 0;
}
