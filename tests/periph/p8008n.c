/* ============================================================
 * YSD9000_poc  tests/periph/p8008n.c
 * Version : 0.1.0
 * Date    : 2026-11-30
 * History :
 *   0.1.0  2026-11-30  Initial release.
 * ============================================================ */
/* YSD8008 GPU stage 6 (docs/YSD8008.md 1.3): LINEA, a line with anti-aliased edges (Wu).  The major axis (x when |dx| >= |dy|) is walked from the smaller end to the larger one; for
 * every k of it the minor coordinate is p = O0 + dm k / D (D the length of the major axis, dm the change of the minor one): the pixel floor(p) is covered by 1 - t and the next one by
 * t (t = the fraction of p, in 16ths: lt = (16 m + D / 2) / D, m the remainder); level 16 is COLOR, 1 .. 15 is RAMP + level, 0 is not drawn.  The program computes the same on the CPU
 * in long integers and compares the window 0 .. WW-1 x 0 .. WH-1 pixel by pixel for directed and random lines (also far off the picture), checks that the two directions of a line give
 * the same picture, then prints a hash of the window: the simulator and the RTL must print the same line (tests/run_tests.sh). */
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
static void linea(unsigned s, int x0, int y0, int x1, int y1)
{
    GPU_DRAW = s; GPU_X0 = x0; GPU_Y0 = y0; GPU_X1 = x1; GPU_Y1 = y1; GPU_COLOR = FG; GPU_RAMP = RAMP; run(GPU_LINEA);
}
static long floordiv(long a, long b)                    /* b > 0 */
{
    long q = a / b;
    if (a % b != 0 && a < 0) q--;
    return q;
}
/* the reference: the expected index of every pixel of the window */
static unsigned char want[WH][WW];
static void put(long x, long y, int level)
{
    if (level <= 0 || x < 0 || x >= WW || y < 0 || y >= WH) return;
    want[(int)y][(int)x] = level >= 16 ? FG : (unsigned char)(RAMP + level);
}
static void reference(int x0, int y0, int x1, int y1)
{
    long ax = x0, ay = y0, bx = x1, by = y1, dxa, dya, m0, m1, o0, o1, t, D, dm, k, n, fl, m, p, lt, X, Y;
    int xmaj, py, px;
    for (py = 0; py < WH; py++) for (px = 0; px < WW; px++) want[py][px] = BG;
    dxa = bx > ax ? bx - ax : ax - bx; dya = by > ay ? by - ay : ay - by;
    if (dxa == 0 && dya == 0) { put(ax, ay, 16); return; }
    xmaj = dxa >= dya;
    m0 = xmaj ? ax : ay; m1 = xmaj ? bx : by; o0 = xmaj ? ay : ax; o1 = xmaj ? by : bx;
    if (m0 > m1) { t = m0; m0 = m1; m1 = t; t = o0; o0 = o1; o1 = t; }
    D = m1 - m0; dm = o1 - o0;
    for (k = 0; k <= D; k++) {
        n = dm * k; fl = floordiv(n, D); m = n - fl * D; p = o0 + fl;
        lt = (16 * m + D / 2) / D;
        X = xmaj ? m0 + k : p; Y = xmaj ? p : m0 + k;
        if (xmaj ? (X >= 0 && X < WW) : (Y >= 0 && Y < WH)) {
            put(X, Y, (int)(16 - lt));
            if (xmaj) put(X, Y + 1, (int)lt); else put(X + 1, Y, (int)lt);
        }
    }
}
static unsigned compare(unsigned s)
{
    int x, y; unsigned bad = 0;
    GPU_DRAW = s;
    for (y = 0; y < WH; y++) {
        waddr((long)y * 320);
        for (x = 0; x < WW; x++) if (rdpx() != want[y][x]) bad++;
    }
    return bad;
}
static unsigned total_bad;
static void check_line(int x0, int y0, int x1, int y1)
{
    unsigned b;
    cls(0, BG);
    linea(0, x0, y0, x1, y1);
    CHECK((GPU_STATUS & 7) == GPU_DONE);
    GPU_STATUS = GPU_DONE | GPU_ERR;
    reference(x0, y0, x1, y1);
    b = compare(0);
    if (b) { dbg("bad "); dbgn(b); dbg(" linea "); dbgn((unsigned)x0); dbg(" "); dbgn((unsigned)y0); dbg(" "); dbgn((unsigned)x1); dbg(" "); dbgn((unsigned)y1); dbg("\n"); }
    total_bad += b;
}

