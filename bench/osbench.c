/* SPDX-License-Identifier: MIT */
/* ============================================================
 * YSD9000_poc  bench/osbench.c
 * Version : 0.1.0
 * Date    : 2026-12-24
 * History :
 *   0.1.0  2026-12-24  Initial release (osbench 1.0).
 *   0.1.0  2026-12-24  osbench 1.1: the clock rate is measured asleep (1.0 said 4316 kHz on the Tang Nano 20K, which has 4000).
 * ============================================================ */
/* osbench - the same measurements on SORA and on MK09 (docs/OSBENCH.md)
 *
 * One line for a test: the name, how often it was done, the clocks and the microseconds for one time.  The clocks come from the counter of the CPU;
 * its rate is 4 or 33.75 MHz, whichever the tick of the system says (the tick itself is 1 - 2 % slow: the timer starts the next period when the
 * interrupt is answered).  A test that the system cannot do (a card that is read only) prints "n/a".
 * tools/osbench_cmp.py runs it on both systems in the simulator, or reads two logs, and prints the figures side by side. */
#include "osbhal.h"

#define FSIZE  16384u
#define FNAME  "/osbench.tmp"

static unsigned char buf[FSIZE];
static unsigned long t0, khz;
static int errs;

static void put(const char *s) { while (*s) putchar(*s++); }
static void putl(const char *s, int w) { while (*s) { putchar(*s++); w--; } while (w-- > 0) putchar(' '); }
static void putnum(unsigned long v, int w)
{
    char b[12];
    int i = 11;
    b[11] = 0;
    do { b[--i] = '0' + (int)(v % 10); v /= 10; w--; } while (v);
    while (w-- > 0) putchar(' ');
    put(b + i);
}

static void start(void)
{
    os_flush();
    os_sleep(HZ / 10);              /* the console is not part of the measurement */
    t0 = os_clocks();
}

/* n times took from start() to now; bad: a result was wrong */
static void stop(const char *name, unsigned n, int bad)
{
    unsigned long c = os_clocks() - t0;
    c = (c + n / 2) / n;
    putl(name, 14);
    putnum(n, 6);
    putnum(c, 12);
    putnum(c > 4000000UL ? c / khz * 1000UL + c % khz * 1000UL / khz : c * 1000UL / khz, 12);
    if (bad) { put("  ERROR"); errs++; }
    putchar('\n');
}
static void na(const char *name) { putl(name, 14); put("   n/a\n"); }

static int near(unsigned long k) { return khz > k - k / 20 && khz < k + k / 20; }
static void calibrate(void)
{
    unsigned long c;
    os_sleep(1);                    /* (asleep, not in a loop of system calls: they delay the timer interrupt, on the board by 8 % of the time) */
    c = os_clocks();
    os_sleep(HZ / 2);
    khz = (os_clocks() - c + 250) / 500;
    if (near(4000UL)) khz = 4000UL;
    else if (near(33750UL)) khz = 33750UL;      /* (else: another clock; the measured rate) */
}

/* ---- the CPU: the same code on both systems; a difference is the timer tick of the system ---- */
#define SIZE 8190
static int sieve(void)
{
    int i, k, prime, count = 0;
    for (i = 0; i <= SIZE; i++) buf[i] = 1;
    for (i = 0; i <= SIZE; i++)
        if (buf[i]) {
            prime = i + i + 3;
            for (k = i + prime; k <= SIZE; k += prime) buf[k] = 0;
            count++;
        }
    return count;
}
static unsigned long arith(void)                /* 32 bit: 100 steps of a generator, multiply and divide */
{
    unsigned long x = 1, s = 0;
    int i;
    for (i = 0; i < 100; i++) { x = x * 1103515245UL + 12345UL; s += x / 1000UL; }
    return s;
}

static void cpu(void)
{
    unsigned i;
    int bad = 0;
    unsigned long r, r1;
    start();
    for (i = 0; i < 4; i++) bad |= sieve() != 1899;
    stop("cpu.sieve", 4, bad);
    r1 = arith();
    bad = 0;
    start();
    for (i = 0; i < 10; i++) { r = arith(); bad |= r != r1; }
    stop("cpu.long100", 10, bad);
    for (i = 0; i < 4096; i++) buf[i] = (unsigned char)(i * 7);
    start();
    for (i = 0; i < 50; i++) memcpy(buf + 8192, buf, 4096);
    stop("mem.copy4k", 50, buf[8192] != 0 || buf[8192 + 4095] != (unsigned char)(4095u * 7));
}

