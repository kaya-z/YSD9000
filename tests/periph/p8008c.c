/* ============================================================
 * YSD9000_poc  tests/periph/p8008c.c
 * Version : 0.1.0
 * Date    : 2026-11-29
 * History :
 *   0.1.0  2026-11-29  Initial release.
 * ============================================================ */
/* YSD8008 GPU stage 2.5 (docs/YSD8008.md 0.4): BLIT and BLITK by words (4 pixels) of the destination: many random operations in a small area (all alignments of the
 * source and the destination, both clipped sides, a source that overlaps the destination on the same surface, from a surface and from the RAM, colour key), the hash of
 * the area on both surfaces.  The simulator (a pixel at a time) and the RTL (a word at a time) must print the same line (tests/run_tests.sh). */
#include "pcheck.h"

static unsigned lfsr = 0xACE1u;
static unsigned rnd(void) { lfsr = (lfsr >> 1) ^ (unsigned)(-(int)(lfsr & 1u) & 0xB400u); return lfsr; }
static unsigned hash = 0x1234u, runs;
static void mix(unsigned v) { hash = (hash * 31u) ^ v ^ (hash >> 11); }

static void run(unsigned char c) { GPU_CMD = c; while (GPU_STATUS & GPU_BUSY) ; }
static void waddr(long a) { GPU_WADDR_L = (unsigned)(a & 0xFFFF); GPU_WADDR_H = (unsigned char)((a >> 16) & 1); }
static unsigned char rdpx(void) { run(GPU_PEEK); return GPU_PDATA; }
static unsigned char pix(int x, int y) { waddr((long)y * 320 + x); return rdpx(); }
static void put(int x, int y, unsigned c) { GPU_X0 = x; GPU_Y0 = y; GPU_COLOR = c; run(GPU_PIXEL); }
static void fill(int x0, int y0, int x1, int y1, unsigned c) { GPU_X0 = x0; GPU_Y0 = y0; GPU_X1 = x1; GPU_Y1 = y1; GPU_COLOR = c; run(GPU_FILL); }
static void cls(unsigned s, unsigned c) { GPU_DRAW = s; GPU_COLOR = c; run(GPU_CLS); }
static unsigned count(int x0, int y0, int x1, int y1, unsigned char c)
{
    unsigned n = 0; int x, y;
    for (y = y0; y <= y1; y++) { waddr((long)y * 320 + x0); for (x = x0; x <= x1; x++) if (rdpx() == c) n++; }
    return n;
}
static void blit(unsigned char cmd, unsigned src, int sx, int sy, unsigned w, unsigned h, int dx, int dy, unsigned key)
{
    GPU_SRC = src; GPU_SX = sx; GPU_SY = sy; GPU_W = w; GPU_H = h; GPU_X0 = dx; GPU_Y0 = dy; GPU_COLOR = key;
    run(cmd);
}
/* a pattern on a surface: the pixel (x, y) of the area 0..15 x 0..11 has the value 1 + x + 16 * y (never 0) */
static void pattern(unsigned s)
{
    int x, y;
    GPU_DRAW = s;
    for (y = 0; y < 12; y++) for (x = 0; x < 16; x++) put(x, y, 1 + x + 16 * y);
}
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
#define bmp ((unsigned char *)0xD000)                       /* a bitmap in the RAM: 8 x 6, pitch 8; 0 is the transparent colour */
#define BMP_PHYS 0x10000L

int main(void)
{
    int x, y;
    unsigned n, k, hsh = 0x4321u;
    map_ram();
    CHECK(GPU_ID == 0x8008);
    for (x = 0; x < 512; x++) bmp[x] = (x % 7 == 0) ? 0 : (unsigned char)(x * 11 + 5);
    cls(0, 0x11); cls(1, 0x22); GPU_DRAW = 0;
    for (n = 0; n < 150; n++) {
        unsigned op = rnd() % 8, w, h; int dx, dy, sx, sy, src;
        GPU_DRAW = rnd() & 1;
        if (n % 25 == 0) { cls(rnd() & 1, 0x30 + (rnd() & 7)); pattern(0); pattern(1); GPU_DRAW = rnd() & 1; }
        dx = (int)(rnd() % 80) - 8; dy = (int)(rnd() % 40) - 6; sx = (int)(rnd() % 80) - 8; sy = (int)(rnd() % 40) - 6;
        w = rnd() % 44; h = rnd() % 14; src = (rnd() % 4 == 0) ? 2 : (int)(rnd() & 1);
        if (op == 0) { GPU_X0 = dx; GPU_X1 = dx + (int)w; GPU_Y0 = dy; GPU_COLOR = rnd() & 0xFF; run(GPU_HSPAN); }
        else if (op == 1) fill(dx, dy, dx + (int)(w & 7), dy + (int)(h & 3), rnd() & 0xFF);
        else {
            GPU_SADDR_L = (unsigned)(rnd() % 64); GPU_SADDR_H = 1; GPU_SPITCH = 8 + (rnd() % 40);
            if (rnd() % 3 == 0) { sx = dx + (int)(rnd() % 9) - 4; sy = dy + (int)(rnd() % 5) - 2; src = GPU_DRAW; }     /* the same surface, a small shift: overlapping */
            blit(op < 5 ? GPU_BLIT : GPU_BLITK, (unsigned)src, sx, sy, w, h, dx, dy, rnd() % 4 == 0 ? 0 : (1 + (rnd() % 60)));
        }
        CHECK((GPU_STATUS & 7) == GPU_DONE || (GPU_STATUS & 7) == (GPU_DONE | GPU_ERR));
        GPU_STATUS = GPU_DONE | GPU_ERR;
    }
    for (k = 0; k < 2; k++) {                                                                   /* the area 0 .. 79 x 0 .. 39 of both surfaces */
        GPU_DRAW = k;
        for (y = 0; y < 40; y++) { waddr((long)y * 320); for (x = 0; x < 80; x++) hsh = (hsh * 31u) ^ rdpx() ^ (hsh >> 11); }
    }
    dbg("p8008c hash "); dbgn(hsh); dbg("\n");
    finish("p8008c");
    return 0;
}
