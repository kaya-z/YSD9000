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
 * ============================================================ */
/* /bin/cube: a turning cube on the screen, drawn by the YSD8008 GPU: first as a wire frame (12 LINE commands), then with anti-aliased lines (LINEA), then with flat faces
 * (back faces left out, TRIA and TRI).  The rotation and the perspective are computed here in 16 bit integers (a sine table in Q7); the GPU draws on the surface that is not
 * shown and the screen is switched at the start of a frame (SHOW), so the picture never tears; the commands of a frame go into the command queue of the GPU (QUEUE) so that the CPU
 * can compute while the GPU draws.  Needs the GPU window (F_GPU: the process server gives it to this program by its name).  The picture covers the screen except where the text is. */
#include <stdio.h>
#include <string.h>
#include "ysdos.h"
#include "ysd9000.h"

#define NF1 60                               /* the frames of each phase: the wire frame, the anti-aliased wire frame, the faces */
#define NF2 60
#define RMP 0x40                             /* the grey levels of the anti-aliased lines: RMP + 1 .. RMP + 15 */
#define FRM 0x50                             /* the shades of the face k: FRM + 16 k + 1 .. FRM + 16 k + 15 (black to the colour of the face) */
#define HS  70                               /* half the side of the cube */
#define FOC 250                              /* the focal length and the distance of the cube from the eye */
#define DST 400
#define WMIN 256                             /* the table of the reciprocals: w = z + DST from WMIN to WMIN + NREC - 1 */
#define NREC 300

static const int sintab[65] = {              /* 128 sin(2 pi i / 256), i = 0 .. 64 (Q7) */
    0, 3, 6, 9, 13, 16, 19, 22, 25, 28, 31, 34, 37, 40, 43, 46, 49, 52, 55, 58, 60, 63, 66, 68, 71, 74, 76, 79, 81, 84, 86, 88,
    91, 93, 95, 97, 99, 101, 103, 105, 106, 108, 110, 111, 113, 114, 116, 117, 118, 119, 121, 122, 122, 123, 124, 125, 126, 126,
    127, 127, 127, 128, 128, 128, 128
};
static int isin(unsigned a)
{
    unsigned q, i;
    a &= 255; q = a >> 6; i = a & 63;
    switch (q) {
    case 0:  return sintab[i];
    case 1:  return sintab[64 - i];
    case 2:  return -sintab[i];
    default: return -sintab[64 - i];
    }
}
static int icos(unsigned a) { return isin(a + 64); }
static unsigned recip[NREC];                 /* 256 FOC / w (rounded), for w = WMIN + i */

static const unsigned char gray[15] = { 72, 99, 119, 136, 150, 163, 175, 186, 196, 206, 215, 224, 232, 240, 248 };   /* 255 (k / 16) ^ (1 / 2.2): the levels of a white line on black */
/* the 12 edges, grouped by the first vertex (the registers X0, Y0 are written once for three edges) */
static const unsigned char estart[4]   = { 0, 3, 5, 6 };
static const unsigned char eend[4][3]  = { {1, 2, 4}, {1, 2, 7}, {1, 4, 7}, {2, 4, 7} };
/* the faces: the vertices counter clockwise seen from outside; the face k has the outward normal +- the axis (k >> 1) */
static const unsigned char faces[6][4] = { {1,3,7,5}, {0,4,6,2}, {2,6,7,3}, {0,1,5,4}, {4,5,7,6}, {0,2,3,1} };
static const unsigned char fcol[6] = { 0xE0, 0x1C, 0x03, 0xFC, 0xE3, 0x1F };   /* red, green, blue, yellow, magenta, cyan */

static int  ex[3], ey[3], ez[3];             /* the three axes of the cube turned (x, y, z of each) */
static int  sx[8], sy[8];                    /* the vertices on the screen */

static unsigned long spin_gpu, spin_vs, spin_frame;      /* spins waiting for the GPU, for the switch of the screen; spins in one frame of the screen (the calibration) */
static void waitidle(void) { unsigned long n = 0; while (GPU_STATUS & GPU_BUSY) n++; spin_gpu += n; }
static int room;                             /* the commands that still fit in the queue without looking at it */
static void need(void)                       /* before a command: the queue has room (it is read only when the known room is used up) */
{
    if (room == 0) {
        unsigned long n = 0; unsigned q;
        for (;;) { q = GPU_QUEUE; if (!(q & GPU_QFULL)) break; n++; }
        spin_gpu += n;
        room = 4 - (int)((q >> 8) & 15);
    }
    room--;
}
static void calibrate(void)                             /* how many spins of the loop fit in one frame of the screen (1 / 60 s) */
{
    unsigned f0 = GPU_FRAME; unsigned long n = 0;
    while (GPU_FRAME == f0) ;
    f0 = GPU_FRAME;
    while (GPU_FRAME == f0) n++;
    spin_frame = n ? n : 1;
}
/* the percentages of the last frames of the screen: dF frames, the spins of the waits */
static void load(unsigned dF, unsigned long g, unsigned long v, unsigned *cpu, unsigned *wg, unsigned *wv)
{
    unsigned long tot = spin_frame * (dF ? dF : 1);
    unsigned a = (unsigned)(g * 100 / tot), b = (unsigned)(v * 100 / tot);
    if (a > 100) a = 100;
    if (b > 100 - a) b = 100 - a;
    *wg = a; *wv = b; *cpu = 100 - a - b;
}

