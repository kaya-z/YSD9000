/* SPDX-License-Identifier: MIT AND LicenseRef-Weicker-Dhrystone (see LICENSES.md, 4.2) */
/*
 * dhry - the Dhrystone 2.1 benchmark for MK09, version 2.0 (2026-12-24, MK09 1.22)
 *
 *   dhry [runs]        (1 .. 32000; 2000 without an argument, as the dhry of SORA)
 *
 * The benchmark is ../../bench/dhrystone.c, the same source as the dhry of SORA, so the figures of the two systems can be compared.
 * This file has only what differs: the argument, the clock (the uptime of the kernel in ticks of 20 ms, counted as 4 MHz clocks),
 * a printf with %lu and a malloc for the two records.
 */
#include <stdarg.h>
#include "types.h"
#include "mk09.h"
#include "mklib.h"
#include "mkstr.h"

static int dhry_runs = 2000;

static u16 pool[64], used;          /* two records of 41 bytes */
static void *dhry_malloc(unsigned n)
{
    void *p = pool + used;
    used += (n + 1) / 2;
    return p;
}

static void put(const char *s) { while (*s) putchar(*s++); }

static void putnum(unsigned long v)
{
    char b[12];
    int i = 11;
    b[11] = 0;
    do { b[--i] = '0' + (int)(v % 10); v /= 10; } while (v);
    put(b + i);
}

static void dhry_printf(const char *f, ...)     /* %d %c %s %lu */
{
    va_list a;
    int v;
    va_start(a, f);
    for (; *f; f++) {
        if (*f != '%') { putchar(*f); continue; }
        switch (*++f) {
        case 'l': f++; putnum(va_arg(a, unsigned long)); break;
        case 's': put(va_arg(a, char *)); break;
        case 'c': putchar(va_arg(a, int)); break;
        case 'd':
            v = va_arg(a, int);
            if (v < 0) { putchar('-'); v = -v; }
            putnum((unsigned)v);
            break;
        }
    }
    va_end(a);
}

/* the uptime in 4 MHz clocks (modulo 2^32: the difference of two values is right) */
static unsigned long dhry_cycles(void)
{
    u16 hi, lo;
    fflush();                       /* the console is not part of the measurement */
    do { hi = mk_tickhi(); lo = mk_ticks(); } while (hi != mk_tickhi());
    return (((unsigned long)hi << 16) | lo) * (4000000UL / TICK_HZ);
}

#define DHRY_MK09
#define OS_USER
#define RUNS       dhry_runs
#define ysd_cycles dhry_cycles
#define printf     dhry_printf
#define malloc     dhry_malloc
#undef main
#define main       dhry_main
#include "../../bench/dhrystone.c"
#undef main
#define main       mk_main

int main(int argc, char **argv)
{
    int bad;
    if (argc > 1) {
        dhry_runs = atoi_(argv[1]);
        if (dhry_runs < 1 || dhry_runs > 32000) { put("usage: dhry [runs]   (1 .. 32000)\n"); return 1; }
    }
    bad = dhry_main();
    put(bad ? "Dhrystone checks WRONG\n" : "Dhrystone checks OK\n");
    return bad;
}
