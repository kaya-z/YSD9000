/* ============================================================
 * YSD9000_poc  os/user/digits.c
 * Version : 0.1.0
 * Date    : 2026-11-28
 * History :
 *   0.1.0  2026-11-28  Initial release.
 * ============================================================ */
/* /bin/digits: the handwritten digit demo of the YSD8007 NPU.  Draw a digit on the 28 x 28 board with the keys, press Enter: the NPU reads it
 * (784 -> 32 -> 10, INT8: two GEMV and an ARGMAX) and the same network is computed by the CPU for the comparison of the clocks.
 * The weights are /data/digits.bin (tools/npu_digits.py, trained on the PC).  Needs the NPU window (F_NPU: the process server gives it to
 * this program by its name) and the screen (80 x 30, UTF-8, ANSI) on the console.
 *   arrows / hjkl / wasd  move      space  pen up / down      x  toggle the pixel      t  thick pen      c  clear
 *   n  the next sample digit        Enter  recognise          q  quit                                                           */
#include <stdio.h>
#include <string.h>
#include "ysdos.h"
#include "ysd9000.h"

#define NIN 784
#define H1  32
#define NOUT 10
#define L_A1  0x0000u                       /* NPU local memory map */
#define L_A2  0x6200u
#define L_X   0x6400u
#define L_H   0x6720u
#define L_S   0x6760u
#define L_B1  0x6780u
#define L_B2  0x6800u

static unsigned char img[NIN];              /* the board: 0 or 127 */
static signed char   w1[H1 * NIN];          /* the weights in the RAM (the CPU's own computation) */
static signed char   w2[NOUT * H1];
static long          b1[H1], b2[NOUT];
static unsigned long samp_off;               /* where the sample digits start in the file */
static unsigned      exp_tab[64];
static int           sh1, sh2, nsamp;
static unsigned char buf[512];

static void putn(unsigned long v)           /* an unsigned number */
{
    char t[12]; int i = 0;
    if (v == 0) t[i++] = '0';
    while (v) { t[i++] = (char)('0' + (int)(v % 10)); v /= 10; }
    while (i) putchar(t[--i]);
}
static void at(int r, int c) { putchar(27); putchar('['); putn((unsigned)r); putchar(';'); putn((unsigned)c); putchar('H'); }
static void sgr(int n) { putchar(27); putchar('['); putn((unsigned)n); putchar('m'); }

/* ---- the file of the weights */
static int rd(unsigned long off, void *p, unsigned n)
{
    unsigned char *d = (unsigned char *)p;
    while (n) {
        unsigned k = n > 512 ? 512 : n;
        int r = ysd_fs_read("/data/digits.bin", off, d, k);
        if (r != (int)k) return -1;
        off += k; d += k; n -= k;
    }
    return 0;
}
static unsigned u16(const unsigned char *p) { return (unsigned)(p[0] | (p[1] << 8)); }
static long i32(const unsigned char *p) { return (long)((unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24)); }

static void up(unsigned dst, const void *src, unsigned n)       /* bytes into the local memory of the NPU */
{
    const unsigned char *s = (const unsigned char *)src;
    NPU_ADDR = dst;
    while (n--) NPU_DATAB = *s++;
}

static int load(void)
{
    unsigned char h[16], t[128 + 8];
    unsigned long o = 16 + 128;
    int i;
    if (rd(0, h, 16) || memcmp(h, "DGT1", 4)) return -1;
    sh1 = (int)u16(h + 4); sh2 = (int)u16(h + 6); nsamp = (int)u16(h + 8);
    if (nsamp > 20) nsamp = 20;
    if (rd(16, t, 128)) return -1;
    for (i = 0; i < 64; i++) exp_tab[i] = u16(t + 2 * i);
    if (rd(o, w1, sizeof w1)) return -1;
    o += sizeof w1;
    for (i = 0; i < H1; i++) { if (rd(o + 4UL * (unsigned)i, t, 4)) return -1; b1[i] = i32(t); }
    o += 4UL * H1;
    if (rd(o, w2, sizeof w2)) return -1;
    o += sizeof w2;
    for (i = 0; i < NOUT; i++) { if (rd(o + 4UL * (unsigned)i, t, 4)) return -1; b2[i] = i32(t); }
    o += 4UL * NOUT;
    samp_off = o;
    /* into the NPU (the weights stay there) */
    up(L_A1, w1, sizeof w1);
    up(L_A2, w2, sizeof w2);
    for (i = 0; i < H1; i++) { NPU_ADDR = L_B1 + 4u * (unsigned)i; NPU_DATAW = (unsigned)b1[i]; NPU_DATAW = (unsigned)((unsigned long)b1[i] >> 16); }
    for (i = 0; i < NOUT; i++) { NPU_ADDR = L_B2 + 4u * (unsigned)i; NPU_DATAW = (unsigned)b2[i]; NPU_DATAW = (unsigned)((unsigned long)b2[i] >> 16); }
    return 0;
}

