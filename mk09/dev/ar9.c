/* ============================================================
 * YSD9000_poc  mk09/dev/ar9.c
 * Version : 0.1.0
 * Date    : 2026-10-26
 * History :
 *   0.1.0  2026-10-26  Initial release.
 * ============================================================ */
/* ar9 : the archiver of MK09 (the program "ar" in /BIN); the same archives as src/tools/ar.c (YAR1), but the members are copied from file to file and
 * never held in memory.
 *   ar rc lib.a obj.o ...     make an archive of objects
 *   ar t lib.a                list the members */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "a9lib.h"

static void fail(const char *a, const char *b)
{
    char m[160];
    a9_snprintf(m, sizeof m, "ysd-ar: %s%s\n", a, b);
    fputs(m, stderr);
    exit(1);
}

static void w32(FILE *f, uint32_t v) { fputc(v & 0xFF, f); fputc((v >> 8) & 0xFF, f); fputc((v >> 16) & 0xFF, f); fputc((v >> 24) & 0xFF, f); }
static uint32_t r32(FILE *f)
{
    uint32_t v = fgetc(f) & 0xFF;
    v |= (uint32_t)(fgetc(f) & 0xFF) << 8;
    v |= (uint32_t)(fgetc(f) & 0xFF) << 16;
    v |= (uint32_t)(fgetc(f) & 0xFF) << 24;
    return v;
}

int main(int argc, char **argv)
{
    a9_args(&argc, &argv);
    int i;
    FILE *f, *o;
    char magic[4];
    uint8_t buf[100];
    if (argc < 3) fail("usage: ysd-ar rc lib.a obj... | ysd-ar t lib.a", "");
    if (argv[1][0] == 't') {
        uint32_t size, pos = 4, nl, len;
        f = fopen(argv[2], "rb");
        if (!f) fail("cannot read ", argv[2]);
        if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "YAR1", 4)) fail(argv[2], ": not a YAR archive");
        fseek(f, 0, SEEK_END);
        size = ftell(f);
        while (pos < size) {
            char name[260];
            uint32_t k;
            fseek(f, pos, SEEK_SET);
            nl = r32(f);
            if (nl > 255 || pos + 8 + nl > size) fail(argv[2], ": corrupt archive");
            for (k = 0; k < nl; k++) name[k] = fgetc(f);
            name[k] = 0;
            len = r32(f);
            if (pos + 8 + nl + len > size) fail(argv[2], ": corrupt archive");
            fputs(name, stdout); fputc('\n', stdout);
            pos += 8 + nl + len;
        }
        fclose(f);
        fflush(stdout);
        return 0;
    }
    /* check the members first (a bad one must not leave a broken archive) */
    for (i = 3; i < argc; i++) {
        f = fopen(argv[i], "rb");
        if (!f) fail("cannot read ", argv[i]);
        if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "YOF1", 4)) fail(argv[i], ": not a YOF object");
        fclose(f);
    }
    o = fopen(argv[2], "wb");
    if (!o) fail("cannot write ", argv[2]);
    fwrite("YAR1", 1, 4, o);
    for (i = 3; i < argc; i++) {
        const char *name = argv[i], *p;
        uint32_t size, done;
        for (p = argv[i]; *p; p++) if (*p == '/' && p[1]) name = p + 1;
        f = fopen(argv[i], "rb");
        fseek(f, 0, SEEK_END);
        size = ftell(f);
        fseek(f, 0, SEEK_SET);
        w32(o, strlen(name));
        fwrite(name, 1, strlen(name), o);
        w32(o, size);
        for (done = 0; done < size;) {
            uint32_t m = size - done > sizeof buf ? sizeof buf : size - done;
            if (fread(buf, 1, m, f) != m) fail("read error ", argv[i]);
            fwrite(buf, 1, m, o);
            done += m;
        }
        fclose(f);
    }
    fclose(o);
    return 0;
}
