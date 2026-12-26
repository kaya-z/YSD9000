/* ============================================================
 * YSD9000_poc  os/user/pas_main.c
 * Version : 0.1.0
 * Date    : 2026-12-26
 * History :
 *   0.1.0  2026-12-26  Initial release.
 * ============================================================ */
/* The glue between a Pascal program (mk09/dev/pas1.c) and the C library of SORA (docs/PASCAL.md, section 8):
 *   - main() calls the body of the program, which pas1 names mk_main
 *   - pas_getchar(): the input of read / readln / eof.  The console server of SORA gives raw keys (no echo, Enter is CR), the run time
 *     (mk09/lib/mk_pasrt.c, compiled with -Dgetchar=pas_getchar) wants lines that end in LF.  So the line is edited here:
 *     echo, BS / DEL, Enter (CR, LF or CR LF), ^D on an empty line = end of the input, ^C = the program ends (exit code 130) */
#include <stdio.h>
#include <stdlib.h>

extern int mk_main(void);

#define LINEMAX 80
static char line[LINEMAX + 1];          /* (+ 1: the LF) */
static int len, pos;                    /* the line: characters, the next one to give */
static int ended;                       /* ^D: every later call gives EOF too */
static int lastcr;                      /* the last key was CR: a LF right after it belongs to it */

static void readline(void)
{
    len = pos = 0;
    for (;;) {
        int c = getchar(), cr = lastcr;
        lastcr = c == '\r';
        if (c == '\n' && cr) continue;
        if (c == '\r' || c == '\n') { putchar('\n'); line[len++] = '\n'; return; }
        if (c == 3) { putchar('\n'); exit(130); }
        if (c == 4) { if (len) continue; ended = 1; return; }
        if (c == 8 || c == 127) {
            if (len) { len--; putchar('\b'); putchar(' '); putchar('\b'); }
            continue;
        }
        if (c == '\t') c = ' ';
        if (c < ' ' || len == LINEMAX) continue;
        line[len++] = c; putchar(c);
    }
}

int pas_getchar(void)
{
    if (pos == len && !ended) readline();
    if (ended) return EOF;
    return (unsigned char)line[pos++];
}

int main(void) { return mk_main(); }
