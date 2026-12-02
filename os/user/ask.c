/* ============================================================
 * YSD9000_poc  os/user/ask.c
 * Version : 0.1.0
 * Date    : 2026-12-01
 * History :
 *   0.1.0  2026-12-02  (ask 0.4.0) The file is read in pieces of 16 KB (the load: 14 s -> about 12 s), the table of the answers is read once, the log is written when the program ends (or every 600 bytes)
 *                      instead of after every question (a write to the card costs about half a second), a dot for every piece while loading.
 *   0.1.0  2026-12-01  (ask 0.3.0) Three candidates (the titles of the three best answers) when the margin is weak; the questions are appended to /data/askq.log (the card must be writable); the answer is read whole
 *                      (it was cut at 95 bytes); the file is ASK4 (every answer: title NUL answer NUL).
 *   0.1.0  2026-12-01  (the program's own version 0.2.0: the header must say the version of the project)  The big network (1024 features, 96 hidden units, 370 answers: /data/ask.bin ASK3): the weights live in RAM frames of the memory server (SYS_FRAMEALLOC / SYS_MAPFRAME, F_MEM) and the NPU
 *                      streams them into its 32 KB by DMA, a tile of 24 rows at a time (docs/NPU_LLM.md 10).
 *   0.1.1  2026-12-01  The weights are read in 4096 byte pieces: a read of the file server costs a fixed time, so 128 bytes at a time took about 25 s, 4096 bytes about 3 s (measured on the board, docs/NPU_LLM.md 9).
 *   0.1.0  2026-12-01  Initial release.
 * ============================================================ */
/* /bin/ask: "Sora" answers questions about this project.  The question (UTF-8, typed on the console) becomes a vector of hashed character 1-3-grams, the NPU computes
 * two GEMVs (a hidden layer with ReLU, then a score for every answer), the CPU takes the best score and its margin to the second; the answer is a sentence of the file
 * /data/ask.bin (tools/npu_intent.py --export, trained on the PC with tools/chat_corpus.txt).  A weak margin or the class "I do not know" gives "I do not know".
 * Needs the NPU window (F_NPU) and frames of the memory server (F_MEM): the process server gives both by the name of the program.
 *   Enter  ask      Backspace  erase a character      Ctrl-C, "q" or "終了"  quit */
#include <stdio.h>
#include <string.h>
#include "ysdos.h"
#include "ysd9000.h"

/* the same source is /bin/ask (the project) and /bin/seiyuu (the voice actors): the names and the words come from the macros (Makefile) */
#ifndef ASK_FILE
#define ASK_FILE "/data/ask.bin"
#define ASK_LOGFILE "/data/askq.log"
#define ASK_BANNER " ソラ  YSD9000 の説明係   NPU が質問を分類して答えます "
#define ASK_REJECT "わかりません。ソラのことなら答えられます。"
#endif
#define FILE_NAME ASK_FILE
#define MAXQ 120                            /* the bytes of a question */
#define MAXC 60                             /* the characters of the normalised question */
#define MAXF 1024                           /* the features of the network (the file says how many) */

static unsigned F, H, N, SH1, XV, UNK;
static long THR, DMIN;
static unsigned long ANS_OFF;
static unsigned L_X, L_H, L_B1, L_B2, L_Y, L_A, TB, R1, R2;          /* the map of the NPU local memory */
static unsigned char xvec[MAXF];
#define MAXN 640
static unsigned long ans_off_tab[MAXN];                                 /* where every answer is in the file (read once: a read of the file server costs 0.1 s) */
static int ppn1[32], ppn2[32], nf1, nf2;                              /* the RAM frames of W1 and W2 (the physical page numbers) */

static void putn(unsigned long v)
{
    char t[12]; int i = 0;
    if (v == 0) t[i++] = '0';
    while (v) { t[i++] = (char)('0' + (int)(v % 10)); v /= 10; }
    while (i) putchar(t[--i]);
}
static void ps(const char *s) { while (*s) putchar(*s++); }
static void sgr(const char *s) { putchar(27); putchar('['); ps(s); putchar('m'); }

/* ---- the file */
static int rd(unsigned long off, void *p, unsigned n)
{
    unsigned char *d = (unsigned char *)p;
    while (n) {
        unsigned k = n > 16384 ? 16384 : n;
        int r = ysd_fs_read(FILE_NAME, off, d, k);
        if (r <= 0) return -1;
        off += (unsigned)r; d += r; n -= (unsigned)r;
    }
    return 0;
}
static unsigned u16(const unsigned char *p) { return (unsigned)(p[0] | (p[1] << 8)); }
static long i32(const unsigned char *p) { return (long)((unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24)); }