int main(void)
{
    int x, y; unsigned n, k, bad;
    CHECK(GPU_ID == 0x8008);
    CHECK((GPU_FEATURES & 256) == 256);

    /* ---- directed: a point, horizontal, vertical, 45 degrees, shallow and steep, both directions of the slope, short, off the picture */
    check_line(5, 5, 5, 5);
    check_line(3, 8, 50, 8);
    check_line(9, 2, 9, 35);
    check_line(2, 2, 30, 30);
    check_line(2, 30, 30, 2);
    check_line(2, 4, 60, 13);                                /* shallow */
    check_line(2, 30, 60, 22);                               /* shallow, going up */
    check_line(10, 2, 17, 38);                               /* steep */
    check_line(30, 36, 22, 2);                               /* steep, going up */
    check_line(1, 1, 2, 1);                                  /* two pixels */
    check_line(-20, -10, 40, 20);                            /* from off the picture */
    check_line(50, 30, 200, 90);                             /* to off the picture */
    check_line(-500, -400, 600, -300);                       /* far away: nothing, or a corner */
    check_line(-300, 5, 400, 35);                            /* across the window */

    /* ---- the two directions of a line are the same picture (LINE is not symmetric, LINEA is) */
    for (n = 0; n < 6; n++) {
        int v[4];
        for (k = 0; k < 4; k++) v[k] = (int)(rnd() % ((k & 1) ? 40 : 64));
        cls(0, BG); cls(1, BG);
        linea(0, v[0], v[1], v[2], v[3]); linea(1, v[2], v[3], v[0], v[1]);
        GPU_STATUS = GPU_DONE | GPU_ERR;
        bad = 0;
        for (y = 0; y < WH; y++) { for (x = 0; x < WW; x++) { GPU_DRAW = 0; waddr((long)y * 320 + x); run(GPU_PEEK); if (GPU_PDATA != 0) { unsigned char a = GPU_PDATA; GPU_DRAW = 1; waddr((long)y * 320 + x); run(GPU_PEEK); if (GPU_PDATA != a) bad++; } else { GPU_DRAW = 1; waddr((long)y * 320 + x); run(GPU_PEEK); if (GPU_PDATA != 0) bad++; } } }
        if (bad) { dbg("directions "); dbgn(bad); dbg("\n"); }
        total_bad += bad;
    }

    /* ---- random lines */
    for (n = 0; n < 12; n++) {
        int v[4];
        for (k = 0; k < 4; k++) v[k] = (int)(rnd() % ((k & 1) ? 70 : 100)) - ((k & 1) ? 15 : 20);
        check_line(v[0], v[1], v[2], v[3]);
    }
    dbg("p8008n bad "); dbgn(total_bad); dbg("\n");
    CHECK(total_bad == 0);

    /* ---- the hash of the window of both surfaces after lines on top of each other */
    cls(0, 0x01); cls(1, 0x02);
    for (n = 0; n < 20; n++) {
        int v[4];
        for (k = 0; k < 4; k++) v[k] = (int)(rnd() % ((k & 1) ? 60 : 90)) - ((k & 1) ? 10 : 12);
        GPU_DRAW = rnd() & 1; GPU_RAMP = 1 + (rnd() % 200);
        GPU_X0 = v[0]; GPU_Y0 = v[1]; GPU_X1 = v[2]; GPU_Y1 = v[3]; GPU_COLOR = 1 + (rnd() % 250); run(GPU_LINEA);
        mix(GPU_STATUS & 7); GPU_STATUS = GPU_DONE | GPU_ERR;
    }
    for (k = 0; k < 2; k++) {
        GPU_DRAW = k;
        for (y = 0; y < WH; y++) { waddr((long)y * 320); for (x = 0; x < WW; x++) mix(rdpx()); }
    }
    dbg("p8008n hash "); dbgn(hash); dbg("\n");
    finish("p8008n");
    return 0;
}
