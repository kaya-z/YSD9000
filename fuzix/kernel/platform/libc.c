/* SPDX-License-Identifier: GPL-2.0-only */
/* ============================================================
 * YSD9000_poc  fuzix/kernel/platform/libc.c
 * Version : 0.1.0
 * Date    : 2026-10-09
 * History :
 *   0.1.0  2026-10-09  Initial release (FUZIX port).
 * ============================================================ */
/* The few C library functions the kernel uses */
#include <kernel.h>

void *memcpy(void *d, const void *s, size_t sz)
{
	uint8_t *dp = d;
	const uint8_t *sp = s;
	while (sz--)
		*dp++ = *sp++;
	return d;
}

void *memmove(void *d, const void *s, size_t sz)
{
	uint8_t *dp = d;
	const uint8_t *sp = s;
	if (dp < sp)
		while (sz--)
			*dp++ = *sp++;
	else {
		dp += sz;
		sp += sz;
		while (sz--)
			*--dp = *--sp;
	}
	return d;
}

void *memset(void *d, int c, size_t sz)
{
	uint8_t *p = d;
	while (sz--)
		*p++ = c;
	return d;
}

size_t strlen(const char *p)
{
	const char *e = p;
	while (*e)
		e++;
	return e - p;
}

int memcmp(const void *a, const void *b, size_t n)
{
	const uint8_t *ap = a;
	const uint8_t *bp = b;
	while (n--) {
		if (*ap != *bp)
			return *ap < *bp ? -1 : 1;
		ap++;
		bp++;
	}
	return 0;
}

int strcmp(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return (uint8_t)*a - (uint8_t)*b;
}

char *strcpy(char *d, const char *s)
{
	char *r = d;
	while ((*d++ = *s++));
	return r;
}

char *strncpy(char *d, const char *s, size_t n)
{
	char *r = d;
	while (n && (*d++ = *s++))
		n--;
	while (n-- > 1)
		*d++ = 0;
	return r;
}

char *strchr(const char *s, int c)
{
	while (*s) {
		if (*s == (char)c)
			return (char *)s;
		s++;
	}
	return c == 0 ? (char *)s : NULL;
}

uint16_t swab(uint16_t v)
{
	return (v << 8) | (v >> 8);
}
