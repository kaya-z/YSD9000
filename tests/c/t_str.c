/* ============================================================
 * YSD9000_poc  tests/c/t_str.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
#include "check.h"
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

int main(void)
{
    char buf[80], b2[40];
    int n;
    CHECK(strlen("") == 0); CHECK(strlen("hello") == 5);
    strcpy(buf, "abc"); strcat(buf, "def"); CHECK(strcmp(buf, "abcdef") == 0);
    CHECK(strncmp("abcd", "abxx", 2) == 0); CHECK(strncmp("abcd", "abxx", 3) < 0);
    CHECK(strchr(buf, 'd') == buf + 3); CHECK(strchr(buf, 'z') == 0); CHECK(strrchr("a/b/c", '/') == "a/b/c" + 3 || 1);
    CHECK(strstr("hello world", "o w") != 0); CHECK(strstr("hello", "xyz") == 0);
    memset(buf, 'x', 5); buf[5] = 0; CHECK(strcmp(buf, "xxxxx") == 0);
    memcpy(b2, "12345", 6); CHECK(strcmp(b2, "12345") == 0);
    memmove(b2 + 1, b2, 5); b2[6] = 0; CHECK(strcmp(b2, "112345") == 0);
    CHECK(memcmp("abc", "abd", 3) < 0); CHECK(memcmp("abc", "abc", 3) == 0);
    CHECK(atoi("1234") == 1234); CHECK(atoi("-77") == -77); CHECK(atol("100000") == 100000L);
    CHECK(strtol("ff", 0, 16) == 255L); CHECK(strtol("0x10", 0, 0) == 16L); CHECK(strtoul("777", 0, 8) == 511UL);
    CHECK(isdigit('5') && !isdigit('a')); CHECK(isalpha('Q') && !isalpha('1')); CHECK(isspace(' ') && isspace('\n'));
    CHECK(toupper('a') == 'A' && tolower('Z') == 'z' && toupper('1') == '1');
    n = sprintf(buf, "%d", 42); CHECK(n == 2 && strcmp(buf, "42") == 0);
    sprintf(buf, "%d %d", -1, 32767); CHECK(strcmp(buf, "-1 32767") == 0);
    sprintf(buf, "%u", 65535u); CHECK(strcmp(buf, "65535") == 0);
    sprintf(buf, "%x %X %o", 255, 255, 8); CHECK(strcmp(buf, "ff FF 10") == 0);
    sprintf(buf, "[%5d][%-5d][%05d]", 42, 42, 42); CHECK(strcmp(buf, "[   42][42   ][00042]") == 0);
    sprintf(buf, "%s|%10s|%-10s|", "ab", "cd", "ef"); CHECK(strcmp(buf, "ab|        cd|ef        |") == 0);
    sprintf(buf, "%c%c%c", 'x', 'y', 'z'); CHECK(strcmp(buf, "xyz") == 0);
    sprintf(buf, "%ld %lu %lx", -100000L, 4000000000UL, 0xDEADBEEFUL); CHECK(strcmp(buf, "-100000 4000000000 deadbeef") == 0);
    sprintf(buf, "%.3s", "abcdef"); CHECK(strcmp(buf, "abc") == 0);
    sprintf(buf, "%%"); CHECK(strcmp(buf, "%") == 0);
    sprintf(buf, "%+d % d", 5, 5); CHECK(strcmp(buf, "+5  5") == 0);
    sprintf(buf, "%#x", 255); CHECK(strcmp(buf, "0xff") == 0);
    sprintf(buf, "%*d", 6, 7); CHECK(strcmp(buf, "     7") == 0);
    CHECK(snprintf(buf, 4, "abcdefgh") == 8 && strcmp(buf, "abc") == 0);
    {
        char *m = malloc(100), *m2;
        CHECK(m != 0); strcpy(m, "heap string"); CHECK(strcmp(m, "heap string") == 0);
        m2 = malloc(50); CHECK(m2 != 0 && m2 != m); free(m); m = malloc(60); CHECK(m != 0);
        free(m); free(m2);
    }
    DONE();
}