/* ---- the NPU */
static int gemv(unsigned a, unsigned x, unsigned y, unsigned rows, unsigned cols, unsigned shift, unsigned flags, unsigned b)
{
    NPU_A_BASE = a; NPU_X_BASE = x; NPU_Y_BASE = y; NPU_ROWS = rows; NPU_COLS = cols; NPU_SHIFT = shift; NPU_FLAGS = flags; NPU_B_BASE = b;
    NPU_CMD = NPU_GEMV;
    while (NPU_STATUS & NPU_BUSY) ;
    if (NPU_STATUS & NPU_ERR) { NPU_STATUS = 7; return -1; }
    NPU_STATUS = NPU_DONE;
    return 0;
}

static signed char score[NOUT];
static unsigned long npu_total, npu_core;

static int npu_recognise(void)
{
    unsigned long t0 = ysd_cycles();
    int i, best;
    up(L_X, img, NIN);
    if (gemv(L_A1, L_X, L_H, H1, NIN, (unsigned)sh1, NPU_F_RELU | NPU_F_BIAS, L_B1)) return -1;
    npu_core = NPU_CYCLES;
    if (gemv(L_A2, L_H, L_S, NOUT, H1, (unsigned)sh2, NPU_F_BIAS, L_B2)) return -1;
    npu_core += NPU_CYCLES;
    NPU_X_BASE = L_S; NPU_COLS = NOUT;
    NPU_CMD = NPU_ARGMAX;
    while (NPU_STATUS & NPU_BUSY) ;
    npu_core += NPU_CYCLES;
    best = (int)NPU_RESULT;
    NPU_STATUS = NPU_DONE;
    NPU_ADDR = L_S;
    for (i = 0; i < NOUT; i++) score[i] = (signed char)NPU_DATAB;
    npu_total = ysd_cycles() - t0;
    return best;
}

/* ---- the same network on the CPU */
static signed char hid[H1];
static unsigned long cpu_clk;
static int cpu_recognise(void)
{
    signed char cs[NOUT];
    int i, j, best = 0;
    long v, acc;
    for (i = 0; i < H1; i++) {
        const signed char *w = w1 + i * NIN;
        acc = b1[i];
        for (j = 0; j < NIN; j++) acc += (long)((int)w[j] * (int)img[j]);
        v = (acc + (1L << (sh1 - 1))) >> sh1;
        hid[i] = (signed char)(v < 0 ? 0 : v > 127 ? 127 : v);
    }
    for (i = 0; i < NOUT; i++) {
        const signed char *w = w2 + i * H1;
        signed char s;
        acc = b2[i];
        for (j = 0; j < H1; j++) acc += (long)((int)w[j] * (int)hid[j]);
        v = (acc + (sh2 ? (1L << (sh2 - 1)) : 0)) >> sh2;
        s = (signed char)(v < -128 ? -128 : v > 127 ? 127 : v);
        cs[i] = s;
        if (i == 0 || s > cs[best]) best = i;
    }
    return best;
}

