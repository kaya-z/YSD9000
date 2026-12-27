/* ============================================================
 * YSD9000_poc  src/cc/parse.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-09  Adjacent string literals in array initializers.
 * ============================================================ */
/* ysd-cc front end, part 2: recursive-descent parser producing a typed AST.
 * int=16, long=32, pointer=16.  No floating point, no bit-fields, no long long. */
#include "cc.h"

void types_init(void);
type_t *common_type(type_t *a, type_t *b);

/* ----------------------------------------------------------------- scopes */
typedef struct var_scope {
    struct var_scope *next;
    char *name;
    obj_t *var;
    type_t *type_def;
    type_t *enum_ty;
    int enum_val;
} var_scope_t;
typedef struct tag_scope { struct tag_scope *next; char *name; type_t *ty; } tag_scope_t;
typedef struct scope { struct scope *next; var_scope_t *vars; tag_scope_t *tags; } scope_t;

static scope_t *scope;
static obj_t *current_fn;
static obj_t *globals_head;
static obj_t **globals_tail = &globals_head;
static node_t *gotos, *labels;
static node_t *current_switch;
static int brk_label_cur, cont_label_cur;
static int label_counter;
static int static_counter;
void (*on_function)(obj_t *fn);
void (*on_global)(obj_t *var);
void (*on_toplevel_asm)(const char *text);
int opt_verbose;
char *cur_fn_name;

int new_label_id(void) { return ++label_counter; }

typedef struct { bool is_typedef, is_static, is_extern, is_inline; bool interrupt, naked; char *section; } var_attr_t;

static node_t *assign_expr(token_t **rest, token_t *tok);
static node_t *expr(token_t **rest, token_t *tok);
static node_t *conditional(token_t **rest, token_t *tok);
static node_t *cast_expr(token_t **rest, token_t *tok);
static node_t *unary(token_t **rest, token_t *tok);
static node_t *stmt(token_t **rest, token_t *tok);
static node_t *compound_stmt(token_t **rest, token_t *tok);
static type_t *declspec(token_t **rest, token_t *tok, var_attr_t *attr);
static type_t *declarator(token_t **rest, token_t *tok, type_t *ty);
static type_t *abstract_declarator(token_t **rest, token_t *tok, type_t *ty);
static type_t *typename_(token_t **rest, token_t *tok);
static node_t *new_add(node_t *l, node_t *r, token_t *tok);
static node_t *new_sub(node_t *l, node_t *r, token_t *tok);
static int64_t eval2(node_t *n, char **label);

static token_t *decl_name;              /* name found by the last declarator() */

static void enter_scope(void) { scope_t *s = xcalloc(1, sizeof *s); s->next = scope; scope = s; }
static void leave_scope(void) { scope = scope->next; }

static bool equal(token_t *t, const char *s) { return (t->kind == TK_PUNCT || t->kind == TK_IDENT) && !strcmp(t->str, s); }
static token_t *skip(token_t *t, const char *s)
{
    if (!equal(t, s)) error_at(t, "expected '%s'", s);
    return t->next;
}
static bool consume(token_t **rest, token_t *t, const char *s)
{
    if (equal(t, s)) { *rest = t->next; return true; }
    *rest = t;
    return false;
}
static char *get_ident(token_t *t)
{
    if (t->kind != TK_IDENT) error_at(t, "expected an identifier");
    return t->str;
}

static var_scope_t *push_scope(const char *name)
{
    var_scope_t *s = xcalloc(1, sizeof *s);
    s->name = xstrdup(name); s->next = scope->vars; scope->vars = s;
    return s;
}
static var_scope_t *find_var_scope(const char *name)
{
    for (scope_t *sc = scope; sc; sc = sc->next)
        for (var_scope_t *v = sc->vars; v; v = v->next) if (!strcmp(v->name, name)) return v;
    return NULL;
}
static type_t *find_tag(token_t *t)
{
    for (scope_t *sc = scope; sc; sc = sc->next)
        for (tag_scope_t *g = sc->tags; g; g = g->next) if (!strcmp(g->name, t->str)) return g->ty;
    return NULL;
}
static void push_tag(token_t *t, type_t *ty)
{
    tag_scope_t *g = xcalloc(1, sizeof *g);
    g->name = xstrdup(t->str); g->ty = ty; g->next = scope->tags; scope->tags = g;
}
static type_t *find_typedef(token_t *t)
{
    if (t->kind != TK_IDENT) return NULL;
    var_scope_t *v = find_var_scope(t->str);
    return v ? v->type_def : NULL;
}
static bool is_typename(token_t *t)
{
    static const char *kw[] = { "void", "_Bool", "char", "short", "int", "long", "struct", "union", "typedef", "enum", "static",
        "extern", "signed", "unsigned", "const", "volatile", "inline", "register", "auto", "__inline__", "__inline",
        "__attribute__", "restrict", "__restrict", NULL };
    if (t->kind == TK_IDENT) {
        for (int i = 0; kw[i]; i++) if (!strcmp(t->str, kw[i])) return true;
        return find_typedef(t) != NULL;
    }
    return false;
}

/* ----------------------------------------------------------------- objects */
static char *mangle(const char *name) { return xsprintf("_%s", name); }

static obj_t *new_var(const char *name, type_t *ty)
{
    obj_t *v = xcalloc(1, sizeof *v);
    v->name = xstrdup(name); v->ty = ty; v->vreg = v->vreg2 = -1; v->slot = -1;
    push_scope(name)->var = v;
    return v;
}
static obj_t *new_lvar(const char *name, type_t *ty)
{
    obj_t *v = new_var(name, ty);
    v->is_local = true;
    v->next = current_fn->locals; current_fn->locals = v;
    return v;
}
static obj_t *new_gvar(const char *name, type_t *ty)
{
    obj_t *v = new_var(name, ty);
    v->asmname = mangle(name);
    *globals_tail = v; globals_tail = &v->next;
    return v;
}
static obj_t *new_anon_gvar(type_t *ty, const char *hint)
{
    obj_t *v = xcalloc(1, sizeof *v);
    v->name = xstrdup(hint); v->ty = ty; v->is_static = true; v->is_definition = true; v->vreg = v->vreg2 = -1; v->slot = -1;
    v->asmname = xsprintf(".LS%d", ++static_counter);
    *globals_tail = v; globals_tail = &v->next;
    return v;
}

/* string literals */
strlit_t *strlits;
char *intern_string(const char *data, int len)
{
    for (strlit_t *s = strlits; s; s = s->next) if (s->len == len && !memcmp(s->data, data, len)) return s->label;
    strlit_t *s = xcalloc(1, sizeof *s);
    s->label = xsprintf(".LC%d", ++static_counter);
    s->data = xmalloc(len); memcpy(s->data, data, len); s->len = len;
    s->next = strlits; strlits = s;
    return s->label;
}

/* ------------------------------------------------------------------- nodes */
static node_t *new_node(int kind, token_t *tok)
{
    node_t *n = xcalloc(1, sizeof *n);
    n->kind = kind;
    n->line = tok ? tok->line : 0;
    return n;
}
static node_t *new_num(int64_t v, token_t *tok)
{
    node_t *n = new_node(ND_NUM, tok);
    n->val = v; n->ty = ty_int;
    return n;
}
static node_t *new_long_num(int64_t v, token_t *tok)
{
    node_t *n = new_node(ND_NUM, tok);
    n->val = v; n->ty = ty_long;
    return n;
}
static node_t *new_var_node(obj_t *v, token_t *tok)
{
    node_t *n = new_node(ND_VAR, tok);
    n->var = v; n->ty = v->ty;
    return n;
}
static node_t *new_cast(node_t *e, type_t *ty)
{
    node_t *n = new_node(ND_CAST, NULL);
    n->lhs = e; n->ty = ty; n->line = e->line;
    return n;
}

static type_t *promote(type_t *t)
{
    if (t->kind == TY_BOOL || t->kind == TY_CHAR || t->kind == TY_ENUM) return ty_int;
    if (t->kind == TY_SHORT) return t->is_unsigned ? ty_uint : ty_int;
    if (t->kind == TY_INT) return t->is_unsigned ? ty_uint : ty_int;
    return t;
}
type_t *common_type(type_t *a, type_t *b)
{
    if (a->base && is_ptrlike(a)) return pointer_to(a->base);
    if (b->base && is_ptrlike(b)) return pointer_to(b->base);
    if (a->kind == TY_FUNC) return pointer_to(a);
    if (b->kind == TY_FUNC) return pointer_to(b);
    a = promote(a); b = promote(b);
    if (a->size == 4 || b->size == 4) {
        bool u = (a->size == 4 && a->is_unsigned) || (b->size == 4 && b->is_unsigned);
        return u ? ty_ulong : ty_long;
    }
    return (a->is_unsigned || b->is_unsigned) ? ty_uint : ty_int;
}
type_t *promote_type(type_t *t) { return promote(t); }
static void usual_arith(node_t **l, node_t **r)
{
    type_t *t = common_type((*l)->ty, (*r)->ty);
    *l = new_cast(*l, t); *r = new_cast(*r, t);
}
static bool is_const_node(node_t *n) { return n->kind == ND_NUM; }

static node_t *new_binary(int kind, node_t *l, node_t *r, token_t *tok)
{
    node_t *n = new_node(kind, tok);
    n->lhs = l; n->rhs = r;
    return n;
}
static void check_arith(node_t *n, token_t *tok)
{
    if (!is_integer(n->ty)) error_at(tok, "arithmetic operand expected");
}
static node_t *arith_binary(int kind, node_t *l, node_t *r, token_t *tok)
{
    check_arith(l, tok); check_arith(r, tok);
    usual_arith(&l, &r);
    node_t *n = new_binary(kind, l, r, tok);
    n->ty = l->ty;
    return n;
}
static node_t *cmp_binary(int kind, node_t *l, node_t *r, token_t *tok)
{
    if (is_ptrlike(l->ty) || is_ptrlike(r->ty) || l->ty->kind == TY_FUNC || r->ty->kind == TY_FUNC) {
        type_t *p = pointer_to(ty_void);
        l = new_cast(l, p); r = new_cast(r, p);
    } else usual_arith(&l, &r);
    node_t *n = new_binary(kind, l, r, tok);
    n->ty = ty_int;
    return n;
}

