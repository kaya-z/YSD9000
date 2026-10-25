/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 YUKARI Semiconductor Devices */
/*
 * hosted_misc.c - qsort (an insertion sort: the arrays are small), basename and strtok_r.
 * One member of libhosted.a: the C library functions that the toolchain programs (src/as, src/ld, src/tools/ar.c, src/common) use and that
 * MK09 does not have.  The members are linked only when a program needs them.  Linked after libmk.a and before libc.a (string, malloc, strtol).
 */
#include "types.h"
#include "mklib.h"
#include "stdio.h"        /* (after mklib.h: fflush is renamed here) */

/* ---- qsort (an insertion sort: the arrays are small) and basename ---- */
void qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
    char *b = base, tmp[32];
    size_t i, j;
    for (i = 1; i < n; i++) {
        memcpy(tmp, b + i * size, size);
        for (j = i; j > 0 && cmp(b + (j - 1) * size, tmp) > 0; j--) memcpy(b + j * size, b + (j - 1) * size, size);
        memcpy(b + j * size, tmp, size);
    }
}

char *basename(char *path)
{
    char *s = path, *p;
    for (p = path; *p; p++) if (*p == '/' && p[1]) s = p + 1;
    return s;
}

char *strtok_r(char *s, const char *delim, char **save)
{
    char *start;
    if (!s) s = *save;
    if (!s) return 0;
    while (*s && strchr(delim, *s)) s++;
    if (!*s) { *save = 0; return 0; }
    start = s;
    while (*s && !strchr(delim, *s)) s++;
    if (*s) { *s++ = 0; *save = s; } else *save = 0;
    return start;
}

