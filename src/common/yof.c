/* ============================================================
 * YSD9000_poc  src/common/yof.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
#include "yof.h"

static void p32(buf_t *b, uint32_t v) { buf_put16(b, v & 0xFFFF); buf_put16(b, v >> 16); }

void yof_write(FILE *f, const yof_t *o)
{
    buf_t str = {0}, out = {0};
    buf_put8(&str, 0);
    uint32_t *soff = xmalloc(sizeof(uint32_t) * (o->nsec + 1));
    uint32_t *yoff = xmalloc(sizeof(uint32_t) * (o->nsym + 1));
    for (int i = 0; i < o->nsec; i++) { soff[i] = str.len; buf_put(&str, o->sec[i].name, strlen(o->sec[i].name) + 1); }
    for (int i = 0; i < o->nsym; i++) { yoff[i] = str.len; buf_put(&str, o->sym[i].name, strlen(o->sym[i].name) + 1); }
    buf_put(&out, "YOF1", 4);
    p32(&out, o->nsec); p32(&out, o->nsym); p32(&out, o->nrel); p32(&out, str.len);
    for (int i = 0; i < o->nsec; i++) {
        const yof_sec_t *s = &o->sec[i];
        p32(&out, soff[i]); p32(&out, s->flags); p32(&out, s->align); p32(&out, s->size);
        if (!(s->flags & SF_BSS)) buf_put(&out, s->data, s->size);
    }
    for (int i = 0; i < o->nsym; i++) {
        const yof_sym_t *y = &o->sym[i];
        p32(&out, yoff[i]); p32(&out, (uint32_t)y->sect); p32(&out, y->value); p32(&out, y->bind); p32(&out, y->size);
    }
    for (int i = 0; i < o->nrel; i++) {
        const yof_rel_t *r = &o->rel[i];
        p32(&out, (uint32_t)r->sect); p32(&out, r->off); p32(&out, r->type); p32(&out, (uint32_t)r->sym); p32(&out, (uint32_t)r->addend);
    }
    buf_put(&out, str.p, str.len);
    fwrite(out.p, 1, out.len, f);
    buf_free(&str); buf_free(&out); free(soff); free(yoff);
}

typedef struct { const uint8_t *p; size_t n, pos; } rd_t;
static uint32_t g32(rd_t *r)
{
    if (r->pos + 4 > r->n) die("truncated object file");
    const uint8_t *q = r->p + r->pos;
    r->pos += 4;
    return q[0] | (q[1] << 8) | (q[2] << 16) | ((uint32_t)q[3] << 24);
}

yof_t *yof_read_mem(const uint8_t *p, size_t n, const char *name)
{
    if (n < 20 || memcmp(p, "YOF1", 4)) die("%s: not a YOF object", name);
    rd_t r = { p, n, 4 };
    yof_t *o = xcalloc(1, sizeof *o);
    o->name = xstrdup(name);
    o->nsec = g32(&r); o->nsym = g32(&r); o->nrel = g32(&r);
    uint32_t strsz = g32(&r);
    o->sec = xcalloc(o->nsec + 1, sizeof(yof_sec_t));
    o->sym = xcalloc(o->nsym + 1, sizeof(yof_sym_t));
    o->rel = xcalloc(o->nrel + 1, sizeof(yof_rel_t));
    uint32_t *soff = xmalloc(4 * (o->nsec + 1)), *yoff = xmalloc(4 * (o->nsym + 1));
    for (int i = 0; i < o->nsec; i++) {
        yof_sec_t *s = &o->sec[i];
        soff[i] = g32(&r); s->flags = g32(&r); s->align = g32(&r); s->size = g32(&r);
        s->data = xcalloc(s->size + 1, 1);
        if (!(s->flags & SF_BSS)) {
            if (r.pos + s->size > n) die("truncated object file");
            memcpy(s->data, p + r.pos, s->size);
            r.pos += s->size;
        }
    }
    for (int i = 0; i < o->nsym; i++) {
        yof_sym_t *y = &o->sym[i];
        yoff[i] = g32(&r); y->sect = (int32_t)g32(&r); y->value = g32(&r); y->bind = g32(&r); y->size = g32(&r);
    }
    for (int i = 0; i < o->nrel; i++) {
        yof_rel_t *x = &o->rel[i];
        x->sect = (int32_t)g32(&r); x->off = g32(&r); x->type = g32(&r); x->sym = (int32_t)g32(&r); x->addend = (int32_t)g32(&r);
    }
    if (r.pos + strsz > n) die("truncated object file");
    const char *str = (const char *)p + r.pos;
    for (int i = 0; i < o->nsec; i++) o->sec[i].name = xstrdup(str + soff[i]);
    for (int i = 0; i < o->nsym; i++) o->sym[i].name = xstrdup(str + yoff[i]);
    free(soff); free(yoff);
    return o;
}

yof_t *yof_read_file(const char *path)
{
    size_t n;
    char *b = read_file(path, &n);
    if (!b) die("cannot read %s", path);
    yof_t *o = yof_read_mem((uint8_t *)b, n, path);
    free(b);
    return o;
}

void yof_free(yof_t *o)
{
    if (!o) return;
    for (int i = 0; i < o->nsec; i++) { free(o->sec[i].name); free(o->sec[i].data); }
    for (int i = 0; i < o->nsym; i++) free(o->sym[i].name);
    free(o->sec); free(o->sym); free(o->rel); free(o->name); free(o);
}

/* ---- archives: "YAR1" { u32 namelen, name, u32 size, bytes }* ---- */
int yof_is_archive(const uint8_t *p, size_t n) { return n >= 4 && !memcmp(p, "YAR1", 4); }

yar_t *yar_read_file(const char *path)
{
    size_t n;
    char *b = read_file(path, &n);
    if (!b) die("cannot read %s", path);
    if (!yof_is_archive((uint8_t *)b, n)) die("%s: not a YAR archive", path);
    yar_t *a = xcalloc(1, sizeof *a);
    rd_t r = { (uint8_t *)b, n, 4 };
    while (r.pos < n) {
        uint32_t nl = g32(&r);
        if (r.pos + nl > n) die("%s: corrupt archive", path);
        yar_member_t m;
        m.name = xstrndup(b + r.pos, nl);
        r.pos += nl;
        m.len = g32(&r);
        if (r.pos + m.len > n) die("%s: corrupt archive", path);
        m.data = xmalloc(m.len);
        memcpy(m.data, b + r.pos, m.len);
        r.pos += m.len;
        a->m = xrealloc(a->m, sizeof(yar_member_t) * (a->n + 1));
        a->m[a->n++] = m;
    }
    free(b);
    return a;
}

void yar_write(FILE *f, const yar_t *a)
{
    buf_t out = {0};
    buf_put(&out, "YAR1", 4);
    for (int i = 0; i < a->n; i++) {
        p32(&out, strlen(a->m[i].name));
        buf_put(&out, a->m[i].name, strlen(a->m[i].name));
        p32(&out, a->m[i].len);
        buf_put(&out, a->m[i].data, a->m[i].len);
    }
    fwrite(out.p, 1, out.len, f);
    buf_free(&out);
}