static node_t *new_add(node_t *l, node_t *r, token_t *tok)
{
    if (is_integer(l->ty) && is_integer(r->ty)) return arith_binary(ND_ADD, l, r, tok);
    if (l->ty->base && r->ty->base) error_at(tok, "invalid operands to '+'");
    if (!l->ty->base && r->ty->base) { node_t *t = l; l = r; r = t; }
    if (!is_ptrlike(l->ty) || !is_integer(r->ty)) error_at(tok, "invalid operands to '+'");
    if (l->ty->base->size == 0 && l->ty->base->kind != TY_VOID) error_at(tok, "arithmetic on pointer to incomplete type");
    int sz = l->ty->base->kind == TY_VOID || l->ty->base->kind == TY_FUNC ? 1 : l->ty->base->size;
    r = new_cast(r, ty_int);
    if (sz != 1) { node_t *m = new_binary(ND_MUL, r, new_num(sz, tok), tok); m->ty = ty_int; r = m; }
    node_t *n = new_binary(ND_ADD, l, r, tok);
    n->ty = pointer_to(l->ty->base);
    return n;
}
static node_t *new_sub(node_t *l, node_t *r, token_t *tok)
{
    if (is_integer(l->ty) && is_integer(r->ty)) return arith_binary(ND_SUB, l, r, tok);
    if (is_ptrlike(l->ty) && is_integer(r->ty)) {
        int sz = l->ty->base->kind == TY_VOID ? 1 : l->ty->base->size;
        r = new_cast(r, ty_int);
        if (sz != 1) { node_t *m = new_binary(ND_MUL, r, new_num(sz, tok), tok); m->ty = ty_int; r = m; }
        node_t *n = new_binary(ND_SUB, l, r, tok);
        n->ty = pointer_to(l->ty->base);
        return n;
    }
    if (is_ptrlike(l->ty) && is_ptrlike(r->ty)) {
        int sz = l->ty->base->kind == TY_VOID ? 1 : l->ty->base->size;
        node_t *n = new_binary(ND_SUB, new_cast(l, ty_int), new_cast(r, ty_int), tok);
        n->ty = ty_int;
        if (sz != 1) { node_t *d = new_binary(ND_DIV, n, new_num(sz, tok), tok); d->ty = ty_int; return d; }
        return n;
    }
    error_at(tok, "invalid operands to '-'");
}

/* mark addr-taken variables */
static void mark_addr_taken(node_t *n)
{
    for (;;) {
        if (n->kind == ND_VAR) { n->var->addr_taken = true; return; }
        if (n->kind == ND_MEMBER) { n = n->lhs; continue; }
        return;
    }
}

/* ----------------------------------------------------------- declarations */
static void skip_attribute(token_t **rest, token_t *tok, var_attr_t *attr)
{
    while (equal(tok, "__attribute__") || equal(tok, "__attribute")) {
        tok = skip(tok->next, "(");
        tok = skip(tok, "(");
        while (!equal(tok, ")")) {
            if (tok->kind != TK_IDENT) error_at(tok, "expected attribute name");
            char *nm = tok->str;
            tok = tok->next;
            char *sect = NULL;
            if (equal(tok, "(")) {
                int depth = 0;
                do {
                    if (equal(tok, "(")) depth++;
                    else if (equal(tok, ")")) depth--;
                    else if (tok->kind == TK_STR) sect = tok->str;
                    tok = tok->next;
                } while (depth > 0);
            }
            if (attr) {
                if (!strcmp(nm, "interrupt") || !strcmp(nm, "__interrupt__")) attr->interrupt = true;
                else if (!strcmp(nm, "naked") || !strcmp(nm, "__naked__")) attr->naked = true;
                else if ((!strcmp(nm, "section") || !strcmp(nm, "__section__")) && sect) attr->section = sect;
            }
            if (!equal(tok, ")")) tok = skip(tok, ",");
        }
        tok = skip(tok, ")");
        tok = skip(tok, ")");
    }
    *rest = tok;
}

static void bump_const(type_t **ty, bool c, bool v)
{
    if (!v) return;
    type_t *t = copy_type(*ty);
    t->is_volatile = true;
    *ty = t;
}

static type_t *struct_decl(token_t **rest, token_t *tok);
static type_t *union_decl(token_t **rest, token_t *tok);
static type_t *enum_specifier(token_t **rest, token_t *tok);

static type_t *declspec(token_t **rest, token_t *tok, var_attr_t *attr)
{
    enum { VOID = 1 << 0, BOOL = 1 << 2, CHAR = 1 << 4, SHORT = 1 << 6, INT = 1 << 8, LONG = 1 << 10, OTHER = 1 << 14,
           SIGNED = 1 << 15, UNSIGNED = 1 << 16 };
    type_t *ty = ty_int;
    int counter = 0;
    bool is_volatile = false;
    while (is_typename(tok)) {
        if (equal(tok, "typedef") || equal(tok, "static") || equal(tok, "extern") || equal(tok, "inline") ||
            equal(tok, "__inline__") || equal(tok, "__inline")) {
            if (!attr) error_at(tok, "storage class specifier is not allowed in this context");
            if (equal(tok, "typedef")) attr->is_typedef = true;
            else if (equal(tok, "static")) attr->is_static = true;
            else if (equal(tok, "extern")) attr->is_extern = true;
            else attr->is_inline = true;
            tok = tok->next;
            continue;
        }
        if (equal(tok, "const") || equal(tok, "register") || equal(tok, "auto") || equal(tok, "restrict") || equal(tok, "__restrict")) { tok = tok->next; continue; }
        if (equal(tok, "volatile")) { is_volatile = true; tok = tok->next; continue; }
        if (equal(tok, "__attribute__") || equal(tok, "__attribute")) { skip_attribute(&tok, tok, attr); continue; }
        type_t *ty2 = find_typedef(tok);
        if (equal(tok, "struct") || equal(tok, "union") || equal(tok, "enum") || ty2) {
            if (counter) break;
            if (equal(tok, "struct")) ty = struct_decl(&tok, tok->next);
            else if (equal(tok, "union")) ty = union_decl(&tok, tok->next);
            else if (equal(tok, "enum")) ty = enum_specifier(&tok, tok->next);
            else { ty = ty2; tok = tok->next; }
            counter += OTHER;
            continue;
        }
        if (equal(tok, "void")) counter += VOID;
        else if (equal(tok, "_Bool")) counter += BOOL;
        else if (equal(tok, "char")) counter += CHAR;
        else if (equal(tok, "short")) counter += SHORT;
        else if (equal(tok, "int")) counter += INT;
        else if (equal(tok, "long")) counter += LONG;
        else if (equal(tok, "signed")) counter |= SIGNED;
        else if (equal(tok, "unsigned")) counter |= UNSIGNED;
        else error_at(tok, "invalid type");
        switch (counter) {
        case VOID: ty = ty_void; break;
        case BOOL: ty = ty_uchar; break;
        case CHAR: case SIGNED + CHAR: ty = ty_char; break;
        case UNSIGNED + CHAR: ty = ty_uchar; break;
        case SHORT: case SHORT + INT: case SIGNED + SHORT: case SIGNED + SHORT + INT: ty = ty_short; break;
        case UNSIGNED + SHORT: case UNSIGNED + SHORT + INT: ty = ty_ushort; break;
        case INT: case SIGNED: case SIGNED + INT: ty = ty_int; break;
        case UNSIGNED: case UNSIGNED + INT: ty = ty_uint; break;
        case LONG: case LONG + INT: case SIGNED + LONG: case SIGNED + LONG + INT: ty = ty_long; break;
        case UNSIGNED + LONG: case UNSIGNED + LONG + INT: ty = ty_ulong; break;
        case LONG + LONG: case LONG + LONG + INT: case SIGNED + LONG + LONG: case UNSIGNED + LONG + LONG:
        case UNSIGNED + LONG + LONG + INT:
            error_at(tok, "'long long' (64-bit integers) is not supported on YSD9000_poc");
        default: error_at(tok, "invalid type");
        }
        tok = tok->next;
    }
    if (is_volatile) bump_const(&ty, false, true);
    *rest = tok;
    return ty;
}

static type_t *func_params(token_t **rest, token_t *tok, type_t *ty)
{
    if (equal(tok, "void") && equal(tok->next, ")")) { ty = func_type(ty); ty->has_proto = true; *rest = tok->next->next; return ty; }
    type_t head = {0}, *cur = &head;
    bool is_variadic = false;
    while (!equal(tok, ")")) {
        if (cur != &head) tok = skip(tok, ",");
        if (equal(tok, "...")) { is_variadic = true; tok = tok->next; break; }
        type_t *ty2 = declspec(&tok, tok, NULL);
        ty2 = declarator(&tok, tok, ty2);
        token_t *name = decl_name;
        if (ty2->kind == TY_ARRAY) { ty2 = pointer_to(ty2->base); }
        else if (ty2->kind == TY_FUNC) ty2 = pointer_to(ty2);
        ty2 = copy_type(ty2);
        ty2->name_tok = name;
        cur = cur->next_param = ty2;
    }
    if (cur == &head) is_variadic = false;
    ty = func_type(ty);
    ty->params = head.next_param;
    ty->is_variadic = is_variadic;
    ty->has_proto = head.next_param != NULL || is_variadic;
    *rest = tok->next;
    return ty;
}

static int const_expr_int(token_t **rest, token_t *tok);
type_t *type_suffix(token_t **rest, token_t *tok, type_t *ty);

static type_t *array_dimensions(token_t **rest, token_t *tok, type_t *ty)
{
    while (equal(tok, "static") || equal(tok, "restrict")) tok = tok->next;
    if (equal(tok, "]")) {
        ty = type_suffix(rest, tok->next, ty);
        return array_of(ty, -1);
    }
    int sz = const_expr_int(&tok, tok);
    tok = skip(tok, "]");
    ty = type_suffix(rest, tok, ty);
    return array_of(ty, sz);
}
type_t *type_suffix(token_t **rest, token_t *tok, type_t *ty);
type_t *type_suffix(token_t **rest, token_t *tok, type_t *ty)
{
    if (equal(tok, "(")) return func_params(rest, tok->next, ty);
    if (equal(tok, "[")) return array_dimensions(rest, tok->next, ty);
    *rest = tok;
    return ty;
}

