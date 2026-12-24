/* ============================================================
 * YSD9000_poc  os/user/xcptest.c
 * Version : 0.1.0
 * Date    : 2026-12-25
 * History :
 *   0.1.0  2026-12-25  Initial release.
 * ============================================================ */
/* xcptest - the copy between address spaces (SYS_GETDATA / SYS_PUTDATA; os/kernel/loader.fs): lengths, odd addresses, page borders, errors, pages of a
 * lazy heap that were never touched.  The server is xcpsrv. */
#include "ysdos.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIZE 8800
#define ROUNDS 160
static unsigned char cbuf[SIZE];
static int srv, checks, bad;
static unsigned rnd = 4711;

static unsigned rand16(void) { rnd = rnd * 25173u + 13849u; return rnd >> 2 ^ rnd << 9; }

static int ask(int op, unsigned a, unsigned b, unsigned n)
{
    ysd_msg_t m;
    m.tag = op; m.w1 = (int)a; m.w2 = (int)b; m.w3 = (int)n;
    if (ysd_call(srv, &m) < 0) return -99;
    return m.w1;
}

static void is(const char *what, int got, int want)
{
    checks++;
    if (got != want) { bad++; printf("xcptest: %s: %d, not %d\n", what, got, want); }
}

static unsigned char pat(unsigned i, unsigned k) { return (unsigned char)(i * 7 + (i >> 8) + k); }

/* n bytes from cbuf + c to the server at s, and back to cbuf + d: exactly those bytes change, on both sides */
static void round_trip(unsigned sbuf, unsigned c, unsigned s, unsigned d, unsigned n, unsigned k)
{
    unsigned i, wrong = 0;
    for (i = 0; i < SIZE; i++) cbuf[i] = pat(i, k);
    ask(7, 0xEE, 0, 0);
    is("get", ask(1, (unsigned)(cbuf + c), sbuf + s, n), (int)n);
    memset(cbuf, 0x33, SIZE);
    is("put", ask(2, (unsigned)(cbuf + d), sbuf + s, n), (int)n);
    for (i = 0; i < SIZE; i++) if (cbuf[i] != (i - d < n ? pat(i - d + c, k) : 0x33)) wrong++;
    is("bytes wrong in the client", (int)wrong, 0);
    is("whole server buffer", ask(2, (unsigned)cbuf, sbuf, SIZE), SIZE);
    for (wrong = 0, i = 0; i < SIZE; i++) if (cbuf[i] != (i - s < n ? pat(i - s + c, k) : 0xEE)) wrong++;
    is("bytes wrong in the server", (int)wrong, 0);
}

int main(void)
{
    static const unsigned len[] = { 0, 1, 2, 3, 15, 16, 17, 30, 31, 32, 33, 511, 512, 513, 4095, 4096, 4097 };
    static const int notid[] = { 0, -1, 16, 100, 1 };
    unsigned sbuf, i, n, c, s, d, wrong;
    unsigned char *h;

    if ((srv = ysd_pm_spawn("xcpsrv", 1)) <= 0) { printf("xcptest: FAIL (no server)\n"); return 1; }
    sbuf = (unsigned)ask(3, 0, 0, 0);
    for (i = 0; i < sizeof len / sizeof len[0]; i++) {
        round_trip(sbuf, 0, 0, 0, len[i], i);
        round_trip(sbuf, (0x1000 - ((unsigned)cbuf & 0xFFF)) - 2, 6, (0x1000 - ((unsigned)cbuf & 0xFFF)) - 4, len[i], i + 50);     /* 2 and 4 bytes before the end of a page */
    }
    for (i = 0; i < ROUNDS; i++) {
        n = rand16() % 4400; c = rand16() % 4400; s = rand16() % 4400; d = rand16() % 4400;
        if (i & 3) { c &= ~1; s &= ~1; d &= ~1; }                                       /* most of them even */
        round_trip(sbuf, c, s, d, n, i);
    }
    /* errors */
    is("get past 64 KB", ask(1, 0xFFF0, sbuf, 0x20), -5);
    is("put past 64 KB", ask(2, 0xFFF0, sbuf, 0x20), -5);
    is("get from page 0", ask(1, 0, sbuf, 16), -5);
    is("get to page 0", ask(1, (unsigned)cbuf, 0, 16), -5);
    is("get from the code", ask(1, 0x1000, sbuf, 64), 64);
    is("put into the code", ask(2, 0x1000, sbuf, 64), -5);
    is("get into the server's code", ask(1, (unsigned)cbuf, 0x1000, 64), -5);
    is("put, the second page is not there", ask(2, 0x0FF0, sbuf, 64), -5);
    is("odd put into the code", ask(2, 0x1001, sbuf, 64), -5);
    for (i = 0; i < sizeof notid / sizeof notid[0]; i++) {
        is("get from a task that does not wait", ask(5, (unsigned)notid[i], 0, 0), -3);
        is("put to a task that does not wait", ask(6, (unsigned)notid[i], 0, 0), -3);
    }
    is("get from the server itself", ask(5, (unsigned)srv, 0, 0), -3);
    /* pages of the heaps that nobody has touched */
    h = (unsigned char *)sbrk(0x2000);
    s = (unsigned)ask(4, 0x2000, 0, 0);
    if (h == (unsigned char *)-1 || s == 0xFFFFu) is("sbrk", 0, 1);
    else {
        for (i = 0; i < SIZE; i++) cbuf[i] = pat(i, 9);
        is("get into an untouched heap", ask(1, (unsigned)cbuf, s, 0x1800), 0x1800);
        is("put into an untouched heap", ask(2, (unsigned)h, s, 0x1800), 0x1800);
        for (wrong = 0, i = 0; i < 0x1800; i++) if (h[i] != pat(i, 9)) wrong++;
        is("bytes wrong in the heap", (int)wrong, 0);
        h = (unsigned char *)sbrk(0x1000);
        is("get from an untouched heap", ask(1, (unsigned)h & ~1u, s, 0x800), 0x800);
        is("put it back", ask(2, (unsigned)cbuf, s, 0x800), 0x800);
        for (wrong = 0, i = 0x10; i < 0x800; i++) if (cbuf[i] != 0) wrong++;
        is("bytes not zero", (int)wrong, 0);
        is("past the break", ask(1, ((unsigned)sbrk(0) + 0xFFF) & 0xF000, s, 16), -5);
    }
    ask(99, 0, 0, 0);
    if (bad) printf("xcptest: FAIL (%d of %d)\n", bad, checks);
    else printf("xcptest: PASS (%d checks)\n", checks);
    return bad != 0;
}