static void make_recip(void)
{
    unsigned i, w;
    for (i = 0; i < NREC; i++) { w = WMIN + i; recip[i] = (unsigned)((FOC * 256u + w / 2) / w); }
}
/* the cube turned by the angles ax (round the x axis) and ay (round y), projected: the axes (HS, 0, 0), (0, HS, 0), (0, 0, HS) turned, the vertices by additions */
static void transform(unsigned ax, unsigned ay)
{
    int i, k, c, s, cx = icos(ax), sxn = isin(ax), cy = icos(ay), syn = isin(ay);
    int x1, z1;
    for (k = 0; k < 3; k++) {
        int x = k == 0 ? HS : 0, y = k == 1 ? HS : 0, z = k == 2 ? HS : 0;
        x1 = (x * cy + z * syn) >> 7;  z1 = (z * cy - x * syn) >> 7;
        ex[k] = x1; ey[k] = (y * cx - z1 * sxn) >> 7; ez[k] = (y * sxn + z1 * cx) >> 7;
    }
    /* ex[k] is the x of the axis k, ey[k] its y, ez[k] its z: the vertex i = (+-axis 0) + (+-axis 1) + (+-axis 2) (bit k of i: + when set) */
    for (i = 0; i < 8; i++) {
        int x = 0, y = 0, z = 0, w, r;
        for (k = 0; k < 3; k++) {
            if (i & (1 << k)) { x += ex[k]; y += ey[k]; z += ez[k]; } else { x -= ex[k]; y -= ey[k]; z -= ez[k]; }
        }
        w = z + DST; r = (int)recip[w - WMIN];
        sx[i] = 160 + ((x * r) >> 8);
        sy[i] = 120 - ((y * r) >> 8);
    }
    (void)c; (void)s;
}
/* a face is seen when its outward normal (+- the axis k >> 1) points to the eye (z < 0: the eye is at z = -DST): the faces 0, 2, 4 have the normal +axis, 1, 3, 5 -axis */
static int visible(int k)
{
    int z = ez[k >> 1];
    return (k & 1) ? z > 0 : z < 0;
}
static int drawn_pixels(unsigned surf)          /* the pixels that are not 0 on a grid of the picture (the GPU is idle) */
{
    int x, y, n = 0;
    waitidle(); GPU_DRAW = surf;
    for (y = 40; y < 200; y += 4) {
        GPU_WADDR_L = (unsigned)(y * 320 + 40); GPU_WADDR_H = 0;
        for (x = 40; x < 280; x += 4) { GPU_PDATA = 0; GPU_CMD = GPU_PEEK; waitidle(); if (GPU_PDATA) n++; GPU_WADDR_L = (unsigned)(y * 320 + x + 4); }
    }
    return n;
}
/* a face drawn as two triangles (a, b, c) and (a, c, d): TRIA when aa is set (with the ramp of the face), TRI otherwise; the registers keep their values, so only what changes is written */
static void face(int k, int aa)
{
    const unsigned char *f = faces[k];
    need();
    GPU_X0 = sx[f[0]]; GPU_Y0 = sy[f[0]]; GPU_X1 = sx[f[1]]; GPU_Y1 = sy[f[1]]; GPU_X2 = sx[f[2]]; GPU_Y2 = sy[f[2]];
    GPU_COLOR = fcol[k]; if (aa) GPU_RAMP = FRM + 16 * k;
    GPU_CMD = aa ? GPU_TRIA : GPU_TRI;
    need();
    GPU_X1 = sx[f[2]]; GPU_Y1 = sy[f[2]]; GPU_X2 = sx[f[3]]; GPU_Y2 = sy[f[3]];             /* the vertex a stays in X0, Y0 */
    GPU_CMD = aa ? GPU_TRIA : GPU_TRI;
}