static type_t *pointers(token_t **rest, token_t *tok, type_t *ty)
{
    while (consume(&tok, tok, "*")) {
        ty = pointer_to(ty);
        while (equal(tok, "const") || equal(tok, "volatile") || equal(tok, "restrict") || equal(tok, "__restrict")) tok = tok->next;
    }
    *rest = tok;
    return ty;
}

static type_t *declarator(token_t **rest, token_t *tok, type_t *ty)
{
    ty = pointers(&tok, tok, ty);
    if (equal(tok, "(")) {
        token_t *start = tok;
        type_t dummy = {0};
        declarator(&tok, start->next, &dummy);
        tok = skip(tok, ")");
        ty = type_suffix(rest, tok, ty);
        token_t *after = *rest;
        type_t *ty2 = declarator(&tok, start->next, ty);
        (void)after;
        return ty2;
    }
    token_t *name = NULL;
    token_t *name_pos = tok;
    if (tok->kind == TK_IDENT) { name = tok; tok = tok->next; }
    ty = type_suffix(rest, tok, ty);
    decl_name = name;
    (void)name_pos;
    return ty;
}

static type_t *abstract_declarator(token_t **rest, token_t *tok, type_t *ty)
{
    ty = pointers(&tok, tok, ty);
    if (equal(tok, "(") && !(is_typename(tok->next) || equal(tok->next, ")"))) {
        token_t *start = tok;
        type_t dummy = {0};
        abstract_declarator(&tok, start->next, &dummy);
        tok = skip(tok, ")");
        ty = type_suffix(rest, tok, ty);
        return abstract_declarator(&tok, start->next, ty);
    }
    return type_suffix(rest, tok, ty);
}

static type_t *typename_(token_t **rest, token_t *tok)
{
    type_t *ty = declspec(&tok, tok, NULL);
    return abstract_declarator(rest, tok, ty);
}

/* struct / union / enum */
static void struct_members(token_t **rest, token_t *tok, type_t *ty)
{
    member_t head = {0}, *cur = &head;
    while (!equal(tok, "}")) {
        type_t *basety = declspec(&tok, tok, NULL);
        bool first = true;
        while (!consume(&tok, tok, ";")) {
            if (!first) tok = skip(tok, ",");
            first = false;
            member_t *m = xcalloc(1, sizeof *m);
            m->ty = declarator(&tok, tok, basety);
            if (!decl_name) error_at(tok, "member name expected");
            m->name = decl_name->str;
            if (equal(tok, ":")) error_at(tok, "bit-fields are not supported");
            cur = cur->next = m;
        }
    }
    *rest = tok->next;
    ty->members = head.next;
}

static type_t *struct_union_decl(token_t **rest, token_t *tok, int kind)
{
    var_attr_t attr = {0};
    skip_attribute(&tok, tok, &attr);
    token_t *tag = NULL;
    if (tok->kind == TK_IDENT) { tag = tok; tok = tok->next; }
    if (tag && !equal(tok, "{")) {
        *rest = tok;
        type_t *ty = find_tag(tag);
        if (ty) return ty;
        ty = new_type(kind, -1, 1);
        ty->complete = false;
        ty->size = 0;
        push_tag(tag, ty);
        return ty;
    }
    tok = skip(tok, "{");
    type_t *ty = new_type(kind, 0, 1);
    struct_members(&tok, tok, ty);
    skip_attribute(&tok, tok, &attr);
    *rest = tok;
    int off = 0, al = 1, maxsz = 0;
    for (member_t *m = ty->members; m; m = m->next) {
        if (m->ty->size == 0 && m->ty->kind != TY_ARRAY && !m->ty->complete) error_at(tok, "member '%s' has incomplete type", m->name);
        int a = m->ty->align ? m->ty->align : 1;
        if (kind == TY_STRUCT) {
            off = (off + a - 1) / a * a;
            m->offset = off;
            off += m->ty->size;
        } else { m->offset = 0; if (m->ty->size > maxsz) maxsz = m->ty->size; }
        if (a > al) al = a;
    }
    int size = kind == TY_STRUCT ? off : maxsz;
    ty->size = (size + al - 1) / al * al;
    ty->align = al;
    ty->complete = true;
    if (tag) {
        for (tag_scope_t *g = scope->tags; g; g = g->next)
            if (!strcmp(g->name, tag->str)) { type_t *old = g->ty; *old = *ty; return old; }
        push_tag(tag, ty);
    }
    return ty;
}
static type_t *struct_decl(token_t **rest, token_t *tok) { return struct_union_decl(rest, tok, TY_STRUCT); }
static type_t *union_decl(token_t **rest, token_t *tok) { return struct_union_decl(rest, tok, TY_UNION); }

static type_t *enum_specifier(token_t **rest, token_t *tok)
{
    type_t *ty = new_type(TY_ENUM, 2, 2);
    token_t *tag = NULL;
    if (tok->kind == TK_IDENT) { tag = tok; tok = tok->next; }
    if (tag && !equal(tok, "{")) {
        type_t *t = find_tag(tag);
        if (!t) error_at(tag, "unknown enum type");
        if (t->kind != TY_ENUM) error_at(tag, "not an enum tag");
        *rest = tok;
        return t;
    }
    tok = skip(tok, "{");
    int i = 0, val = 0;
    while (!equal(tok, "}")) {
        if (i++ > 0) tok = skip(tok, ",");
        if (equal(tok, "}")) break;
        char *name = get_ident(tok);
        tok = tok->next;
        if (equal(tok, "=")) val = const_expr_int(&tok, tok->next);
        var_scope_t *sc = push_scope(name);
        sc->enum_ty = ty; sc->enum_val = val++;
    }
    *rest = tok->next;
    if (tag) push_tag(tag, ty);
    return ty;
}

/* ------------------------------------------------------------ initializers */
typedef struct initializer {
    struct initializer *next;
    type_t *ty;
    token_t *tok;
    bool is_flexible;
    node_t *expr;
    struct initializer **children;
} initializer_t;

static initializer_t *new_initializer(type_t *ty, bool is_flexible)
{
    initializer_t *init = xcalloc(1, sizeof *init);
    init->ty = ty;
    if (ty->kind == TY_ARRAY) {
        if (is_flexible && ty->array_len < 0) { init->is_flexible = true; return init; }
        init->children = xcalloc(ty->array_len > 0 ? ty->array_len : 1, sizeof(initializer_t *));
        for (int i = 0; i < ty->array_len; i++) init->children[i] = new_initializer(ty->base, false);
        return init;
    }
    if (ty->kind == TY_STRUCT || ty->kind == TY_UNION) {
        int len = 0;
        for (member_t *m = ty->members; m; m = m->next) len++;
        init->children = xcalloc(len + 1, sizeof(initializer_t *));
        int i = 0;
        for (member_t *m = ty->members; m; m = m->next) init->children[i++] = new_initializer(m->ty, false);
        return init;
    }
    return init;
}

static bool is_end(token_t *t) { return equal(t, "}") || (equal(t, ",") && equal(t->next, "}")); }
static bool consume_end(token_t **rest, token_t *t)
{
    if (equal(t, "}")) { *rest = t->next; return true; }
    if (equal(t, ",") && equal(t->next, "}")) { *rest = t->next->next; return true; }
    return false;
}
static void initializer2(token_t **rest, token_t *tok, initializer_t *init);

static void skip_excess(token_t **rest, token_t *tok)
{
    if (equal(tok, "{")) {
        tok = tok->next;
        int depth = 1;
        while (depth) { if (equal(tok, "{")) depth++; else if (equal(tok, "}")) depth--; tok = tok->next; }
        *rest = tok; return;
    }
    assign_expr(&tok, tok);
    *rest = tok;
}

static void string_initializer(token_t **rest, token_t *tok, initializer_t *init)
{
    if (tok->next && tok->next->kind == TK_STR) {              /* adjacent string literals are one literal */
        buf_t b = {0};
        token_t *t = tok;
        while (t->kind == TK_STR) { buf_put(&b, t->str, t->len - 1); t = t->next; }
        buf_put8(&b, 0);
        token_t *m = xcalloc(1, sizeof *m);
        *m = *tok;
        m->str = (char *)b.p; m->len = b.len; m->next = t;
        tok = m;
    }
    if (init->is_flexible) {
        init->ty = array_of(init->ty->base, tok->len);
        init->children = xcalloc(tok->len, sizeof(initializer_t *));
        for (int i = 0; i < tok->len; i++) init->children[i] = new_initializer(init->ty->base, false);
    }
    int len = init->ty->array_len < tok->len ? init->ty->array_len : tok->len;
    for (int i = 0; i < len; i++) {
        node_t *n = new_num((signed char)tok->str[i], tok);
        init->children[i]->expr = n;
    }
    *rest = tok->next;
}
static int count_array_init_elements(token_t *tok, type_t *ty)
{
    initializer_t *dummy = new_initializer(ty->base, true);
    int i = 0, max = 0;
    while (!consume_end(&tok, tok)) {
        if (i > 0) tok = skip(tok, ",");
        i++;
        if (i > max) max = i;
        initializer2(&tok, tok, dummy);
    }
    return max;
}
static void array_initializer1(token_t **rest, token_t *tok, initializer_t *init)
{
    tok = skip(tok, "{");
    if (init->is_flexible) {
        int len = count_array_init_elements(tok, init->ty);
        *init = *new_initializer(array_of(init->ty->base, len), false);
    }
    for (int i = 0; !consume_end(rest, tok); i++) {
        if (i > 0) tok = skip(tok, ",");
        if (i < init->ty->array_len) initializer2(&tok, tok, init->children[i]);
        else skip_excess(&tok, tok);
    }
}
static void array_initializer2(token_t **rest, token_t *tok, initializer_t *init)
{
    if (init->is_flexible) {
        int len = count_array_init_elements(tok, init->ty);
        *init = *new_initializer(array_of(init->ty->base, len), false);
    }
    for (int i = 0; i < init->ty->array_len && !is_end(tok); i++) {
        if (i > 0) tok = skip(tok, ",");
        initializer2(&tok, tok, init->children[i]);
    }
    *rest = tok;
}
static void struct_initializer1(token_t **rest, token_t *tok, initializer_t *init)
{
    tok = skip(tok, "{");
    int idx = 0;
    member_t *mem = init->ty->members;
    while (!consume_end(rest, tok)) {
        if (idx > 0) tok = skip(tok, ",");
        if (mem) { initializer2(&tok, tok, init->children[idx]); mem = mem->next; idx++; }
        else skip_excess(&tok, tok);
    }
}
static void struct_initializer2(token_t **rest, token_t *tok, initializer_t *init)
{
    int idx = 0;
    for (member_t *mem = init->ty->members; mem && !is_end(tok); mem = mem->next, idx++) {
        token_t *start = tok;
        if (idx > 0) tok = skip(tok, ",");
        (void)start;
        initializer2(&tok, tok, init->children[idx]);
    }
    *rest = tok;
}
static void union_initializer(token_t **rest, token_t *tok, initializer_t *init)
{
    if (equal(tok, "{")) {
        initializer2(&tok, tok->next, init->children[0]);
        consume(&tok, tok, ",");
        *rest = skip(tok, "}");
    } else initializer2(rest, tok, init->children[0]);
}

