/* ============================================================
 * YSD9000_poc  lib/stdlib.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-04  free() gives whole pages at the top of the heap back (heap_trim).
 * ============================================================ */
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* first-fit allocator; memory comes from the platform through __morecore() (bare: static region, OS: sbrk) */
typedef struct blk { unsigned int size; struct blk *next; } blk_t;     /* size excludes header; low bit = in use */
extern char *__morecore(unsigned int *n);
extern int __lesscore(char *end, unsigned int n);
static blk_t *heap_head, *heap_tail;

static int heap_grow(unsigned int need)
{
    unsigned int n = need + sizeof(blk_t);
    blk_t *b;
    char *p;
    if (n < 2048) n = 2048;
    p = __morecore(&n);
    if (!p || n < sizeof(blk_t) + 2) return 0;
    b = (blk_t *)p;
    b->size = n - sizeof(blk_t);
    b->next = 0;
    if (heap_tail) heap_tail->next = b; else heap_head = b;
    heap_tail = b;
    return 1;
}
static void coalesce(void)
{
    blk_t *q;
    for (q = heap_head; q; q = q->next)
        while (!(q->size & 1) && q->next && !(q->next->size & 1) && (char *)q + sizeof(blk_t) + q->size == (char *)q->next) {
            q->size += sizeof(blk_t) + q->next->size;
            if (heap_tail == q->next) heap_tail = q;
            q->next = q->next->next;
        }
}
void *malloc(size_t n)
{
    blk_t *b;
    int tries;
    n = (n + 1) & ~1;
    if (n < 2) n = 2;
    for (tries = 0; tries < 2; tries++) {
        for (b = heap_head; b; b = b->next) {
            if (!(b->size & 1) && b->size >= n) {
                if (b->size >= n + sizeof(blk_t) + 2) {
                    blk_t *r = (blk_t *)((char *)b + sizeof(blk_t) + n);
                    r->size = b->size - n - sizeof(blk_t);
                    r->next = b->next;
                    if (heap_tail == b) heap_tail = r;
                    b->next = r;
                    b->size = n;
                }
                b->size |= 1;
                return (char *)b + sizeof(blk_t);
            }
        }
        if (!heap_grow(n)) return 0;
        coalesce();
    }
    return 0;
}
/* the free block at the top of the heap gives whole pages back to the system (OS: sbrk shrinks; bare metal: nothing) */
static void heap_trim(void)
{
    blk_t *b = heap_tail;
    unsigned int start, end, keep_end, give;
    if (!b || (b->size & 1) || b->size < 4096 + 8) return;
    start = (unsigned int)b + sizeof(blk_t);
    end = start + b->size;
    keep_end = (start + 2 + 4095u) & ~4095u;                 /* the page that holds the header and at least one word stays */
    if (keep_end >= end) return;
    give = end - keep_end;
    if (!__lesscore((char *)end, give)) return;
    b->size = keep_end - start;
}
void free(void *p)
{
    blk_t *b;
    if (!p) return;
    b = (blk_t *)((char *)p - sizeof(blk_t));
    b->size &= ~1;
    coalesce();
    heap_trim();
}
void *calloc(size_t n, size_t m) { void *p = malloc(n * m); if (p) memset(p, 0, n * m); return p; }
void *realloc(void *p, size_t n)
{
    blk_t *b; void *q;
    if (!p) return malloc(n);
    b = (blk_t *)((char *)p - sizeof(blk_t));
    if ((b->size & ~1) >= n) return p;
    q = malloc(n);
    if (q) { memcpy(q, p, b->size & ~1); free(p); }
    return q;
}
int abs(int x) { return x < 0 ? -x : x; }
long labs(long x) { return x < 0 ? -x : x; }
unsigned long strtoul(const char *s, char **end, int base)
{
    unsigned long v = 0;
    int d;
    while (isspace(*s)) s++;
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { s += 2; base = 16; }
    else if (base == 0) base = s[0] == '0' ? 8 : 10;
    for (;; s++) {
        if (isdigit(*s)) d = *s - '0';
        else if (isalpha(*s)) d = tolower(*s) - 'a' + 10;
        else break;
        if (d >= base) break;
        v = v * base + d;
    }
    if (end) *end = (char *)s;
    return v;
}
long strtol(const char *s, char **end, int base)
{
    int neg = 0;
    long v;
    while (isspace(*s)) s++;
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    v = (long)strtoul(s, end, base);
    return neg ? -v : v;
}
int atoi(const char *s) { return (int)strtol(s, 0, 10); }
long atol(const char *s) { return strtol(s, 0, 10); }
static unsigned int seed = 1;
int rand(void) { seed = seed * 25173u + 13849u; return (seed >> 1) & 0x7FFF; }
void srand(unsigned int s) { seed = s; }
