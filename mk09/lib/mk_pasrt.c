/* SPDX-License-Identifier: MIT */
/* lib/mk_pasrt.c - the run time of the Pascal of MK09 (dev/pas1.c): write, read, abs.  Also built for the bare machine (tests/pas) */
extern int putchar(int c);
extern int getchar(void);
extern void exit(int code);

static void pad(int n) { while (n-- > 0) putchar(' '); }

void pr_ws(const char *s, int len, int w)
{
    int i;
    pad(w - len);
    for (i = 0; i < len; i++) putchar((unsigned char)s[i]);
}
void pr_wc(int c, int w) { pad(w - 1); putchar(c); }
void pr_wb(int b, int w)
{
    if (b) pr_ws("TRUE", 4, w); else pr_ws("FALSE", 5, w);
}
void pr_wl(long v, int w)
{
    char t[12];
    int n = 0, neg = v < 0;
    unsigned long u = neg ? -(unsigned long)v : (unsigned long)v;
    do { t[n++] = '0' + (int)(u % 10); u /= 10; } while (u);
    if (neg) t[n++] = '-';
    pad(w - n);
    while (n) putchar(t[--n]);
}
void pr_wi(int v, int w) { pr_wl((long)v, w); }
void pr_nl(void) { putchar('\n'); }

int pr_abs(int v) { return v < 0 ? -v : v; }
long pr_absl(long v) { return v < 0 ? -v : v; }
void pr_halt(int code) { exit(code); }

/* input: one character of look-ahead */
static int la = -2;
static int peek(void)
{
    if (la == -2) la = getchar();
    return la;
}
static int get(void)
{
    int c = peek();
    la = -2;
    return c;
}
int pr_eof(void) { return peek() < 0; }
int pr_eoln(void) { int c = peek(); return c == '\n' || c < 0; }
int pr_rc(void)
{
    int c = get();
    if (c == '\n' || c < 0) return ' ';
    return c;
}
long pr_rl(void)
{
    long v = 0;
    int c, neg = 0;
    while ((c = peek()) == ' ' || c == '\n' || c == '\t' || c == '\r') get();
    if (c == '-') { neg = 1; get(); c = peek(); } else if (c == '+') { get(); c = peek(); }
    while (c >= '0' && c <= '9') { v = v * 10 + (c - '0'); get(); c = peek(); }
    return neg ? -v : v;
}
int pr_ri(void) { return (int)pr_rl(); }
void pr_rnl(void)
{
    int c;
    while ((c = get()) != '\n' && c >= 0) ;
}
