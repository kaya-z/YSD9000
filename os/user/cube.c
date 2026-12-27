/* ============================================================
 * YSD9000_poc  os/user/cube.c
 * Version : 0.1.0
 * Date    : 2026-11-30
 * History :
 *   0.1.0  2026-11-30  Initial release.
 *   0.2.0  2026-11-30  A third phase: the wire frame with the anti-aliased lines of the GPU (LINEA: the grey levels RAMP + 1 .. 15 of a palette set here, gamma 2.2).
 *                      The faces are drawn twice: first with TRIA (the edges shaded from black to the colour of the face, a palette set here), then with TRI over it: TRI fills the pixels
 *                      whose centre is inside exactly (no seam between the two triangles of a face or between two faces) and the pixels whose centre is outside keep the shade of TRIA,
 *                      so the outside of the cube gets a smooth fringe.
 *   0.3.0  2026-11-30  The load of the CPU: the time the CPU waits (for the GPU and for the switch of the screen) is counted in spins and calibrated with the frame counter of the
 *                      screen (a program has no clock counter); a line of text over the picture every 30 frames (frames a second, CPU, waiting for the GPU, waiting for the screen).
 *   0.4.0  2026-11-30  The CPU work of a frame made small (the CPU was busy 83 - 92% of the time: it was the bottleneck, not the GPU): 16 bit integers only (a 32 bit multiply and divide
 *                      are library routines), the cube is made of three turned axes (9 products a frame, the vertices by additions), the perspective by a table of reciprocals (no division in a
 *                      frame), the visible faces from the sign of the z of the axes, and fewer register writes (the colour once; the edges with the same start one after the other).
 *   0.5.0  2026-11-30  A better looking picture: a light from the upper left front lights the faces (flat shading: the brightness of a face from its normal, 10 levels from a deep blue
 *                      in the shade over steel blue to a warm white), and the background is a gradient of 16 bands (FILL) instead of black.  The palette is made here: BG, then the lit
 *                      material: for each level the colour of the face and the 15 colours of its edges (TRIA) that go from the background to the face; RMP for the lines.
 *   0.6.0  2026-11-30  Two styles, chosen with a key while it runs: the lit steel blue (default) and the flat colours of before (each face its own hue, softened); `c` toggles (the palette
 *                      is written again), space goes on to the next phase, `q` quits.  Each phase is 360 frames (about 7 s) instead of 60.
 *   0.7.0  2026-12-27  More work for the GPU (it was busy 26 - 36% of the time while the CPU waited for the screen): the large cube is larger on the screen and two smaller cubes go
 *                      round it (drawn from the back to the front); the picture is computed while the GPU fills the background; the queue is looked at in line; the faces that are seen are found
 *                      from the direction of their vertices on the screen.
 *                      The load of the CPU was shown too high (80% for 60%): the compiler had expanded the waiting loops in line, each with another time for a spin; now all the waits
 *                      and the calibration run the same loop.  The line of text shows the load of the GPU too (BUSY sampled while the CPU works, and the waits).
 *                      The summary gives the frames really drawn (it said 360 after space too).
 *                      The faces ran at 47 - 51 frames a second on the board: the next scene (and the faces that are seen) is computed while the CPU waits for the switch of the
 *                      screen, the text and the keys are done while the GPU fills the background, no snprintf and no 32 bit division in a frame, one scale for a whole small cube.
 * ============================================================ */
/* /bin/cube: a turning cube on the screen, drawn by the YSD8008 GPU: first as a wire frame (12 LINE commands), then with anti-aliased lines (LINEA), then with flat faces
 * (back faces left out, TRIA and TRI).  The rotation and the perspective are computed here in 16 bit integers (a sine table in Q7); the GPU draws on the surface that is not
 * shown and the screen is switched at the start of a frame (SHOW), so the picture never tears; the commands of a frame go into the command queue of the GPU (QUEUE) so that the CPU
 * can compute while the GPU draws.  Needs the GPU window (F_GPU: the process server gives it to this program by its name).  The picture covers the screen except where the text is. */