/* ---- the screen: the board is 28 rows; a pixel is a full width cell of 2 columns */
static int cx = 14, cy = 14, pen, thick;
static void cell(int x, int y, int cur)
{
    at(y + 1, 3 + 2 * x);
    if (cur) sgr(43); else if (img[y * 28 + x]) sgr(47); else sgr(40);
    if (!cur && !img[y * 28 + x]) { sgr(37); putchar(' '); putchar('.'); } else { putchar(' '); putchar(' '); }
    sgr(0);
}
static void redraw(void)
{
    int x, y;
    sgr(0); putchar(27); putchar('['); putchar('2'); putchar('J');
    for (y = 0; y < 28; y++) for (x = 0; x < 28; x++) cell(x, y, x == cx && y == cy);
}
static void set(int x, int y)
{
    if (x < 0 || y < 0 || x > 27 || y > 27) return;
    img[y * 28 + x] = 127; cell(x, y, 0);
}
static void stamp(void)
{
    set(cx, cy);
    if (thick) { set(cx + 1, cy); set(cx, cy + 1); set(cx + 1, cy + 1); }
}
static void move(int dx, int dy)
{
    int ox = cx, oy = cy;
    cx += dx; cy += dy;
    if (cx < 0) cx = 0; if (cx > 27) cx = 27; if (cy < 0) cy = 0; if (cy > 27) cy = 27;
    cell(ox, oy, 0);
    if (pen) stamp();
    cell(cx, cy, 1);
}
static void panel(void)
{
    at(1, 62);  puts("YSD8007 NPU");
    at(2, 62);  puts("digit demo");
    at(4, 62);  puts("arrows hjkl wasd");
    at(5, 62);  puts("space  pen");
    at(6, 62);  puts("x  pixel");
    at(7, 62);  puts("t  thick pen");
    at(8, 62);  puts("c  clear");
    at(9, 62);  puts("n  sample");
    at(10, 62); puts("Enter  judge");
    at(11, 62); puts("q  quit");
}
static void status(void)
{
    at(13, 62); puts(pen ? "pen: down " : "pen: up   ");
    at(14, 62); puts(thick ? "thick     " : "thin      ");
}
static void result(int npu, int cpu)
{
    unsigned sum = 0, pct, i;
    int mx = score[npu];
    for (i = 0; i < NOUT; i++) { int d = mx - score[i]; sum += d > 63 ? 0 : exp_tab[d]; }
    pct = sum ? (unsigned)((25600UL) / sum) : 0;
    at(16, 62); puts("answer:           ");
    at(16, 70); putn((unsigned)npu); puts("  ("); putn(pct); puts("%)  ");
    at(18, 62); puts("NPU compute   "); at(19, 62); putn(npu_core); puts(" clk    ");
    at(20, 62); puts("NPU with I/O  "); at(21, 62); putn(npu_total); puts(" clk    ");
    at(23, 62); puts("CPU only      "); at(24, 62); putn(cpu_clk); puts(" clk    ");
    at(26, 62); puts("x "); putn(npu_core ? cpu_clk / npu_core : 0); puts(" (compute)    ");
    at(27, 62); puts("x "); putn(npu_total ? cpu_clk / npu_total : 0); puts(" (with I/O)    ");
    at(28, 62); puts(cpu == npu ? "CPU = NPU      " : "CPU != NPU !!  ");
}

int main(void)
{
    puts("digits: loading /data/digits.bin ...");
    if (load()) { puts("digits: cannot read /data/digits.bin (tools/npu_digits.py)"); return 1; }
    if (NPU_ID != 0x8007) { puts("digits: no NPU (the NPU window needs F_NPU)"); return 2; }
    redraw(); panel(); status();
    cell(cx, cy, 1);
    for (;;) {
        int c = getchar();
        if (c == 27) {
            int c2 = getchar();
            if (c2 == '[') { int c3 = getchar(); c = c3 == 'A' ? 'k' : c3 == 'B' ? 'j' : c3 == 'C' ? 'l' : c3 == 'D' ? 'h' : 0; }
        }
        if (c == 'q') break;
        else if (c == 'h' || c == 'a') move(-1, 0);
        else if (c == 'l' || c == 'd') move(1, 0);
        else if (c == 'k' || c == 'w') move(0, -1);
        else if (c == 'j' || c == 's') move(0, 1);
        else if (c == ' ') { pen = !pen; if (pen) stamp(); status(); cell(cx, cy, 1); }
        else if (c == 'x') { img[cy * 28 + cx] = img[cy * 28 + cx] ? 0 : 127; cell(cx, cy, 1); }
        else if (c == 't') { thick = !thick; status(); }
        else if (c == 'c') { memset(img, 0, sizeof img); redraw(); panel(); status(); cell(cx, cy, 1); }
        else if (c == 'n') {
            static int ns;
            if (rd(samp_off + (unsigned long)(ns % nsamp) * (NIN + 1), img, NIN)) { at(29, 1); puts("digits: sample read error"); continue; }
            ns++;
            redraw(); panel(); status(); cell(cx, cy, 1);
        }
        else if (c == '\r' || c == '\n') {
            unsigned long t0;
            int npu = npu_recognise(), cpu;
            if (npu < 0) { at(16, 62); puts("NPU error      "); continue; }
            t0 = ysd_cycles();
            cpu = cpu_recognise();
            cpu_clk = ysd_cycles() - t0;
            result(npu, cpu);
        }
    }
    at(29, 1); sgr(0); puts("digits: bye");
    return 0;
}