static void initializer2(token_t **rest, token_t *tok, initializer_t *init)
{
    if (init->ty->kind == TY_ARRAY && init->ty->base->kind == TY_CHAR && tok->kind == TK_STR) { string_initializer(rest, tok, init); return; }
    if (init->ty->kind == TY_ARRAY && init->ty->base->kind == TY_CHAR && equal(tok, "{") && tok->next && tok->next->kind == TK_STR) {
        token_t *t = tok->next;                                /* char s[] = { "text" };  (the braces around a string literal, C11 6.7.9p14) */
        while (t->kind == TK_STR) t = t->next;
        if (equal(t, "}") || (equal(t, ",") && equal(t->next, "}"))) {
            token_t *after;
            string_initializer(&after, tok->next, init);
            if (equal(after, ",")) after = after->next;
            *rest = skip(after, "}");
            return;
        }
    }
    if (init->ty->kind == TY_ARRAY) {
        if (equal(tok, "{")) array_initializer1(rest, tok, init); else array_initializer2(rest, tok, init);
        return;
    }
    if (init->ty->kind == TY_STRUCT) {
        if (equal(tok, "{")) { struct_initializer1(rest, tok, init); return; }
        node_t *e = assign_expr(rest, tok);
        if (e->ty->kind == TY_STRUCT && e->ty->members == init->ty->members) { init->expr = e; return; }
        struct_initializer2(rest, tok, init);
        return;
    }
    if (init->ty->kind == TY_UNION) { union_initializer(rest, tok, init); return; }
    if (equal(tok, "{")) { initializer2(&tok, tok->next, init); *rest = skip(tok, "}"); return; }
    init->expr = assign_expr(rest, tok);
}

static initializer_t *initializer(token_t **rest, token_t *tok, type_t *ty, type_t **new_ty)
{
    initializer_t *init = new_initializer(ty, true);
    initializer2(rest, tok, init);
    *new_ty = init->ty;
    return init;
}

/* local variable initialisation -> assignment expression chain */
static node_t *init_lvalue(obj_t *var, int offset, type_t *ty, token_t *tok)
{
    if (offset == 0 && ty == var->ty && is_scalar(ty)) return new_var_node(var, tok);   /* stays register-resident */
    node_t *addr = new_node(ND_ADDR, tok);
    addr->lhs = new_var_node(var, tok);
    addr->ty = pointer_to(ty_char);
    var->addr_taken = true;
    node_t *n = new_node(ND_DEREF, tok);
    if (offset) {
        node_t *a = new_binary(ND_ADD, addr, new_num(offset, tok), tok);
        a->ty = addr->ty;
        n->lhs = a;
    } else n->lhs = addr;
    n->ty = ty;
    return n;
}
static node_t *create_lvar_init(initializer_t *init, type_t *ty, obj_t *var, int offset, token_t *tok)
{
    if (ty->kind == TY_ARRAY) {
        node_t *n = new_node(ND_NOP, tok);
        for (int i = 0; i < ty->array_len; i++) {
            node_t *rhs = create_lvar_init(init->children[i], ty->base, var, offset + i * ty->base->size, tok);
            node_t *c = new_binary(ND_COMMA, n, rhs, tok);
            c->ty = ty_void;
            n = c;
        }
        return n;
    }
    if (ty->kind == TY_STRUCT && !init->expr) {
        node_t *n = new_node(ND_NOP, tok);
        int i = 0;
        for (member_t *m = ty->members; m; m = m->next, i++) {
            node_t *rhs = create_lvar_init(init->children[i], m->ty, var, offset + m->offset, tok);
            node_t *c = new_binary(ND_COMMA, n, rhs, tok);
            c->ty = ty_void;
            n = c;
        }
        return n;
    }
    if (ty->kind == TY_UNION && !init->expr) return create_lvar_init(init->children[0], ty->members->ty, var, offset, tok);
    if (!init->expr) return new_node(ND_NOP, tok);
    node_t *lhs = init_lvalue(var, offset, ty, tok);
    node_t *as = new_node(ND_ASSIGN, tok);
    as->lhs = lhs;
    as->rhs = (ty->kind == TY_STRUCT) ? init->expr : new_cast(init->expr, ty);
    as->ty = ty;
    return as;
}
static node_t *lvar_initializer(token_t **rest, token_t *tok, obj_t *var)
{
    initializer_t *init = initializer(rest, tok, var->ty, &var->ty);
    if (is_scalar(var->ty)) return create_lvar_init(init, var->ty, var, 0, tok);
    node_t *lhs = new_node(ND_MEMZERO, tok);
    lhs->var = var;
    node_t *rhs = create_lvar_init(init, var->ty, var, 0, tok);
    node_t *c = new_binary(ND_COMMA, lhs, rhs, tok);
    c->ty = ty_void;
    return c;
}

/* global initialisation */
static void gadd(obj_t *var, int offset, int size, int64_t val, char *sym, int64_t soff, char *bytes)
{
    init_item_t *it = xcalloc(1, sizeof *it);
    it->offset = offset; it->size = size; it->val = val; it->sym = sym; it->sym_off = soff; it->bytes = bytes;
    init_item_t **p = &var->init;
    while (*p) p = &(*p)->next;
    *p = it;
}
static void write_gvar_data(obj_t *var, initializer_t *init, type_t *ty, int offset)
{
    if (ty->kind == TY_ARRAY) {
        for (int i = 0; i < ty->array_len; i++) write_gvar_data(var, init->children[i], ty->base, offset + i * ty->base->size);
        return;
    }
    if (ty->kind == TY_STRUCT) {
        int i = 0;
        for (member_t *m = ty->members; m; m = m->next, i++) write_gvar_data(var, init->children[i], m->ty, offset + m->offset);
        return;
    }
    if (ty->kind == TY_UNION) { write_gvar_data(var, init->children[0], ty->members->ty, offset); return; }
    if (!init->expr) return;
    char *label = NULL;
    int64_t v = eval2(init->expr, &label);
    if (!label) {
        if (ty->size == 4) { gadd(var, offset, 2, v & 0xFFFF, NULL, 0, NULL); gadd(var, offset + 2, 2, (v >> 16) & 0xFFFF, NULL, 0, NULL); }
        else gadd(var, offset, ty->size, v, NULL, 0, NULL);
        return;
    }
    if (ty->size != 2) error_at(NULL, "invalid initializer: address does not fit in a %d-byte object", ty->size);
    gadd(var, offset, 2, 0, label, v, NULL);
}
static void gvar_initializer(token_t **rest, token_t *tok, obj_t *var)
{
    initializer_t *init = initializer(rest, tok, var->ty, &var->ty);
    write_gvar_data(var, init, var->ty, 0);
    var->has_init = true;
}

