/* ============================================================
 * YSD9000_poc  tests/periph/p8008b.c
 * Version : 0.1.0
 * Date    : 2026-11-28
 * History :
 *   0.1.0  2026-11-28  Initial release.
 * ============================================================ */
/* YSD8008 GPU stage 2 (docs/YSD8008.md 0.3): HSPAN, BLIT and BLITK (colour key) from a surface and from the RAM: clipping on both sides, a source that
 * overlaps the destination (memmove), the errors.  Directed checks against a C reference, then random operations whose result (both surfaces) is hashed:
 * the simulator and the RTL must print the same line (tests/run_tests.sh).  The RAM is read at its physical address (the MMU is off: a variable's address). */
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
    int x, y, ok;
    unsigned n, k;
    unsigned long q;
    map_ram();
    CHECK(GPU_ID == 0x8008);
    CHECK((GPU_FEATURES & 8) == 8);

    /* ---- HSPAN = FILL with Y1 = Y0 */
    cls(0, 0); GPU_DRAW = 0;
    GPU_X0 = 10; GPU_Y0 = 20; GPU_X1 = 19; GPU_Y1 = 99; GPU_COLOR = 7; run(GPU_HSPAN);          /* Y1 is not used */
    CHECK(count(0, 20, 319, 20, 7) == 10); CHECK(count(0, 21, 319, 21, 7) == 0); CHECK(pix(10, 20) == 7 && pix(19, 20) == 7 && pix(20, 20) == 0 && pix(9, 20) == 0);
    GPU_X0 = 25; GPU_X1 = 22; GPU_Y0 = 21; GPU_COLOR = 8; run(GPU_HSPAN);                         /* the ends the other way round */
    CHECK(count(0, 21, 319, 21, 8) == 4);
    GPU_X0 = -5; GPU_X1 = 3; GPU_Y0 = 22; GPU_COLOR = 9; run(GPU_HSPAN); CHECK(count(0, 22, 319, 22, 9) == 4);          /* clipped at the left */
    GPU_X0 = 316; GPU_X1 = 400; GPU_Y0 = 22; GPU_COLOR = 10; run(GPU_HSPAN); CHECK(count(0, 22, 319, 22, 10) == 4);      /* clipped at the right */
    GPU_X0 = 5; GPU_X1 = 9; GPU_Y0 = -1; GPU_COLOR = 11; run(GPU_HSPAN);
    GPU_Y0 = 240; run(GPU_HSPAN);
    CHECK(count(0, 0, 319, 0, 11) == 0); CHECK(count(0, 23, 319, 23, 11) == 0);                  /* rows outside the picture: nothing */
    CHECK((GPU_STATUS & GPU_ERR) == 0);

    /* ---- BLIT surface 1 -> surface 0: the 16 x 12 pattern to (100, 50) */
    cls(0, 0); pattern(1); GPU_DRAW = 0;
    blit(GPU_BLIT, 1, 0, 0, 16, 12, 100, 50, 0);
    ok = 1; for (y = 0; y < 12; y++) for (x = 0; x < 16; x++) if (pix(100 + x, 50 + y) != 1 + x + 16 * y) ok = 0;
    CHECK(ok); CHECK(pix(99, 50) == 0 && pix(116, 50) == 0 && pix(100, 49) == 0 && pix(100, 62) == 0);
    CHECK((GPU_STATUS & GPU_ERR) == 0);
    /* a part of it, the destination not aligned to the words of the SDRAM */
    cls(0, 0);
    blit(GPU_BLIT, 1, 3, 2, 7, 5, 51, 31, 0);
    ok = 1; for (y = 0; y < 5; y++) for (x = 0; x < 7; x++) if (pix(51 + x, 31 + y) != 1 + (3 + x) + 16 * (2 + y)) ok = 0;
    CHECK(ok); CHECK(count(48, 28, 62, 40, 0) == 15 * 13 - 35);
    /* clipped at the destination (left and top) */
    cls(0, 0);
    blit(GPU_BLIT, 1, 0, 0, 16, 12, -4, -3, 0);
    ok = 1; for (y = 0; y < 9; y++) for (x = 0; x < 12; x++) if (pix(x, y) != 1 + (x + 4) + 16 * (y + 3)) ok = 0;
    CHECK(ok); CHECK(pix(12, 0) == 0 && pix(0, 9) == 0);
    /* clipped at the destination (right and bottom) */
    cls(0, 0);
    blit(GPU_BLIT, 1, 0, 0, 16, 12, 312, 235, 0);
    ok = 1; for (y = 0; y < 5; y++) for (x = 0; x < 8; x++) if (pix(312 + x, 235 + y) != 1 + x + 16 * y) ok = 0;
    CHECK(ok);
    /* the source outside the picture: those pixels are not copied (the surface 1 holds 0 elsewhere? no: the pixels are read where they are; here the source is clipped) */
    cls(0, 0x55);
    blit(GPU_BLIT, 1, -2, -2, 6, 6, 200, 100, 0);                                              /* source x, y from -2: the first two rows and columns are outside */
    ok = 1; for (y = 0; y < 4; y++) for (x = 0; x < 4; x++) if (pix(202 + x, 102 + y) != 1 + x + 16 * y) ok = 0;
    CHECK(ok); CHECK(pix(200, 100) == 0x55 && pix(201, 101) == 0x55 && pix(202, 100) == 0x55 && pix(200, 102) == 0x55);
    CHECK(count(200, 100, 205, 105, 0x55) == 36 - 16);
    /* nothing to do: W or H = 0 is not an error */
    blit(GPU_BLIT, 1, 0, 0, 0, 5, 0, 0, 0); blit(GPU_BLIT, 1, 0, 0, 5, 0, 0, 0, 0);
    CHECK((GPU_STATUS & GPU_ERR) == 0);

    /* ---- BLITK: the key colour is not copied */
    cls(0, 0xF0);
    blit(GPU_BLITK, 1, 0, 0, 16, 12, 10, 10, 1 + 5 + 16 * 3);                                  /* the pixel (5, 3) of the pattern is the key */
    CHECK(pix(15, 13) == 0xF0); CHECK(pix(14, 13) == 1 + 4 + 48 && pix(16, 13) == 1 + 6 + 48); CHECK(count(10, 10, 25, 21, 0xF0) == 1);
    /* the key = the destination's own colour keeps it: nothing special */

    /* ---- overlapping copies inside one surface (memmove): right/down, left/up, down only, right only */
    for (k = 0; k < 4; k++) {
        static const int ddx[4] = { 3, -3, 0, 2 }, ddy[4] = { 2, -2, 4, 0 };
        unsigned char ref[12 * 16];
        int sx0 = 10, sy0 = 10;
        cls(0, 0); pattern(0);
        for (y = 0; y < 12; y++) for (x = 0; x < 16; x++) ref[y * 16 + x] = 1 + x + 16 * y;
        GPU_DRAW = 0;
        blit(GPU_BLIT, 0, 0, 0, 16, 12, 0 + ddx[k] + 10 - 10 + 0, 0 + ddy[k] + 0, 0);
        (void)sx0; (void)sy0;
        ok = 1;
        for (y = 0; y < 12; y++) for (x = 0; x < 16; x++) {
            int rx = x - ddx[k], ry = y - ddy[k];                                              /* the pixel that the copy puts here, if it is inside the source rectangle */
            unsigned char want = (rx >= 0 && rx < 16 && ry >= 0 && ry < 12) ? ref[ry * 16 + rx] : ref[y * 16 + x];
            if (x + 0 >= 0 && pix(x, y) != want) ok = 0;
        }
        CHECK(ok);
        /* (a destination to the left or above the picture is clipped: those cases have x or y >= 0 here since the pattern sits at 0, 0) */
        if (!ok) { dbg("overlap case "); dbgn(k); dbg("\n"); }
    }

    /* ---- from the RAM: an 8 x 6 bitmap with pitch 8; BLITK with the key 0 */
    for (y = 0; y < 6; y++) for (x = 0; x < 8; x++) bmp[y * 8 + x] = (x == y) ? 0 : (unsigned char)(0x40 + x + 8 * y);
    cls(0, 0x77);
    GPU_SADDR_L = 0; GPU_SADDR_H = 1; GPU_SPITCH = 8;
    blit(GPU_BLIT, 2, 0, 0, 8, 6, 30, 40, 0);
    ok = 1; for (y = 0; y < 6; y++) for (x = 0; x < 8; x++) if (pix(30 + x, 40 + y) != bmp[y * 8 + x]) ok = 0;
    CHECK(ok);
    cls(0, 0x77);
    blit(GPU_BLITK, 2, 0, 0, 8, 6, 31, 41, 0);                                                  /* the diagonal is 0 = transparent */
    ok = 1; for (y = 0; y < 6; y++) for (x = 0; x < 8; x++) if (pix(31 + x, 41 + y) != (x == y ? 0x77 : bmp[y * 8 + x])) ok = 0;
    CHECK(ok);
    GPU_SPITCH = 4;                                                                             /* a pitch of 4 reads the next row's bytes: bytes 4.. of row 0 are row 0 of the next */
    cls(0, 0x77); blit(GPU_BLIT, 2, 0, 0, 4, 2, 0, 0, 0);
    CHECK(pix(0, 0) == bmp[0] && pix(3, 0) == bmp[3] && pix(0, 1) == bmp[4] && pix(3, 1) == bmp[7]);
    GPU_SPITCH = 8;

    /* ---- the errors */
    GPU_STATUS = GPU_DONE | GPU_ERR;
    cls(0, 0x20);
    blit(GPU_BLIT, 3, 0, 0, 4, 4, 0, 0, 0);                                                     /* SRC = 3 */
    CHECK((GPU_STATUS & 7) == (GPU_DONE | GPU_ERR)); CHECK(pix(0, 0) == 0x20);
    GPU_STATUS = GPU_DONE | GPU_ERR;
    GPU_SRC = 1; run(12); CHECK((GPU_STATUS & GPU_ERR) != 0); GPU_STATUS = GPU_DONE | GPU_ERR;   /* 12 is not a command */

    /* the random operations read up to 8 + 29 * 11 + 39 bytes of the RAM source: fill 512 bytes (nothing may depend on what the RAM held before; 0 is the colour key) */
    for (x = 0; x < 512; x++) bmp[x] = (x % 5 == 0) ? 0 : (unsigned char)(x * 7 + 3);
    /* ---- random operations: the hash of both surfaces */
    for (n = 0; n < 40; n++) {
        unsigned op = rnd() % 6, w, h; int dx, dy, sx, sy, src;
        GPU_DRAW = rnd() & 1;
        if (n == 0) { cls(0, 0x11); pattern(0); cls(1, 0x22); pattern(1); }
        dx = (int)(rnd() % 350) - 20; dy = (int)(rnd() % 270) - 15; sx = (int)(rnd() % 40) - 10; sy = (int)(rnd() % 30) - 8;
        w = rnd() % 40; h = rnd() % 30; src = rnd() % 3;
        if (op == 0) { GPU_X0 = dx; GPU_X1 = dx + (int)w; GPU_Y0 = dy; GPU_COLOR = rnd() & 0xFF; run(GPU_HSPAN); }
        else if (op == 1) fill(dx, dy, dx + (int)w, dy + (int)h, rnd() & 0xFF);
        else {
            GPU_SADDR_L = (unsigned)(rnd() % 8); GPU_SADDR_H = 1; GPU_SPITCH = 8 + (rnd() % 4);
            blit(op == 2 ? GPU_BLIT : GPU_BLITK, src, sx, sy, w, h, dx, dy, rnd() % 4 == 0 ? 0 : (1 + (rnd() % 100)));
        }
        runs++; mix(GPU_STATUS & 7);
        GPU_STATUS = GPU_DONE | GPU_ERR;
    }
    for (k = 0; k < 2; k++) {                                                                   /* both surfaces, the whole picture */
        GPU_DRAW = k; waddr(0L);
        for (q = 0; q < 76800UL; q++) mix(rdpx());
    }
    dbg("p8008b hash "); dbgn(hash); dbg(" runs "); dbgn(runs); dbg("\n");
    finish("p8008b");
    return 0;
}
