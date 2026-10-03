/* ============================================================
 * YSD9000_poc  src/tools/objdump.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* ysd-objdump : dump YOF objects / archives (sections, symbols, relocations, disassembly) */
#include "../common/yof.h"
#include "../common/ysd_isa.h"

static const char *rtn[] = { "?", "ABS16", "ABS8", "PCREL16", "BR9" };

static void dump(yof_t *o, int dis)
{
    printf("== %s\n", o->name);
    for (int i = 0; i < o->nsec; i++) {
        yof_sec_t *s = &o->sec[i];
        printf("section %d %-10s size=%-5u align=%u %s%s%s\n", i, s->name, s->size, s->align,
               s->flags & SF_EXEC ? "X" : "", s->flags & SF_WRITE ? "W" : "", s->flags & SF_BSS ? "B" : "");
        if (dis && (s->flags & SF_EXEC) && s->size) {
            for (uint32_t a = 0; a + 1 < s->size;) {
                char t[96];
                uint8_t tmp[4] = { s->data[a], s->data[a + 1], a + 3 < s->size ? s->data[a + 2] : 0, a + 3 < s->size ? s->data[a + 3] : 0 };
                int n = ysd_disasm(tmp, a, t, sizeof t);
                printf("  %04X: ", a);
                for (int k = 0; k < n; k += 2) printf("%02X%02X ", tmp[k + 1], tmp[k]);
                for (int k = n; k < 4; k += 2) printf("     ");
                printf(" %s\n", t);
                a += n;
            }
        } else if (dis && !(s->flags & SF_BSS) && s->size) {
            for (uint32_t a = 0; a < s->size; a += 16) {
                printf("  %04X:", a);
                for (uint32_t k = a; k < a + 16 && k < s->size; k++) printf(" %02X", s->data[k]);
                printf("\n");
            }
        }
    }
    printf("symbols:\n");
    for (int i = 0; i < o->nsym; i++) {
        yof_sym_t *y = &o->sym[i];
        const char *sn = y->sect >= 0 ? o->sec[y->sect].name : y->sect == SYM_UNDEF ? "*UND*" : y->sect == SYM_ABS ? "*ABS*" : "*COM*";
        printf("  %3d %-24s %c %-8s %04X", i, y->name, y->bind == BIND_GLOBAL ? 'G' : y->bind == BIND_WEAK ? 'W' : 'L', sn, y->value);
        if (y->sect == SYM_COMMON) printf(" size=%u", y->size);
        printf("\n");
    }
    printf("relocations:\n");
    for (int i = 0; i < o->nrel; i++) {
        yof_rel_t *r = &o->rel[i];
        printf("  %-8s %04X %-8s %s%+d\n", o->sec[r->sect].name, r->off, rtn[r->type], o->sym[r->sym].name, r->addend);
    }
}

int main(int argc, char **argv)
{
    ysd_version_check(argc, argv, "ysd-objdump");
    int dis = 1;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-n")) { dis = 0; continue; }
        size_t n;
        char *b = read_file(argv[i], &n);
        if (!b) die("cannot read %s", argv[i]);
        if (yof_is_archive((uint8_t *)b, n)) {
            yar_t *a = yar_read_file(argv[i]);
            for (int k = 0; k < a->n; k++) dump(yof_read_mem(a->m[k].data, a->m[k].len, a->m[k].name), dis);
        } else dump(yof_read_mem((uint8_t *)b, n, argv[i]), dis);
    }
    return 0;
}
