/* ============================================================
 * YSD9000_poc  mk09/dev/irtree.h
 * Version : 0.1.0
 * Date    : 2026-10-26
 * History :
 *   0.1.0  2026-10-26  Initial release (the trees of the intermediate language, taken out of cg9.c: cg and inl share them).
 * ============================================================ */
/* The trees of the intermediate language (cdef.h): nd_t, parse().  The includer defines xm(), err() and the buffer of the line (ip points into it). */
#ifndef IRTREE_H
#define IRTREE_H
/* ============================================================== trees */
typedef struct nd {
    char op, t, t2, o;
    struct nd *k[3], *nx;
    long v;
    char *s;
} nd_t;

static char *ip;
#define CHUNK 64
static nd_t *chunks[40]; static unsigned nnodes;
static char strpool[1200]; static unsigned strpool_n;

static nd_t *newnd(void)
{
    unsigned c = nnodes / CHUNK;
    nd_t *n;
    if (c >= 40) { fputs("cg: the expression is too big\n", stderr); exit(1); }
    if (!chunks[c]) chunks[c] = xm(sizeof(nd_t) * CHUNK);       /* (the nodes do not move: the children are pointers) */
    n = &chunks[c][nnodes % CHUNK];
    nnodes++;
    memset(n, 0, sizeof *n);
    return n;
}
static void while_blank(void);
static char *token(void)
{
    char *t;
    while (*ip == ' ') ip++;
    t = ip;
    while (*ip && *ip != ' ' && *ip != '\n') ip++;
    if (*ip) *ip++ = 0;
    return t;
}
static void while_blank(void) { while (*ip == ' ') ip++; }
static int wide(int t) { return t == 'l' || t == 'm'; }
static int is_signed(int t) { return t == 'c' || t == 'i' || t == 'l'; }
/* indices are used while the statement is parsed (the pool may move), then the pointers are made: simply parse into a fresh pool each time */
static nd_t *parse(void)
{
    char *tk = token();
    nd_t *n;
    int i, cnt;
    n = newnd();
    n->op = tk[0];
    switch (n->op) {
    case 'K': n->t = tk[1]; n->v = atol(token()); break;
    case 'G': n->t = 'u'; { char *s = token(); size_t l = strlen(s) + 1; if (strpool_n + l > sizeof strpool) { err("too many names in a statement"); l = 1; s = (char *)""; } n->s = strcpy(strpool + strpool_n, s); strpool_n += l; } n->v = atol(token()); break;
    case 'L': case 'P': n->t = 'u'; n->v = atol(token()); break;
    case 'M': n->t = tk[1]; n->k[0] = parse(); break;
    case 'A': n->t = tk[1]; n->k[0] = parse(); n->k[1] = parse(); break;
    case 'a': n->o = tk[1]; n->t = tk[2]; n->t2 = tk[3]; n->k[0] = parse(); n->k[1] = parse(); break;
    case 'i': case 'j': n->t = tk[1]; n->k[0] = parse(); n->v = atol(token()); break;
    case 'n': case '~': case '!': n->t = tk[1]; n->k[0] = parse(); break;
    case 'Y': case 'Z': n->k[0] = parse(); n->k[1] = parse(); break;
    case '?': n->t = tk[1]; n->k[0] = parse(); n->k[1] = parse(); n->k[2] = parse(); break;
    case ',': n->t = tk[1]; n->k[0] = parse(); n->k[1] = parse(); break;
    case 'X': n->t = tk[1]; n->t2 = tk[2]; n->k[0] = parse(); break;
    case 'C': {
        nd_t **tail = &n->k[1];
        n->t = tk[1]; cnt = atoi(token()); n->v = cnt;
        n->k[0] = parse();
        for (i = 0; i < cnt; i++) { nd_t *a = parse(); *tail = a; tail = &a->nx; }
        break;
    }
    case 'Q': n->v = atol(token()); n->k[0] = parse(); n->k[1] = parse(); break;
    case 'W': n->v = atol(token()); n->k[0] = parse(); break;
    default: n->t = tk[1]; n->k[0] = parse(); n->k[1] = parse(); break;
    }
    return n;
}



#endif
