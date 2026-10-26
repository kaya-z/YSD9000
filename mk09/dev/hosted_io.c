/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 YUKARI Semiconductor Devices */
/*
 * hosted_io.c - FILE on the file calls of MK09 (mklib.h: open / read / write / seek) with a small output buffer, and the memory for malloc: the library of the C
 * compiler, libc.a, gets it through __morecore (a static area of HEAPSZ bytes).
 * One member of libhosted.a: the C library functions that the toolchain programs (src/as, src/ld, src/tools/ar.c, src/common) use and that
 * MK09 does not have.  The members are linked only when a program needs them.  Linked after libmk.a and before libc.a (string, malloc, strtol).
 */
#include "types.h"
#include "mklib.h"
#include "stdio.h"        /* (after mklib.h: fflush is renamed here) */

#ifndef HEAPSZ
#define HEAPSZ 20000
#endif
static unsigned heap_w[(HEAPSZ + 1) / 2];       /* (words: the heap must start at an even address) */
#define heap ((char *)heap_w)
static unsigned hused;

char *__morecore(unsigned int *n)
{
    unsigned want = (*n + 15u) & ~15u;
    char *p;
    if (want > HEAPSZ - hused) {             /* what is left (malloc asks again if it is not enough) */
        want = (HEAPSZ - hused) & ~15u;
        if (want < 32) { *n = 0; return 0; }
    }
    p = heap + hused;
    hused += want;
    *n = want;
    return p;
}
int __lesscore(char *end, unsigned int n) { (void)end; (void)n; return 0; }

FILE _std[3] = { { 0, 0, 0, 0, 0, -1 }, { 1, 1, 0, 0, 0, -1 }, { 2, 1, 0, 0, 0, -1 } };
#ifndef NFILES
#define NFILES 6                    /* (-DNFILES=n per tool: every FILE has a buffer) */
#endif
static FILE files[NFILES];

FILE *fopen(const char *path, const char *mode)
{
    FILE *f = 0;
    u8 fl, i;
    int fd;
    int plus = 0;
    for (i = 1; mode[i]; i++) if (mode[i] == '+') plus = 1;
    if (mode[0] == 'r' && plus) fl = FO_READ | FO_WRITE;       /* "r+": read and write at any place, without a buffer */
    else if (mode[0] == 'r') fl = FO_READ;
    else if (mode[0] == 'w') fl = FO_WRITE | FO_CREATE | FO_TRUNC;
    else if (mode[0] == 'a') fl = FO_WRITE | FO_CREATE | FO_APPEND;
    else return 0;
    for (i = 0; i < NFILES; i++) if (files[i].fd == 0) { f = &files[i]; break; }
    if (!f) return 0;
    fd = open(path, fl);
    if (fd < 0) return 0;
    f->fd = fd; f->wr = plus ? 2 : mode[0] != 'r'; f->err = f->eof = f->nb = f->rp = 0; f->unget = -1; f->kpos = 0;
    return f;
}

int _fflush_file(FILE *f)
{
    int r = 0;
    if (f->wr == 1 && f->nb) {
        if (write(f->fd, f->buf, f->nb) != f->nb) { f->err = 1; r = EOF; }
        f->nb = 0;
    }
    return r;
}

int fclose(FILE *f)
{
    int r = fflush(f);
    if (f->fd > 2) close(f->fd);
    f->fd = 0;
    return r;
}

size_t fwrite(const void *p, size_t size, size_t n, FILE *f)
{
    const unsigned char *s = p;
    unsigned long tot = (unsigned long)size * n, i;
    if (f->wr == 2) return write(f->fd, p, (u16)tot) == (int)tot ? n : 0;
    for (i = 0; i < tot; i++) {
        f->buf[f->nb++] = s[i];
        if (f->nb == sizeof f->buf && fflush(f)) return 0;
    }
    if (f->fd <= 2) fflush(f);
    return n;
}

