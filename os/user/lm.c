/* ============================================================
 * YSD9000_poc  os/user/lm.c
 * Version : 0.1.0
 * Date    : 2026-11-28
 * History :
 *   0.1.0  2026-11-28  Initial release.
 *   0.2.0  2026-11-28  A clearer screen: the line that is being written in one place, the finished lines as a list marked "new" (not in the training data)
 *                      or "learned", the temperature as a selector, one line of keys.
 * ============================================================ */
/* /bin/lm: the character level language model demo of the YSD8007 NPU.  A small recurrent network (tools/npu_lm.py, trained on the PC) writes
 * Japanese one character at a time: every step is two GEMV on the NPU (the state and the scores of the next character); the CPU only picks a
 * character from the scores with a temperature.  Needs the NPU window (F_NPU, given to this program by its name) and the screen (UTF-8) on the console.
 *   1 2 3 4  the temperature (0.5 0.8 1.0 1.4)    space  pause / go on     q  quit                                                          */
#include <stdio.h>
#include <string.h>
#include "ysdos.h"
#include "ysd9000.h"

#define MAXV 560
#define DE 32
#define HH 48
#define XW (DE + HH)                        /* the columns of the state matrix: the character embedding and the state */
#define MAXC 2200                           /* the training lines: the length and the characters, in u16 */
#define LMAX 30                             /* the longest line */
#define NHIST 9                             /* the finished lines on the screen (the screen has 80 x 25 characters) */

static int V, sh1, sh2, ntab, nline;
static unsigned etab[4][256];
static unsigned char chars[MAXV][4];
static signed char   emb[MAXV * DE];
static unsigned      ctext[MAXC];
static unsigned      l_w, l_x[2], l_b, l_wo, l_bo, l_s;     /* the local memory of the NPU */
static signed char   sc[MAXV];
static unsigned long rng = 1;
static const char *tname[4] = { "0.5", "0.8", "1.0", "1.4" };

static void putn(unsigned long v)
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
static unsigned rnd(void) { rng ^= rng << 7; rng ^= rng >> 9; rng ^= rng << 8; return (unsigned)(rng & 0xFFFF); }

static unsigned u16(const unsigned char *p) { return (unsigned)(p[0] | (p[1] << 8)); }
static unsigned long off;
static int rd(void *p, unsigned n)                 /* the next n bytes of /data/lm.bin */
{
    unsigned char *d = (unsigned char *)p;
    while (n) {
        unsigned k = n > 512 ? 512 : n;
        if (ysd_fs_read("/data/lm.bin", off, d, k) != (int)k) return -1;
        off += k; d += k; n -= k;
    }
    return 0;
}
static int up(unsigned dst, unsigned n)            /* n bytes of the file into the local memory of the NPU (the weights never go through the RAM of the program) */
{
    unsigned char b[256];
    NPU_ADDR = dst;
    while (n) {
        unsigned k = n > 256 ? 256 : n, i;
        if (rd(b, k)) return -1;
        for (i = 0; i < k; i++) NPU_DATAB = b[i];
        n -= k;
    }
    return 0;
}

static int load(void)
{
    unsigned char h[16], b2[2];
    unsigned a, i;
    off = 0;
    if (rd(h, 16) || memcmp(h, "LMK1", 4)) return -1;
    V = (int)u16(h + 4); sh1 = (int)u16(h + 10); sh2 = (int)u16(h + 12); ntab = (int)u16(h + 14);
    if (V > MAXV || (int)u16(h + 6) != DE || (int)u16(h + 8) != HH || ntab > 4) return -1;
    for (i = 0; i < (unsigned)ntab; i++) { unsigned char b[512]; int j; if (rd(b, 512)) return -1; for (j = 0; j < 256; j++) etab[i][j] = u16(b + 2 * j); }
    if (rd(chars, (unsigned)V * 4) || rd(emb, (unsigned)V * DE)) return -1;
    /* the local memory: W, the two state buffers (e | h), b, Wo, bo, scores */
    l_w = 0;
    l_x[0] = (unsigned)(HH * XW);              /* 3840: a multiple of 8 */
    l_x[1] = l_x[0] + XW;                      /* 80 more: a multiple of 8 */
    l_b  = l_x[1] + XW;
    l_wo = l_b + 4u * HH;
    l_bo = l_wo + (unsigned)V * HH;
    l_s  = (l_bo + 4u * (unsigned)V + 7u) & ~7u;
    if (l_s + (unsigned)V > 0x8000u) return -2;
    if (up(l_w, (unsigned)(HH * XW)) || up(l_b, 4u * HH) || up(l_wo, (unsigned)(V * HH)) || up(l_bo, 4u * (unsigned)V)) return -1;
    for (a = 0; a < XW; a++) { NPU_ADDR = l_x[0] + a; NPU_DATAB = 0; NPU_ADDR = l_x[1] + a; NPU_DATAB = 0; }
    /* the training lines (to tell a new line from a learned one) */
    if (rd(b2, 2)) return -1;
    nline = (int)u16(b2);
    for (i = 0, a = 0; i < (unsigned)nline; i++) {
        unsigned n;
        if (rd(b2, 2)) return -1;
        n = u16(b2);
        if (a + 1 + n > MAXC) return -1;
        ctext[a++] = n;
        if (rd(ctext + a, 2 * n)) return -1;
        a += n;
    }
    return 0;
}