#include <stdio.h>
#include <string.h>
#include "ysdos.h"
#include "ysd9000.h"

#define NF1 360                              /* the frames of each phase: the wire frame, the anti-aliased wire frame, the faces */
#define NF2 360
#define RMP 0xE0                             /* the grey levels of the anti-aliased lines: RMP + 1 .. RMP + 15 */
#define BG  0x01                             /* the 16 bands of the background: BG .. BG + 15 (dark blue at the top to a dark violet at the bottom) */
#define MAT 0x20                             /* the lit material: the level l: the colour of the face MAT + 16 l, the 15 colours of its edges MAT + 16 l + 1 .. + 15 */
#define NLV 12                               /* the levels of the brightness (0 .. NLV - 1) */
#define HS  70                               /* half the side of the large cube */
#define HS2 26                               /* half the side of the small cubes */
#define ORB 160                              /* the radius of their orbit */
#define NCUBE 3                              /* the cubes: 0 the large one, 1 and 2 the small ones */
#define FOC 320                              /* the focal length and the distance of the cube from the eye */
#define DST 400
#define WMIN 180                             /* the table of the reciprocals: w = z + DST from WMIN to WMIN + NREC - 1 */
#define NREC 440

static const int sintab[65] = {              /* 128 sin(2 pi i / 256), i = 0 .. 64 (Q7) */
    0, 3, 6, 9, 13, 16, 19, 22, 25, 28, 31, 34, 37, 40, 43, 46, 49, 52, 55, 58, 60, 63, 66, 68, 71, 74, 76, 79, 81, 84, 86, 88,
    91, 93, 95, 97, 99, 101, 103, 105, 106, 108, 110, 111, 113, 114, 116, 117, 118, 119, 121, 122, 122, 123, 124, 125, 126, 126,
    127, 127, 127, 128, 128, 128, 128
};
static int sn[256 + 64];                     /* 128 sin(2 pi i / 256) for a whole turn and a quarter (made from sintab) */
#define isin(a) (sn[(unsigned char)(a)])
#define icos(a) (sn[(unsigned char)(a) + 64])
static void make_sin(void)
{
    int i;
    for (i = 0; i < 64; i++) { sn[i] = sn[i + 256] = sintab[i]; sn[i + 64] = sintab[64 - i]; sn[i + 128] = -sintab[i]; sn[i + 192] = -sintab[64 - i]; }
}
static unsigned recip[NREC];                 /* 256 FOC / w (rounded), for w = WMIN + i */

static const unsigned char gray[15] = { 72, 99, 119, 136, 150, 163, 175, 186, 196, 206, 215, 224, 232, 240, 248 };   /* 255 (k / 16) ^ (1 / 2.2): the levels of a white line on black */
static int style;                            /* 0: the lit blue, 1: a hue for each face */
static int quit;                             /* q was typed */
static int  lev[6];                          /* the colour of each face: MAT + 16 x the brightness level */
/* the light: a direction towards the light in the view, Q7 and times 128 / HS (so that the dot product with an axis (ex, ey, ez) of length HS is in Q7 after >> 7): from the upper left, in front */
static const int LX = -140, LY = 140, LZ = -124;

static int  ex[3], ey[3], ez[3];             /* the three axes of the large cube turned (x, y, z of each) */
static int  sx[NCUBE][8], sy[NCUBE][8];      /* the vertices on the screen */
static int  cz[NCUBE];                       /* the z of the centres */
static unsigned char order[NCUBE];           /* the cubes from the back to the front */

/* the waits.  Spin while (register & mask) == val, at most `max` times.  The program has no clock: the time is counted in spins, so the waits and the calibration must run the very same
 * loop; it is called through a volatile pointer because the compiler would expand it in line, each place with another time for a spin. */