static unsigned char iobuf[16384];
static void to_npu(unsigned dst, unsigned long off, unsigned n)       /* n bytes of the file to the local memory of the NPU (through the window) */
{
    NPU_ADDR = dst;
    while (n) {
        unsigned k = n > sizeof iobuf ? (unsigned)sizeof iobuf : n, i;
        if (rd(off, iobuf, k)) return;
        for (i = 0; i < k; i++) NPU_DATAB = iobuf[i];
        off += k; n -= k;
    }
}

/* a matrix of the file into RAM frames: a frame is mapped into this task for the copy, then unmapped; the page numbers stay for the DMA */
static int to_frames(unsigned long off, unsigned long bytes, int *ppn, int *nf)
{
    int tid = ysd_gettid();
    static int vp = -1;                                                    /* one page of this task's space for all the copies (every mapping lowers the limit of the break for good) */
    *nf = 0;
    while (bytes) {
        unsigned k = bytes > sizeof iobuf ? (unsigned)sizeof iobuf : (unsigned)bytes, o = 0;
        if (rd(off, iobuf, k)) return -3;                                  /* a big piece at a time: every read of the file server has a fixed cost (the directories) */
        putchar('.');                                                       /* the load takes a while: a dot for every piece */
        while (o < k) {
            unsigned n = k - o > 4096 ? 4096 : k - o;
            int p = ysd_framealloc();
            if (p < 0) { ps("ask: framealloc error "); putn((unsigned long)(-p)); ps("\r\n"); return -1; }
            ppn[(*nf)++] = p;
            if (vp < 0) vp = ysd_findva(tid, 1);
            if (vp < 0) { ps("ask: findva error "); putn((unsigned long)(-vp)); ps("\r\n"); return -2; }
            { int mr = ysd_mapframe(tid, (unsigned)vp, p, 1); if (mr < 0) { ps("ask: mapframe error "); putn((unsigned long)(-mr)); ps(" page "); putn((unsigned long)vp); ps("\r\n"); return -2; } }
            memcpy((void *)((unsigned)vp << 12), iobuf + o, n);
            ysd_mapframe(tid, (unsigned)vp, 0, 0);
            o += n;
        }
        off += k; bytes -= k;
    }
    return 0;
}
static void free_frames(void)
{
    int i;
    for (i = 0; i < nf1; i++) ysd_framefree(ppn1[i]);
    for (i = 0; i < nf2; i++) ysd_framefree(ppn2[i]);
    nf1 = nf2 = 0;
}

static int load(void)
{
    unsigned char h[32];
    unsigned long o = 32, b1off, w2off, b2off;
    unsigned a;
    int r;
    if (rd(0, h, 32) || memcmp(h, "ASK4", 4)) return -1;
    F = u16(h + 4); H = u16(h + 6); N = u16(h + 8); SH1 = u16(h + 10); XV = u16(h + 12); UNK = u16(h + 14);
    THR = i32(h + 16); ANS_OFF = (unsigned long)i32(h + 20); DMIN = i32(h + 24);
    if (F > MAXF || (F & 7) || (H & 7)) return -2;
    a = 0;
    L_X = a; a += F;
    L_H = a; a += H; a = (a + 7) & ~7u;
    L_B1 = a; a += 4 * H;
    L_B2 = a; a += 4 * N; a = (a + 7) & ~7u;
    L_Y = a; a += 4 * N; a = (a + 7) & ~7u;
    L_A = a;
    if (a >= 0x8000u - 4096u) return -3;
    TB = ((0x8000u - a) / 4096u) * 4096u;                                 /* the tile: whole frames */
    R1 = TB / F; R2 = TB / H;                                              /* the rows of a tile of W1, of W2 */
    if (R1 == 0 || R2 == 0 || R1 > H) R1 = H;
    b1off = o + (unsigned long)H * F; w2off = b1off + 4UL * H; b2off = w2off + (unsigned long)N * H;
    if (N > MAXN) return -4;
    to_npu(L_B1, b1off, 4 * H);
    to_npu(L_B2, b2off, 4 * N);
    r = to_frames(o, (unsigned long)H * F, ppn1, &nf1);
    if (r) { free_frames(); return -10 + r; }
    r = to_frames(w2off, (unsigned long)N * H, ppn2, &nf2);
    if (r) { free_frames(); return -20 + r; }
    if (rd(ANS_OFF, iobuf, 4 * N)) { free_frames(); return -30; }
    { unsigned i; for (i = 0; i < N; i++) ans_off_tab[i] = (unsigned long)i32(iobuf + 4 * i); }
    return 0;
}

