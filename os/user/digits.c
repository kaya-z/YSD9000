/* ============================================================
 * YSD9000_poc  os/user/digits.c
 * Version : 0.1.0
 * Date    : 2026-11-28
 * History :
 *   0.1.0  2026-11-28  Initial release.
 *   0.2.0  2026-11-28  The screen of the board has 80 x 25 characters (0.1.0 assumed 30 rows: the lower part was written over the last row): a 14 x 14 board
 *                      (every cell is 2 x 2 pixels of the network's 28 x 28 input, drawn with the full width square of the font), the confidence of the ten
 *                      digits as bars, the clocks of the NPU and of the CPU below.
 * ============================================================ */
/* /bin/digits: the handwritten digit demo of the YSD8007 NPU.  Draw a digit on the 14 x 14 board with the keys, press Enter: the NPU reads it
 * (784 -> 32 -> 10, INT8: two GEMV and an ARGMAX) and the same network is computed by the CPU for the comparison of the clocks.
 * The weights are /data/digits.bin (tools/npu_digits.py, trained on the PC).  Needs the NPU window (F_NPU: the process server gives it to
 * this program by its name) and the screen (80 x 25, UTF-8, ANSI) on the console.
 *   arrows / hjkl / wasd  move      space  pen up / down      x  toggle the cell      c  clear      n  the next sample digit      Enter  recognise      q  quit */
#include <stdio.h>
#include <string.h>
#include "ysdos.h"
#include "ysd9000.h"

#define NIN 784
#define H1  32
#define NOUT 10
#define BW  14                              /* the board: 14 x 14 cells, every cell is 2 x 2 pixels of the 28 x 28 image */
#define L_A1  0x0000u                       /* NPU local memory map */
#define L_A2  0x6200u
#define L_X   0x6400u
#define L_H   0x6720u
#define L_S   0x6760u
#define L_B1  0x6780u
#define L_B2  0x6800u

static unsigned char img[NIN];              /* the image of the network: 0 or 127 */
static unsigned char board[BW][BW];         /* the board: 0 or 1 */
static signed char   w1[H1 * NIN];          /* the weights in the RAM (the CPU's own computation) */
static signed char   w2[NOUT * H1];
static long          b1[H1], b2[NOUT];
static unsigned      exp_tab[64];
static int           sh1, sh2, nsamp;
static unsigned long samp_off;              /* where the sample digits start in the file */

static void putn(unsigned long v)           /* an unsigned number */
{
    char t[12]; int i = 0;
    if (v == 0) t[i++] = '0';
    while (v) { t[i++] = (char)('0' + (int)(v % 10)); v /= 10; }
    while (i) putchar(t[--i]);
}
static void ps(const char *s) { while (*s) putchar(*s++); }
static void at(int r, int c) { putchar(27); putchar('['); putn((unsigned)r); putchar(';'); putn((unsigned)c); putchar('H'); }
static void sgr(const char *s) { putchar(27); putchar('['); ps(s); putchar('m'); }
static void spaces(int n) { while (n-- > 0) putchar(' '); }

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
static unsigned long npu_total, npu_core, cpu_clk;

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

