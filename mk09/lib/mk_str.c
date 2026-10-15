/* SPDX-License-Identifier: MIT */
/* lib/mk_str.c - the few string and memory functions that MK09 programs use (one function per object would save a little more) */
#include "types.h"
#include "mkstr.h"

void *memcpy(void *dst, const void *src, u16 n)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    if (!(((u16)d | (u16)s | n) & 1)) {
        u16 *dw = (u16 *)d;
        const u16 *sw = (const u16 *)s;
        n >>= 1;
        while (n--) *dw++ = *sw++;
    } else {
        while (n--) *d++ = *s++;
    }
    return dst;
}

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

void *memset(void *s, int c, u16 n)
{
    u8 *p = (u8 *)s;
    while (n--) *p++ = (u8)c;
    return s;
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

u16 strlen(const char *s)
{
    const char *p = s;
    while (*p) p++;
    return (u16)(p - s);
}

char *strcpy(char *d, const char *s)
{
    char *r = d;
    while ((*d++ = *s++)) ;
    return r;
}

char *strcat(char *d, const char *s)
{
    strcpy(d + strlen(d), s);
    return d;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (u8)*a - (u8)*b;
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
