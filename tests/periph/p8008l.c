/* ============================================================
 * YSD9000_poc  tests/periph/p8008l.c
 * Version : 0.1.0
 * Date    : 2026-11-29
 * History :
 *   0.1.0  2026-11-29  Initial release.
 * ============================================================ */
/* YSD8008 GPU stage 5 (docs/YSD8008.md 1.1): LIST, the commands of a list in the RAM (16 bytes each: cmd | draw << 8, X0, Y0, X1, Y1, X2, Y2, COLOR | RAMP << 8; cmd 0 ends the
 * list; a command that is not for a list is skipped).  The list is read by the GPU at physical addresses (SADDR, the count W).  Checks: the same commands with a list (surface 0)
 * and with the registers (surface 1) give the same window; the count, the end mark, the skipped commands, the surface of a record, the end of the RAM (0xB0000), LIST while busy;
 * random lists: the hash of the window is printed (simulator = RTL). */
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
static void clearflags(void) { GPU_STATUS = GPU_DONE | GPU_ERR; }
/* the kernel map (as p8007d.c and the boot ROM's setup_map): pages 0-7 ROM, 8-B boot RAM (block RAM: the GPU cannot see it), F I/O, and the page D = the RAM frame 0x10
 * (physical 10000-10FFF, in the SDRAM); the MMU on.  The bitmap is in that frame. */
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
        "mov r0,#1\n mtsr mmuctl,r0\n" : : : "memory");
}
/* the kernel map (as p8007d.c and the boot ROM's setup_map): pages 0-7 ROM, 8-B boot RAM (block RAM: the GPU cannot see it), F I/O, and the page D = the RAM frame 0x10
 * (physical 10000-10FFF, in the SDRAM); the MMU on.  The bitmap is in that frame. */
static void map_ram_af(void)
{
    __asm__ volatile (
        "mfsr r0,mmuctl\n and r0,#1\n jne 4f\n"
        "clr r2\n"
        "1: mov r3,r2\n or r3,#16\n mov r4,r2\n add r4,#0xF0\n cmp r2,#8\n jhs 2f\n or r4,#0xA000\n bra 3f\n"
        "2: or r4,#0xC000\n"
        "3: mapw r3,r4\n inc r2\n cmp r2,#12\n jne 1b\n"
        "mov r3,#0x1F\n mov r4,#0xC0FF\n mapw r3,r4\n"
        "4: mov r3,#0x1D\n mov r4,#0xC0AF\n mapw r3,r4\n"
        "mov r0,#1\n mtsr mmuctl,r0\n" : : : "memory");
}

#define L ((volatile unsigned *)0xD000)                    /* the list in the RAM frame 0x10 (physical 0x10000) */
static void rec(unsigned *p, unsigned cmd, unsigned draw, int x0, int y0, int x1, int y1, int x2, int y2, unsigned color, unsigned ramp)
{
    p[0] = cmd | (draw << 8); p[1] = (unsigned)x0; p[2] = (unsigned)y0; p[3] = (unsigned)x1; p[4] = (unsigned)y1; p[5] = (unsigned)x2; p[6] = (unsigned)y2; p[7] = color | (ramp << 8);
}
static void list(unsigned long addr, unsigned count)
{
    GPU_SADDR_L = (unsigned)(addr & 0xFFFF); GPU_SADDR_H = (unsigned)(addr >> 16); GPU_W = count; GPU_CMD = GPU_LIST;
}
/* the same command with the registers */
static void direct(unsigned cmd, unsigned draw, int x0, int y0, int x1, int y1, int x2, int y2, unsigned color, unsigned ramp)
{
    GPU_DRAW = draw; GPU_X0 = x0; GPU_Y0 = y0; GPU_X1 = x1; GPU_Y1 = y1; GPU_X2 = x2; GPU_Y2 = y2; GPU_COLOR = color; GPU_RAMP = ramp; run(cmd);
}
static unsigned windiff(void)
{
    int x, y; unsigned bad = 0;
    for (y = 0; y < WH; y++) for (x = 0; x < WW; x++) if (pix(0, x, y) != pix(1, x, y)) bad++;
    return bad;
}