int fputc(int c, FILE *f)
{
    if (f->wr == 2) { unsigned char b = (unsigned char)c; write(f->fd, &b, 1); return c & 255; }
    f->buf[f->nb++] = (unsigned char)c;
    if (f->nb == sizeof f->buf || (f->fd <= 2 && c == '\n')) fflush(f);
    return c & 255;
}

int fputs(const char *s, FILE *f) { while (*s) fputc(*s++, f); if (f->fd <= 2) fflush(f); return 0; }

size_t fread(void *p, size_t size, size_t n, FILE *f)
{
    unsigned char *d = p;
    unsigned long tot = (unsigned long)size * n, got = 0;
    int r;
    if (!size) return 0;
    if (f->unget >= 0 && tot) { d[got++] = (unsigned char)f->unget; f->unget = -1; }
    while (got < tot && f->rp < f->nb && !f->wr) d[got++] = f->buf[f->rp++];
    while (got < tot) {
        u16 want = (u16)(tot - got > 4096 ? 4096 : tot - got);
        r = read(f->fd, d + got, want);
        if (r <= 0) { if (r < 0) f->err = 1; else f->eof = 1; break; }
        got += r;
        if (!f->wr) { f->kpos += r; f->nb = f->rp = 0; }
    }
    return (size_t)(got / size);
}

int fgetc(FILE *f)
{
    unsigned char c;
    int r;
    if (f->unget >= 0) { c = (unsigned char)f->unget; f->unget = -1; return c; }
    if (f->fd == 0) return getchar();
    if (f->wr == 2) return read(f->fd, &c, 1) == 1 ? c : EOF;
    if (f->rp >= f->nb) {
        r = read(f->fd, f->buf, sizeof f->buf);
        if (r <= 0) { f->nb = f->rp = 0; return EOF; }
        f->nb = (unsigned)r; f->rp = 0; f->kpos += r;
    }
    return f->buf[f->rp++];
}
int getc(FILE *f) { return fgetc(f); }
int ungetc(int c, FILE *f) { f->unget = c; return c; }

char *fgets(char *s, int n, FILE *f)
{
    int i = 0, c;
    while (i < n - 1) {
        c = fgetc(f);
        if (c == EOF) break;
        s[i++] = (char)c;
        if (c == '\n') break;
    }
    s[i] = 0;
    return i ? s : 0;
}

int fseek(FILE *f, long off, int whence)
{
    u16 rh, rl;
    fflush(f);
    if (!f->wr && f->fd > 2) {                                    /* inside the bytes that were read ahead: no request to the file system */
        long cur = f->kpos - (f->nb - f->rp), tgt = whence == SEEK_SET ? off : whence == SEEK_CUR ? cur + off : -1;
        if (tgt >= 0 && f->nb && tgt >= f->kpos - f->nb && tgt <= f->kpos) { f->rp = (unsigned)(tgt - (f->kpos - f->nb)); f->unget = -1; return 0; }
    }
    if (!f->wr && whence == SEEK_CUR) off -= f->nb - f->rp;      /* (the bytes that were read ahead) */
    f->unget = -1; f->nb = f->rp = 0;
    if (seek(f->fd, (u16)(off >> 16), (u16)off, (u8)whence, &rh, &rl) < 0) return -1;
    if (!f->wr) f->kpos = ((long)rh << 16) | rl;
    return 0;
}

long ftell(FILE *f)
{
    u16 rh, rl;
    long pos;
    fflush(f);
    if (!f->wr && f->fd > 2) return f->kpos - (f->nb - f->rp);
    if (seek(f->fd, 0, 0, SEEK_CUR, &rh, &rl) < 0) return -1;
    pos = ((long)rh << 16) | rl;
    if (!f->wr) pos -= f->nb - f->rp;
    return pos;
}

int remove(const char *path) { return unlink(path) < 0 ? -1 : 0; }
void rewind(FILE *f) { fseek(f, 0, SEEK_SET); }