static int gemv(unsigned a, unsigned x, unsigned y, unsigned rows, unsigned cols, unsigned shift, unsigned flags, unsigned b)
{
    NPU_A_BASE = a; NPU_X_BASE = x; NPU_Y_BASE = y; NPU_ROWS = rows; NPU_COLS = cols; NPU_SHIFT = shift; NPU_FLAGS = flags; NPU_B_BASE = b;
    NPU_CMD = NPU_GEMV;
    while (NPU_STATUS & NPU_BUSY) ;
    if (NPU_STATUS & NPU_ERR) { NPU_STATUS = 7; return -1; }
    NPU_STATUS = NPU_DONE;
    return 0;
}

static int cur;                                    /* the buffer that holds the current state */
static unsigned long npu_clk;
static int step(int c, int temp)                   /* feeds the character c, returns the next character */
{
    unsigned nxt = 1 - cur, i;
    int best;
    unsigned long total = 0, r;
    const signed char *e = emb + c * DE;
    NPU_ADDR = l_x[cur];                           /* the embedding goes in front of the state of the last step */
    for (i = 0; i < DE; i++) NPU_DATAB = (unsigned char)e[i];
    /* the new state goes to the other buffer (the matrix reads the old one: no overlap) */
    if (gemv(l_w, l_x[cur], l_x[nxt] + DE, HH, XW, (unsigned)sh1, NPU_F_RELU | NPU_F_BIAS, l_b)) return -1;
    npu_clk = NPU_CYCLES;
    if (gemv(l_wo, l_x[nxt] + DE, l_s, (unsigned)V, HH, (unsigned)sh2, NPU_F_BIAS, l_bo)) return -1;
    npu_clk += NPU_CYCLES;
    cur = (int)nxt;
    NPU_ADDR = l_s;
    for (i = 0; i < (unsigned)V; i++) sc[i] = (signed char)NPU_DATAB;
    best = 0;
    for (i = 1; i < (unsigned)V; i++) if (sc[i] > sc[best]) best = (int)i;
    for (i = 0; i < (unsigned)V; i++) { int d = sc[best] - sc[i]; total += d > 255 ? 0 : etab[temp][d]; }
    r = ((unsigned long)rnd() * total) >> 16;
    for (i = 0; i < (unsigned)V; i++) {
        int d = sc[best] - sc[i];
        unsigned w = d > 255 ? 0 : etab[temp][d];
        if (r < w) break;
        r -= w;
    }
    return i < (unsigned)V ? (int)i : best;
}

/* ---- the screen (80 x 25): a title bar, the line that is being written, the finished lines, the numbers of the NPU, the keys */
static unsigned short hist[NHIST][LMAX];
static unsigned char  histn[NHIST], histnew[NHIST];
static int nhist;

static void putch(int c) { int k; for (k = 0; k < 4 && chars[c][k]; k++) putchar(chars[c][k]); }