/* ------------------------------------------------------- constant evaluation */
static int64_t eval_rval(node_t *n, char **label);
static int64_t eval2(node_t *n, char **label)
{
    switch (n->kind) {
    case ND_ADD: {
        int64_t l = eval2(n->lhs, label);
        char *l2 = NULL;
        int64_t r = eval2(n->rhs, &l2);
        if (l2) { if (*label) error_at(NULL, "invalid constant expression"); *label = l2; }
        return l + r;
    }
    case ND_SUB: {
        int64_t l = eval2(n->lhs, label);
        int64_t r = eval2(n->rhs, NULL);
        return l - r;
    }
    case ND_MUL: return eval2(n->lhs, NULL) * eval2(n->rhs, NULL);
    case ND_DIV: { int64_t r = eval2(n->rhs, NULL); if (!r) error_at(NULL, "division by zero in constant expression");
        if (n->ty->is_unsigned) return (int64_t)((uint32_t)eval2(n->lhs, NULL) / (uint32_t)r); return eval2(n->lhs, NULL) / r; }
    case ND_MOD: { int64_t r = eval2(n->rhs, NULL); if (!r) error_at(NULL, "division by zero in constant expression");
        if (n->ty->is_unsigned) return (int64_t)((uint32_t)eval2(n->lhs, NULL) % (uint32_t)r); return eval2(n->lhs, NULL) % r; }
    case ND_AND: return eval2(n->lhs, NULL) & eval2(n->rhs, NULL);
    case ND_OR: return eval2(n->lhs, NULL) | eval2(n->rhs, NULL);
    case ND_XOR: return eval2(n->lhs, NULL) ^ eval2(n->rhs, NULL);
    case ND_SHL: return eval2(n->lhs, NULL) << eval2(n->rhs, NULL);
    case ND_SHR: {
        int64_t l = eval2(n->lhs, NULL), r = eval2(n->rhs, NULL);
        if (n->ty->is_unsigned) return (int64_t)((uint32_t)l >> r);
        return l >> r;
    }
    case ND_EQ: return eval2(n->lhs, NULL) == eval2(n->rhs, NULL);
    case ND_NE: return eval2(n->lhs, NULL) != eval2(n->rhs, NULL);
    case ND_LT: if (n->lhs->ty->is_unsigned) return (uint32_t)eval2(n->lhs, NULL) < (uint32_t)eval2(n->rhs, NULL); return eval2(n->lhs, NULL) < eval2(n->rhs, NULL);
    case ND_LE: if (n->lhs->ty->is_unsigned) return (uint32_t)eval2(n->lhs, NULL) <= (uint32_t)eval2(n->rhs, NULL); return eval2(n->lhs, NULL) <= eval2(n->rhs, NULL);
    case ND_GT: if (n->lhs->ty->is_unsigned) return (uint32_t)eval2(n->lhs, NULL) > (uint32_t)eval2(n->rhs, NULL); return eval2(n->lhs, NULL) > eval2(n->rhs, NULL);
    case ND_GE: if (n->lhs->ty->is_unsigned) return (uint32_t)eval2(n->lhs, NULL) >= (uint32_t)eval2(n->rhs, NULL); return eval2(n->lhs, NULL) >= eval2(n->rhs, NULL);
    case ND_COND: return eval2(n->cond, NULL) ? eval2(n->then, label) : eval2(n->els, label);
    case ND_COMMA: return eval2(n->rhs, label);
    case ND_NOT: return !eval2(n->lhs, NULL);
    case ND_BITNOT: return ~eval2(n->lhs, NULL);
    case ND_NEG: return -eval2(n->lhs, NULL);
    case ND_LOGAND: return eval2(n->lhs, NULL) && eval2(n->rhs, NULL);
    case ND_LOGOR: return eval2(n->lhs, NULL) || eval2(n->rhs, NULL);
    case ND_CAST: {
        int64_t v = eval2(n->lhs, label);
        if (label && *label) return v;       /* pointer-sized cast of an address */
        type_t *t = n->ty;
        if (is_integer(t)) {
            switch (t->size) {
            case 1: return t->is_unsigned ? (uint8_t)v : (int8_t)v;
            case 2: return t->is_unsigned ? (uint16_t)v : (int16_t)v;
            case 4: return t->is_unsigned ? (uint32_t)v : (int32_t)v;
            }
        }
        if (t->kind == TY_PTR) return (uint16_t)v;
        return v;
    }
    case ND_NUM: return n->val;
    case ND_ADDR: return eval_rval(n->lhs, label);
    case ND_MEMBER:
        if (!label) error_at(NULL, "invalid constant expression");
        return eval_rval(n, label);
    case ND_VAR:
        if (!label) error_at(NULL, "not a compile-time constant");
        if (n->var->is_local && !n->var->is_static) error_at(NULL, "initializer element is not constant");
        if (n->ty->kind != TY_ARRAY && n->ty->kind != TY_FUNC) error_at(NULL, "initializer element is not constant");
        *label = n->var->asmname;
        return 0;
    case ND_STR:
        if (!label) error_at(NULL, "string literal in constant expression");
        *label = n->str;
        return 0;
    case ND_DEREF:
        if (n->ty->kind == TY_ARRAY || n->ty->kind == TY_FUNC || n->ty->kind == TY_STRUCT) return eval2(n->lhs, label);
        error_at(NULL, "initializer element is not constant");
    default: break;
    }
    error_at(NULL, "not a compile-time constant");
}
static int64_t eval_rval(node_t *n, char **label)
{
    switch (n->kind) {
    case ND_VAR:
        if (n->var->is_local && !n->var->is_static) error_at(NULL, "address of automatic variable in constant expression");
        *label = n->var->asmname;
        return 0;
    case ND_DEREF: return eval2(n->lhs, label);
    case ND_MEMBER: return eval_rval(n->lhs, label) + n->member->offset;
    case ND_STR: *label = n->str; return 0;
    default: break;
    }
    error_at(NULL, "invalid initializer");
}
int64_t eval_const(node_t *n) { return eval2(n, NULL); }
static int const_expr_int(token_t **rest, token_t *tok)
{
    node_t *n = conditional(rest, tok);
    return (int)eval2(n, NULL);
}

/* -------------------------------------------------------------- expressions */
static node_t *funcall(token_t **rest, token_t *tok, node_t *fn);

static node_t *primary(token_t **rest, token_t *tok)
{
    token_t *start = tok;
    if (equal(tok, "(") && equal(tok->next, "{")) error_at(tok, "statement expressions are not supported");
    if (equal(tok, "(")) {
        node_t *n = expr(&tok, tok->next);
        *rest = skip(tok, ")");
        return n;
    }
    if (equal(tok, "sizeof")) {
        if (equal(tok->next, "(") && is_typename(tok->next->next)) {
            type_t *ty = typename_(&tok, tok->next->next);
            *rest = skip(tok, ")");
            if (!ty->complete && ty->kind != TY_ARRAY) error_at(start, "sizeof applied to incomplete type");
            node_t *n = new_num(ty->size, start);
            n->ty = ty_uint;
            return n;
        }
        node_t *n = unary(rest, tok->next);
        node_t *r = new_num(n->ty->size, start);
        r->ty = ty_uint;
        return r;
    }
    if (equal(tok, "__builtin_offsetof")) {
        tok = skip(tok->next, "(");
        type_t *ty = typename_(&tok, tok);
        tok = skip(tok, ",");
        int off = 0;
        type_t *cur = ty;
        for (;;) {
            char *nm = get_ident(tok);
            tok = tok->next;
            member_t *m;
            for (m = cur->members; m; m = m->next) if (!strcmp(m->name, nm)) break;
            if (!m) error_at(tok, "no member named '%s'", nm);
            off += m->offset;
            cur = m->ty;
            if (equal(tok, ".")) { tok = tok->next; continue; }
            break;
        }
        *rest = skip(tok, ")");
        node_t *n = new_num(off, start);
        n->ty = ty_uint;
        return n;
    }
    if (tok->kind == TK_IDENT) {
        if (!strcmp(tok->str, "__func__") || !strcmp(tok->str, "__FUNCTION__")) {
            const char *f = cur_fn_name ? cur_fn_name : "";
            node_t *n = new_node(ND_STR, tok);
            n->str = intern_string(f, strlen(f) + 1);
            n->ty = array_of(ty_char, strlen(f) + 1);
            *rest = tok->next;
            return n;
        }
        var_scope_t *sc = find_var_scope(tok->str);
        if (sc) {
            *rest = tok->next;
            if (sc->var) return new_var_node(sc->var, tok);
            if (sc->enum_ty) return new_num(sc->enum_val, tok);
            error_at(tok, "'%s' is a type name, not a value", tok->str);
        }
        if (equal(tok->next, "(")) {
            /* implicit declaration: int f() */
            type_t *fty = func_type(ty_int);
            obj_t *f = xcalloc(1, sizeof *f);
            f->name = xstrdup(tok->str); f->asmname = mangle(tok->str); f->ty = fty; f->is_function = true; f->is_extern = true;
            f->vreg = f->vreg2 = -1; f->slot = -1;
            scope_t *save = scope;
            while (scope->next) scope = scope->next;
            push_scope(tok->str)->var = f;
            scope = save;
            *rest = tok->next;
            return new_var_node(f, tok);
        }
        error_at(tok, "undefined identifier '%s'", tok->str);
    }
    if (tok->kind == TK_STR) {
        buf_t b = {0};
        token_t *t = tok;
        while (t->kind == TK_STR) { buf_put(&b, t->str, t->len - 1); t = t->next; }
        buf_put8(&b, 0);
        node_t *n = new_node(ND_STR, tok);
        n->str = intern_string((char *)b.p, b.len);
        n->strlen_ = b.len;
        n->ty = array_of(ty_char, b.len);
        *rest = t;
        return n;
    }
    if (tok->kind == TK_NUM || tok->kind == TK_CHAR) {
        node_t *n;
        if (tok->kind == TK_CHAR) { n = new_num((signed char)tok->val, tok); *rest = tok->next; return n; }
        int64_t v = tok->val;
        bool dec = tok->len == 10;
        bool uns = tok->is_unsigned, lng = tok->is_long;
        type_t *ty;
        if (!lng && !uns) {
            if (v <= 32767) ty = ty_int;
            else if (!dec && v <= 65535) ty = ty_uint;
            else if (v <= 0x7FFFFFFFLL) ty = ty_long;
            else ty = ty_ulong;
        } else if (!lng && uns) ty = v <= 65535 ? ty_uint : ty_ulong;
        else if (lng && !uns) ty = v <= 0x7FFFFFFFLL ? ty_long : ty_ulong;
        else ty = ty_ulong;
        if (v > 0xFFFFFFFFLL) error_at(tok, "integer constant too large for 32 bits");
        n = new_node(ND_NUM, tok);
        n->ty = ty;
        n->val = ty->size == 4 ? (ty->is_unsigned ? (int64_t)(uint32_t)v : (int64_t)(int32_t)v)
                               : (ty->is_unsigned ? (int64_t)(uint16_t)v : (int64_t)(int16_t)v);
        *rest = tok->next;
        return n;
    }
    error_at(tok, "expected an expression");
}

static node_t *postfix(token_t **rest, token_t *tok)
{
    node_t *n = primary(&tok, tok);
    for (;;) {
        token_t *start = tok;
        if (equal(tok, "(")) { n = funcall(&tok, tok->next, n); continue; }
        if (equal(tok, "[")) {
            node_t *idx = expr(&tok, tok->next);
            tok = skip(tok, "]");
            node_t *a = new_add(n, idx, start);
            node_t *d = new_node(ND_DEREF, start);
            d->lhs = a; d->ty = a->ty->base;
            if (d->ty->kind == TY_VOID) error_at(start, "dereferencing void pointer");
            n = d;
            continue;
        }
        if (equal(tok, ".") || equal(tok, "->")) {
            bool arrow = equal(tok, "->");
            tok = tok->next;
            if (arrow) {
                if (!is_ptrlike(n->ty)) error_at(start, "'->' on a non-pointer");
                node_t *d = new_node(ND_DEREF, start);
                d->lhs = n; d->ty = n->ty->base;
                n = d;
            }
            if (n->ty->kind != TY_STRUCT && n->ty->kind != TY_UNION) error_at(start, "member access on a non-struct");
            char *nm = get_ident(tok);
            member_t *m;
            for (m = n->ty->members; m; m = m->next) if (!strcmp(m->name, nm)) break;
            if (!m) error_at(tok, "no member named '%s'", nm);
            tok = tok->next;
            node_t *mn = new_node(ND_MEMBER, start);
            mn->lhs = n; mn->member = m; mn->ty = m->ty;
            n = mn;
            continue;
        }
        if (equal(tok, "++") || equal(tok, "--")) {
            node_t *p = new_node(equal(tok, "++") ? ND_POSTINC : ND_POSTDEC, tok);
            p->lhs = n; p->ty = n->ty;
            p->val = is_ptrlike(n->ty) ? (n->ty->base->kind == TY_VOID ? 1 : n->ty->base->size) : 1;
            n = p;
            tok = tok->next;
            continue;
        }
        *rest = tok;
        return n;
    }
}

