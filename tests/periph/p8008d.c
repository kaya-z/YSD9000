/* ============================================================
 * YSD9000_poc  tests/periph/p8008d.c
 * Version : 0.1.0
 * Date    : 2026-11-29
 * History :
 *   0.1.0  2026-11-29  Initial release.
 * ============================================================ */
/* YSD8008 GPU stage 3 (docs/YSD8008.md 0.5): TRI, a filled triangle: the pixels whose centre is inside (an edge of the left side and the top belong to the triangle, one of
 * the right side and the bottom does not: triangles that share an edge never overlap and leave no gap).  The program computes the same on the CPU in long integers (for each
 * row the two edges that cross it, c = xa + ceil((dx (2k + 1) - dy) / (2 dy)), the row from the smaller c to the larger c - 1) and compares the window 0 .. WW-1 x
 * 0 .. WH-1 of the picture pixel by pixel, for directed and random triangles (also vertices far off the picture), checks on the CPU that a triangle is exactly the sum of
 * the three triangles of a point inside it, then prints a hash of the window of both surfaces: the simulator and the RTL must print the same line (tests/run_tests.sh). */
#include "pcheck.h"

#define WW 64
#define WH 40

static unsigned lfsr = 0xACE1u;
static unsigned rnd(void) { lfsr = (lfsr >> 1) ^ (unsigned)(-(int)(lfsr & 1u) & 0xB400u); return lfsr; }
static unsigned hash = 0x1234u;
static void mix(unsigned v) { hash = (hash * 31u) ^ v ^ (hash >> 11); }

static void run(unsigned char c) { GPU_CMD = c; while (GPU_STATUS & GPU_BUSY) ; }
static void waddr(long a) { GPU_WADDR_L = (unsigned)(a & 0xFFFF); GPU_WADDR_H = (unsigned char)((a >> 16) & 1); }
static unsigned char rdpx(void) { run(GPU_PEEK); return GPU_PDATA; }
static void cls(unsigned s, unsigned c) { GPU_DRAW = s; GPU_COLOR = c; run(GPU_CLS); }
static void tri(int x0, int y0, int x1, int y1, int x2, int y2, unsigned c)
{
    GPU_X0 = x0; GPU_Y0 = y0; GPU_X1 = x1; GPU_Y1 = y1; GPU_X2 = x2; GPU_Y2 = y2; GPU_COLOR = c; run(GPU_TRI);
}

/* the reference: the left and the right end of every row of the window (lo > hi: nothing) */
static int lo[WH], hi[WH];
static void reference(int x0, int y0, int x1, int y1, int x2, int y2)
{
    long vx[3], vy[3], ax, ay, bx, by, t, k, d, q, c, cmin, cmax, y, ymin, ymax;
    int e, n;
    vx[0] = x0; vx[1] = x1; vx[2] = x2; vy[0] = y0; vy[1] = y1; vy[2] = y2;
    ymin = ymax = y0;
    for (e = 1; e < 3; e++) { if (vy[e] < ymin) ymin = vy[e]; if (vy[e] > ymax) ymax = vy[e]; }
    for (y = 0; y < WH; y++) { lo[(int)y] = 4000; hi[(int)y] = -1; }
    for (y = (ymin < 0 ? 0 : ymin); y <= ymax - 1 && y < WH; y++) {
        cmin = cmax = 0; n = 0;
        for (e = 0; e < 3; e++) {
            ax = vx[e]; ay = vy[e]; bx = vx[(e + 1) % 3]; by = vy[(e + 1) % 3];
            if (ay > by) { t = ax; ax = bx; bx = t; t = ay; ay = by; by = t; }
            if (by == ay || y < ay || y >= by) continue;
            k = y - ay; d = 2 * (by - ay); t = (bx - ax) * (2 * k + 1) - (by - ay);
            q = t / d; if (t % d != 0 && t > 0) q++;
            c = ax + q;
            if (n == 0 || c < cmin) cmin = c;
            if (n == 0 || c > cmax) cmax = c;
            n++;
        }
        if (n < 2) continue;
        lo[(int)y] = cmin < 0 ? 0 : (cmin > 320 ? 320 : (int)cmin);
        hi[(int)y] = cmax - 1 > 319 ? 319 : (cmax - 1 < -1 ? -1 : (int)(cmax - 1));
    }
}
/* the number of pixels of the window that differ from the reference (the colour c on the rows' spans, bg elsewhere) */
static unsigned compare(unsigned char c, unsigned char bg)
{
    int x, y; unsigned bad = 0;
    for (y = 0; y < WH; y++) {
        waddr((long)y * 320);
        for (x = 0; x < WW; x++) {
            unsigned char want = (lo[y] <= hi[y] && x >= lo[y] && x <= hi[y]) ? c : bg;
            if (rdpx() != want) bad++;
        }
    }
    return bad;
}
static unsigned total_bad;
static void check_tri(int x0, int y0, int x1, int y1, int x2, int y2)
{
    unsigned b;
    cls(0, 0x11); GPU_DRAW = 0;
    tri(x0, y0, x1, y1, x2, y2, 0xA5);
    CHECK((GPU_STATUS & 7) == GPU_DONE);
    GPU_STATUS = GPU_DONE | GPU_ERR;
    reference(x0, y0, x1, y1, x2, y2);
    b = compare(0xA5, 0x11);
    if (b) { dbg("bad "); dbgn(b); dbg(" tri "); dbgn((unsigned)x0); dbg(" "); dbgn((unsigned)y0); dbg(" "); dbgn((unsigned)x1); dbg(" "); dbgn((unsigned)y1); dbg(" "); dbgn((unsigned)x2); dbg(" "); dbgn((unsigned)y2); dbg("\n"); }
    total_bad += b;
}

