/* ============================================================
 * YSD9000_poc  src/common/util.h
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* small utilities shared by all YSD9000 host tools */
#ifndef YSD_UTIL_H
#define YSD_UTIL_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>

/* handle "-V": print "<tool> <version> (<date>)" and exit(0) */
void ysd_version_check(int argc, char **argv, const char *tool);
void die(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));
void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t m);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);
char *read_file(const char *path, size_t *len);   /* NUL-terminated copy */
char *xsprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* growable byte buffer */
typedef struct { uint8_t *p; size_t len, cap; } buf_t;
void buf_put(buf_t *b, const void *d, size_t n);
void buf_put8(buf_t *b, uint8_t v);
void buf_put16(buf_t *b, uint16_t v);
void buf_free(buf_t *b);
#endif
