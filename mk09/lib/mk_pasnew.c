/* SPDX-License-Identifier: MIT */
/* lib/mk_pasnew.c - new and dispose of the Pascal of MK09: blocks of a static area, freed blocks are used again for the same size */
#define POOLW 4096
static unsigned pool[POOLW];                 /* (words: the blocks are word aligned) */
static unsigned used;
static unsigned freelist;                     /* index of the first free block (0: none); block = [size, next, ...] */

void *pr_new(int size)
{
    unsigned w = (size + 1) / 2 + 1, f, *prev = 0;
    if (w < 2) w = 2;
    for (f = freelist; f; prev = &pool[f + 1], f = pool[f + 1])
        if (pool[f] == w) {
            if (prev) *prev = pool[f + 1]; else freelist = pool[f + 1];
            return &pool[f + 1];
        }
    if (used + w + 1 > POOLW) return 0;
    f = used + 1;                              /* (index 0 is not used: 0 means none) */
    pool[f] = w;
    used += w;
    return &pool[f + 1];
}
void pr_dispose(void *p)
{
    unsigned f = (unsigned)((unsigned *)p - pool) - 1;
    pool[f + 1] = freelist;
    freelist = f;
}