int main(void)
{
    int x, y; unsigned n, k, hsh = 0x4321u, bad;
    volatile unsigned *p = L;
    map_ram();
    CHECK(GPU_ID == 0x8008);
    CHECK((GPU_FEATURES & 128) == 128);

    /* ---- the same commands with a list and with the registers */
    cls(0, 0x11); cls(1, 0x11);
    rec(p + 0 * 8, GPU_FILL, 0, 5, 5, 20, 12, 0, 0, 0x41, 0);
    rec(p + 1 * 8, GPU_LINE, 0, 2, 30, 50, 8, 0, 0, 0x42, 0);
    rec(p + 2 * 8, GPU_HSPAN, 0, 10, 20, 40, 0, 0, 0, 0x43, 0);
    rec(p + 3 * 8, GPU_TRI, 0, 30, 5, 60, 20, 40, 35, 0x44, 0);
    rec(p + 4 * 8, GPU_TRIA, 0, 5, 20, 25, 25, 12, 38, 0x45, 100);
    rec(p + 5 * 8, GPU_PIXEL, 0, 63, 39, 0, 0, 0, 0, 0x46, 0);
    list(0x10000UL, 6); waitidle(); CHECK((GPU_STATUS & GPU_ERR) == 0); clearflags();
    direct(GPU_FILL, 1, 5, 5, 20, 12, 0, 0, 0x41, 0);
    direct(GPU_LINE, 1, 2, 30, 50, 8, 0, 0, 0x42, 0);
    direct(GPU_HSPAN, 1, 10, 20, 40, 0, 0, 0, 0x43, 0);
    direct(GPU_TRI, 1, 30, 5, 60, 20, 40, 35, 0x44, 0);
    direct(GPU_TRIA, 1, 5, 20, 25, 25, 12, 38, 0x45, 100);
    direct(GPU_PIXEL, 1, 63, 39, 0, 0, 0, 0, 0x46, 0);
    CHECK(windiff() == 0);
    CHECK(pix(0, 6, 6) == 0x41 && pix(0, 63, 39) == 0x46 && pix(0, 20, 20) == 0x43);

    /* ---- the count: only the first records run */
    cls(0, 0x11);
    rec(p + 0 * 8, GPU_FILL, 0, 0, 0, 3, 3, 0, 0, 0x51, 0);
    rec(p + 1 * 8, GPU_FILL, 0, 10, 10, 13, 13, 0, 0, 0x52, 0);
    rec(p + 2 * 8, GPU_FILL, 0, 20, 20, 23, 23, 0, 0, 0x53, 0);
    list(0x10000UL, 2); waitidle();
    CHECK(pix(0, 1, 1) == 0x51 && pix(0, 11, 11) == 0x52 && pix(0, 21, 21) == 0x11);
    cls(0, 0x11); list(0x10000UL, 0); waitidle(); CHECK(pix(0, 1, 1) == 0x11);              /* none */

    /* ---- the end mark: the command 0 ends the list */
    cls(0, 0x11);
    rec(p + 1 * 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    list(0x10000UL, 3); waitidle(); CHECK((GPU_STATUS & GPU_ERR) == 0); clearflags();
    CHECK(pix(0, 1, 1) == 0x51 && pix(0, 11, 11) == 0x11 && pix(0, 21, 21) == 0x11);

    /* ---- the commands that are not for a list are skipped (BLIT, PEEK, a command that does not exist), the next ones run */
    cls(0, 0x11);
    rec(p + 0 * 8, GPU_BLIT, 0, 0, 0, 0, 0, 0, 0, 0x99, 0);
    rec(p + 1 * 8, GPU_PEEK, 0, 0, 0, 0, 0, 0, 0, 0x99, 0);
    rec(p + 2 * 8, 77, 0, 0, 0, 0, 0, 0, 0, 0x99, 0);
    rec(p + 3 * 8, GPU_FILL, 0, 30, 30, 33, 33, 0, 0, 0x61, 0);
    list(0x10000UL, 4); waitidle(); CHECK((GPU_STATUS & GPU_ERR) == 0); clearflags();
    CHECK(pix(0, 31, 31) == 0x61 && pix(0, 0, 0) == 0x11);

    /* ---- the surface of a record (bit 8 of the first field), whatever DRAW is */
    cls(0, 0x11); cls(1, 0x11);
    rec(p + 0 * 8, GPU_FILL, 1, 4, 4, 9, 9, 0, 0, 0x71, 0);
    rec(p + 1 * 8, GPU_FILL, 0, 14, 14, 19, 19, 0, 0, 0x72, 0);
    GPU_DRAW = 1; list(0x10000UL, 2); waitidle();
    CHECK(pix(1, 5, 5) == 0x71 && pix(0, 5, 5) == 0x11 && pix(0, 15, 15) == 0x72 && pix(1, 15, 15) == 0x11);
    GPU_DRAW = 0; CHECK(GPU_DRAW == 0);                                                     /* the register DRAW is not changed by the list */

    /* ---- LIST while the GPU is busy is an error (it needs an idle GPU) */
    GPU_COLOR = 0x20; GPU_DRAW = 0; GPU_CMD = GPU_CLS;
    list(0x10000UL, 1); CHECK((GPU_STATUS & GPU_ERR) != 0);
    waitidle(); clearflags();

    /* ---- the end of the RAM: the list ends where the RAM ends (0xB0000): 2 records fit at 0xAFFE0 */
    map_ram_af();
    cls(0, 0x11);
    rec((volatile unsigned *)0xDFE0, GPU_FILL, 0, 40, 4, 45, 9, 0, 0, 0x81, 0);
    rec((volatile unsigned *)0xDFF0, GPU_FILL, 0, 50, 4, 55, 9, 0, 0, 0x82, 0);
    list(0xAFFE0UL, 5); waitidle(); CHECK((GPU_STATUS & GPU_ERR) == 0); clearflags();
    CHECK(pix(0, 42, 6) == 0x81 && pix(0, 52, 6) == 0x82);
    map_ram();

    /* ---- random lists: with the list (surface 0) and with the registers (surface 1) */
    cls(0, 0x11); cls(1, 0x11);
    lfsr = 0x1357u;
    for (k = 0; k < 60; k++) {
        unsigned op = rnd() % 7, col = 1 + (rnd() % 250);
        int dx = (int)(rnd() % 90) - 12, dy = (int)(rnd() % 50) - 8, w = rnd() % 30, h = rnd() % 15;
        unsigned cmd = op == 0 ? GPU_LINE : op == 1 ? GPU_FILL : op == 2 ? GPU_HSPAN : op == 3 ? GPU_TRI : op == 4 ? GPU_TRIA : op == 5 ? GPU_PIXEL : GPU_LINE;
        int x1 = dx + w, y1 = dy + h, x2 = dx + 5, y2 = dy + h;
        if (cmd == GPU_HSPAN) y1 = 0;
        rec(p + k * 8, cmd, 0, dx, dy, x1, y1, x2, y2, col, 100);
    }
    list(0x10000UL, 60); waitidle(); CHECK((GPU_STATUS & GPU_ERR) == 0); clearflags();
    for (k = 0; k < 60; k++) {
        unsigned cmd = p[k * 8] & 0xFF;
        direct(cmd, 1, (int)p[k * 8 + 1], (int)p[k * 8 + 2], (int)p[k * 8 + 3], (int)p[k * 8 + 4], (int)p[k * 8 + 5], (int)p[k * 8 + 6], p[k * 8 + 7] & 0xFF, p[k * 8 + 7] >> 8);
    }
    bad = windiff();
    dbg("p8008l bad "); dbgn(bad); dbg("\n");
    CHECK(bad == 0);
    for (y = 0; y < WH; y++) { for (x = 0; x < WW; x++) hsh = (hsh * 31u) ^ pix(0, x, y) ^ (hsh >> 11); }
    dbg("p8008l hash "); dbgn(hsh); dbg("\n");
    finish("p8008l");
    return 0;
}