static unsigned spin_loop(volatile unsigned *reg, unsigned mask, unsigned val, unsigned max)
{
    unsigned n = 0;
    while ((*reg & mask) == val && n < max) n++;
    return n;
}
static unsigned (*volatile spin)(volatile unsigned *, unsigned, unsigned, unsigned) = spin_loop;
#define SPINMAX 60000u
#define GPU_STATUSW (*(volatile unsigned *)0xFD42)       /* STATUS as a word (the high byte is 0 or CMD: masked) */
static unsigned long spin_gpu, spin_vs, spin_frame;      /* spins waiting for the GPU, for the switch of the screen; spins in one frame of the screen (the calibration) */
static void waitidle(void) { unsigned n; do { n = spin(&GPU_STATUSW, GPU_BUSY, GPU_BUSY, SPINMAX); spin_gpu += n; } while (n == SPINMAX); }
static void queue_wait(void) { spin_gpu += spin(&GPU_QUEUE, GPU_QFULL, GPU_QFULL, SPINMAX); }
#define need() do { if (GPU_QUEUE & GPU_QFULL) queue_wait(); } while (0)      /* before a command: the queue has room */
static void calibrate(void)                             /* how many spins of the loop fit in one frame of the screen (1 / 60 s) */
{
    unsigned n;
    spin(&GPU_FRAME, 0xFFFFu, GPU_FRAME, SPINMAX);
    n = spin(&GPU_FRAME, 0xFFFFu, GPU_FRAME, SPINMAX);
    spin_frame = n ? n : 1;
}
/* the load of the GPU while the CPU works: BUSY is sampled at points spread over the work of a frame */
static unsigned ns, nb;                      /* the samples, the samples with BUSY */
#define SAMPLE() do { ns++; if (GPU_STATUS & GPU_BUSY) nb++; } while (0)
/* the percentages of the last dF frames of the screen, from the spins g (the GPU) and v (the switch of the screen) and the samples: the CPU works when it does not wait; the GPU is busy
 * while the CPU waits for it, idle while the CPU waits for the screen, and in the rest of the time busy as often as the samples say */
static void load(unsigned dF, unsigned long g, unsigned long v, unsigned *cpu, unsigned *gpu)
{
    unsigned long tot = spin_frame * (dF ? dF : 1);
    unsigned a, b, c, t;
    while (tot > 600) { tot >>= 1; g >>= 1; v >>= 1; }                /* 16 bit divisions (600 x 100 fits): the 32 bit ones cost more than half a frame */
    t = tot ? (unsigned)tot : 1; if (g > 600) g = 600; if (v > 600) v = 600;
    a = (unsigned)g * 100 / t; b = (unsigned)v * 100 / t;
    while (ns > 600) { ns >>= 1; nb >>= 1; }
    if (b > 100) b = 100;
    if (a > 100 - b) a = 100 - b;
    c = 100 - a - b;
    *cpu = c; *gpu = a + c * nb / (ns ? ns : 1);
    ns = nb = 0;
}

static void make_recip(void)
{
    unsigned i, w;
    for (i = 0; i < NREC; i++) { w = WMIN + i; recip[i] = (unsigned)((FOC * 256UL + w / 2) / w); }
}
#define SCALE(v, r) ((v) < 0 ? -(int)(((unsigned)-(v) * (r)) >> 8) : (int)(((unsigned)(v) * (r)) >> 8))     /* v r / 256; |v| r < 65536 */
/* the vertex i of the cube n at (x, y, z) (z from WMIN), projected */
#define VERTEX(i) do { unsigned r = recip[z]; px[i] = 160 + SCALE(x, r); py[i] = 120 - SCALE(y, r); } while (0)
/* the vertices of the cube n with the centre (x, y, z) and the axes (ax, ay, az): the vertex i = the centre +- axis 0 +- axis 1 +- axis 2 (bit k of i: + when set); from one vertex to the
 * next only one axis changes its sign (0 1 3 2 6 7 5 4), so a vertex is three additions and two products */