/* the sum of the three triangles of a point P inside the triangle ABC is the triangle ABC: no pixel twice, none missing (counted in the window, on the CPU) */
static long count_ref(int x0, int y0, int x1, int y1, int x2, int y2)
{
    long n = 0; int y;
    reference(x0, y0, x1, y1, x2, y2);
    for (y = 0; y < WH; y++) if (lo[y] <= hi[y]) n += hi[y] - lo[y] + 1;
    return n;
}
static unsigned tile_bad;
/* P = v[6..7] is inside the triangle ABC = v[0..5] (or on its boundary): the three cross products have the same sign */
static int inside(const int *v)
{
    long c1, c2, c3;
    c1 = ((long)v[2] - v[0]) * ((long)v[7] - v[1]) - ((long)v[3] - v[1]) * ((long)v[6] - v[0]);
    c2 = ((long)v[4] - v[2]) * ((long)v[7] - v[3]) - ((long)v[5] - v[3]) * ((long)v[6] - v[2]);
    c3 = ((long)v[0] - v[4]) * ((long)v[7] - v[5]) - ((long)v[1] - v[5]) * ((long)v[6] - v[4]);
    return (c1 >= 0 && c2 >= 0 && c3 >= 0) || (c1 <= 0 && c2 <= 0 && c3 <= 0);
}
static unsigned tiles;
static void check_tiling(const int *v)                  /* ABC = v[0..5], P = v[6..7] */
{
    long whole, parts, p1, p2, p3;
    if (!inside(v)) return;
    tiles++;
    whole = count_ref(v[0], v[1], v[2], v[3], v[4], v[5]);
    p1 = count_ref(v[6], v[7], v[0], v[1], v[2], v[3]);
    p2 = count_ref(v[6], v[7], v[2], v[3], v[4], v[5]);
    p3 = count_ref(v[6], v[7], v[4], v[5], v[0], v[1]);
    parts = p1 + p2 + p3;
    if (whole != parts) { tile_bad++; dbg("tiling "); dbgn((unsigned)whole); dbg(" "); dbgn((unsigned)parts); dbg("\n"); }
}
static void tile(int a, int b, int c, int d, int e, int f, int g, int h)
{
    int v[8];
    v[0] = a; v[1] = b; v[2] = c; v[3] = d; v[4] = e; v[5] = f; v[6] = g; v[7] = h;
    check_tiling(v);
}

