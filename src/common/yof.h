/* ============================================================
 * YSD9000_poc  src/common/yof.h
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* YOF1: YSD9000 relocatable object file, and YAR1 archive */
#ifndef YSD_YOF_H
#define YSD_YOF_H
#include "util.h"

#define SF_EXEC  1u
#define SF_WRITE 2u
#define SF_BSS   4u      /* no file contents, zero-filled */

#define SYM_UNDEF  (-1)
#define SYM_ABS    (-2)
#define SYM_COMMON (-3)  /* value = alignment, size = size */
#define BIND_LOCAL  0
#define BIND_GLOBAL 1
#define BIND_WEAK   2

#define R_ABS16   1   /* 16-bit word = S + A */
#define R_ABS8    2   /* byte = S + A */
#define R_PCREL16 3   /* ext word at off: S + A - (P + 2) */
#define R_BR9     4   /* Bcc word at off: disp9 = (S + A - (P + 2)) / 2 */

typedef struct { char *name; uint32_t flags, align, size; uint8_t *data; } yof_sec_t;
typedef struct { char *name; int32_t sect; uint32_t value; uint8_t bind; uint32_t size; } yof_sym_t;
typedef struct { int32_t sect; uint32_t off; uint8_t type; int32_t sym; int32_t addend; } yof_rel_t;

typedef struct {
    char *name;                 /* origin (file) name */
    yof_sec_t *sec;  int nsec;
    yof_sym_t *sym;  int nsym;
    yof_rel_t *rel;  int nrel;
} yof_t;

void yof_write(FILE *f, const yof_t *o);
yof_t *yof_read_mem(const uint8_t *p, size_t n, const char *name);
yof_t *yof_read_file(const char *path);
void yof_free(yof_t *o);

/* archive: list of (name, YOF image) */
typedef struct { char *name; uint8_t *data; size_t len; } yar_member_t;
typedef struct { yar_member_t *m; int n; } yar_t;
int yof_is_archive(const uint8_t *p, size_t n);
yar_t *yar_read_file(const char *path);
void yar_write(FILE *f, const yar_t *a);

/* disassembler (disasm.c). Returns number of bytes consumed (2 or 4). */
int ysd_disasm(const uint8_t *code, uint16_t pc, char *out, size_t outsz);
#endif