static void project(int n, int x, int y, int z, const int *ax, const int *ay, const int *az)
{
    int *px = sx[n], *py = sy[n]; int dx, dy, dz;
    cz[n] = z; z += DST - WMIN;
    SAMPLE();
    x -= ax[0] + ax[1] + ax[2]; y -= ay[0] + ay[1] + ay[2]; z -= az[0] + az[1] + az[2];
    VERTEX(0);
    dx = 2 * ax[0]; dy = 2 * ay[0]; dz = 2 * az[0];
    x += dx; y += dy; z += dz; VERTEX(1);
    x += 2 * ax[1]; y += 2 * ay[1]; z += 2 * az[1]; VERTEX(3);
    x -= dx; y -= dy; z -= dz; VERTEX(2);
    SAMPLE();
    x += 2 * ax[2]; y += 2 * ay[2]; z += 2 * az[2]; VERTEX(6);
    x += dx; y += dy; z += dz; VERTEX(7);
    x -= 2 * ax[1]; y -= 2 * ay[1]; z -= 2 * az[1]; VERTEX(5);
    x -= dx; y -= dy; z -= dz; VERTEX(4);
}
/* a small cube: the scale of its centre for all the vertices (the depth of the cube is small against its distance), so the edges are three vectors on the screen and a vertex is two additions */
static void project_small(int n, int x, int y, int z, const int *ax, const int *ay)
{
    int *px = sx[n], *py = sy[n]; unsigned r = recip[z + DST - WMIN]; int k, X, Y, ux, uy, vx, vy, wx, wy;
    cz[n] = z;
    SAMPLE();
    k = 2 * ax[0]; ux = SCALE(k, r); k = -2 * ay[0]; uy = SCALE(k, r);
    k = 2 * ax[1]; vx = SCALE(k, r); k = -2 * ay[1]; vy = SCALE(k, r);
    k = 2 * ax[2]; wx = SCALE(k, r); k = -2 * ay[2]; wy = SCALE(k, r);
    X = 160 + SCALE(x, r) - ((ux + vx + wx) >> 1); Y = 120 - SCALE(y, r) - ((uy + vy + wy) >> 1);
    px[0] = X; py[0] = Y; px[4] = X + wx; py[4] = Y + wy;
    X += ux; Y += uy; px[1] = X; py[1] = Y; px[5] = X + wx; py[5] = Y + wy;
    X += vx; Y += vy; px[3] = X; py[3] = Y; px[7] = X + wx; py[7] = Y + wy;
    X -= ux; Y -= uy; px[2] = X; py[2] = Y; px[6] = X + wx; py[6] = Y + wy;
}
/* the scene for the angle a, in four steps (background() does them while the GPU fills the bands): 0 the axes of the large cube (turned round x and y), 1 the large cube, 2 and 3 the small
 * cubes (the same axes, HS2 long) on a tilted circle round it, half a turn apart; 3 also the order from the back to the front */
