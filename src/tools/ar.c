/* ============================================================
 * YSD9000_poc  src/tools/ar.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* ysd-ar : archive tool.  ysd-ar rc lib.a a.o b.o ...   |   ysd-ar t lib.a */
#include "../common/yof.h"
#include <libgen.h>

int main(int argc, char **argv)
{
    ysd_version_check(argc, argv, "ysd-ar");
    if (argc < 3) die("usage: ysd-ar rc lib.a obj... | ysd-ar t lib.a");
    if (argv[1][0] == 't') {
        yar_t *a = yar_read_file(argv[2]);
        for (int i = 0; i < a->n; i++) puts(a->m[i].name);
        return 0;
    }
    yar_t a = {0};
    for (int i = 3; i < argc; i++) {
        size_t n;
        char *b = read_file(argv[i], &n);
        if (!b) die("cannot read %s", argv[i]);
        yof_t *chk = yof_read_mem((uint8_t *)b, n, argv[i]);   /* validate */
        yof_free(chk);
        a.m = xrealloc(a.m, sizeof(yar_member_t) * (a.n + 1));
        char *tmp = xstrdup(argv[i]);
        a.m[a.n].name = xstrdup(basename(tmp));
        a.m[a.n].data = (uint8_t *)b;
        a.m[a.n].len = n;
        a.n++;
    }
    FILE *f = fopen(argv[2], "wb");
    if (!f) die("cannot write %s", argv[2]);
    yar_write(f, &a);
    fclose(f);
    return 0;
}
