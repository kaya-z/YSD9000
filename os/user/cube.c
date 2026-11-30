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
 * ============================================================ */
/* /bin/cube: a turning cube on the screen, drawn by the YSD8008 GPU: first as a wire frame (12 LINE commands), then with anti-aliased lines (LINEA), then with flat faces (back faces left out, TRI).  The
 * rotation and the perspective are computed here in integers (a sine table in Q14); the GPU draws on the surface that is not shown and the screen is switched at the start of a
 * frame (SHOW), so the picture never tears; the commands of a frame go into the command queue of the GPU (QUEUE) so that the CPU can compute while the GPU draws.
 * Needs the GPU window (F_GPU: the process server gives it to this program by its name).  The picture covers the screen except where the text is (the text stays on top). */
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

static const int sintab[65] = {              /* sin(2 pi i / 256) in Q14, i = 0 .. 64 */
    0, 402, 804, 1205, 1606, 2006, 2404, 2801, 3196, 3590, 3981, 4370, 4756, 5139, 5520, 5897, 6270, 6639, 7005, 7366, 7723, 8076, 8423,
    8765, 9102, 9434, 9760, 10080, 10394, 10702, 11003, 11297, 11585, 11866, 12140, 12406, 12665, 12916, 13160, 13395, 13623, 13842, 14053,
    14256, 14449, 14635, 14811, 14978, 15137, 15286, 15426, 15557, 15679, 15791, 15893, 15986, 16069, 16143, 16207, 16261, 16305, 16340,
    16364, 16379, 16384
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

static const unsigned char gray[15] = { 72, 99, 119, 136, 150, 163, 175, 186, 196, 206, 215, 224, 232, 240, 248 };   /* 255 * (k / 16) ^ (1 / 2.2): the levels of a white line on black */
static const unsigned char edges[12][2] = { {0,1}, {2,3}, {4,5}, {6,7}, {0,2}, {1,3}, {4,6}, {5,7}, {0,4}, {1,5}, {2,6}, {3,7} };
static const unsigned char faces[6][4] = { {1,3,7,5}, {0,4,6,2}, {2,6,7,3}, {0,1,5,4}, {4,5,7,6}, {0,2,3,1} };    /* seen from outside: counter clockwise */
static const unsigned char fcol[6] = { 0xE0, 0x1C, 0x03, 0xFC, 0xE3, 0x1F };                                     /* red, green, blue, yellow, magenta, cyan */

static long vx[8], vy[8], vz[8];             /* the rotated vertices */
static int  sx[8], sy[8];                    /* on the screen */

static unsigned long spin_gpu, spin_vs, spin_frame;      /* spins waiting for the GPU, for the switch of the screen; spins in one frame of the screen (the calibration) */
static void waitidle(void) { unsigned long n = 0; while (GPU_STATUS & GPU_BUSY) n++; spin_gpu += n; }
static void qwait(void) { unsigned long n = 0; while (GPU_QUEUE & GPU_QFULL) n++; spin_gpu += n; }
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

/* the cube turned by the angles ax (round the x axis) and ay (round y), projected */
static void transform(unsigned ax, unsigned ay)
{
    int i; long x, y, z, x1, z1, y2, z2, w;
    long cx = icos(ax), sxn = isin(ax), cy = icos(ay), syn = isin(ay);
    for (i = 0; i < 8; i++) {
        x = (i & 1) ? HS : -HS; y = (i & 2) ? HS : -HS; z = (i & 4) ? HS : -HS;
        x1 = (x * cy + z * syn) >> 14;  z1 = (z * cy - x * syn) >> 14;
        y2 = (y * cx - z1 * sxn) >> 14; z2 = (y * sxn + z1 * cx) >> 14;
        vx[i] = x1; vy[i] = y2; vz[i] = z2;
        w = z2 + DST;
        sx[i] = (int)(160 + x1 * FOC / w);
        sy[i] = (int)(120 - y2 * FOC / w);
    }
}
static void gline(int a, int b, unsigned c)
{
    GPU_X0 = sx[a]; GPU_Y0 = sy[a]; GPU_X1 = sx[b]; GPU_Y1 = sy[b]; GPU_COLOR = c; GPU_CMD = GPU_LINE;
}
static void glinea(int a, int b)
{
    GPU_X0 = sx[a]; GPU_Y0 = sy[a]; GPU_X1 = sx[b]; GPU_Y1 = sy[b]; GPU_COLOR = 0xFF; GPU_RAMP = RMP; GPU_CMD = GPU_LINEA;
}
static void gtri(int a, int b, int c, unsigned col)
{
    GPU_X0 = sx[a]; GPU_Y0 = sy[a]; GPU_X1 = sx[b]; GPU_Y1 = sy[b]; GPU_X2 = sx[c]; GPU_Y2 = sy[c]; GPU_COLOR = col; GPU_CMD = GPU_TRI;
}
static void gtria(int a, int b, int c, unsigned col, unsigned ramp)
{
    GPU_X0 = sx[a]; GPU_Y0 = sy[a]; GPU_X1 = sx[b]; GPU_Y1 = sy[b]; GPU_X2 = sx[c]; GPU_Y2 = sy[c]; GPU_COLOR = col; GPU_RAMP = ramp; GPU_CMD = GPU_TRIA;
}
/* a face is seen when its outward normal points to the eye (z < 0: the eye is at z = -DST) */
static int visible(const unsigned char *f)
{
    long ax = vx[f[1]] - vx[f[0]], ay = vy[f[1]] - vy[f[0]], bx = vx[f[2]] - vx[f[0]], by = vy[f[2]] - vy[f[0]];
    return ax * by - ay * bx < 0;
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
/* a phase: n frames, wire (0) or faces (1); returns the pixels of the last picture and the frames of the screen that passed */
static unsigned phase_cpu, phase_wg, phase_wv;                  /* the load of the last phase */
static int phase(int kind, int n, unsigned *vframes, unsigned *ang)                /* kind: 0 wire frame, 1 faces, 2 anti-aliased wire frame */
{
    int f, k, px = 0; unsigned long sg_start = spin_gpu, sv_start = spin_vs; unsigned back = 1, t0 = GPU_FRAME, fr0 = GPU_FRAME; unsigned long sg0 = spin_gpu, sv0 = spin_vs;
    for (f = 0; f < n; f++) {
        unsigned ax = *ang, ay = *ang * 2 + 13;
        transform(ax & 255, ay & 255);
        qwait();
        GPU_DRAW = back; GPU_COLOR = 0; GPU_CMD = GPU_CLS;
        if (kind != 1) {
            for (k = 0; k < 12; k++) {
                qwait();
                GPU_DRAW = back;
                if (kind == 0) gline(edges[k][0], edges[k][1], 0xFF); else glinea(edges[k][0], edges[k][1]);
            }
        } else {
            for (k = 0; k < 6; k++) if (visible(faces[k])) {                    /* the shades at the edges of the faces (TRIA) */
                qwait();
                GPU_DRAW = back; gtria(faces[k][0], faces[k][1], faces[k][2], fcol[k], FRM + 16 * k);
                qwait();
                GPU_DRAW = back; gtria(faces[k][0], faces[k][2], faces[k][3], fcol[k], FRM + 16 * k);
            }
            for (k = 0; k < 6; k++) if (visible(faces[k])) {                    /* the faces over them (TRI): the pixels whose centre is inside, no seams */
                qwait();
                GPU_DRAW = back; gtri(faces[k][0], faces[k][1], faces[k][2], fcol[k]);
                qwait();
                GPU_DRAW = back; gtri(faces[k][0], faces[k][2], faces[k][3], fcol[k]);
            }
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
    }
    *vframes = GPU_FRAME - t0;
    { unsigned cpu, wg, wv; load(*vframes, spin_gpu - sg_start, spin_vs - sv_start, &cpu, &wg, &wv); phase_cpu = cpu; phase_wg = wg; phase_wv = wv; }
    return px;
}

int main(void)
{
    unsigned ang = 0, v1, v2, v3, c1, c2, c3; int p1, p2, p3, k, f;
    if (GPU_ID != 0x8008) { puts("cube: no GPU (the GPU window needs F_GPU)"); return 2; }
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