static int fx[3], fy[3];              /* the axes of the small cubes */
static void shade(void);
static void scene(unsigned a, int step)
{
    int i, j, k;
    if (step == 0) {
        int cx = icos(a), sxn = isin(a), cy = icos(2 * a + 13), syn = isin(2 * a + 13);
        for (k = 0; k < 3; k++) {
            int x = k == 0 ? HS : 0, y = k == 1 ? HS : 0, z = k == 2 ? HS : 0, z1;
            ex[k] = (x * cy + z * syn) >> 7;  z1 = (z * cy - x * syn) >> 7;
            ey[k] = (y * cx - z1 * sxn) >> 7; ez[k] = (y * sxn + z1 * cx) >> 7;
            fx[k] = (ex[k] * (HS2 * 256 / HS)) >> 8; fy[k] = (ey[k] * (HS2 * 256 / HS)) >> 8;
        }
        shade();
    } else if (step == 1) project(0, 0, 0, 0, ex, ey, ez);
    else {
        int u = (ORB * icos(a)) >> 7, v = (ORB * isin(a)) >> 7, w = (v * 3) >> 3;
        if (step == 2) { project_small(1, u, w, v, fx, fy); return; }
        project_small(2, -u, -w, -v, fx, fy);
        for (i = 0; i < NCUBE; i++) {                                        /* sorted by z, the largest (the farthest) first */
            for (j = i; j > 0 && cz[order[j - 1]] < cz[i]; j--) order[j] = order[j - 1];
            order[j] = (unsigned char)i;
        }
    }
}
/* the brightness level of the faces: 2 (ambient) .. NLV - 1 (facing the light); the face k has the outward normal +- the axis k >> 1; the cubes have the same axes */
static void shade(void)
{
    int a, d;
    if (style) { for (a = 0; a < 6; a++) lev[a] = MAT + 16 * a; return; }
    for (a = 0; a < 3; a++) {
        d = (ex[a] * LX + ey[a] * LY + ez[a] * LZ) >> 7;      /* the axis . the light, Q7 */
        lev[2 * a] = MAT + 32 + (d > 0 ? ((d * (NLV - 3)) >> 7) << 4 : 0);
        lev[2 * a + 1] = MAT + 32 + (d < 0 ? ((-d * (NLV - 3)) >> 7) << 4 : 0);
    }
}
static int drawn_pixels(unsigned surf)          /* the pixels that are not 0 on a grid of the picture (the GPU is idle) */
{
    int x, y, n = 0;
    waitidle(); GPU_DRAW = surf;
    for (y = 40; y < 200; y += 4) {
        GPU_WADDR_L = (unsigned)(y * 320 + 40); GPU_WADDR_H = 0;
        for (x = 40; x < 280; x += 4) { GPU_PDATA = 0; GPU_CMD = GPU_PEEK; waitidle(); if (GPU_PDATA >= MAT) n++; GPU_WADDR_L = (unsigned)(y * 320 + x + 4); }
    }
    return n;
}
/* the faces: the vertices in the order round the face; the face k has the outward normal +- the axis (k >> 1).  Written out with constant indices: a loop over tables costs the CPU
 * more than the GPU needs for a small cube. */
#define FACES(F) F(0, 1, 3, 7, 5) F(1, 0, 4, 6, 2) F(2, 2, 6, 7, 3) F(3, 0, 1, 5, 4) F(4, 4, 5, 7, 6) F(5, 0, 2, 3, 1)
#define FACES3(F) F(0, 1, 3, 7, 5) F(2, 2, 6, 7, 3) F(4, 4, 5, 7, 6)      /* one of each pair of opposite faces */
/* a face is seen when its vertices go round clockwise on the screen (the nearest face with no turn, {0,2,3,1}: bottom left, top left, top right): the cross product of two edges; the products are compared, their difference could overflow */
#define SEEN(k, a, b, c, d) if ((px[b] - px[a]) * (py[c] - py[a]) > (py[b] - py[a]) * (px[c] - px[a])) seen |= 1 << k;
/* a face as two triangles (a, b, c) and (a, c, d); the registers keep their values, so only what changes is written: the vertex a stays in X0, Y0 */
#define DRAW(k, a, b, c, d) if (seen & (1 << k)) { \
    int x2 = px[c], y2 = py[c]; \
    SAMPLE(); need(); \
    GPU_X0 = px[a]; GPU_Y0 = py[a]; GPU_X1 = px[b]; GPU_Y1 = py[b]; GPU_X2 = x2; GPU_Y2 = y2; \
    COLOURS(lev[k]) GPU_CMD = TRIANGLE; \
    need(); \
    GPU_X1 = x2; GPU_Y1 = y2; GPU_X2 = px[d]; GPU_Y2 = py[d]; GPU_CMD = TRIANGLE; }