static void screen(void)
{
    sgr("0"); putchar(27); ps("[2J");
    at(1, 1); sgr("1;37;44"); ps(" YSD8007 NPU   AI が日本語を 1 文字ずつ書く      小さな RNN（48 ユニット）"); spaces(5); sgr("0");
    at(3, 2); sgr("36"); ps("いま書いている文"); sgr("0");
    at(6, 2); sgr("36"); ps("書き終えた文"); sgr("0");
    at(17, 2); sgr("36"); ps("1 文字ごとに NPU がやること"); sgr("0");
    at(18, 4); ps("1. 前の状態と今の文字から、次の状態を作る  （GEMV 48 x 80）");
    at(19, 4); ps("2. 次に来る文字ごとの点数を出す            （GEMV 380 x 48）");
    at(20, 4); ps("CPU は点数から文字を選ぶだけ（温度で堅実か冒険かが変わる）");
    at(24, 1); sgr("7"); ps(" 1-4 温度   スペース 一時停止   q 終了 "); sgr("0");
}
static void temp_line(int temp, int paused)
{
    int i;
    at(22, 2); sgr("36"); ps("温度"); sgr("0"); putchar(' ');
    for (i = 0; i < ntab; i++) {
        if (i == temp) sgr("1;30;47");
        putchar(' '); putchar((char)('1' + i)); putchar(' '); ps(tname[i]); putchar(' ');
        if (i == temp) sgr("0");
        putchar(' ');
    }
    ps("  低い = 堅実   高い = 冒険");
    at(23, 2); sgr("36"); ps("NPU"); sgr("0"); ps("  1 文字 "); putn(npu_clk); ps(" クロック（約 "); putn(npu_clk ? 4000000UL / npu_clk : 0); ps(" 文字/秒、4 MHz）"); spaces(8);
    at(24, 60); if (paused) { sgr("1;33"); ps("一時停止中"); sgr("0"); } else spaces(10);
}
static void show_hist(void)
{
    int i, j;
    for (i = 0; i < NHIST; i++) {
        at(7 + i, 4); spaces(60);
        if (i < nhist) {
            at(7 + i, 4);
            for (j = 0; j < histn[i]; j++) putch(hist[i][j]);
            at(7 + i, 56);
            if (histnew[i]) { sgr("1;32"); ps("新作"); } else { sgr("34"); ps("学習済み"); }
            sgr("0");
        }
    }
}
static int is_learned(const unsigned short *g, int n)
{
    unsigned a = 0;
    int i, k;
    for (k = 0; k < nline; k++) {
        unsigned len = ctext[a];
        if ((int)len == n) {
            for (i = 0; i < n; i++) if (ctext[a + 1 + (unsigned)i] != g[i]) break;
            if (i == n) return 1;
        }
        a += 1 + len;
    }
    return 0;
}

int main(void)
{
    int temp = 2, c = 0, pause = 0, n = 0, r;
    unsigned short gen[LMAX];
    puts("lm: loading /data/lm.bin ...");
    r = load();
    if (r) { puts(r == -2 ? "lm: the model does not fit the local memory" : "lm: cannot read /data/lm.bin (tools/npu_lm.py)"); return 1; }
    if (NPU_ID != 0x8007) { puts("lm: no NPU (the NPU window needs F_NPU)"); return 2; }
    rng = (ysd_cycles() | 1);
    screen(); temp_line(temp, 0);
    at(4, 4); sgr("1;33"); putchar('_'); sgr("0");
    for (;;) {
        if (ysd_kbhit()) {
            int k = getchar();
            if (k == 'q') break;
            if (k >= '1' && k <= '4' && k - '1' < ntab) { temp = k - '1'; temp_line(temp, pause); }
            if (k == ' ') { pause = !pause; temp_line(temp, pause); }
        }
        if (pause) continue;
        c = step(c, temp);
        if (c < 0) { at(24, 1); puts("lm: NPU error"); return 3; }
        if (c == 0 || n >= LMAX) {                           /* the end of the line: it goes to the list */
            int i;
            if (n >= 3) {                                    /* (a line of one or two characters is not worth a place in the list) */
                if (nhist == NHIST) { for (i = 1; i < NHIST; i++) { memcpy(hist[i - 1], hist[i], sizeof hist[0]); histn[i - 1] = histn[i]; histnew[i - 1] = histnew[i]; } nhist--; }
                memcpy(hist[nhist], gen, (unsigned)n * sizeof gen[0]); histn[nhist] = (unsigned char)n; histnew[nhist] = (unsigned char)!is_learned(gen, n); nhist++;
                show_hist();
            }
            at(4, 4); spaces(70); at(4, 4); sgr("1;33"); putchar('_'); sgr("0");
            n = 0; c = 0; NPU_ADDR = l_x[cur] + DE; for (i = 0; i < HH; i++) NPU_DATAB = 0;      /* the next line starts from the empty state (as in the training) */
            temp_line(temp, pause);
            { unsigned long w = ysd_cycles() + 1000000UL; while ((long)(w - ysd_cycles()) > 0) ; }       /* a longer pause between lines (250 ms) */
            continue;
        }
        gen[n] = (unsigned short)c;
        at(4, 4 + 2 * n); sgr("1;33"); putch(c); putchar('_'); sgr("0");
        n++;
        { unsigned long w = ysd_cycles() + 200000UL; while ((long)(w - ysd_cycles()) > 0) ; }     /* 50 ms at 4 MHz: a character at a time, readable */
    }
    at(25, 1); sgr("0"); puts("lm: bye");
    return 0;
}
