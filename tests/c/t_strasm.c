/* ============================================================
 * YSD9000_poc  tests/c/t_strasm.c
 * Version : 0.1.0
 * Date    : 2026-10-20
 * History :
 *   0.1.0  2026-10-20  Initial release.
 * ============================================================ */
/* strcpy and strcmp (lib/strasm.s) against plain byte loops: every alignment of both pointers, lengths 0..20, the terminator in a low or a high byte, a
 * difference at every position (also with bytes above 0x7F: the comparison is unsigned), equal strings, the guard bytes around the copy. */
#include "check.h"
#include <string.h>

static char src[48], dst[48], other[48];

static int ref_cmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
static int sign(int x) { return x < 0 ? -1 : x > 0; }

int main(void)
{
    int sa, da, len, i, k;
    for (sa = 0; sa < 2; sa++)
        for (da = 0; da < 2; da++)
            for (len = 0; len <= 20; len++) {
                char *s = src + 4 + sa, *d = dst + 4 + da, *r;
                for (i = 0; i < 48; i++) { src[i] = (char)(0x41 + i); dst[i] = (char)0x5A; }
                for (i = 0; i < len; i++) s[i] = (char)(0x80 + 7 * i + 1);       /* bytes above 0x7F, never zero */
                s[len] = 0;
                r = strcpy(d, s);
                CHECK(r == d);
                for (i = 0; i <= len; i++) if (d[i] != s[i]) { CHECK(0); break; }
                CHECK(d[len + 1] == (char)0x5A && d[-1] == (char)0x5A);           /* nothing written behind the terminator or in front */
            }
    for (sa = 0; sa < 2; sa++)
        for (da = 0; da < 2; da++)
            for (len = 0; len <= 20; len++) {
                char *a = src + 4 + sa, *b = other + 4 + da;
                for (i = 0; i < len; i++) a[i] = (char)(0x30 + i);
                a[len] = 0;
                strcpy(b, a);
                CHECK(strcmp(a, b) == 0);
                for (k = 0; k <= len; k++) {                                       /* a difference at position k (the terminator included) */
                    char save = b[k];
                    b[k] = (char)(save == 0x55 ? 0x56 : 0x55);
                    CHECK(sign(strcmp(a, b)) == sign(ref_cmp(a, b)));
                    CHECK(sign(strcmp(b, a)) == sign(ref_cmp(b, a)));
                    b[k] = (char)0xF0;                                              /* above 0x7F: bigger than any ASCII character, unsigned */
                    CHECK(sign(strcmp(a, b)) == sign(ref_cmp(a, b)) && (k == len || strcmp(a, b) < 0));
                    b[k] = save;
                }
                b[len] = 'x'; b[len + 1] = 0;                                      /* b longer than a */
                CHECK(strcmp(a, b) < 0 && strcmp(b, a) > 0);
            }
    CHECK(strcmp("", "") == 0 && strcmp("", "a") < 0 && strcmp("a", "") > 0);
    CHECK(strcmp("abc", "abc") == 0 && strcmp("abc", "abd") < 0 && strcmp("abd", "abc") > 0 && strcmp("ab", "abc") < 0);
    DONE();
}