static unsigned char vis[NCUBE];             /* the faces of each cube that are seen (bit k: the face k) */
static void visible(int n)
{
    const int *px = sx[n], *py = sy[n]; unsigned seen = 0;
    if (n == 2) { vis[2] = vis[1]; return; }                              /* the small cubes are turned alike */
    if (n == 1) { FACES3(SEEN) seen |= (~seen & 0x15) << 1; }              /* no perspective inside a small cube: of two opposite faces one is seen */
    else { FACES(SEEN) }
    vis[n] = (unsigned char)seen;
}
static void draw_faces(int n)
{
    const int *px = sx[n], *py = sy[n]; unsigned seen = vis[n];
#define TRIANGLE GPU_TRIA                    /* the shades at the edges of the faces */
#define COLOURS(l) GPU_COLOR = l; GPU_RAMP = l;
    FACES(DRAW)
#undef TRIANGLE
#undef COLOURS
#define TRIANGLE GPU_TRI                     /* the faces over them: the pixels whose centre is inside, no seams */
#define COLOURS(l) GPU_COLOR = l;
    FACES(DRAW)
}
/* the 12 edges, three from each of four vertices (X0, Y0 are written once for the three) */
#define EDGE(e) need(); GPU_X1 = px[e]; GPU_Y1 = py[e]; GPU_CMD = cmd;
#define EDGES(a, b, c, d) SAMPLE(); need(); GPU_X0 = px[a]; GPU_Y0 = py[a]; EDGE(b) EDGE(c) EDGE(d)
static void draw_wire(int n, int cmd)
{
    const int *px = sx[n], *py = sy[n];
    EDGES(0, 1, 2, 4)
    EDGES(3, 1, 2, 7)
    EDGES(5, 1, 4, 7)
    EDGES(6, 2, 4, 7)
}

/* the background: 16 horizontal bands over the whole picture (15 rows each); a band takes the GPU about 0.3 ms and four wait in the queue: in that time the rest of the scene for the angle a is computed
 * (the steps from sdone; the others were done while the frame before waited for the switch of the screen) */
static int sdone, nstep;                     /* the steps of the next scene that are done; the steps of a scene: 4, with the faces that are seen 4 + NCUBE; 0 before the first phase:
                                                only the background, and no key is read (it would be lost) */
static void step(unsigned a) { if (sdone < 4) scene(a, sdone); else visible(sdone - 4); sdone++; }
static void chores(void);
static void background(unsigned a)
{
    int b, y = 0;
    need(); GPU_X0 = 0; GPU_X1 = 319;
    for (b = 0; b < 16; b++, y += 15) {
        if ((b & 3) == 3) SAMPLE();
        need();
        GPU_Y0 = y; GPU_Y1 = y + 14; GPU_COLOR = BG + b; GPU_CMD = GPU_FILL;
        if (b >= 2 && (b & 1) == 0 && sdone < nstep) step(a);
        if (b == 5 && nstep) chores();
    }
    sdone = 0;
}
static void make_palette(void);
/* the keys: c = the other style, space = the next phase, q = quit; returns 1 for the next phase */
static int keys(void)
{
    int next = 0;
    while (!quit && ysd_kbhit()) {
        int c = getchar();
        if (c == 'c' || c == 'C') { style ^= 1; waitidle(); make_palette(); shade(); }      /* (the levels of the scene that is computed already) */
        else if (c == 'q' || c == 'Q') quit = 1;
        else if (c == ' ') next = 1;
    }
    return next;
}
/* the line of text: 9600 baud is 16 characters a frame of the screen, so a line printed at once would stop the picture for 2 or 3 frames: it is sent 3 characters every 3rd frame (the console needs CPU time for each) */
#define WIN 60                               /* the frames of a window of the load */
static char line[] = "\033[1;1Hfps     CPU    %  GPU    % ", *lp = line + sizeof line - 1;
#define L_FPS 10                             /* the places of the numbers in it (3 characters each) */
#define L_CPU 18
#define L_GPU 28
/* a number of 3 digits without the zeros in front (snprintf costs the CPU half a frame) */
static void num3(char *p, unsigned v)
{
    unsigned h = v / 100, t; v -= h * 100; t = v / 10;
    p[0] = h ? '0' + h : ' '; p[1] = h || t ? '0' + t : ' '; p[2] = '0' + (v - t * 10);
}
static void send_line(int all)
{
    int k;
    if (!*lp) return;
    for (k = 0; *lp && (all || k < 3); k++) putchar(*lp++);
    ysd_flush();
}
/* the work beside the picture, done while the GPU fills the background: the line of text, the keys, each every 3rd frame */
static int skip, tick;
static void chores(void)                     /* (3 characters cost the CPU about 5 ms: not in frames one after the other) */
{
    if (++tick == 3) { tick = 0; send_line(0); }
    else if (tick == 1 && keys()) skip = 1;
}
static unsigned phase_cpu, phase_gpu;                           /* the load of the last phase */
static int phase_n;                                            /* the frames it drew (less than asked for after space or q) */
/* a phase: n frames; kind 0 the wire frame, 1 the faces, 2 the anti-aliased wire frame; returns the pixels of the last picture and the frames of the screen that passed */
static int phase(int kind, int n, unsigned *vframes, unsigned *ang)
{
    int f, i, px = 0; unsigned back = 1, t0, fr0, nw = 0, sc = 0, sg = 0; unsigned long sg0, sv0;
    ns = nb = 0; sdone = 0; nstep = kind == 1 ? 4 + NCUBE : 4; skip = 0; t0 = fr0 = GPU_FRAME; sg0 = spin_gpu; sv0 = spin_vs;
    for (f = 0; f < n && !skip && !quit; f++) {
        need();
        GPU_DRAW = back;
        background(*ang & 255);
        if (kind != 1) { need(); GPU_COLOR = 0xFF; GPU_RAMP = RMP; }           /* the white of the lines */
        for (i = 0; i < NCUBE; i++) {
            if (kind == 1) draw_faces(order[i]); else draw_wire(order[i], kind == 0 ? GPU_LINE : GPU_LINEA);
        }
        *ang += 2;                                             /* the GPU still draws: the load of the last WIN frames */
        if ((f % WIN) == WIN - 1) {
            unsigned cpu, gpu, now = GPU_FRAME;
            load(now - fr0, spin_gpu - sg0, spin_vs - sv0, &cpu, &gpu);
            num3(line + L_FPS, WIN * 60u / ((now - fr0) ? (now - fr0) : 1)); num3(line + L_CPU, cpu); num3(line + L_GPU, gpu); lp = line;
            sc += cpu; sg += gpu; nw++; fr0 = now; sg0 = spin_gpu; sv0 = spin_vs;
        }
        waitidle();
        if (f == n - 1 || skip || quit) { *vframes = GPU_FRAME - t0; if (nw) { phase_cpu = sc / nw; phase_gpu = sg / nw; } px = drawn_pixels(back); }
        GPU_SHOW = back;                                       /* it is switched at the start of the next frame of the screen */
        while (sdone < nstep && (GPU_STATUSW & GPU_FLIP)) step(*ang & 255);      /* the next scene: a frame with more work than others (the text) then still ends in time */
        spin_vs += spin(&GPU_STATUSW, GPU_FLIP, GPU_FLIP, SPINMAX);
        back ^= 1;
    }
    phase_n = f;
    send_line(1);
    return px;
}

