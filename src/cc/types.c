/* ============================================================
 * YSD9000_poc  src/cc/types.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* ysd-cc: type system helpers.  int = 16 bit, long = 32 bit, pointer = 16 bit. */
#include "cc.h"

type_t *ty_void, *ty_char, *ty_uchar, *ty_short, *ty_ushort, *ty_int, *ty_uint, *ty_long, *ty_ulong;

type_t *new_type(int kind, int size, int align)
{
    type_t *t = xcalloc(1, sizeof *t);
    t->kind = kind; t->size = size; t->align = align; t->array_len = -1; t->complete = true;
    return t;
}
static type_t *mk(int kind, int size, int align, bool uns)
{
    type_t *t = new_type(kind, size, align);
    t->is_unsigned = uns;
    return t;
}
void types_init(void)
{
    ty_void = mk(TY_VOID, 1, 1, false); ty_void->complete = false;
    ty_char = mk(TY_CHAR, 1, 1, false);   ty_uchar = mk(TY_CHAR, 1, 1, true);
    ty_short = mk(TY_SHORT, 2, 2, false); ty_ushort = mk(TY_SHORT, 2, 2, true);
    ty_int = mk(TY_INT, 2, 2, false);     ty_uint = mk(TY_INT, 2, 2, true);
    ty_long = mk(TY_LONG, 4, 2, false);   ty_ulong = mk(TY_LONG, 4, 2, true);
}
type_t *copy_type(type_t *t) { type_t *c = xmalloc(sizeof *c); *c = *t; return c; }
type_t *pointer_to(type_t *base)
{
    type_t *t = new_type(TY_PTR, 2, 2);
    t->base = base; t->is_unsigned = true;
    return t;
}
type_t *array_of(type_t *base, int len)
{
    type_t *t = new_type(TY_ARRAY, base->size * (len < 0 ? 0 : len), base->align);
    t->base = base; t->array_len = len;
    if (len < 0) t->complete = false;
    return t;
}
type_t *func_type(type_t *ret)
{
    type_t *t = new_type(TY_FUNC, 1, 1);
    t->base = ret;
    return t;
}
bool is_integer(type_t *t) { return t->kind == TY_BOOL || t->kind == TY_CHAR || t->kind == TY_SHORT || t->kind == TY_INT || t->kind == TY_LONG || t->kind == TY_ENUM; }
bool is_scalar(type_t *t) { return is_integer(t) || t->kind == TY_PTR; }
bool is_long_ty(type_t *t) { return t->kind == TY_LONG; }
bool is_ptrlike(type_t *t) { return t->kind == TY_PTR || t->kind == TY_ARRAY; }
type_t *unqual(type_t *t) { return t; }
bool same_type(type_t *a, type_t *b)
{
    if (a == b) return true;
    if (a->kind != b->kind) return false;
    switch (a->kind) {
    case TY_CHAR: case TY_SHORT: case TY_INT: case TY_LONG: case TY_BOOL: return a->is_unsigned == b->is_unsigned;
    case TY_PTR: return same_type(a->base, b->base);
    case TY_ARRAY: return a->array_len == b->array_len && same_type(a->base, b->base);
    case TY_FUNC: return same_type(a->base, b->base);
    default: return a == b || a->kind == TY_VOID;
    }
}