/* ---- the kernel ---- */
static void kernel(void)
{
    unsigned i;
    int self = os_self(), bad = 0;
    start();
    for (i = 0; i < 2000; i++) bad |= os_self() != self;
    stop("sys.self", 2000, bad);
    start();
    for (i = 0; i < 2000; i++) os_yield();
    stop("sys.yield", 2000, 0);
}

/* ---- messages: this program and osbsrv, two ordinary programs with the same priority ---- */
static void ipc(void)
{
    unsigned i;
    int srv = os_start("osbsrv"), bad = 0;
    osb_msg m;
    if (srv < 0) { na("ipc.echo"); na("ipc.get512"); na("ipc.put512"); errs++; return; }
    M_OP(m) = OP_ECHO; M_A(m) = 1; M_B(m) = 0; M_C(m) = 0;
    bad |= os_call(srv, &m);                    /* (the first call waits until the server runs) */
    start();
    for (i = 0; i < 500; i++) {
        M_OP(m) = OP_ECHO; M_A(m) = i; M_B(m) = i; M_C(m) = 0;
        if (os_call(srv, &m) || M_OP(m) != 0 || M_A(m) != i + 1 || M_B(m) != (i ^ 0x5555)) bad = 1;
    }
    stop("ipc.echo", 500, bad);
    for (i = 0; i < XFER; i++) { buf[i] = (unsigned char)(i ^ (i >> 8)); buf[1024 + i] = 0; }
    bad = 0;
    start();
    for (i = 0; i < 200; i++) {
        M_OP(m) = OP_GET; M_A(m) = 0; M_B(m) = (unsigned)buf; M_C(m) = XFER;
        if (os_callget(srv, &m) || M_OP(m) != 0) bad = 1;
    }
    stop("ipc.get512", 200, bad);
    bad = 0;
    start();
    for (i = 0; i < 200; i++) {
        M_OP(m) = OP_PUT; M_A(m) = 0; M_B(m) = (unsigned)(buf + 1024); M_C(m) = XFER;
        if (os_callput(srv, &m) || M_OP(m) != 0) bad = 1;
    }
    stop("ipc.put512", 200, bad || memcmp(buf, buf + 1024, XFER) != 0);
    M_OP(m) = OP_QUIT; M_A(m) = M_B(m) = M_C(m) = 0;
    os_call(srv, &m);
}

/* ---- the file system: a file of 16 KB in the root directory of the card ---- */
static int differs(void) { unsigned i; for (i = 0; i < FSIZE; i++) if (buf[i] != (unsigned char)(i * 5 + (i >> 8))) return 1; return 0; }

static void files(void)
{
    unsigned i;
    int bad = 0;
    os_unlink(FNAME);
    if (os_create(FNAME)) { na("fs.create"); na("fs.write512"); na("fs.read512"); na("fs.read4k"); return; }
    os_unlink(FNAME);
    start();
    for (i = 0; i < 4; i++) bad |= os_create(FNAME) || os_unlink(FNAME) || os_sync();
    stop("fs.create", 4, bad);                  /* create, remove */
    for (i = 0; i < FSIZE; i++) buf[i] = (unsigned char)(i * 5 + (i >> 8));
    bad = os_create(FNAME);
    start();
    bad |= os_fwrite(FNAME, buf, FSIZE, 512) || os_sync();
    stop("fs.write512", FSIZE / 512, bad);
    memset(buf, 0, FSIZE);
    start();
    bad = os_fread(FNAME, buf, FSIZE, 512);
    stop("fs.read512", FSIZE / 512, bad || differs());
    memset(buf, 0, FSIZE);
    start();
    bad = os_fread(FNAME, buf, FSIZE, 4096);
    stop("fs.read4k", FSIZE / 4096, bad || differs());
    os_unlink(FNAME);
    os_sync();
}

/* ---- programs: load osbnop from the card, run it, wait for its end ---- */
static void programs(void)
{
    unsigned i;
    int bad = 0;
    start();
    for (i = 0; i < 4; i++) bad |= os_run("osbnop") != 7;
    stop("proc.run", 4, bad);
}

int main(void)
{
    calibrate();
    put("osbench 1.1 on " OS_NAME ", clock ");
    putnum(khz, 0);
    put(" kHz\n");
    putl("test", 14); put(" times   clocks/op       us/op\n");
    cpu();
    kernel();
    ipc();
    files();
    programs();
    if (errs) { put("osbench: errors: "); putnum((unsigned long)errs, 0); putchar('\n'); }
    else put("osbench: OK\n");
    return errs != 0;
}