static unsigned phase_cpu, phase_wg, phase_wv;                  /* the load of the last phase */
/* a phase: n frames; kind 0 the wire frame, 1 the faces, 2 the anti-aliased wire frame; returns the pixels of the last picture and the frames of the screen that passed */
static int phase(int kind, int n, unsigned *vframes, unsigned *ang)
{
    int f, k, j, px = 0; unsigned long sg_start = spin_gpu, sv_start = spin_vs; unsigned back = 1, t0 = GPU_FRAME, fr0 = GPU_FRAME; unsigned long sg0 = spin_gpu, sv0 = spin_vs;
    for (f = 0; f < n; f++) {
        unsigned ax = *ang, ay = *ang * 2 + 13;
        transform(ax & 255, ay & 255);
        need();
        GPU_DRAW = back; GPU_COLOR = 0; GPU_CMD = GPU_CLS;
        if (kind != 1) {
            GPU_COLOR = 0xFF; GPU_RAMP = RMP;                                  /* the white of the lines */
            for (k = 0; k < 4; k++) {
                GPU_X0 = sx[estart[k]]; GPU_Y0 = sy[estart[k]];
                for (j = 0; j < 3; j++) {
                    need();
                    GPU_X1 = sx[eend[k][j]]; GPU_Y1 = sy[eend[k][j]];
                    GPU_CMD = kind == 0 ? GPU_LINE : GPU_LINEA;
                }
            }
        } else {
            for (k = 0; k < 6; k++) if (visible(k)) face(k, 1);              /* the shades at the edges of the faces (TRIA) */
            for (k = 0; k < 6; k++) if (visible(k)) face(k, 0);              /* the faces over them (TRI): the pixels whose centre is inside, no seams */
        }
        waitidle();
        if (f == n - 1) px = drawn_pixels(back);
        GPU_SHOW = back;                                       /* it is switched at the start of the next frame of the screen */
        { unsigned long t = 0; while ((GPU_STATUS & GPU_FLIP) && t < 4000000UL) t++; spin_vs += t; }
        if ((f % 30) == 29) {                                  /* a line of text over the picture: the load of the last 30 frames */
            unsigned cpu, wg, wv, now = GPU_FRAME;
            load(now - fr0, spin_gpu - sg0, spin_vs - sv0, &cpu, &wg, &wv);
            printf("\033[1;1Hfps %2u  CPU %3u%%  wait GPU %3u%%  wait screen %3u%%   ", (unsigned)(30u * 60u / ((now - fr0) ? (now - fr0) : 1)), cpu, wg, wv);
            fr0 = GPU_FRAME; sg0 = spin_gpu; sv0 = spin_vs;
        }
        back ^= 1; *ang += 3;
        room = 0;                                              /* (the GPU was waited for: look at the queue again) */
    }
    *vframes = GPU_FRAME - t0;
    { unsigned cpu, wg, wv; load(*vframes, spin_gpu - sg_start, spin_vs - sv_start, &cpu, &wg, &wv); phase_cpu = cpu; phase_wg = wg; phase_wv = wv; }
    return px;
}

int main(void)
{
    unsigned ang = 0, v1, v2, v3, c1, c2, c3; int p1, p2, p3, k, f;
    if (GPU_ID != 0x8008) { puts("cube: no GPU (the GPU window needs F_GPU)"); return 2; }
    make_recip();
    waitidle(); GPU_QUEUE = GPU_QEN; calibrate();
    GPU_DRAW = 0; GPU_COLOR = 0; GPU_CMD = GPU_CLS; waitidle();
    GPU_DRAW = 1; GPU_CMD = GPU_CLS; waitidle();
    for (k = 0; k < 15; k++) { GPU_PIDX = RMP + 1 + k; GPU_PDAT = gray[k]; GPU_PDAT = gray[k]; GPU_PDAT = gray[k]; }
    for (f = 0; f < 6; f++) {                                     /* the shades of the faces: the 3-3-2 colour of the face times the grey level */
        unsigned col = fcol[f], cr = ((col >> 5) & 7) * 255 / 7, cg = ((col >> 2) & 7) * 255 / 7, cb = (col & 3) * 255 / 3;
        for (k = 0; k < 15; k++) { GPU_PIDX = FRM + 16 * f + 1 + k; GPU_PDAT = (unsigned char)(cr * gray[k] / 255); GPU_PDAT = (unsigned char)(cg * gray[k] / 255); GPU_PDAT = (unsigned char)(cb * gray[k] / 255); }
    }
    GPU_SHOW = 0; GPU_MODE = 3;                                   /* the picture on, the text on top */
    puts("cube: the wire frame");
    p1 = phase(0, NF1, &v1, &ang); c1 = phase_cpu;
    puts("cube: the anti-aliased wire frame");
    p3 = phase(2, NF1, &v3, &ang); c3 = phase_cpu;
    puts("cube: the faces");
    p2 = phase(1, NF2, &v2, &ang); c2 = phase_cpu;
    waitidle(); GPU_QUEUE = 0; GPU_MODE = 0;
    printf("\033[26;1H\ncube: wire frame %d frames in %u screen frames (%d pixels), anti-aliased %d frames in %u screen frames (%d pixels), faces %d frames in %u screen frames (%d pixels)\n", NF1, v1, p1, NF1, v3, p3, NF2, v2, p2);
    printf("cube: the CPU works %u%% (wire frame), %u%% (anti-aliased), %u%% (faces) of the time; the rest it waits for the GPU or the screen (%lu spins a frame of the screen)\n", c1, c3, c2, spin_frame);
    puts(p1 > 20 && p3 > 20 && p2 > 200 ? "cube: ok" : "cube: nothing was drawn");
    puts("cube: bye");
    return 0;
}
