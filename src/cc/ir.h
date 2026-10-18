/* ============================================================
 * YSD9000_poc  src/cc/ir.h
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* ysd-cc intermediate representation.
 *
 * A function is a doubly-linked list of three-address instructions over 16-bit virtual
 * registers.  Basic blocks are delimited by IR_LABEL and by branches (IR_BR/IR_JMP/IR_RET);
 * IR_BR falls through to the next instruction when the condition is false.
 * 32-bit `long` values are lowered by irgen into pairs of 16-bit vregs (lo, hi), so every
 * IR value is one machine word.  This keeps the optimiser and register allocator simple and
 * carries the O2-class passes (CSE, LICM, strength reduction, inlining: opt2.c, inline.c) without touching the front end.
 * -O2 adds three things to an instruction: `post` ([Rb]+), `bmem` (a memory operand b) and `sym` on LOAD/STORE ([Rb+sym]).
 */
#ifndef IR_H
#define IR_H
#include "cc.h"

enum {
    IR_NOP, IR_CONST, IR_MOV, IR_ADDRSYM, IR_ADDRFRM,
    IR_LOAD, IR_LOADSYM, IR_LOADFRM,
    IR_STORE, IR_STORESYM, IR_STOREFRM,
    IR_ADD, IR_SUB, IR_AND, IR_OR, IR_XOR, IR_SHL, IR_SHR, IR_SAR, IR_MUL, IR_DIV, IR_UDIV, IR_MOD, IR_UMOD,
    IR_NEG, IR_NOT, IR_SXT, IR_ZXT,
    IR_SET, IR_BR, IR_JMP, IR_LABEL,
    IR_CALL, IR_RET, IR_MEMCPY, IR_MEMZERO, IR_ASM,
    IR_NOPS
};

/* condition codes for IR_BR / IR_SET (a cc b) */
enum { C_EQ, C_NE, C_LT, C_GE, C_GT, C_LE, C_LO, C_HS, C_HI, C_LS };

typedef struct { int v; bool k; int32_t kv; } arg_t;     /* call argument word: vreg or constant */

typedef struct asmop {
    int kind;               /* 'r' register, 'm' memory, 'i' immediate */
    bool out, rw;
    int vreg;               /* input value vreg (r) / output destination vreg */
    int outv;
    int32_t kv;             /* immediate */
    int reg;                /* assigned scratch register 0..3 */
    /* memory operand description */
    char *sym; int slot; int32_t off; int base;   /* [sym+off] | [frame slot+off] | [vreg+off] */
} asmop_t;

typedef struct ir {
    struct ir *next, *prev;
    int op;
    int dst, dst2;
    int a, b;
    bool bimm;              /* operand b is the constant `k` */
    int32_t k;              /* constant operand */
    int32_t imm;            /* displacement / addend */
    char *sym;              /* symbol (ADDRSYM, LOADSYM, STORESYM, CALL callee) */
    int slot;
    int size;               /* 1 or 2 bytes for loads/stores */
    bool sign, vol;
    int cc;
    int post;               /* -O2: LOAD/STORE through the register a, which is then advanced by `post` bytes ([Rb]+); the register is also a result (dst2 of a load, dst of a store) */
    int bmem;               /* -O2: operand b of ADD/SUB/AND/OR/XOR/BR/SET is a word in memory: 1 [sym+imm]  2 [slot+imm]  3 [vreg b (+sym)+imm] */
    int label, label2;
    arg_t *args; int nargs;
    char *text; asmop_t *ops; int nops;     /* inline asm */
    int line;
    int idx;                /* linear index (opt/regalloc scratch) */
} ir_t;

typedef struct { int size, align; int off; bool is_param; int param_off; bool used; } slot_t;

typedef struct {
    char *name;             /* assembler name */
    obj_t *obj;
    ir_t *head, *tail;
    int nvregs;
    slot_t *slots; int nslots, capslots;
    int maxout;             /* outgoing argument bytes */
    bool is_interrupt, is_naked, is_static, has_call;
    int nlabels;
    char *section;
} ir_func_t;

ir_func_t *irgen_function(obj_t *fn);
void ir_dump(ir_func_t *f, FILE *out);
void ir_remove(ir_func_t *f, ir_t *i);
ir_t *ir_new(int op);
void ir_insert_before(ir_func_t *f, ir_t *pos, ir_t *i);
void ir_append(ir_func_t *f, ir_t *i);
int ir_new_vreg(ir_func_t *f);
int ir_new_slot(ir_func_t *f, int size, int align);
int ir_new_label(void);
const char *ir_op_name(int op);
const char *ir_cc_name(int cc);
int ir_cc_invert(int cc);
int ir_cc_swap(int cc);          /* a cc b  ==  b swap(cc) a */

/* helpers: uses/defs */
int ir_uses(const ir_t *i, int *out, int max);      /* returns number of used vregs */
int ir_defs(const ir_t *i, int *out, int max);
bool ir_has_side_effect(const ir_t *i);
bool ir_is_branch(const ir_t *i);

/* optimiser and backend */
extern int opt_level;
void opt_function(ir_func_t *f);
void cg_function(ir_func_t *f, FILE *out);
void cg_global(obj_t *v, FILE *out);
void cg_strings(FILE *out);

/* shared with parser */
type_t *common_type(type_t *a, type_t *b);
type_t *promote_type(type_t *t);
#endif
