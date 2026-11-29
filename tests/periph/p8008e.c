/* ============================================================
 * YSD9000_poc  tests/periph/p8008e.c
 * Version : 0.1.0
 * Date    : 2026-11-29
 * History :
 *   0.1.0  2026-11-29  Initial release.
 * ============================================================ */
/* YSD8008 GPU stage 3 (docs/YSD8008.md 0.6): TRIA, a triangle with anti-aliased edges.  Four sub-rows in every row; the crossing of an edge at the sub-row s = 4k + i is
 * X16 = 16 xa + floor(2 dx (2s + 1) / dy) (in 1/16 pixel); L, R of a sub-row: the smaller and the larger crossing of the two edges; the pixel x covers
 * S = sum over the 4 sub-rows of clamp(min(R, 16x + 16) - max(L, 16x), 0, 16); level = (S + 2) >> 2 (0 .. 16): 0 is not drawn, 16 is COLOR, 1 .. 15 is RAMP + level.
 * The program computes the same on the CPU in long integers (the pixels of the edges one by one, the inside by the rows) and compares the window 0 .. WW-1 x 0 .. WH-1 of the
 * picture pixel by pixel, for directed and random triangles (also vertices far off the picture), then prints a hash of the window of both surfaces: the simulator and the RTL
 * must print the same line (tests/run_tests.sh). */
#include "pcheck.h"

#define WW 64
#define WH 40
#define RAMP 100
#define FG 0xA5
#define BG 0x11

static unsigned lfsr = 0xACE1u;
static unsigned rnd(void) { lfsr = (lfsr >> 1) ^ (unsigned)(-(int)(lfsr & 1u) & 0xB400u); return lfsr; }
static unsigned hash = 0x1234u;
static void mix(unsigned v) { hash = (hash * 31u) ^ v ^ (hash >> 11); }

static void run(unsigned char c) { GPU_CMD = c; while (GPU_STATUS & GPU_BUSY) ; }
static void waddr(long a) { GPU_WADDR_L = (unsigned)(a & 0xFFFF); GPU_WADDR_H = (unsigned char)((a >> 16) & 1); }
static unsigned char rdpx(void) { run(GPU_PEEK); return GPU_PDATA; }
static void cls(unsigned s, unsigned c) { GPU_DRAW = s; GPU_COLOR = c; run(GPU_CLS); }
static void tria(int x0, int y0, int x1, int y1, int x2, int y2, unsigned c)
{
    GPU_X0 = x0; GPU_Y0 = y0; GPU_X1 = x1; GPU_Y1 = y1; GPU_X2 = x2; GPU_Y2 = y2; GPU_COLOR = c; GPU_RAMP = RAMP; run(GPU_TRIA);
}

static long floordiv(long a, long b)                    /* b > 0 */
{
    long q = a / b;
    if (a % b != 0 && a < 0) q--;
    return q;
}
/* the reference: the expected index of every pixel of the window */
static unsigned char want[WH][WW];
static void reference(int x0, int y0, int x1, int y1, int x2, int y2)
{
    long vx[3], vy[3], ymin, ymax, y, xa[3], ya[3], yb[3], dx[3], dy[3], tx, ty, Lq[4], Rq[4], lo, hi, xq, ss, minL, maxL, minR, maxR, xs, xe, xin_lo, xin_hi, x, S, h, l, w;
    int e, i, n, ok, px, py, lv;
    vx[0] = x0; vx[1] = x1; vx[2] = x2; vy[0] = y0; vy[1] = y1; vy[2] = y2;
    ymin = ymax = y0;
    for (e = 0; e < 3; e++) {
        long ax = vx[e], ay = vy[e], bx = vx[(e + 1) % 3], by = vy[(e + 1) % 3];
        if (ay > by) { tx = ax; ax = bx; bx = tx; ty = ay; ay = by; by = ty; }
        xa[e] = ax; ya[e] = ay; yb[e] = by; dx[e] = bx - ax; dy[e] = by - ay;
        if (vy[e] < ymin) ymin = vy[e];
        if (vy[e] > ymax) ymax = vy[e];
    }
    for (py = 0; py < WH; py++) for (px = 0; px < WW; px++) want[py][px] = BG;
    for (y = (ymin < 0 ? 0 : ymin); y <= ymax - 1 && y < WH; y++) {
        ok = 1;
        for (i = 0; i < 4; i++) {
            n = 0; lo = hi = 0;
            for (e = 0; e < 3; e++) {
                if (dy[e] == 0 || y < ya[e] || y >= yb[e]) continue;
                ss = 4 * (y - ya[e]) + i;
                xq = 16 * xa[e] + floordiv(2 * dx[e] * (2 * ss + 1), dy[e]);
                if (n == 0 || xq < lo) lo = xq;
                if (n == 0 || xq > hi) hi = xq;
                n++;
            }
            if (n < 2) { ok = 0; break; }
            Lq[i] = lo; Rq[i] = hi;
        }
        if (!ok) continue;
        minL = maxL = Lq[0]; minR = maxR = Rq[0];
        for (i = 1; i < 4; i++) {
            if (Lq[i] < minL) minL = Lq[i];
            if (Lq[i] > maxL) maxL = Lq[i];
            if (Rq[i] < minR) minR = Rq[i];
            if (Rq[i] > maxR) maxR = Rq[i];
        }
        xs = minL >> 4; xe = (maxR - 1) >> 4;
        xin_lo = (maxL + 15) >> 4; xin_hi = (minR >> 4) - 1;
        for (x = xs; x <= xe; ) {
            if (xin_lo <= xin_hi && x >= xin_lo && x <= xin_hi) {              /* inside: all four sub-rows cover the whole pixel */
                long xend = xin_hi < xe ? xin_hi : xe, xx;
                for (xx = (x < 0 ? 0 : x); xx <= xend && xx < WW; xx++) want[(int)y][(int)xx] = FG;
                x = xend + 1;
                continue;
            }
            S = 0;
            for (i = 0; i < 4; i++) {
                h = Rq[i] < 16 * x + 16 ? Rq[i] : 16 * x + 16; l = Lq[i] > 16 * x ? Lq[i] : 16 * x; w = h - l;
                if (w > 0) S += w;
            }
            lv = (int)((S + 2) >> 2);
            if (lv > 0 && x >= 0 && x < WW) want[(int)y][(int)x] = lv >= 16 ? FG : (unsigned char)(RAMP + lv);
            x++;
        }
    }
}
static unsigned compare(void)
{
    int x, y; unsigned bad = 0;
    for (y = 0; y < WH; y++) {
        waddr((long)y * 320);
        for (x = 0; x < WW; x++) if (rdpx() != want[y][x]) bad++;
    }
    return bad;
}
static unsigned total_bad;
static void check_tria(int x0, int y0, int x1, int y1, int x2, int y2)
{
    unsigned b;
    cls(0, BG); GPU_DRAW = 0;
    tria(x0, y0, x1, y1, x2, y2, FG);
    CHECK((GPU_STATUS & 7) == GPU_DONE);
    GPU_STATUS = GPU_DONE | GPU_ERR;
    reference(x0, y0, x1, y1, x2, y2);
    b = compare();
    if (b) { dbg("bad "); dbgn(b); dbg(" tria "); dbgn((unsigned)x0); dbg(" "); dbgn((unsigned)y0); dbg(" "); dbgn((unsigned)x1); dbg(" "); dbgn((unsigned)y1); dbg(" "); dbgn((unsigned)x2); dbg(" "); dbgn((unsigned)y2); dbg("\n"); }
    total_bad += b;
}