static node_t *funcall(token_t **rest, token_t *tok, node_t *fn)
{
    token_t *start = tok;
    type_t *fty = fn->ty;
    if (fty->kind == TY_PTR && fty->base->kind == TY_FUNC) fty = fty->base;
    if (fty->kind != TY_FUNC) error_at(start, "called object is not a function");
    node_t head = {0}, *cur = &head;
    type_t *pt = fty->params;
    while (!equal(tok, ")")) {
        if (cur != &head) tok = skip(tok, ",");
        node_t *arg = assign_expr(&tok, tok);
        if (pt) {
            if (pt->kind != TY_STRUCT && pt->kind != TY_UNION) arg = new_cast(arg, pt);
            else if (arg->ty->kind != pt->kind) error_at(start, "incompatible argument type");
            pt = pt->next_param;
        } else {
            if (fty->has_proto && !fty->is_variadic) error_at(start, "too many arguments to function call");
            if (is_integer(arg->ty)) arg = new_cast(arg, promote(arg->ty));
        }
        if (arg->ty->kind == TY_STRUCT || arg->ty->kind == TY_UNION) error_at(start, "passing structures by value is not supported");
        cur = cur->next = arg;
    }
    if (pt) error_at(start, "too few arguments to function call");
    *rest = skip(tok, ")");
    node_t *n = new_node(ND_CALL, start);
    n->lhs = fn; n->func_ty = fty; n->args = head.next;
    n->ty = fty->base;
    if (n->ty->kind == TY_STRUCT || n->ty->kind == TY_UNION) error_at(start, "returning structures by value is not supported");
    return n;
}

static node_t *unary(token_t **rest, token_t *tok)
{
    token_t *start = tok;
    if (equal(tok, "+")) return cast_expr(rest, tok->next);
    if (equal(tok, "-")) {
        node_t *o = cast_expr(rest, tok->next);
        check_arith(o, start);
        o = new_cast(o, promote(o->ty));
        node_t *n = new_node(ND_NEG, start);
        n->lhs = o; n->ty = o->ty;
        return n;
    }
    if (equal(tok, "&")) {
        node_t *o = cast_expr(rest, tok->next);
        mark_addr_taken(o);
        node_t *n = new_node(ND_ADDR, start);
        n->lhs = o; n->ty = pointer_to(o->ty);
        return n;
    }
    if (equal(tok, "*")) {
        node_t *o = cast_expr(rest, tok->next);
        if (o->ty->kind == TY_FUNC) return o;
        if (!is_ptrlike(o->ty)) error_at(start, "invalid dereference");
        if (o->ty->base->kind == TY_VOID) error_at(start, "dereferencing a void pointer");
        node_t *n = new_node(ND_DEREF, start);
        n->lhs = o; n->ty = o->ty->base;
        return n;
    }
    if (equal(tok, "!")) {
        node_t *o = cast_expr(rest, tok->next);
        node_t *n = new_node(ND_NOT, start);
        n->lhs = o; n->ty = ty_int;
        return n;
    }
    if (equal(tok, "~")) {
        node_t *o = cast_expr(rest, tok->next);
        check_arith(o, start);
        o = new_cast(o, promote(o->ty));
        node_t *n = new_node(ND_BITNOT, start);
        n->lhs = o; n->ty = o->ty;
        return n;
    }
    if (equal(tok, "++") || equal(tok, "--")) {
        node_t *o = unary(rest, tok->next);
        node_t *n = new_node(equal(tok, "++") ? ND_PREINC : ND_PREDEC, start);
        n->lhs = o; n->ty = o->ty;
        n->val = is_ptrlike(o->ty) ? (o->ty->base->kind == TY_VOID ? 1 : o->ty->base->size) : 1;
        return n;
    }
    return postfix(rest, tok);
}

static node_t *cast_expr(token_t **rest, token_t *tok)
{
    if (equal(tok, "(") && is_typename(tok->next)) {
        token_t *start = tok;
        type_t *ty = typename_(&tok, tok->next);
        tok = skip(tok, ")");
        if (equal(tok, "{")) error_at(tok, "compound literals are not supported");
        node_t *n = new_cast(cast_expr(rest, tok), ty);
        n->line = start->line;
        return n;
    }
    return unary(rest, tok);
}

static node_t *mul(token_t **rest, token_t *tok)
{
    node_t *n = cast_expr(&tok, tok);
    for (;;) {
        token_t *start = tok;
        if (equal(tok, "*")) { n = arith_binary(ND_MUL, n, cast_expr(&tok, tok->next), start); continue; }
        if (equal(tok, "/")) { n = arith_binary(ND_DIV, n, cast_expr(&tok, tok->next), start); continue; }
        if (equal(tok, "%")) { n = arith_binary(ND_MOD, n, cast_expr(&tok, tok->next), start); continue; }
        *rest = tok;
        return n;
    }
}
static node_t *add(token_t **rest, token_t *tok)
{
    node_t *n = mul(&tok, tok);
    for (;;) {
        token_t *start = tok;
        if (equal(tok, "+")) { n = new_add(n, mul(&tok, tok->next), start); continue; }
        if (equal(tok, "-")) { n = new_sub(n, mul(&tok, tok->next), start); continue; }
        *rest = tok;
        return n;
    }
}
static node_t *shift(token_t **rest, token_t *tok)
{
    node_t *n = add(&tok, tok);
    for (;;) {
        token_t *start = tok;
        if (equal(tok, "<<") || equal(tok, ">>")) {
            int kind = equal(tok, "<<") ? ND_SHL : ND_SHR;
            node_t *r = add(&tok, tok->next);
            check_arith(n, start); check_arith(r, start);
            n = new_cast(n, promote(n->ty));
            r = new_cast(r, ty_int);
            node_t *b = new_binary(kind, n, r, start);
            b->ty = n->ty;
            n = b;
            continue;
        }
        *rest = tok;
        return n;
    }
}
static node_t *relational(token_t **rest, token_t *tok)
{
    node_t *n = shift(&tok, tok);
    for (;;) {
        token_t *start = tok;
        if (equal(tok, "<")) { n = cmp_binary(ND_LT, n, shift(&tok, tok->next), start); continue; }
        if (equal(tok, "<=")) { n = cmp_binary(ND_LE, n, shift(&tok, tok->next), start); continue; }
        if (equal(tok, ">")) { n = cmp_binary(ND_GT, n, shift(&tok, tok->next), start); continue; }
        if (equal(tok, ">=")) { n = cmp_binary(ND_GE, n, shift(&tok, tok->next), start); continue; }
        *rest = tok;
        return n;
    }
}
static node_t *equality(token_t **rest, token_t *tok)
{
    node_t *n = relational(&tok, tok);
    for (;;) {
        token_t *start = tok;
        if (equal(tok, "==")) { n = cmp_binary(ND_EQ, n, relational(&tok, tok->next), start); continue; }
        if (equal(tok, "!=")) { n = cmp_binary(ND_NE, n, relational(&tok, tok->next), start); continue; }
        *rest = tok;
        return n;
    }
}
static node_t *bitand_(token_t **rest, token_t *tok)
{
    node_t *n = equality(&tok, tok);
    while (equal(tok, "&")) { token_t *s = tok; n = arith_binary(ND_AND, n, equality(&tok, tok->next), s); }
    *rest = tok;
    return n;
}
static node_t *bitxor_(token_t **rest, token_t *tok)
{
    node_t *n = bitand_(&tok, tok);
    while (equal(tok, "^")) { token_t *s = tok; n = arith_binary(ND_XOR, n, bitand_(&tok, tok->next), s); }
    *rest = tok;
    return n;
}
static node_t *bitor_(token_t **rest, token_t *tok)
{
    node_t *n = bitxor_(&tok, tok);
    while (equal(tok, "|")) { token_t *s = tok; n = arith_binary(ND_OR, n, bitxor_(&tok, tok->next), s); }
    *rest = tok;
    return n;
}
static node_t *logand(token_t **rest, token_t *tok)
{
    node_t *n = bitor_(&tok, tok);
    while (equal(tok, "&&")) {
        token_t *s = tok;
        node_t *b = new_binary(ND_LOGAND, n, bitor_(&tok, tok->next), s);
        b->ty = ty_int; n = b;
    }
    *rest = tok;
    return n;
}
static node_t *logor(token_t **rest, token_t *tok)
{
    node_t *n = logand(&tok, tok);
    while (equal(tok, "||")) {
        token_t *s = tok;
        node_t *b = new_binary(ND_LOGOR, n, logand(&tok, tok->next), s);
        b->ty = ty_int; n = b;
    }
    *rest = tok;
    return n;
}
static node_t *conditional(token_t **rest, token_t *tok)
{
    node_t *cond = logor(&tok, tok);
    if (!equal(tok, "?")) { *rest = tok; return cond; }
    token_t *start = tok;
    node_t *then = expr(&tok, tok->next);
    tok = skip(tok, ":");
    node_t *els = conditional(rest, tok);
    node_t *n = new_node(ND_COND, start);
    n->cond = cond;
    if (then->ty->kind == TY_VOID || els->ty->kind == TY_VOID) { n->then = then; n->els = els; n->ty = ty_void; return n; }
    if (then->ty->kind == TY_STRUCT || then->ty->kind == TY_UNION) { n->then = then; n->els = els; n->ty = then->ty; return n; }
    type_t *t = common_type(then->ty, els->ty);
    n->then = new_cast(then, t); n->els = new_cast(els, t); n->ty = t;
    return n;
}

