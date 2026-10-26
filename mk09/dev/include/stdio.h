/* SPDX-License-Identifier: MIT */
/* stdio.h for the development tools of MK09 (mk09/dev): FILE on the files of MK09 (hosted.c), snprintf and friends of hosted.c */
#ifndef _STDIO_H
#define _STDIO_H
#include <stddef.h>
#include <stdarg.h>
#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#ifndef FBUFSZ
#define FBUFSZ 128                       /* the size of the buffer of a file: a request to the file system for every buffer (-DFBUFSZ=512 per tool) */
#endif
typedef struct _FILE {
    int fd;
    unsigned char wr, err, eof;          /* wr: opened for writing */
    unsigned nb;                         /* bytes in buf (writing: to be written, reading: valid) */
    int unget;                           /* -1: none */
    unsigned char buf[FBUFSZ];           /* the buffer of the output or of the input */
    unsigned rp;                         /* reading: the next byte in buf */
    long kpos;                           /* reading: the position of the file in the system (the end of buf in the file): fseek inside buf needs no request */
} FILE;
extern FILE _std[3];
#define stdin  (&_std[0])
#define stdout (&_std[1])
#define stderr (&_std[2])
FILE *fopen(const char *path, const char *mode);
int fclose(FILE *f);
size_t fread(void *p, size_t size, size_t n, FILE *f);
size_t fwrite(const void *p, size_t size, size_t n, FILE *f);
int fputc(int c, FILE *f);
int fputs(const char *s, FILE *f);
int fgetc(FILE *f);
int getc(FILE *f);
int ungetc(int c, FILE *f);
char *fgets(char *s, int n, FILE *f);
int fseek(FILE *f, long off, int whence);
long ftell(FILE *f);
int remove(const char *path);
void rewind(FILE *f);
int _fflush_file(FILE *f);
#define fflush(f) _fflush_file(f)       /* (the library of MK09 has a fflush(void) for its own stdout) */
int fprintf(FILE *f, const char *fmt, ...);
int vfprintf(FILE *f, const char *fmt, va_list ap);
int putchar(int c);
int getchar(void);
int puts(const char *s);
int printf(const char *fmt, ...);
int sprintf(char *buf, const char *fmt, ...);
int snprintf(char *buf, size_t n, const char *fmt, ...);
int vsnprintf(char *buf, size_t n, const char *fmt, va_list ap);
int vsprintf(char *buf, const char *fmt, va_list ap);
/* not in the libc of SORA/MK09, supplied by dev/hosted.c (an implicit declaration passed the arguments wrongly) */
char *strtok_r(char *s, const char *delim, char **save);
#endif
