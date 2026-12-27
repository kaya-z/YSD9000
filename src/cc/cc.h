/* ============================================================
 * YSD9000_poc  src/cc/cc.h
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* ysd-cc : C compiler for YSD9000_poc — shared declarations.
 *
 * Pipeline:  lex/cpp  ->  parse (typed AST)  ->  irgen (three-address IR, basic blocks)
 *            ->  opt (IR passes)  ->  regalloc + codegen (assembly text)  ->  ysd-as
 */
#ifndef CC_H
#define CC_H
#include "../common/util.h"
#include <stdbool.h>
#include <ctype.h>

/* ------------------------------------------------------------------ tokens */
enum { TK_EOF, TK_IDENT, TK_PUNCT, TK_NUM, TK_STR, TK_CHAR };

typedef struct hideset { char *name; struct hideset *next; } hideset_t;

typedef struct token {
    int kind;
    struct token *next;
    char *str;                  /* identifier / punctuator text / string bytes (with NUL) */
    int len;                    /* string length including NUL */
    int64_t val;                /* numeric / char value */
    bool is_unsigned, is_long;  /* integer suffixes / needed type */
    int line;
    const char *file;
    bool bol;                   /* beginning of line */
    bool spc;                   /* preceded by whitespace */
    hideset_t *hs;
    struct macro_arg *origin;
} token_t;

token_t *tokenize_file(const char *path);
token_t *preprocess(token_t *tok);
void cpp_add_include_dir(const char *d);
void cpp_define(const char *name, const char *val);
void cpp_init(void);
void error_at(token_t *t, const char *fmt, ...) __attribute__((noreturn, format(printf, 2, 3)));
void warn_at(token_t *t, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
extern int cc_nwarn;
extern int opt_werror;

/* ------------------------------------------------------------------- types */
enum { TY_VOID, TY_BOOL, TY_CHAR, TY_SHORT, TY_INT, TY_LONG, TY_PTR, TY_ARRAY, TY_STRUCT, TY_UNION, TY_FUNC, TY_ENUM };

typedef struct type type_t;
typedef struct member {
    struct member *next;
    char *name;
    type_t *ty;
    int offset;
    int bitwidth, bitoff;       /* bit-fields are rejected */
} member_t;

struct type {
    int kind;
    int size, align;
    bool is_unsigned, is_const, is_volatile;
    type_t *base;               /* ptr / array / func return */
    int array_len;              /* -1 = incomplete */
    member_t *members;          /* struct / union */
    bool complete;
    /* function */
    type_t *params;             /* linked via ->next_param */
    type_t *next_param;
    token_t *name_tok;          /* declarator name (params) */
    bool is_variadic, has_proto;
    char *tag;
};

extern type_t *ty_void, *ty_char, *ty_uchar, *ty_short, *ty_ushort, *ty_int, *ty_uint, *ty_long, *ty_ulong;
type_t *new_type(int kind, int size, int align);
type_t *pointer_to(type_t *base);
type_t *array_of(type_t *base, int len);
type_t *func_type(type_t *ret);
type_t *copy_type(type_t *t);
bool is_integer(type_t *t);
bool is_scalar(type_t *t);
bool is_long_ty(type_t *t);
bool is_ptrlike(type_t *t);     /* pointer or array */
type_t *unqual(type_t *t);
bool same_type(type_t *a, type_t *b);

/* --------------------------------------------------------------------- AST */
typedef struct obj {
    struct obj *next;
    char *name;                 /* source name */
    char *asmname;              /* assembler name (globals/functions/statics) */
    type_t *ty;
    bool is_local, is_static, is_extern, is_function, is_definition, is_param, is_tentative;
    bool addr_taken, is_volatile_obj;
    bool is_inline, is_interrupt, is_naked;
    char *section;
    /* local */
    int param_index;            /* byte offset in the incoming argument area */
    int vreg, vreg2;            /* IR registers if register-resident (vreg2 = high word of long) */
    int slot;                   /* frame slot id if memory-resident */
    /* global init */
    struct init_item *init;
    bool has_init;
    /* function */
    struct node *body;
    struct obj *params;         /* linked list of param objs (->next) */
    struct obj *locals;
    bool is_variadic;
    int line;
} obj_t;

enum {
    ND_NUM, ND_STR, ND_VAR, ND_FUNCNAME,
    ND_ADD, ND_SUB, ND_MUL, ND_DIV, ND_MOD, ND_AND, ND_OR, ND_XOR, ND_SHL, ND_SHR,
    ND_EQ, ND_NE, ND_LT, ND_LE, ND_GT, ND_GE,
    ND_LOGAND, ND_LOGOR, ND_NOT, ND_BITNOT, ND_NEG, ND_COND, ND_COMMA,
    ND_ASSIGN, ND_ADDR, ND_DEREF, ND_MEMBER, ND_CAST, ND_CALL,
    ND_PREINC, ND_PREDEC, ND_POSTINC, ND_POSTDEC,
    ND_OPASSIGN,            /* lhs op= rhs ; ->op holds the binary node kind */
    ND_ASM, ND_MEMZERO, ND_STMT_EXPR,
    /* statements */
    ND_BLOCK, ND_EXPR_STMT, ND_IF, ND_FOR, ND_DO, ND_SWITCH, ND_CASE, ND_RETURN,
    ND_BREAK, ND_CONTINUE, ND_GOTO, ND_LABEL, ND_NOP
};

typedef struct node {
    int kind;
    type_t *ty;
    struct node *next;
    struct node *lhs, *rhs;
    struct node *cond, *then, *els, *init, *inc, *body;
    int op;                     /* ND_OPASSIGN: operator kind */
    int64_t val;                /* ND_NUM value / case value / member offset */
    obj_t *var;
    member_t *member;
    char *str; int strlen_;     /* ND_STR / ND_ASM template / label name */
    struct node *args;          /* ND_CALL args (via ->next) */
    type_t *func_ty;
    int label;                  /* switch/case/label ids */
    struct node *case_next, *default_case;
    int brk_label, cont_label;
    int line;
    /* inline asm */
    struct asm_op *aouts, *ains; int naouts, nains; char **clobbers; int nclobbers; bool asm_volatile;
} node_t;

typedef struct asm_op { char *constraint; node_t *expr; } asm_op_t;

/* initializer representation (global data) */
typedef struct init_item {
    struct init_item *next;
    int offset;
    int size;                   /* 1, 2 or bytes for strings */
    int64_t val;
    char *sym; int64_t sym_off; /* relocatable */
    char *bytes;                /* raw bytes (string) */
} init_item_t;

/* parser entry */
typedef struct { obj_t *funcs; obj_t *globals; } program_t;
void parse_init(void);
bool parse_next_toplevel(token_t **tok);       /* parses one external declaration; emits functions through cb */
extern void (*on_function)(obj_t *fn);
extern void (*on_global)(obj_t *var);
extern void (*on_toplevel_asm)(const char *text);
int64_t eval_const(node_t *n);
extern char *cur_fn_name;
void parse_program(token_t *tok);
int new_label_id(void);
obj_t *find_tentative_flush(void);
void finish_globals(void);
void for_each_global(void (*f)(obj_t *));
extern int opt_verbose;

/* strings */
typedef struct strlit { struct strlit *next; char *label; char *data; int len; } strlit_t;
extern strlit_t *strlits;
char *intern_string(const char *data, int len);

#endif