static node_t *to_op_assign(int kind, node_t *lhs, node_t *rhs, token_t *tok)
{
    node_t *n = new_node(ND_OPASSIGN, tok);
    n->op = kind; n->lhs = lhs; n->ty = lhs->ty;
    if (is_ptrlike(lhs->ty) && (kind == ND_ADD || kind == ND_SUB)) {
        int sz = lhs->ty->base->kind == TY_VOID ? 1 : lhs->ty->base->size;
        rhs = new_cast(rhs, ty_int);
        if (sz != 1) { node_t *m = new_binary(ND_MUL, rhs, new_num(sz, tok), tok); m->ty = ty_int; rhs = m; }
    } else if (kind == ND_SHL || kind == ND_SHR) rhs = new_cast(rhs, ty_int);
    n->rhs = rhs;
    return n;
}
static node_t *assign_expr(token_t **rest, token_t *tok)
{
    node_t *n = conditional(&tok, tok);
    token_t *start = tok;
    if (equal(tok, "=")) {
        node_t *rhs = assign_expr(rest, tok->next);
        node_t *a = new_node(ND_ASSIGN, start);
        a->lhs = n;
        if (n->ty->kind == TY_STRUCT || n->ty->kind == TY_UNION) {
            if (rhs->ty->kind != n->ty->kind) error_at(start, "incompatible types in assignment");
            a->rhs = rhs;
        } else if (n->ty->kind == TY_ARRAY) error_at(start, "assignment to an array");
        else a->rhs = new_cast(rhs, n->ty);
        a->ty = n->ty;
        return a;
    }
    static const struct { const char *s; int k; } ops[] = {
        { "+=", ND_ADD }, { "-=", ND_SUB }, { "*=", ND_MUL }, { "/=", ND_DIV }, { "%=", ND_MOD },
        { "&=", ND_AND }, { "|=", ND_OR }, { "^=", ND_XOR }, { "<<=", ND_SHL }, { ">>=", ND_SHR } };
    for (unsigned i = 0; i < sizeof ops / sizeof ops[0]; i++)
        if (equal(tok, ops[i].s)) return to_op_assign(ops[i].k, n, assign_expr(rest, tok->next), start);
    *rest = tok;
    return n;
}
static node_t *expr(token_t **rest, token_t *tok)
{
    node_t *n = assign_expr(&tok, tok);
    if (equal(tok, ",")) {
        token_t *s = tok;
        node_t *c = new_binary(ND_COMMA, n, expr(rest, tok->next), s);
        c->ty = c->rhs->ty;
        return c;
    }
    *rest = tok;
    return n;
}

/* -------------------------------------------------------------- statements */
static node_t *asm_stmt(token_t **rest, token_t *tok)
{
    token_t *start = tok;
    tok = tok->next;
    bool vol = false;
    while (equal(tok, "volatile") || equal(tok, "__volatile__")) { vol = true; tok = tok->next; }
    tok = skip(tok, "(");
    if (tok->kind != TK_STR) error_at(tok, "asm template string expected");
    buf_t b = {0};
    while (tok->kind == TK_STR) { buf_put(&b, tok->str, tok->len - 1); tok = tok->next; }
    buf_put8(&b, 0);
    node_t *n = new_node(ND_ASM, start);
    n->str = (char *)b.p; n->asm_volatile = vol;
    asm_op_t *outs = NULL, *ins = NULL; int no = 0, ni = 0;
    char **clob = NULL; int nc = 0;
    if (equal(tok, ":")) {
        tok = tok->next;
        while (tok->kind == TK_STR) {
            asm_op_t o; o.constraint = tok->str;
            tok = skip(tok->next, "(");
            o.expr = expr(&tok, tok);
            tok = skip(tok, ")");
            mark_addr_taken(o.expr);       /* outputs live in memory of the variable (copied back by codegen) */
            outs = xrealloc(outs, sizeof(asm_op_t) * (no + 1)); outs[no++] = o;
            if (!consume(&tok, tok, ",")) break;
        }
        if (equal(tok, ":")) {
            tok = tok->next;
            while (tok->kind == TK_STR) {
                asm_op_t o; o.constraint = tok->str;
                tok = skip(tok->next, "(");
                o.expr = expr(&tok, tok);
                tok = skip(tok, ")");
                ins = xrealloc(ins, sizeof(asm_op_t) * (ni + 1)); ins[ni++] = o;
                if (!consume(&tok, tok, ",")) break;
            }
            if (equal(tok, ":")) {
                tok = tok->next;
                while (tok->kind == TK_STR) {
                    clob = xrealloc(clob, sizeof(char *) * (nc + 1)); clob[nc++] = tok->str;
                    tok = tok->next;
                    if (!consume(&tok, tok, ",")) break;
                }
            }
        }
    }
    *rest = skip(skip(tok, ")"), ";");
    n->aouts = (struct asm_op *)outs; n->naouts = no; n->ains = (struct asm_op *)ins; n->nains = ni;
    n->clobbers = clob; n->nclobbers = nc;
    return n;
}

static void declaration_local(token_t **rest, token_t *tok, type_t *basety, var_attr_t *attr, node_t **out);

static node_t *stmt(token_t **rest, token_t *tok)
{
    token_t *start = tok;
    if (equal(tok, "return")) {
        node_t *n = new_node(ND_RETURN, tok);
        if (consume(rest, tok->next, ";")) return n;
        node_t *e = expr(&tok, tok->next);
        *rest = skip(tok, ";");
        type_t *rt = current_fn->ty->base;
        if (rt->kind == TY_VOID) error_at(start, "returning a value from a void function");
        n->lhs = new_cast(e, rt);
        return n;
    }
    if (equal(tok, "if")) {
        node_t *n = new_node(ND_IF, tok);
        tok = skip(tok->next, "(");
        n->cond = expr(&tok, tok);
        tok = skip(tok, ")");
        n->then = stmt(&tok, tok);
        if (equal(tok, "else")) n->els = stmt(&tok, tok->next);
        *rest = tok;
        return n;
    }
    if (equal(tok, "switch")) {
        node_t *n = new_node(ND_SWITCH, tok);
        tok = skip(tok->next, "(");
        n->cond = expr(&tok, tok);
        n->cond = new_cast(n->cond, promote(n->cond->ty));
        tok = skip(tok, ")");
        node_t *sw = current_switch;
        current_switch = n;
        int brk = brk_label_cur;
        n->brk_label = brk_label_cur = new_label_id();
        n->then = stmt(rest, tok);
        current_switch = sw;
        brk_label_cur = brk;
        return n;
    }
    if (equal(tok, "case")) {
        if (!current_switch) error_at(tok, "stray case");
        node_t *n = new_node(ND_CASE, tok);
        int val = const_expr_int(&tok, tok->next);
        tok = skip(tok, ":");
        n->label = new_label_id();
        n->lhs = stmt(rest, tok);
        n->val = val;
        n->case_next = current_switch->case_next;
        current_switch->case_next = n;
        return n;
    }
    if (equal(tok, "default")) {
        if (!current_switch) error_at(tok, "stray default");
        node_t *n = new_node(ND_CASE, tok);
        tok = skip(tok->next, ":");
        n->label = new_label_id();
        n->lhs = stmt(rest, tok);
        current_switch->default_case = n;
        return n;
    }
    if (equal(tok, "for")) {
        node_t *n = new_node(ND_FOR, tok);
        tok = skip(tok->next, "(");
        enter_scope();
        int brk = brk_label_cur, cont = cont_label_cur;
        n->brk_label = brk_label_cur = new_label_id();
        n->cont_label = cont_label_cur = new_label_id();
        if (is_typename(tok)) {
            var_attr_t attr = {0};
            type_t *basety = declspec(&tok, tok, &attr);
            node_t *blk = NULL;
            declaration_local(&tok, tok, basety, &attr, &blk);
            n->init = blk;
        } else {
            if (!equal(tok, ";")) { node_t *e = new_node(ND_EXPR_STMT, tok); e->lhs = expr(&tok, tok); n->init = e; }
            tok = skip(tok, ";");
        }
        if (!equal(tok, ";")) n->cond = expr(&tok, tok);
        tok = skip(tok, ";");
        if (!equal(tok, ")")) n->inc = expr(&tok, tok);
        tok = skip(tok, ")");
        n->then = stmt(rest, tok);
        leave_scope();
        brk_label_cur = brk; cont_label_cur = cont;
        return n;
    }
    if (equal(tok, "while")) {
        node_t *n = new_node(ND_FOR, tok);
        tok = skip(tok->next, "(");
        n->cond = expr(&tok, tok);
        tok = skip(tok, ")");
        int brk = brk_label_cur, cont = cont_label_cur;
        n->brk_label = brk_label_cur = new_label_id();
        n->cont_label = cont_label_cur = new_label_id();
        n->then = stmt(rest, tok);
        brk_label_cur = brk; cont_label_cur = cont;
        return n;
    }
    if (equal(tok, "do")) {
        node_t *n = new_node(ND_DO, tok);
        int brk = brk_label_cur, cont = cont_label_cur;
        n->brk_label = brk_label_cur = new_label_id();
        n->cont_label = cont_label_cur = new_label_id();
        n->then = stmt(&tok, tok->next);
        brk_label_cur = brk; cont_label_cur = cont;
        tok = skip(tok, "while");
        tok = skip(tok, "(");
        n->cond = expr(&tok, tok);
        tok = skip(tok, ")");
        *rest = skip(tok, ";");
        return n;
    }
    if (equal(tok, "goto")) {
        node_t *n = new_node(ND_GOTO, tok);
        n->str = get_ident(tok->next);
        n->case_next = gotos; gotos = n;
        *rest = skip(tok->next->next, ";");
        return n;
    }
    if (equal(tok, "break")) {
        if (!brk_label_cur) error_at(tok, "stray break");
        node_t *n = new_node(ND_BREAK, tok);
        n->label = brk_label_cur;
        *rest = skip(tok->next, ";");
        return n;
    }
    if (equal(tok, "continue")) {
        if (!cont_label_cur) error_at(tok, "stray continue");
        node_t *n = new_node(ND_CONTINUE, tok);
        n->label = cont_label_cur;
        *rest = skip(tok->next, ";");
        return n;
    }
    if (equal(tok, "asm") || equal(tok, "__asm__") || equal(tok, "__asm")) return asm_stmt(rest, tok);
    if (tok->kind == TK_IDENT && equal(tok->next, ":") && !find_typedef(tok)) {
        node_t *n = new_node(ND_LABEL, tok);
        n->str = tok->str;
        n->label = new_label_id();
        n->lhs = stmt(rest, tok->next->next);
        n->case_next = labels; labels = n;
        return n;
    }
    if (equal(tok, "{")) return compound_stmt(rest, tok->next);
    if (equal(tok, ";")) { *rest = tok->next; return new_node(ND_BLOCK, tok); }
    node_t *n = new_node(ND_EXPR_STMT, tok);
    n->lhs = expr(&tok, tok);
    *rest = skip(tok, ";");
    return n;
}