int main(void)
{
    int x, y; unsigned n, k;
    CHECK(GPU_ID == 0x8008);
    CHECK((GPU_FEATURES & 16) == 16);

    /* ---- the registers X2, Y2 */
    GPU_X2 = 0x1234; GPU_Y2 = 0xFEDC; CHECK(GPU_X2 == 0x1234 && GPU_Y2 == 0xFEDC);

    /* ---- directed: a point, a line (degenerate), a triangle each way round, a flat top and bottom, clipped on every side, far off the picture */
    check_tri(5, 5, 5, 5, 5, 5);                             /* a point and a line: nothing (no area) */
    check_tri(3, 3, 40, 20, 3, 3);
    check_tri(3, 3, 40, 20, 21, 11);
    check_tri(10, 10, 50, 10, 30, 35);
    check_tri(10, 10, 30, 35, 50, 10);                       /* the other way round */
    check_tri(10, 30, 50, 30, 30, 5);
    check_tri(2, 2, 60, 5, 20, 38);
    check_tri(-20, -10, 30, 20, -5, 60);                     /* off the left and the top */
    check_tri(40, -30, 90, 20, 50, 70);                      /* off the top, the right and the bottom */
    check_tri(-500, -400, 600, -300, 100, 500);              /* the window is inside */
    check_tri(70, 5, 100, 10, 80, 30);                       /* right of the window: nothing in it */
    check_tri(0, 0, 63, 0, 0, 39);                           /* the corners of the window */
    check_tri(1000, -900, -800, 700, 1500, 1200);            /* far away, steep */

    /* ---- the tiling on the CPU: a triangle is the sum of the three triangles around a point inside it (also with a flat top, a flat bottom, a point on an edge or a vertex) */
    tile(5, 5, 60, 8, 20, 38, 25, 18);
    tile(10, 10, 50, 10, 30, 35, 30, 20);
    tile(10, 30, 50, 30, 30, 5, 30, 20);
    tile(-20, -10, 80, 20, 10, 70, 20, 15);
    tile(2, 2, 60, 5, 20, 38, 31, 3);                 /* on an edge */
    tile(2, 2, 60, 5, 20, 38, 20, 38);                /* on a vertex */
    tile(0, 0, 63, 0, 0, 39, 10, 10);
    tile(-300, -200, 400, -100, 50, 300, 40, 20);
    for (n = 0; n < 10; n++) {
        int v[8];
        for (k = 0; k < 8; k++) v[k] = (int)(rnd() % ((k & 1) ? 80 : 120)) - ((k & 1) ? 20 : 25);
        v[6] = (v[0] + v[2] + v[4]) / 3 + (int)(rnd() % 7) - 3; v[7] = (v[1] + v[3] + v[5]) / 3 + (int)(rnd() % 7) - 3;     /* near the middle: mostly inside */
        check_tiling(v);
    }
    dbg("p8008d tiling "); dbgn(tile_bad); dbg(" of "); dbgn(tiles); dbg("\n");
    CHECK(tile_bad == 0 && tiles >= 12);

    /* ---- the same on the surface 1 and the surface 0 stays as it was */
    cls(0, 0x44); cls(1, 0x55); GPU_DRAW = 1;
    tri(5, 5, 50, 8, 20, 35, 0x77);
    CHECK((GPU_STATUS & 7) == GPU_DONE); GPU_STATUS = GPU_DONE | GPU_ERR;
    GPU_DRAW = 0; waddr(0L); CHECK(rdpx() == 0x44); waddr(30L * 320 + 20); CHECK(rdpx() == 0x44);
    GPU_DRAW = 1; waddr(0L); CHECK(rdpx() == 0x55); waddr(10L * 320 + 20); CHECK(rdpx() == 0x77);

    /* ---- TRI while busy is an error */
    GPU_DRAW = 0; GPU_X0 = 0; GPU_Y0 = 0; GPU_X1 = 300; GPU_Y1 = 200; GPU_X2 = 0; GPU_Y2 = 200; GPU_COLOR = 9; GPU_CMD = GPU_TRI;
    GPU_CMD = GPU_TRI;
    while (GPU_STATUS & GPU_BUSY) ;
    CHECK((GPU_STATUS & GPU_ERR) != 0); GPU_STATUS = GPU_DONE | GPU_ERR;

    /* ---- random triangles, compared pixel by pixel */
    for (n = 0; n < 20; n++) {
        int v[6];
        for (k = 0; k < 6; k++) v[k] = (int)(rnd() % ((k & 1) ? 90 : 130)) - ((k & 1) ? 25 : 30);
        if (n % 7 == 6) { v[0] += 1500; v[3] -= 1700; v[5] += 900; }     /* far off the picture */
        check_tri(v[0], v[1], v[2], v[3], v[4], v[5]);
    }
    dbg("p8008d bad "); dbgn(total_bad); dbg("\n");
    CHECK(total_bad == 0);

    /* ---- the hash of the window of both surfaces after triangles on top of each other */
    cls(0, 0x01); cls(1, 0x02);
    for (n = 0; n < 24; n++) {
        int v[6];
        for (k = 0; k < 6; k++) v[k] = (int)(rnd() % ((k & 1) ? 70 : 110)) - ((k & 1) ? 15 : 20);
        GPU_DRAW = rnd() & 1;
        tri(v[0], v[1], v[2], v[3], v[4], v[5], 1 + (rnd() % 250));
        mix(GPU_STATUS & 7); GPU_STATUS = GPU_DONE | GPU_ERR;
    }
    for (k = 0; k < 2; k++) {
        GPU_DRAW = k;
        for (y = 0; y < WH; y++) { waddr((long)y * 320); for (x = 0; x < WW; x++) mix(rdpx()); }
    }
    dbg("p8008d hash "); dbgn(hash); dbg("\n");
    finish("p8008d");
    return 0;
}