static unsigned char pal_bg[16][3];           /* the colours of the bands */
static void putc3(unsigned char r, unsigned char g, unsigned char b) { GPU_PDAT = r; GPU_PDAT = g; GPU_PDAT = b; }
static unsigned char mix(int a, int b, unsigned w) { return (unsigned char)(a + (int)(((long)(b - a) * (long)w) / 255L)); }      /* a + (b - a) w / 255 */
static const unsigned char hue[6][3] = { {230, 50, 50}, {60, 200, 80}, {60, 100, 235}, {240, 210, 50}, {210, 70, 200}, {60, 200, 220} };   /* red, green, blue, yellow, magenta, cyan */
/* the colour of a face and the 15 colours of its edges (from about the middle band of the background to the face, the gamma 2.2 levels): the entries idx .. idx + 15 */
static void setmat(int idx, int r, int g, int b)
{
    int k;
    GPU_PIDX = idx; putc3((unsigned char)r, (unsigned char)g, (unsigned char)b);
    for (k = 0; k < 15; k++) { GPU_PDAT = mix(pal_bg[7][0], r, gray[k]); GPU_PDAT = mix(pal_bg[7][1], g, gray[k]); GPU_PDAT = mix(pal_bg[7][2], b, gray[k]); }
}
static void make_palette(void)
{
    int i, l, k;
    /* the background: from (6, 8, 30) at the top to (36, 26, 70) at the bottom */
    for (i = 0; i < 16; i++) {
        pal_bg[i][0] = (unsigned char)(6 + (30 * i) / 15); pal_bg[i][1] = (unsigned char)(8 + (18 * i) / 15); pal_bg[i][2] = (unsigned char)(30 + (40 * i) / 15);
        GPU_PIDX = BG + i; putc3(pal_bg[i][0], pal_bg[i][1], pal_bg[i][2]);
    }
    if (style == 0) {
        /* the material: three stops: the shade (30, 40, 110), steel blue (80, 160, 220) at 60%, a warm white (255, 244, 210) */
        for (l = 0; l < NLV; l++) {
            int r, g, b, t = (l * 255) / (NLV - 1);                      /* 0 .. 255 */
            if (t < 153) { unsigned w = (unsigned)(t * 255 / 153); r = mix(30, 80, w); g = mix(40, 160, w); b = mix(110, 220, w); }
            else { unsigned w = (unsigned)((t - 153) * 255 / 102); r = mix(80, 255, w); g = mix(160, 244, w); b = mix(220, 210, w); }
            setmat(MAT + 16 * l, r, g, b);
        }
    } else {
        for (l = 0; l < 6; l++) setmat(MAT + 16 * l, hue[l][0], hue[l][1], hue[l][2]);   /* the face l has the hue l */
    }
    GPU_PIDX = RMP; putc3(255, 255, 255);                            /* the lines: the grey levels of a white line over the background */
    for (k = 0; k < 15; k++) { GPU_PDAT = mix(pal_bg[7][0], 255, gray[k]); GPU_PDAT = mix(pal_bg[7][1], 255, gray[k]); GPU_PDAT = mix(pal_bg[7][2], 255, gray[k]); }
}