static void declaration_local(token_t **rest, token_t *tok, type_t *basety, var_attr_t *attr, node_t **out)
{
    node_t head = {0}, *cur = &head;
    int i = 0;
    while (!equal(tok, ";")) {
        if (i++ > 0) tok = skip(tok, ",");
        type_t *ty = declarator(&tok, tok, basety);
        skip_attribute(&tok, tok, NULL);
        if (!decl_name) error_at(tok, "variable name expected");
        token_t *name = decl_name;
        if (ty->kind == TY_VOID) error_at(name, "variable declared void");
        if (attr->is_typedef) { push_scope(name->str)->type_def = ty; continue; }
        if (ty->kind == TY_FUNC) {
            obj_t *f = xcalloc(1, sizeof *f);
            f->name = name->str; f->asmname = mangle(name->str); f->ty = ty; f->is_function = true; f->is_extern = true;
            f->vreg = f->vreg2 = -1; f->slot = -1;
            push_scope(name->str)->var = f;
            continue;
        }
        if (attr->is_extern) {
            obj_t *v = new_gvar(name->str, ty);
            v->is_extern = true;
            continue;
        }
        if (attr->is_static) {
            obj_t *v = new_anon_gvar(ty, name->str);
            push_scope(name->str)->var = v;
            if (equal(tok, "=")) gvar_initializer(&tok, tok->next, v);
            v->asmname = xsprintf("_%s.%d", name->str, ++static_counter);
            continue;
        }
        obj_t *var = new_lvar(name->str, ty);
        if (equal(tok, "=")) {
            node_t *e = lvar_initializer(&tok, tok->next, var);
            node_t *s = new_node(ND_EXPR_STMT, tok);
            s->lhs = e;
            cur = cur->next = s;
        }
        if (var->ty->size < 0 || (!var->ty->complete && var->ty->kind != TY_ARRAY)) error_at(name, "variable '%s' has incomplete type", name->str);
        if (var->ty->kind == TY_ARRAY && var->ty->array_len < 0) error_at(name, "array '%s' has unknown size", name->str);
    }
    node_t *blk = new_node(ND_BLOCK, tok);
    blk->body = head.next;
    *out = blk;
    *rest = tok->next;
}

static node_t *compound_stmt(token_t **rest, token_t *tok)
{
    node_t *n = new_node(ND_BLOCK, tok);
    node_t head = {0}, *cur = &head;
    enter_scope();
    while (!equal(tok, "}")) {
        if (tok->kind == TK_EOF) error_at(tok, "unterminated block");
        if (is_typename(tok) && !(tok->kind == TK_IDENT && equal(tok->next, ":"))) {
            var_attr_t attr = {0};
            type_t *basety = declspec(&tok, tok, &attr);
            if (equal(tok, ";")) { tok = tok->next; continue; }      /* struct/enum declaration only */
            node_t *blk = NULL;
            declaration_local(&tok, tok, basety, &attr, &blk);
            cur = cur->next = blk;
        } else cur = cur->next = stmt(&tok, tok);
    }
    leave_scope();
    n->body = head.next;
    *rest = tok->next;
    return n;
}

/* ----------------------------------------------------- top-level declarations */
static void resolve_goto_labels(void)
{
    for (node_t *g = gotos; g; g = g->case_next) {
        node_t *l;
        for (l = labels; l; l = l->case_next) if (!strcmp(l->str, g->str)) break;
        if (!l) error_at(NULL, "label '%s' used but not defined", g->str);
        g->label = l->label;
    }
    gotos = labels = NULL;
}

static obj_t *find_func_obj(const char *name)
{
    scope_t *sc = scope;
    while (sc->next) sc = sc->next;
    for (var_scope_t *v = sc->vars; v; v = v->next) if (!strcmp(v->name, name) && v->var && v->var->is_function) return v->var;
    return NULL;
}

static token_t *function(token_t *tok, type_t *basety, var_attr_t *attr)
{
    type_t *ty = declarator(&tok, tok, basety);
    skip_attribute(&tok, tok, attr);
    if (!decl_name) error_at(tok, "function name omitted");
    char *name = decl_name->str;
    obj_t *fn = find_func_obj(name);
    if (fn) {
        if (fn->is_definition && !equal(tok, ";")) error_at(decl_name, "redefinition of '%s'", name);
        fn->ty = ty;
    } else {
        fn = xcalloc(1, sizeof *fn);
        fn->name = xstrdup(name); fn->asmname = mangle(name); fn->ty = ty; fn->is_function = true;
        fn->vreg = fn->vreg2 = -1; fn->slot = -1;
        scope_t *save = scope;
        while (scope->next) scope = scope->next;
        push_scope(name)->var = fn;
        scope = save;
    }
    fn->is_static = attr->is_static || (fn->is_static && !attr->is_extern);
    fn->is_interrupt |= attr->interrupt; fn->is_naked |= attr->naked;
    if (attr->section) fn->section = attr->section;
    fn->is_definition = !consume(&tok, tok, ";");
    if (!fn->is_definition) return tok;
    if (ty->base->kind == TY_STRUCT || ty->base->kind == TY_UNION) error_at(decl_name, "returning structures by value is not supported");
    current_fn = fn;
    fn->locals = NULL;
    fn->params = NULL;
    cur_fn_name = fn->name;
    enter_scope();
    {
        int off = 0;
        obj_t *plast = NULL;
        for (type_t *p = ty->params; p; p = p->next_param) {
            if (!p->name_tok) error_at(decl_name, "parameter name omitted in definition of '%s'", name);
            obj_t *v = new_lvar(get_ident(p->name_tok), p);
            v->is_param = true; v->param_index = off;
            off += (p->size + 1) & ~1;
            /* keep params in declaration order through ->params list using a shadow chain */
            if (plast) plast->params = v; else fn->params = v;
            plast = v;
        }
        fn->is_variadic = ty->is_variadic;
    }
    gotos = labels = NULL;
    tok = skip(tok, "{");
    fn->body = compound_stmt(&tok, tok);
    resolve_goto_labels();
    leave_scope();
    on_function(fn);
    current_fn = NULL;
    cur_fn_name = NULL;
    return tok;
}

static token_t *global_variable(token_t *tok, type_t *basety, var_attr_t *attr)
{
    bool first = true;
    while (!consume(&tok, tok, ";")) {
        if (!first) tok = skip(tok, ",");
        first = false;
        type_t *ty = declarator(&tok, tok, basety);
        skip_attribute(&tok, tok, attr);
        if (!decl_name) error_at(tok, "variable name omitted");
        token_t *name = decl_name;
        if (attr->is_typedef) { push_scope(name->str)->type_def = ty; continue; }
        if (ty->kind == TY_FUNC) {
            obj_t *f = find_func_obj(name->str);
            if (!f) {
                f = xcalloc(1, sizeof *f);
                f->name = name->str; f->asmname = mangle(name->str); f->ty = ty; f->is_function = true; f->is_extern = true;
                f->vreg = f->vreg2 = -1; f->slot = -1;
                push_scope(name->str)->var = f;
            } else if (ty->has_proto) f->ty = ty;
            continue;
        }
        /* redeclaration of an existing global? */
        obj_t *v = NULL;
        for (var_scope_t *s = scope->vars; s; s = s->next) if (!strcmp(s->name, name->str) && s->var && !s->var->is_function) { v = s->var; break; }
        if (v) { if (ty->kind == TY_ARRAY && ty->array_len >= 0 && v->ty->array_len < 0) v->ty = ty; }
        else {
            v = new_gvar(name->str, ty);
            v->is_static = attr->is_static;
            v->is_extern = attr->is_extern;
            v->is_volatile_obj = ty->is_volatile;
            v->section = attr->section;
        }
        if (equal(tok, "=")) {
            if (v->has_init) error_at(name, "redefinition of '%s'", name->str);
            v->is_definition = true; v->is_extern = false;
            gvar_initializer(&tok, tok->next, v);
        } else if (!attr->is_extern) { v->is_tentative = true; v->is_definition = true; }
        if (v->ty->kind == TY_ARRAY && v->ty->array_len < 0 && !v->is_extern) {
            if (!v->has_init) { v->ty = array_of(v->ty->base, 1); warn_at(name, "array '%s' assumed to have one element", name->str); }
        }
    }
    return tok;
}

void parse_program(token_t *tok)
{
    types_init();
    scope = NULL;
    enter_scope();
    while (tok->kind != TK_EOF) {
        if (equal(tok, "asm") || equal(tok, "__asm__") || equal(tok, "__asm")) {
            tok = tok->next;
            while (equal(tok, "volatile")) tok = tok->next;
            tok = skip(tok, "(");
            buf_t b = {0};
            while (tok->kind == TK_STR) { buf_put(&b, tok->str, tok->len - 1); tok = tok->next; }
            buf_put8(&b, 0);
            tok = skip(skip(tok, ")"), ";");
            if (on_toplevel_asm) on_toplevel_asm((char *)b.p);
            continue;
        }
        if (equal(tok, ";")) { tok = tok->next; continue; }
        var_attr_t attr = {0};
        type_t *basety = declspec(&tok, tok, &attr);
        if (equal(tok, ";")) { tok = tok->next; continue; }
        /* function definition or declaration? */
        token_t *save = tok;
        type_t *probe = declarator(&tok, tok, basety);
        bool multi = equal(tok, ",");                       /* "void a(void), b(void);" is a plain declaration list */
        tok = save;
        if (probe->kind == TY_FUNC && !attr.is_typedef && !multi) tok = function(tok, basety, &attr);
        else tok = global_variable(tok, basety, &attr);
    }
}

void for_each_global(void (*f)(obj_t *))               /* the variables that this unit defines */
{
    for (obj_t *v = globals_head; v; v = v->next) {
        if (v->is_function) continue;
        if (!v->is_definition && !v->is_tentative) continue;
        f(v);
    }
}
void finish_globals(void) { for_each_global(on_global); }
