/* ============================================================
 * YSD9000_poc  src/cc/optint.h
 * Version : 0.1.0
 * Date    : 2026-10-18
 * History :
 *   0.1.0  2026-10-18  Initial release (shared by opt.c and opt2.c).
 * ============================================================ */
/* ysd-cc: what the optimiser passes share. */
#ifndef OPTINT_H
#define OPTINT_H
#include "ir.h"

/* def/use counts of every vreg and the defining instruction of the single-def ones (filled by gather) */
typedef struct { int *ndefs, *nuses; ir_t **def; } info_t;

void gather(ir_func_t *f, info_t *in);
void opt_generic(ir_func_t *f);                 /* phase 1 of the optimiser */
void opt_lower(ir_func_t *f);                   /* phase 2: memory operands, [Rb]+ */
void to_const(ir_t *i, int32_t k);
void to_mov(ir_t *i, int src);

/* the -O2 passes (opt2.c) */
bool pass_mulk(ir_func_t *f, info_t *gi);        /* multiplication by a constant -> shifts and adds */
bool pass_cse(ir_func_t *f, info_t *gi);         /* redundant expressions and loads inside an extended basic block */
bool pass_addrfuse(ir_func_t *f, info_t *gi);    /* base + symbol addressing: [Rb+sym+d] */
bool pass_memfuse(ir_func_t *f, info_t *gi);     /* a word loaded and used once becomes a memory operand */
bool pass_postinc(ir_func_t *f, info_t *gi);     /* *p++ -> the post-increment addressing mode */
bool pass_licm(ir_func_t *f, info_t *gi);        /* loop invariant code motion */
bool pass_ivsr(ir_func_t *f, info_t *gi);        /* strength reduction of induction variables */

/* inline.c: with -O2 the functions of a unit are collected, small ones are copied into their callers, and the code is generated at the end */
void inline_add(ir_func_t *f);
void inline_note_ref(const char *sym);           /* a symbol that initialised data refers to */
void inline_note_asm(void);                      /* top level assembly: keep the static functions */
void inline_flush(FILE *out, bool dump_ir);
#endif