int main(void)
{
    int x, y; unsigned n, k;
    CHECK(GPU_ID == 0x8008);
    CHECK((GPU_FEATURES & 32) == 32);
    GPU_RAMP = 0x1234; CHECK(GPU_RAMP == 0x34);                  /* the low byte only */

    /* ---- directed: a point, a line (nothing), a triangle each way round, flat top and bottom, steep and shallow edges, clipped, far off the picture */
    check_tria(3, 3, 40, 20, 21, 11);
    check_tria(5, 5, 5, 5, 5, 5);                            /* no area: nothing */
    check_tria(10, 10, 50, 10, 30, 35);
    check_tria(10, 30, 50, 30, 30, 5);
    check_tria(2, 2, 60, 5, 20, 38);                         /* a shallow edge */
    check_tria(40, -30, 90, 20, 50, 70);
    check_tria(-500, -400, 600, -300, 100, 500);
    check_tria(1000, -900, -800, 700, 1500, 1200);

    /* ---- on the surface 1 (the surface 0 stays as it was), the ramp base wraps round 255 */
    cls(0, 0x44); cls(1, 0x55); GPU_DRAW = 1;
    GPU_RAMP = 250; GPU_X0 = 5; GPU_Y0 = 5; GPU_X1 = 50; GPU_Y1 = 8; GPU_X2 = 20; GPU_Y2 = 35; GPU_COLOR = 0x77; run(GPU_TRIA);
    CHECK((GPU_STATUS & 7) == GPU_DONE); GPU_STATUS = GPU_DONE | GPU_ERR;
    GPU_DRAW = 0; waddr(0L); CHECK(rdpx() == 0x44); waddr(30L * 320 + 20); CHECK(rdpx() == 0x44);
    GPU_DRAW = 1; waddr(0L); CHECK(rdpx() == 0x55); waddr(10L * 320 + 20); CHECK(rdpx() == 0x77);
    waddr(6L * 320 + 5); y = rdpx(); CHECK(y == 0x55 || y == 0x77 || (y >= 251 && y <= 255) || y <= 9);

    /* ---- random triangles, compared pixel by pixel */
    for (n = 0; n < 5; n++) {
        int v[6];
        for (k = 0; k < 6; k++) v[k] = (int)(rnd() % ((k & 1) ? 90 : 130)) - ((k & 1) ? 25 : 30);
        if (n == 4) { v[0] += 1500; v[3] -= 1700; v[5] += 900; }
        check_tria(v[0], v[1], v[2], v[3], v[4], v[5]);
    }
    dbg("p8008e bad "); dbgn(total_bad); dbg("\n");
    CHECK(total_bad == 0);

    /* ---- the hash of the window of both surfaces after triangles on top of each other */
    cls(0, 0x01); cls(1, 0x02);
    for (n = 0; n < 6; n++) {
        int v[6];
        for (k = 0; k < 6; k++) v[k] = (int)(rnd() % ((k & 1) ? 70 : 110)) - ((k & 1) ? 15 : 20);
        GPU_DRAW = rnd() & 1;
        GPU_RAMP = 1 + (rnd() % 200);
        GPU_X0 = v[0]; GPU_Y0 = v[1]; GPU_X1 = v[2]; GPU_Y1 = v[3]; GPU_X2 = v[4]; GPU_Y2 = v[5]; GPU_COLOR = 1 + (rnd() % 250); run(GPU_TRIA);
        mix(GPU_STATUS & 7); GPU_STATUS = GPU_DONE | GPU_ERR;
    }
    for (k = 0; k < 2; k++) {
        GPU_DRAW = k;
        for (y = 0; y < WH; y++) { waddr((long)y * 320); for (x = 0; x < WW; x++) mix(rdpx()); }
    }
    dbg("p8008e hash "); dbgn(hash); dbg("\n");
    finish("p8008e");
    return 0;
}
