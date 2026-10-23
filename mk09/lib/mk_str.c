/* SPDX-License-Identifier: MIT */
/* lib/mk_str.c - the few string and memory functions that MK09 programs use (one function per object would save a little more).
 * memcpy, memset, strlen, strcpy, strcat and strcmp are in assembler (../lib/strasm.s, built into libmk.a): a word at a time on even addresses. */
#include "types.h"
#include "mkstr.h"

void *memmove(void *dst, const void *src, u16 n)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    if (d <= s) return memcpy(dst, src, n);
    d += n;
    s += n;
    while (n--) *--d = *--s;
    return dst;
}

int memcmp(const void *a, const void *b, u16 n)
{
    const u8 *x = (const u8 *)a, *y = (const u8 *)b;
    while (n--) {
        if (*x != *y) return *x < *y ? -1 : 1;
        x++;
        y++;
    }
    return 0;
}

char *strncpy(char *d, const char *s, u16 n)
{
    char *r = d;
    while (n && (*d = *s)) { d++; s++; n--; }
    while (n--) *d++ = 0;                    /* (padded with NULs like the C library) */
    return r;
}

int strncmp(const char *a, const char *b, u16 n)
{
    while (n && *a && *a == *b) { a++; b++; n--; }
    return n ? (u8)*a - (u8)*b : 0;
}

char *strchr(const char *s, int c)
{
    for (; *s; s++)
        if (*s == (char)c) return (char *)s;
    return c == 0 ? (char *)s : (char *)0;
}

char *strrchr(const char *s, int c)
{
    const char *r = 0;
    for (; *s; s++)
        if (*s == (char)c) r = s;
    return c == 0 ? (char *)s : (char *)r;
}