/* ---- the screen (80 x 25): the board at the left (14 rows of 14 cells, a cell is a full width square of 2 columns), the bars at the right */
static int cx = 7, cy = 7, pen;
static void cell(int x, int y, int cur)
{
    at(4 + y, 4 + 2 * x);
    if (cur) { sgr("1;33"); ps(board[y][x] ? "■" : "□"); }
    else if (board[y][x]) { sgr("1;37"); ps("■"); }
    else { sgr("34"); ps("・"); }
    sgr("0");
}
static void to_image(void)
{
    int x, y;
    memset(img, 0, sizeof img);
    for (y = 0; y < BW; y++) for (x = 0; x < BW; x++) if (board[y][x]) {
        img[(2 * y) * 28 + 2 * x] = img[(2 * y) * 28 + 2 * x + 1] = img[(2 * y + 1) * 28 + 2 * x] = img[(2 * y + 1) * 28 + 2 * x + 1] = 127;
    }
}
static void draw_board(void)
{
    int x, y;
    for (y = 0; y < BW; y++) for (x = 0; x < BW; x++) cell(x, y, x == cx && y == cy);
}
static void pen_line(void)
{
    at(18, 3); spaces(40); at(18, 3);
    if (pen) { sgr("1;32"); ps("ペン: 下げ（動くと描く）"); } else { sgr("1;30"); ps("ペン: 上げ（スペースで描き始める）"); }
    sgr("0"); spaces(2);
}
static void panel(void)
{
    sgr("0"); putchar(27); ps("[2J");
    at(1, 1); sgr("1;37;44"); ps(" YSD8007 NPU   手書き数字認識（784 → 32 → 10）"); spaces(27); sgr("0");
    at(3, 3); sgr("36"); ps("描く"); sgr("0");
    at(3, 36); sgr("36"); ps("判定（確信度）"); sgr("0");
    at(23, 3); ps("移動: 矢印 / hjkl / wasd   ペン: スペース   反転: x");
    at(24, 3); ps("消す: c    手本: n    判定: Enter    終了: q");
    draw_board(); pen_line();
}
static void clear_result(void)
{
    int i;
    for (i = 0; i < NOUT; i++) { at(4 + i, 36); spaces(42); }
    at(15, 36); spaces(42);
    for (i = 19; i <= 21; i++) { at(i, 3); spaces(76); }
}
static void result(int npu, int cpu)
{
    unsigned sum = 0, i, p[NOUT];
    int mx = score[npu];
    for (i = 0; i < NOUT; i++) { int d = mx - score[i]; sum += d > 63 ? 0 : exp_tab[d]; }
    for (i = 0; i < NOUT; i++) { int d = mx - score[i]; p[i] = sum ? (unsigned)(((unsigned long)(d > 63 ? 0 : exp_tab[d]) * 100UL) / sum) : 0; }
    for (i = 0; i < NOUT; i++) {
        unsigned n = p[i] * 18 / 100, k;
        at(4 + (int)i, 36); sgr((int)i == npu ? "1;33" : "0"); putn(i);
        at(4 + (int)i, 38); if (p[i] < 10) putchar(' '); if (p[i] < 100) putchar(' '); putn(p[i]); putchar('%');
        at(4 + (int)i, 44); sgr((int)i == npu ? "1;32" : "34");
        for (k = 0; k < 18; k++) ps(k < n ? "■" : "　");
        sgr("0");
    }
    at(15, 36); sgr("1;33"); ps("答え: "); putn((unsigned)npu); sgr("0"); ps(cpu == npu ? "   （CPU も同じ答え）" : "   （CPU と答えが違う！）");
    at(19, 3); sgr("36"); ps("NPU"); sgr("0"); ps("  "); putn(npu_core); ps(" クロック   ← 25,408 回の積和（784×32 + 32×10）");
    at(20, 3); sgr("36"); ps("CPU"); sgr("0"); ps("  "); putn(cpu_clk); ps(" クロック   ← 同じ計算をソフトウェアで");
    at(21, 3); sgr("1;33"); ps("NPU は CPU の約 "); putn(npu_core ? cpu_clk / npu_core : 0); ps(" 倍速い"); sgr("0");
    ps("（盤面を送る時間を入れても約 "); putn(npu_total ? cpu_clk / npu_total : 0); ps(" 倍）");
}

static void put_cell(int x, int y) { board[y][x] = 1; cell(x, y, x == cx && y == cy); }
static void move(int dx, int dy)
{
    int ox = cx, oy = cy;
    cx += dx; cy += dy;
    if (cx < 0) cx = 0;
    if (cx >= BW) cx = BW - 1;
    if (cy < 0) cy = 0;
    if (cy >= BW) cy = BW - 1;
    if (pen) board[cy][cx] = 1;
    cell(ox, oy, 0);
    cell(cx, cy, 1);
}

int main(void)
{
    puts("digits: loading /data/digits.bin ...");
    if (load()) { puts("digits: cannot read /data/digits.bin (tools/npu_digits.py)"); return 1; }
    if (NPU_ID != 0x8007) { puts("digits: no NPU (the NPU window needs F_NPU)"); return 2; }
    panel();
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
        else if (c == ' ') { pen = !pen; if (pen) put_cell(cx, cy); pen_line(); }
        else if (c == 'x') { board[cy][cx] = !board[cy][cx]; cell(cx, cy, 1); }
        else if (c == 'c') { memset(board, 0, sizeof board); clear_result(); draw_board(); }
        else if (c == 'n') {
            static int ns;
            unsigned char s[NIN];
            int x, y;
            if (rd(samp_off + (unsigned long)(ns % nsamp) * (NIN + 1), s, NIN)) { at(25, 1); puts("digits: sample read error"); continue; }
            ns++;
            for (y = 0; y < BW; y++) for (x = 0; x < BW; x++) {
                int m = s[(2 * y) * 28 + 2 * x] | s[(2 * y) * 28 + 2 * x + 1] | s[(2 * y + 1) * 28 + 2 * x] | s[(2 * y + 1) * 28 + 2 * x + 1];
                board[y][x] = m > 63;
            }
            clear_result(); draw_board();
        }
        else if (c == '\r' || c == '\n') {
            unsigned long t0;
            int npu, cpu;
            to_image();
            at(15, 36); sgr("1;33"); ps("判定中..."); sgr("0");
            npu = npu_recognise();
            if (npu < 0) { at(15, 36); ps("NPU エラー          "); continue; }
            t0 = ysd_cycles();
            cpu = cpu_recognise();
            cpu_clk = ysd_cycles() - t0;
            result(npu, cpu);
        }
    }
    at(25, 1); sgr("0"); puts("digits: bye");
    return 0;
}