/* ---- the question: UTF-8 -> the normalised characters -> hashed 1-3-grams (as tools/npu_intent.py feats()) */
static unsigned long crc32(const unsigned char *p, unsigned n)
{
    unsigned long c = 0xFFFFFFFFUL;
    unsigned i;
    int k;
    for (i = 0; i < n; i++) {
        c ^= p[i];
        for (k = 0; k < 8; k++) c = (c & 1) ? (c >> 1) ^ 0xEDB88320UL : (c >> 1);
    }
    return c ^ 0xFFFFFFFFUL;
}
static unsigned clen(unsigned char c) { return c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1; }
static int dropped(const unsigned char *p, unsigned n)           /* the characters that norm() removes: ? . ! space, and the full width ? 。 、 ， 　 ！ */
{
    if (n == 1) return p[0] == ' ' || p[0] == '?' || p[0] == '.' || p[0] == '!';
    if (n == 3) {
        if (p[0] == 0xEF && p[1] == 0xBC && (p[2] == 0x9F || p[2] == 0x8C || p[2] == 0x81)) return 1;       /* ？ ， ！ */
        if (p[0] == 0xE3 && p[1] == 0x80 && (p[2] == 0x82 || p[2] == 0x81 || p[2] == 0x80)) return 1;       /* 。 、 全角の空白 */
    }
    return 0;
}
static unsigned make_features(const unsigned char *q, unsigned qn)
{
    unsigned char nb[MAXC * 3 + 4];
    unsigned cs[MAXC + 1];
    unsigned nbn = 0, nc = 0, i, n, active = 0;
    memset(xvec, 0, F);
    for (i = 0; i < qn && nc < MAXC; ) {
        unsigned l = clen(q[i]), k;
        if (i + l > qn) break;
        if (!dropped(q + i, l)) {
            cs[nc++] = nbn;
            for (k = 0; k < l; k++) {
                unsigned char c = q[i + k];
                nb[nbn++] = (l == 1 && c >= 'A' && c <= 'Z') ? (unsigned char)(c + 32) : c;
            }
        }
        i += l;
    }
    cs[nc] = nbn;
    for (n = 1; n <= 3; n++)
        for (i = 0; i + n <= nc; i++) {
            unsigned idx = (unsigned)(crc32(nb + cs[i], cs[i + n] - cs[i]) % F);
            if (!xvec[idx]) active++;
            xvec[idx] = (unsigned char)XV;
        }
    return active;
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
static int dma_frame(int ppn, unsigned loc, unsigned len)             /* a RAM frame (physical address ppn * 4096) into the local memory */
{
    NPU_DMA_RAM_L = (unsigned)(((unsigned)ppn << 12) & 0xFFFF); NPU_DMA_RAM_H = (unsigned)ppn >> 4; NPU_DMA_LOC = loc; NPU_DMA_LEN = len;
    NPU_CMD = NPU_DMA_IN;
    while (NPU_STATUS & NPU_BUSY) ;
    if (NPU_STATUS & NPU_ERR) { NPU_STATUS = 7; return -1; }
    NPU_STATUS = NPU_DONE;
    return 0;
}
/* the tile of a matrix that starts at the byte `start` and has `bytes` bytes: the frames to the local memory at L_A */
static int dma_tile(const int *ppn, unsigned long start, unsigned bytes)
{
    unsigned j = 0;
    int f = (int)(start / 4096);
    while (bytes) {
        unsigned k = bytes > 4096 ? 4096 : bytes;
        if (dma_frame(ppn[f++], L_A + j * 4096u, k)) return -1;
        bytes -= k; j++;
    }
    return 0;
}
static unsigned long npu_clk;
static long best_margin;
static long unk_sc;                                                     /* the score of the "out of scope" class */
static int top_idx[3];                                                  /* the three best answers */
static long top_sc[3];
static int classify(void)
{
    unsigned i, t, best = 0;
    unsigned long dclk = 0;
    long bs = -2147483647L - 1, ss = -2147483647L - 1;
    NPU_ADDR = L_X;
    for (i = 0; i < F; i++) NPU_DATAB = xvec[i];
    npu_clk = 0;
    for (t = 0; t * R1 < H; t++) {                                        /* the hidden layer: W1 tile by tile */
        unsigned rows = H - t * R1 < R1 ? H - t * R1 : R1;
        if (dma_tile(ppn1, (unsigned long)t * R1 * F, rows * F)) return -1;
        dclk += NPU_CYCLES;
        if (gemv(L_A, L_X, L_H + t * R1, rows, F, SH1, NPU_F_RELU | NPU_F_BIAS, L_B1 + 4 * t * R1)) return -1;
        npu_clk += NPU_CYCLES;
    }
    for (t = 0; t * R2 < N; t++) {                                        /* the scores: W2 tile by tile */
        unsigned rows = N - t * R2 < R2 ? N - t * R2 : R2;
        if (dma_tile(ppn2, (unsigned long)t * R2 * H, rows * H)) return -1;
        if (gemv(L_A, L_H, L_Y + 4 * t * R2, rows, H, 0, NPU_F_BIAS | NPU_F_OUT32, L_B2 + 4 * t * R2)) return -1;
        npu_clk += NPU_CYCLES;
    }
    NPU_ADDR = L_Y;
    for (i = 0; i < 3; i++) { top_idx[i] = -1; top_sc[i] = -2147483647L - 1; }
    for (i = 0; i < N; i++) {
        unsigned lo = NPU_DATAW, hi = NPU_DATAW;
        long s = (long)(((unsigned long)hi << 16) | lo);
        if (i == UNK) unk_sc = s;
        if (s > top_sc[2]) {
            int k = 2;
            while (k > 0 && s > top_sc[k - 1]) { top_sc[k] = top_sc[k - 1]; top_idx[k] = top_idx[k - 1]; k--; }
            top_sc[k] = s; top_idx[k] = (int)i;
        }
    }
    bs = top_sc[0]; ss = top_sc[1]; best = (unsigned)top_idx[0];
    best_margin = bs - ss;
    return (int)best;
}

static unsigned char line[MAXQ + 4];                                  /* the question as it was typed */
static unsigned linelen;

/* ---- the answer: printed in rows of at most 72 columns (a three byte character is two columns wide) after "ソラ  : "; the file has "title NUL answer NUL" for every answer */
static unsigned char ebuf[320];
static int read_entry(int idx, const unsigned char **title, const unsigned char **ans)
{
    int n, k;
    n = ysd_fs_read(FILE_NAME, ANS_OFF + ans_off_tab[idx], ebuf, sizeof ebuf - 2);
    if (n < 0) return -1;
    ebuf[n] = 0; ebuf[n + 1] = 0;
    for (k = 0; k < n && ebuf[k]; k++) ;
    *title = ebuf; *ans = ebuf + (k < n ? k + 1 : n);
    return 0;
}
static void print_wrapped(const unsigned char *s, int indent)
{
    int col = 0;
    while (*s) {
        unsigned l = clen(*s), w = l == 1 ? 1 : 2, k;
        if (col + (int)w > 72) { ps("\r\n"); for (k = 0; k < (unsigned)indent; k++) putchar(' '); col = 0; }
        for (k = 0; k < l && *s; k++) putchar(*s++);
        col += (int)w;
    }
}
static void answer(int idx)
{
    const unsigned char *ti, *an;
    if (read_entry(idx, &ti, &an)) { ps("(read error)"); return; }
    print_wrapped(an, 8);
}
static int candidates(void)                                            /* the titles of the three best answers (not "out of scope"): returns how many */
{
    int i, shown = 0;
    for (i = 0; i < 3; i++) {
        const unsigned char *ti, *an;
        if (top_idx[i] < 0 || (unsigned)top_idx[i] == UNK) continue;
        if (read_entry(top_idx[i], &ti, &an)) continue;
        ps("\r\n"); sgr("33"); ps("        "); putn((unsigned long)(shown + 1)); ps(". "); sgr("0"); print_wrapped(ti, 11);
        shown++;
    }
    return shown;
}

/* ---- the log of the questions (the card must be writable; no card, no log) */
#define LOG_NAME ASK_LOGFILE
static int log_ok = 1;
static void put_num(unsigned char *d, unsigned *n, long v)
{
    char t[12]; int i = 0;
    if (v < 0) { d[(*n)++] = '-'; v = -v; }
    if (v == 0) t[i++] = '0';
    while (v) { t[i++] = (char)('0' + (int)(v % 10)); v /= 10; }
    while (i) d[(*n)++] = (unsigned char)t[--i];
}
static unsigned char logbuf[768];                                     /* the lines wait here: a write to the card costs about half a second */
static unsigned loglen;
static unsigned long logsize;
static int logsize_known;
static void log_flush(void)
{
    if (!log_ok || loglen == 0) return;
    if (!logsize_known) {
        int type = 0;
        if (ysd_fs_stat(LOG_NAME, &logsize, &type) < 0) {
            if (ysd_fs_create(LOG_NAME, 1) < 0) { log_ok = 0; return; }
            logsize = 0;
        }
        logsize_known = 1;
    }
    if (ysd_fs_write(LOG_NAME, logsize, logbuf, loglen) < 0) { log_ok = 0; return; }
    logsize += loglen; loglen = 0;
}
static void log_question(char kind, int idx)
{
    unsigned n = loglen, i;
    if (!log_ok) return;
    if (n + MAXQ + 40 > sizeof logbuf) { log_flush(); n = loglen; if (!log_ok) return; }
    for (i = 0; i < linelen && i < MAXQ; i++) logbuf[n++] = line[i];
    logbuf[n++] = '\t'; logbuf[n++] = (unsigned char)kind; logbuf[n++] = '\t'; put_num(logbuf, &n, idx); logbuf[n++] = '\t'; put_num(logbuf, &n, best_margin); logbuf[n++] = '\n';
    loglen = n;
}

/* ---- the line of the question */
static int readline(void)
{
    linelen = 0;
    for (;;) {
        int c = getchar();
        if (c == 3 || c == 4) return -1;
        if (c == 27) { int c2 = getchar(); if (c2 == '[') getchar(); continue; }
        if (c == '\r' || c == '\n') { ps("\r\n"); line[linelen] = 0; return 0; }
        if (c == 8 || c == 127) {
            if (linelen) {
                unsigned p = linelen, w;
                do { p--; } while (p > 0 && (line[p] & 0xC0) == 0x80);
                w = (linelen - p) == 1 ? 1 : 2;
                linelen = p;
                while (w--) ps("\b \b");
            }
            continue;
        }
        if (c < 32) continue;
        if (linelen < MAXQ) { line[linelen++] = (unsigned char)c; putchar(c); }
    }
}

int main(void)
{
    puts("ask: loading " FILE_NAME " ...");
    { unsigned long t0 = ysd_cycles(); int r = load(); if (r) { ps("ask: cannot read " FILE_NAME " (tools/npu_ask.py --flat --export), code "); putn((unsigned long)(-r)); ps("\r\n"); return 1; } ps("ask: loaded in "); putn((ysd_cycles() - t0) / 4000000UL); ps(" s\r\n"); }
    if (NPU_ID != 0x8007) { puts("ask: no NPU (the NPU window needs F_NPU)"); return 2; }
    sgr("1;37;44"); ps(ASK_BANNER); sgr("0"); ps("\r\n");
    sgr("36"); ps(" 質問を入力して Enter。終了は q か Ctrl-C。"); sgr("0"); ps("\r\n\r\n");
    for (;;) {
        unsigned active;
        int idx;
        sgr("1;33"); ps("あなた> "); sgr("0");
        if (readline()) break;
        if (linelen == 0) continue;
        if ((linelen == 1 && line[0] == 'q') || !strcmp((char *)line, "終了")) break;
        active = make_features(line, linelen);
        idx = classify();
        sgr("1;32"); ps("ソラ  : "); sgr("0");
        if (idx < 0) ps("NPU エラー");
        else if ((unsigned)idx == UNK || active == 0) { ps(ASK_REJECT); log_question('U', idx); }
        else if (top_sc[0] - unk_sc < DMIN) { ps(ASK_REJECT); log_question('U', idx); }   /* too near to "out of scope" */
        else if (best_margin < THR) {                                     /* not sure: the three nearest titles */
            ps("はっきり分かりません。もしかして:");
            if (candidates() == 0) ps(" (候補なし)");
            log_question('C', idx);
        }
        else { answer(idx); log_question('A', idx); }
        ps("\r\n"); sgr("36"); ps("        NPU "); putn(npu_clk); ps(" クロック"); sgr("0"); ps("\r\n\r\n");
    }
    log_flush();
    free_frames();
    puts("ask: bye");
    return 0;
}