int main(void)
{
    unsigned ang = 0, v1 = 0, v2 = 0, v3 = 0, c1 = 0, c2 = 0, c3 = 0, g1 = 0, g2 = 0, g3 = 0; int p1 = 0, p2 = 0, p3 = 0, n1 = 0, n2 = 0, n3 = 0;
    if (GPU_ID != 0x8008) { puts("cube: no GPU (the GPU window needs F_GPU)"); return 2; }
    make_sin(); make_recip();
    waitidle(); GPU_QUEUE = GPU_QEN; calibrate();
    make_palette();
    GPU_DRAW = 0; background(0); waitidle();
    GPU_DRAW = 1; background(0); waitidle();
    GPU_SHOW = 0; GPU_MODE = 3;                                   /* the picture on, the text on top */
    printf("\033[25;1Hc: colours  space: next  q: quit");               /* the keys, on the last row */
    puts("cube: the wire frame");
    p1 = phase(0, NF1, &v1, &ang); c1 = phase_cpu; g1 = phase_gpu; n1 = phase_n;
    if (!quit) { puts("cube: the anti-aliased wire frame"); p3 = phase(2, NF1, &v3, &ang); c3 = phase_cpu; g3 = phase_gpu; n3 = phase_n; }
    if (!quit) { puts("cube: the faces"); p2 = phase(1, NF2, &v2, &ang); c2 = phase_cpu; g2 = phase_gpu; n2 = phase_n; }
    waitidle(); GPU_QUEUE = 0; GPU_MODE = 0;
    if (quit) { printf("\033[26;1H\ncube: stopped\ncube: bye\n"); waitidle(); GPU_QUEUE = 0; GPU_MODE = 0; return 0; }
    printf("\033[26;1H\ncube: wire frame %d frames in %u screen frames (%d pixels), anti-aliased %d frames in %u screen frames (%d pixels), faces %d frames in %u screen frames (%d pixels)\n", n1, v1, p1, n3, v3, p3, n2, v2, p2);
    printf("cube: the CPU works %u%% (wire frame), %u%% (anti-aliased), %u%% (faces) of the time, the GPU %u%%, %u%%, %u%% (%lu spins a frame of the screen)\n", c1, c3, c2, g1, g3, g2, spin_frame);
    puts(p1 > 20 && p3 > 20 && p2 > 200 ? "cube: ok" : "cube: nothing was drawn");
    puts("cube: bye");
    return 0;
}
