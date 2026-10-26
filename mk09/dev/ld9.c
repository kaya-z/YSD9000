/* ============================================================
 * YSD9000_poc  mk09/dev/ld9.c
 * Version : 0.1.0
 * Date    : 2026-10-26
 * History :
 *   0.1.0  2026-10-26  Initial release.
 * ============================================================ */
/* ld9 : the linker of MK09 (the program "ld" in /BIN).  The same linker scripts, the same options and the same output as the cross linker src/ld/ld.c,
 * and one more format, -f mx (an MX executable of MK09: the header that tools/mkmx.py writes).  The objects stay in their files: the memory holds
 * the symbol table and a few numbers for each section; the code is copied from the object files into a temporary image "<out>.tmi" (the extension
 * of the output name is replaced), the relocations are applied there, and the output is written from the image.  The temporary file is removed at the end.
 *
 *   ld [-T script] [-f hex|yxe|bin|mx] [-o out] [-m map] [-e entry] [-s stack] [-Ldir] [-lname] objs...
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "yof.h"
#include "a9lib.h"

#define HASH 256
#define MAXLINE 120

/* ----------------------------------------------------------------- types */
typedef struct {
    uint32_t size, nameoff, dataoff;    /* dataoff: in the file of the object */
    uint32_t off;                       /* offset in the output section */
    uint16_t align;
    uint8_t flags, out;
} insec_t;

typedef struct {
    const char *path;                   /* the file */
    char *name;                         /* for the messages: path or path(member) */
    uint32_t base;                      /* the object starts here in the file */
    uint32_t symoff, reloff, stroff;
    uint16_t nsec, nsym, nrel;
    uint32_t strsz;
    insec_t *secs;
    uint8_t from_lib;
} obj_t;

typedef struct { uint32_t nameoff; int32_t sect; uint32_t value, size; uint8_t bind; } ysym_t;   /* a symbol of an object, as it is read */

typedef struct outsec {
    char *name;
    uint32_t flags, align, size;
    uint32_t vma, lma;
    uint32_t base;                      /* in the image */
    uint16_t nin;                       /* the input sections that were merged */
    uint8_t placed;
    uint8_t has_at, has_after, has_load, has_loadafter, user_align;
    uint32_t at, load, palign;
    char *after, *loadafter;
} outsec_t;

typedef struct gsym {
    struct gsym *next;
    char *name;
    uint32_t addr, csize;               /* addr: the address of a symbol of the linker, or the offset in the .bss of a common */
    uint32_t value;                     /* the value in its section (an object symbol) */
    int16_t obj, sect;                  /* the defining object and its section (or SYM_ABS) */
    uint16_t calign, seq;               /* seq: the order of the definitions (see host_sorted) */
    uint8_t defined, weak, common, is_abs;
} gsym_t;

static obj_t *objs; static int nobj;
static outsec_t **outs; static int nout;
static uint32_t window;
static char *entry_name;
typedef struct { char *name; uint32_t val; } def_t;
static def_t *defs; static int ndefs;
static int nerr;
static int bss_out = -1;

static void *xm(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) { fputs("ysd-ld: out of memory\n", stderr); exit(1); }
    return p;
}
static void *xr(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (!p) { fputs("ysd-ld: out of memory\n", stderr); exit(1); }
    return p;
}
static char *xdup(const char *s) { return strcpy(xm(strlen(s) + 1), s); }

static void vmsg(const char *pre, const char *fmt, va_list ap)
{
    char m[200];
    a9_snprintf(m, sizeof m, "%s", pre);
    fputs(m, stderr);
    a9_vsn(m, sizeof m, fmt, ap);
    fputs(m, stderr);
    fputc('\n', stderr);
}
static void lerr(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt); vmsg("ysd-ld: error: ", fmt, ap); va_end(ap);
    nerr++;
}
static void ldie(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt); vmsg("", fmt, ap); va_end(ap);          /* (like die() of the cross tools: the text alone) */
    exit(1);
}

/* ---------------------------------------------------------------- symbols */
static gsym_t *gtab[HASH];
static uint16_t seqctr;
static unsigned hash(const char *s) { unsigned h = 5381; while (*s) h = h * 33 + (unsigned char)*s++; return h % HASH; }
static gsym_t *g_find(const char *n)
{
    gsym_t *g;
    for (g = gtab[hash(n)]; g; g = g->next) if (!strcmp(g->name, n)) return g;
    return NULL;
}
static gsym_t *g_get(const char *n)
{
    gsym_t *g = g_find(n);
    unsigned h;
    if (g) return g;
    g = xm(sizeof *g);
    memset(g, 0, sizeof *g);
    g->name = xdup(n);
    g->obj = -1;
    g->seq = ++seqctr;
    h = hash(n);
    g->next = gtab[h]; gtab[h] = g;
    return g;
}
/* a name that was only referenced is a new entry for the cross linker when it is defined: it moves to the front, with a new number */
static void g_front(gsym_t *g)
{
    unsigned h = hash(g->name);
    gsym_t **pp = &gtab[h];
    while (*pp && *pp != g) pp = &(*pp)->next;
    if (*pp) { *pp = g->next; g->next = gtab[h]; gtab[h] = g; }
    g->seq = ++seqctr;
}

/* the cross linker has a hash table of 4096 lists, the newest entry first, and walks it for the commons and for the map; here the order is made
 * from the same hash (the table of ld9 is smaller): by the hash of 4096, then the newest first.  mode 0: the commons, 1: commons and linker symbols */
static unsigned hash4096(const char *s) { uint32_t h = 5381; while (*s) h = h * 33 + (unsigned char)*s++; return (unsigned)(h % 4096); }
static gsym_t **host_sorted(int mode, int *count)
{
    int n = 0, h, i, j;
    gsym_t *g, **v;
    for (h = 0; h < HASH; h++) for (g = gtab[h]; g; g = g->next) n++;
    v = xm(sizeof(gsym_t *) * (n + 1));
    n = 0;
    for (h = 0; h < HASH; h++)
        for (g = gtab[h]; g; g = g->next)
            if (g->defined && (g->common || (mode && g->is_abs))) v[n++] = g;
    for (i = 1; i < n; i++) {
        gsym_t *t = v[i];
        unsigned kt = hash4096(t->name);
        for (j = i; j > 0; j--) {
            unsigned kp = hash4096(v[j - 1]->name);
            if (kp < kt || (kp == kt && v[j - 1]->seq > t->seq)) break;
            v[j] = v[j - 1];
        }
        v[j] = t;
    }
    *count = n;
    return v;
}

static outsec_t *out_find(const char *name, int create)
{
    int i;
    outsec_t *o;
    for (i = 0; i < nout; i++) if (!strcmp(outs[i]->name, name)) return outs[i];
    if (!create) return NULL;
    o = xm(sizeof *o);
    memset(o, 0, sizeof *o);
    o->name = xdup(name);
    o->align = 1;
    outs = xr(outs, sizeof(outsec_t *) * (nout + 1));
    outs[nout++] = o;
    return o;
}
static int out_index(const outsec_t *o) { int i; for (i = 0; i < nout; i++) if (outs[i] == o) return i; return -1; }

/* ------------------------------------------------------------ file access */
/* the file that is open now (objects are used one after the other) */
static FILE *cf; static const char *cpath;
static FILE *use_file(const char *path)
{
    if (cf && cpath == path) return cf;
    if (cf) fclose(cf);
    cf = fopen(path, "rb");
    cpath = path;
    if (!cf) ldie("cannot read %s", path);
    return cf;
}
static uint32_t rd32(FILE *f)
{
    uint32_t v = fgetc(f) & 0xFF;
    v |= (uint32_t)(fgetc(f) & 0xFF) << 8;
    v |= (uint32_t)(fgetc(f) & 0xFF) << 16;
    v |= (uint32_t)(fgetc(f) & 0xFF) << 24;
    return v;
}
static void w32(FILE *f, uint32_t v) { fputc(v & 0xFF, f); fputc((v >> 8) & 0xFF, f); fputc((v >> 16) & 0xFF, f); fputc((v >> 24) & 0xFF, f); }

/* read the header and the section table of the object at 'base' in the file; the sections are allocated if 'secs' is not NULL */
static int scan_obj(const char *path, uint32_t base, uint32_t len, obj_t *o)
{
    FILE *f = use_file(path);
    uint32_t pos, i, soff;
    char magic[4];
    memset(o, 0, sizeof *o);
    o->path = path; o->base = base;
    fseek(f, base, SEEK_SET);
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "YOF1", 4)) return -1;
    o->nsec = rd32(f); o->nsym = rd32(f); o->nrel = rd32(f); o->strsz = rd32(f);
    pos = base + 20;
    o->secs = xm(sizeof(insec_t) * (o->nsec + 1));
    for (i = 0; i < o->nsec; i++) {
        insec_t *s = &o->secs[i];
        uint32_t fl;
        fseek(f, pos, SEEK_SET);
        soff = rd32(f); fl = rd32(f); s->align = rd32(f); s->size = rd32(f);
        s->nameoff = soff; s->flags = fl; s->dataoff = pos + 16; s->off = 0; s->out = 0;
        pos += 16 + ((fl & SF_BSS) ? 0 : s->size);
    }
    o->symoff = pos;
    o->reloff = pos + 20 * (uint32_t)o->nsym;
    o->stroff = o->reloff + 20 * (uint32_t)o->nrel;
    if (o->stroff + o->strsz > base + len) { free(o->secs); o->secs = NULL; return -1; }
    return 0;
}

/* all the symbols of an object, and its string pool */
static ysym_t *read_syms(const obj_t *o, char **str)
{
    FILE *f = use_file(o->path);
    ysym_t *v = xm(sizeof(ysym_t) * (o->nsym + 1));
    int i;
    fseek(f, o->symoff, SEEK_SET);
    for (i = 0; i < o->nsym; i++) {
        v[i].nameoff = rd32(f); v[i].sect = (int32_t)rd32(f); v[i].value = rd32(f); v[i].bind = rd32(f); v[i].size = rd32(f);
    }
    *str = xm(o->strsz + 1);
    fseek(f, o->stroff, SEEK_SET);
    if (o->strsz && fread(*str, 1, o->strsz, f) != o->strsz) ldie("%s: truncated object file", o->path);
    (*str)[o->strsz] = 0;
    return v;
}

/* a name from the string pool of the object (for the sections) */
static void read_name(const obj_t *o, uint32_t off, char *buf, size_t n)
{
    FILE *f = use_file(o->path);
    size_t i = 0;
    int c;
    fseek(f, o->stroff + off, SEEK_SET);
    while (i + 1 < n && (c = fgetc(f)) > 0) buf[i++] = c;
    buf[i] = 0;
}

/* ---------------------------------------------------------------- script */
static int tokens(char *line, char **tok, int max)
{
    int n = 0;
    char *p = line;
    while (*p && n < max) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (!*p) break;
        tok[n++] = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
        if (*p) *p++ = 0;
    }
    return n;
}

static void parse_script(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[MAXLINE + 2];
    int ln = 0;
    if (!f) ldie("cannot read linker script %s", path);
    while (fgets(line, sizeof line, f)) {
        char *tok[16], *c;
        int n, i;
        ln++;
        c = strchr(line, '#');
        if (c) *c = 0;
        n = tokens(line, tok, 16);
        if (!n) continue;
        if (!strcmp(tok[0], "window") && n >= 2) window = strtoul(tok[1], NULL, 0);
        else if (!strcmp(tok[0], "entry") && n >= 2) entry_name = xdup(tok[1]);
        else if (!strcmp(tok[0], "define") && n >= 3) {
            defs = xr(defs, sizeof(def_t) * (ndefs + 1));
            defs[ndefs].name = xdup(tok[1]); defs[ndefs].val = strtoul(tok[2], NULL, 0); ndefs++;
        } else if (!strcmp(tok[0], "place") && n >= 3) {
            outsec_t *o = out_find(tok[1], 1);
            for (i = 2; i < n; i++) {
                if (!strcmp(tok[i], "at") && i + 1 < n) { o->has_at = 1; o->at = strtoul(tok[++i], NULL, 0); }
                else if (!strcmp(tok[i], "after") && i + 1 < n) { o->has_after = 1; o->after = xdup(tok[++i]); }
                else if (!strcmp(tok[i], "load") && i + 1 < n) { o->has_load = 1; o->load = strtoul(tok[++i], NULL, 0); }
                else if (!strcmp(tok[i], "load-after") && i + 1 < n) { o->has_loadafter = 1; o->loadafter = xdup(tok[++i]); }
                else if (!strcmp(tok[i], "align") && i + 1 < n) { o->user_align = 1; o->palign = strtoul(tok[++i], NULL, 0); }
                else ldie("%s:%d: bad place clause '%s'", path, ln, tok[i]);
            }
        } else ldie("%s:%d: syntax error in linker script", path, ln);
    }
    fclose(f);
}

/* --------------------------------------------------------------- objects */
static int add_obj(const obj_t *o, const char *name, int lib)
{
    objs = xr(objs, sizeof(obj_t) * (nobj + 1));
    objs[nobj] = *o;
    objs[nobj].name = xdup(name);
    objs[nobj].from_lib = lib;
    return nobj++;
}

/* register the global definitions of object k, and note the names that it needs (they get an entry that is not defined: the archives look for them) */
static void register_defs(int k)
{
    obj_t *o = &objs[k];
    char *str;
    ysym_t *v = read_syms(o, &str);
    int i;
    for (i = 0; i < o->nsym; i++) {
        ysym_t *y = &v[i];
        const char *nm = str + y->nameoff;
        gsym_t *g;
        int weak, wasdef;
        if (y->bind == BIND_LOCAL) continue;
        g = g_get(nm);
        if (y->sect == SYM_UNDEF) continue;
        wasdef = g->defined;
        if (y->sect == SYM_COMMON) {
            if (g->defined && !g->common) continue;           /* real definition wins */
            if (!g->defined) { g->defined = 1; g->common = 1; g->obj = k; g->sect = SYM_COMMON; g_front(g); }
            if (y->size > g->csize) g->csize = y->size;
            if (y->value > g->calign) g->calign = y->value;
            continue;
        }
        weak = y->bind == BIND_WEAK;
        if (g->defined && !g->common) {
            if (!weak && !g->weak) { lerr("multiple definition of '%s' (%s and %s)", nm, objs[g->obj].name, o->name); continue; }
            if (weak) continue;                               /* keep existing */
        }
        g->defined = 1; g->common = 0; g->weak = weak; g->obj = k; g->sect = (int16_t)y->sect; g->value = y->value;
        if (!wasdef) g_front(g);
    }
    free(v); free(str);
}

/* ---------------------------------------------------------------- archives */
typedef struct { uint32_t doff, len, noff; char **defs; uint16_t ndefs; uint8_t nlen, used, indexed; } member_t;   /* defs: the global names that the member defines (read once: the archives are searched again and again) */
typedef struct { const char *path; member_t *m; int n; } arch_t;
static arch_t *archs; static int narch;

static void load_archive(const char *path)
{
    FILE *f = use_file(path);
    arch_t *a;
    uint32_t pos = 4, nl, len, size;
    int cap = 0;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    archs = xr(archs, sizeof(arch_t) * (narch + 1));
    a = &archs[narch++];
    a->path = path; a->m = NULL; a->n = 0;
    while (pos < size) {
        f = use_file(path);
        fseek(f, pos, SEEK_SET);
        nl = rd32(f);
        if (pos + 4 + nl + 4 > size || nl > 255) ldie("%s: corrupt archive", path);
        fseek(f, pos + 4 + nl, SEEK_SET);
        len = rd32(f);
        if (pos + 8 + nl + len > size) ldie("%s: corrupt archive", path);
        if (a->n == cap) { cap = cap ? cap * 2 : 16; a->m = xr(a->m, sizeof(member_t) * cap); }
        a->m[a->n].noff = pos + 4; a->m[a->n].nlen = nl; a->m[a->n].doff = pos + 8 + nl; a->m[a->n].len = len; a->m[a->n].used = 0; a->m[a->n].indexed = 0; a->m[a->n].ndefs = 0; a->m[a->n].defs = NULL;
        a->n++;
        pos += 8 + nl + len;
    }
}

static char *member_name(const arch_t *a, const member_t *m)
{
    FILE *f = use_file(a->path);
    char nm[260];
    char *r = xm(strlen(a->path) + m->nlen + 3);
    size_t i;
    fseek(f, m->noff, SEEK_SET);
    for (i = 0; i < m->nlen; i++) nm[i] = fgetc(f);
    nm[i] = 0;
    a9_snprintf(r, strlen(a->path) + m->nlen + 3, "%s(%s)", a->path, nm);
    return r;
}

/* the global names that the member defines, read once */
static void index_member(const arch_t *a, member_t *m)
{
    obj_t o;
    char *str;
    ysym_t *v;
    int i, n = 0;
    if (scan_obj(a->path, m->doff, m->len, &o)) ldie("%s: not a YOF object", a->path);
    v = read_syms(&o, &str);
    for (i = 0; i < o.nsym; i++) if (v[i].bind != BIND_LOCAL && v[i].sect != SYM_UNDEF) n++;
    m->defs = n ? xm(sizeof(char *) * n) : NULL;
    for (i = 0; i < o.nsym; i++)
        if (v[i].bind != BIND_LOCAL && v[i].sect != SYM_UNDEF) {
            char *nm = xm(strlen(str + v[i].nameoff) + 1);
            strcpy(nm, str + v[i].nameoff);
            m->defs[m->ndefs++] = nm;
        }
    m->indexed = 1;
    free(v); free(str); free(o.secs);
}

/* does the member define a name that is used and not defined? */
static int member_needed(const arch_t *a, member_t *m)
{
    int i;
    if (!m->indexed) index_member(a, m);
    for (i = 0; i < m->ndefs; i++) {
        gsym_t *g = g_find(m->defs[i]);
        if (g && !g->defined) return 1;
    }
    return 0;
}

static void pull_archives(void)
{
    int changed = 1, x, i;
    while (changed) {
        changed = 0;
        for (x = 0; x < narch; x++)
            for (i = 0; i < archs[x].n; i++) {
                member_t *m = &archs[x].m[i];
                obj_t o;
                char *nm;
                int k;
                if (m->used || !member_needed(&archs[x], m)) continue;
                m->used = 1; changed = 1;
                scan_obj(archs[x].path, m->doff, m->len, &o);
                nm = member_name(&archs[x], m);
                k = add_obj(&o, nm, 1);
                free(nm);
                register_defs(k);
            }
    }
}

/* ---------------------------------------------------------------- layout */
static uint32_t alignup(uint32_t v, uint32_t a) { return a > 1 ? (v + a - 1) / a * a : v; }

static void merge_sections(void)
{
    int k, s;
    char nm[48];
    for (k = 0; k < nobj; k++) {
        obj_t *o = &objs[k];
        for (s = 0; s < o->nsec; s++) {
            insec_t *is = &o->secs[s];
            outsec_t *os;
            read_name(o, is->nameoff, nm, sizeof nm);
            os = out_find(nm, 1);
            if (!os->nin && !os->flags) os->flags = is->flags;
            if ((os->flags & SF_BSS) != (is->flags & SF_BSS) && is->size)
                lerr("section '%s' mixes bss and initialised contributions (%s)", nm, o->name);
            os->flags |= is->flags & (SF_EXEC | SF_WRITE);
            if (is->flags & SF_BSS) os->flags |= SF_BSS;
            if (is->align > os->align) os->align = is->align;
            is->off = alignup(os->size, is->align ? is->align : 1);
            os->size = is->off + is->size;
            is->out = out_index(os);
            os->nin++;
        }
    }
    /* common symbols go to .bss */
    {
        int n, c;
        gsym_t **v = host_sorted(0, &n);
        for (c = 0; c < n; c++) {
            gsym_t *g = v[c];
            outsec_t *bss = out_find(".bss", 1);
            uint32_t al;
            bss->flags |= SF_WRITE | SF_BSS;
            bss_out = out_index(bss);
            al = g->calign ? g->calign : 2;
            g->addr = alignup(bss->size, al);
            bss->size = g->addr + g->csize;
            if (al > bss->align) bss->align = al;
        }
        free(v);
    }
}

static void place_sections(void)
{
    uint32_t endv = 0;
    int have = 0, i;
    for (i = 0; i < nout; i++) {
        outsec_t *o = outs[i], *p;
        uint32_t al = o->align;
        if (o->user_align && o->palign > al) al = o->palign;
        if (o->has_at) { o->vma = alignup(o->at, al); }
        else if (o->has_after) {
            p = out_find(o->after, 0);
            if (!p || !p->placed) { lerr("section '%s': 'after %s' refers to an unplaced section", o->name, o->after); continue; }
            o->vma = alignup(p->vma + p->size, al);
        } else { o->vma = alignup(have ? endv : 0x0100, al); }
        if (o->has_load) o->lma = o->load;
        else if (o->has_loadafter) {
            p = out_find(o->loadafter, 0);
            if (!p || !p->placed) { lerr("section '%s': 'load-after %s' refers to an unplaced section", o->name, o->loadafter); continue; }
            o->lma = alignup(p->lma + (p->flags & SF_BSS ? 0 : p->size), al);
        } else if (o->has_after && !o->has_at) {
            p = out_find(o->after, 0);
            o->lma = alignup(p->lma + (p->flags & SF_BSS ? 0 : p->size), al);
            if (o->vma - p->vma != o->lma - p->lma) o->lma = o->vma + window;
        } else o->lma = o->vma + window;
        o->placed = 1;
        have = 1;
        endv = o->vma + o->size;
        if (o->vma + o->size > 0x10000) lerr("section '%s' exceeds the 64KB logical address space (vma=%04lX size=%lu)", o->name, (unsigned long)o->vma, (unsigned long)o->size);
    }
}

static void define_section_syms(void)
{
    int i, k;
    char a[60], b[60], c[60], d[60], u[64];
    for (i = 0; i < nout; i++) {
        outsec_t *o = outs[i];
        const char *n = o->name[0] == '.' ? o->name + 1 : o->name;
        const char *nm[4];
        uint32_t val[4];
        a9_snprintf(a, sizeof a, "__%s_start", n); a9_snprintf(b, sizeof b, "__%s_end", n);
        a9_snprintf(c, sizeof c, "__%s_load", n); a9_snprintf(d, sizeof d, "__%s_size", n);
        nm[0] = a; nm[1] = b; nm[2] = c; nm[3] = d;
        val[0] = o->vma; val[1] = o->vma + o->size; val[2] = o->lma - window; val[3] = o->size;
        for (k = 0; k < 4; k++) {
            /* both the assembler spelling (__x_start) and the C spelling (___x_start = C name __x_start) */
            gsym_t *g = g_get(nm[k]), *g2;
            if (!g->defined) { g->defined = 1; g->is_abs = 1; g->addr = val[k]; g_front(g); }
            a9_snprintf(u, sizeof u, "_%s", nm[k]);
            g2 = g_get(u);
            if (!g2->defined) { g2->defined = 1; g2->is_abs = 1; g2->addr = val[k]; g_front(g2); }
        }
    }
    for (i = 0; i < ndefs; i++) {
        gsym_t *g = g_get(defs[i].name);
        if (!g->defined) g_front(g);
        g->defined = 1; g->is_abs = 1; g->addr = defs[i].val; g->common = 0;
        a9_snprintf(u, sizeof u, "_%s", defs[i].name);
        g = g_get(u);
        if (!g->defined) g_front(g);
        g->defined = 1; g->is_abs = 1; g->addr = defs[i].val; g->common = 0;
    }
}

/* ------------------------------------------------------------- addresses */
static uint32_t sect_addr(int k, int sect, uint32_t value)
{
    insec_t *in = &objs[k].secs[sect];
    return outs[in->out]->vma + in->off + value;
}

static uint32_t gsym_address(const gsym_t *g)
{
    if (g->is_abs) return g->addr;
    if (g->common) return outs[bss_out]->vma + g->addr;
    if (g->sect == SYM_ABS) return g->value;
    return sect_addr(g->obj, g->sect, g->value);
}

/* the address of symbol y of object k */
static uint32_t resolve(int k, const ysym_t *y, const char *str, int *ok)
{
    gsym_t *g;
    *ok = 1;
    if (y->bind == BIND_LOCAL) {
        if (y->sect == SYM_ABS) return y->value;
        if (y->sect >= 0) return sect_addr(k, y->sect, y->value);
    }
    g = g_find(str + y->nameoff);
    if (!g || !g->defined) {
        if (y->bind == BIND_WEAK) return 0;
        *ok = 0;
        return 0;
    }
    return gsym_address(g);
}

/* ----------------------------------------------------------------- image */
static char imgpath[120];
static FILE *img;

static void zeros(FILE *f, uint32_t n)
{
    static const uint8_t z[32];
    while (n) { uint32_t m = n > sizeof z ? sizeof z : n; fwrite(z, 1, m, f); n -= m; }
}

/* the contents of the output sections (without the bss) one after the other, from the object files */
static void make_image(void)
{
    uint32_t total = 0;
    int i, k, s;
    uint8_t buf[100];
    for (i = 0; i < nout; i++) if (!(outs[i]->flags & SF_BSS)) { outs[i]->base = total; total += outs[i]->size; }
    img = fopen(imgpath, "wb");
    if (!img) ldie("cannot write %s", imgpath);
    for (i = 0; i < nout; i++) {
        uint32_t pos = 0;
        if (outs[i]->flags & SF_BSS) continue;
        for (k = 0; k < nobj; k++)
            for (s = 0; s < objs[k].nsec; s++) {
                insec_t *is = &objs[k].secs[s];
                uint32_t n = is->size, done = 0;
                if (is->out != i || (is->flags & SF_BSS) || !n) continue;
                zeros(img, is->off - pos);
                fseek(use_file(objs[k].path), is->dataoff, SEEK_SET);        /* (one seek: the reads that follow are in order) */
                while (done < n) {
                    uint32_t m = n - done > sizeof buf ? sizeof buf : n - done;
                    FILE *f = use_file(objs[k].path);
                    if (fread(buf, 1, m, f) != m) ldie("%s: truncated object file", objs[k].name);
                    fwrite(buf, 1, m, img);
                    done += m;
                }
                pos = is->off + n;
            }
        zeros(img, outs[i]->size - pos);
    }
    fclose(img);
    img = NULL;
}

/* the patches of the relocations go through a page of the image (a 512 byte window: the bytes of an object are near each other, and every access to the
 * file is a request to the file system, a sector of the card) */
#define PGSZ 512
static uint8_t pgbuf[PGSZ]; static long pgbase = -1; static int pglen, pgdirty;
static void pg_flush(void)
{
    if (pgbase >= 0 && pgdirty) { fseek(img, pgbase, SEEK_SET); fwrite(pgbuf, 1, pglen, img); }
    pgdirty = 0;
}
static void pg_load(uint32_t pos)
{
    long b = (long)(pos & ~(uint32_t)(PGSZ - 1));
    if (b == pgbase) return;
    pg_flush();
    fseek(img, b, SEEK_SET);
    pglen = (int)fread(pgbuf, 1, PGSZ, img);
    pgbase = b;
}
static uint8_t pg_get(uint32_t pos)
{
    pg_load(pos);
    if ((long)pos - pgbase >= pglen) ldie("image: read error");
    return pgbuf[pos - pgbase];
}
static void pg_put(uint32_t pos, uint8_t v)
{
    pg_load(pos);
    pgbuf[pos - pgbase] = v;
    if ((long)pos - pgbase >= pglen) pglen = (int)(pos - pgbase) + 1;
    pgdirty = 1;
}

static void apply_relocs(void)
{
    int k, i;
    img = fopen(imgpath, "r+b");
    if (!img) ldie("cannot write %s", imgpath);
    for (k = 0; k < nobj; k++) {
        obj_t *o = &objs[k];
        char *str;
        ysym_t *v;
        if (!o->nrel) continue;
        v = read_syms(o, &str);
        fseek(use_file(o->path), o->reloff, SEEK_SET);                       /* (the relocations are read in order) */
        for (i = 0; i < o->nrel; i++) {
            FILE *f = use_file(o->path);
            int32_t sect, sym, addend, val, dd;
            int type;
            uint32_t off, S, P, pos;
            insec_t *in;
            outsec_t *os;
            ysym_t *y;
            int ok;
            uint8_t d[2];
            sect = rd32(f); off = rd32(f); type = (int)rd32(f); sym = rd32(f); addend = rd32(f);
            in = &o->secs[sect];
            os = outs[in->out];
            if (os->flags & SF_BSS) { lerr("relocation in bss section '%s' (%s)", os->name, o->name); continue; }
            y = &v[sym];
            S = resolve(k, y, str, &ok);
            if (!ok) { lerr("undefined symbol '%s' (referenced from %s)", str + y->nameoff, o->name); continue; }
            val = (int32_t)S + addend;
            P = os->vma + in->off + off;
            pos = os->base + in->off + off;
            switch (type) {
            case R_ABS16:
                if (val < -32768 || val > 65535) lerr("%s: address %ld out of 16-bit range (%s)", o->name, (long)val, str + y->nameoff);
                d[0] = val & 0xFF; d[1] = (val >> 8) & 0xFF;
                pg_put(pos, d[0]); pg_put(pos + 1, d[1]);
                break;
            case R_ABS8:
                if (val < -128 || val > 255) lerr("%s: value %ld does not fit in a byte", o->name, (long)val);
                d[0] = val & 0xFF;
                pg_put(pos, d[0]);
                break;
            case R_PCREL16:
                dd = val - (int32_t)(P + 2);
                if (dd < -32768 || dd > 32767) lerr("%s: pc-relative target out of range", o->name);
                d[0] = dd & 0xFF; d[1] = (dd >> 8) & 0xFF;
                pg_put(pos, d[0]); pg_put(pos + 1, d[1]);
                break;
            case R_BR9: {
                uint16_t w;
                dd = val - (int32_t)(P + 2);
                if (dd & 1) lerr("%s: branch to odd address", o->name);
                dd /= 2;
                if (dd < -256 || dd > 255) lerr("%s: short branch out of range (use jmp)", o->name);
                d[0] = pg_get(pos); d[1] = pg_get(pos + 1);
                w = d[0] | (d[1] << 8);
                w = (w & ~0x1FF) | (dd & 0x1FF);
                d[0] = w & 0xFF; d[1] = w >> 8;
                pg_put(pos, d[0]); pg_put(pos + 1, d[1]);
                break;
            }
            default: lerr("unknown relocation type %d", type);
            }
        }
        free(v); free(str);
    }
    pg_flush();
    pgbase = -1;
    fclose(img);
    img = NULL;
}

/* --------------------------------------------------------------- output */
/* the bytes of an output section from the image */
static FILE *rimg;
static void sec_bytes(const outsec_t *o, uint32_t a, uint8_t *buf, uint32_t n)
{
    fseek(rimg, o->base + a, SEEK_SET);
    if (fread(buf, 1, n, rimg) != n) ldie("image: read error");
}

/* the sections that have contents, in the order of their addresses (lma: lma != 0, otherwise vma) */
static int order[16];
static int sorted_secs(int use_lma, int writable_only, int exec_only)
{
    int n = 0, i, j;
    for (i = 0; i < nout && n < 16; i++) {
        outsec_t *o = outs[i];
        if ((o->flags & SF_BSS) || !o->size) continue;
        if (writable_only && !(o->flags & SF_WRITE)) continue;
        if (exec_only && (o->flags & SF_WRITE)) continue;
        order[n++] = i;
    }
    for (i = 1; i < n; i++) {                                    /* insertion sort (stable) */
        int t = order[i];
        uint32_t key = use_lma ? outs[t]->lma : outs[t]->vma;
        for (j = i; j > 0 && (use_lma ? outs[order[j - 1]]->lma : outs[order[j - 1]]->vma) > key; j--) order[j] = order[j - 1];
        order[j] = t;
    }
    return n;
}

static void hexrec(FILE *f, int type, uint32_t addr, const uint8_t *d, int n)
{
    char line[80];
    int sum = n + ((addr >> 8) & 0xFF) + (addr & 0xFF) + type, i, o;
    o = a9_snprintf(line, sizeof line, ":%02X%04X%02X", n, (unsigned)(addr & 0xFFFF), type);
    for (i = 0; i < n; i++) { o += a9_snprintf(line + o, sizeof line - o, "%02X", d[i]); sum += d[i]; }
    a9_snprintf(line + o, sizeof line - o, "%02X\n", (-sum) & 0xFF);
    fputs(line, f);
}

static void write_hex(const char *path)
{
    FILE *f = fopen(path, "w");
    int n, i;
    uint32_t curhi = 0xFFFFFFFF, a;
    uint8_t buf[16];
    if (!f) ldie("cannot write %s", path);
    n = sorted_secs(1, 0, 0);
    for (i = 1; i < n; i++)
        if (outs[order[i - 1]]->lma + outs[order[i - 1]]->size > outs[order[i]]->lma)
            lerr("load addresses of '%s' and '%s' overlap", outs[order[i - 1]]->name, outs[order[i]]->name);
    for (i = 0; i < n; i++) {
        outsec_t *o = outs[order[i]];
        for (a = 0; a < o->size;) {
            uint32_t pa = o->lma + a, n2 = o->size - a;
            if ((pa >> 16) != curhi) {
                uint8_t b[2];
                curhi = pa >> 16;
                b[0] = curhi >> 8; b[1] = curhi & 0xFF;
                hexrec(f, 4, 0, b, 2);
            }
            if (n2 > 16) n2 = 16;
            if (((pa & 0xFFFF) + n2) > 0x10000) n2 = 0x10000 - (pa & 0xFFFF);
            sec_bytes(o, a, buf, n2);
            hexrec(f, 0, pa & 0xFFFF, buf, n2);
            a += n2;
        }
    }
    hexrec(f, 1, 0, NULL, 0);
    fclose(f);
}

/* output bytes with a replacement for the first ones (the header of an MX file) */
static uint8_t hdr[16]; static int nhdr;
static uint32_t outpos;
static void obytes(FILE *f, const uint8_t *b, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++, outpos++) fputc(outpos < (uint32_t)nhdr ? hdr[outpos] : b[i], f);
}
static void ozeros(FILE *f, uint32_t n)
{
    static const uint8_t z[32];
    while (n) { uint32_t m = n > sizeof z ? sizeof z : n; obytes(f, z, m); n -= m; }
}
/* the contents of section o */
static void ocopy(FILE *f, const outsec_t *o)
{
    uint8_t buf[64];
    uint32_t a;
    for (a = 0; a < o->size;) {
        uint32_t m = o->size - a > sizeof buf ? sizeof buf : o->size - a;
        sec_bytes(o, a, buf, m);
        obytes(f, buf, m);
        a += m;
    }
}

/* a flat image from the lowest load address to the highest; with a header: the first bytes are replaced */
static void write_bin(const char *path, int header)
{
    FILE *f;
    int n, i;
    uint32_t lo = 0xFFFFFFFF, hi = 0, pos;
    n = sorted_secs(1, 0, 0);
    for (i = 0; i < n; i++) {
        outsec_t *o = outs[order[i]];
        if (o->lma < lo) lo = o->lma;
        if (o->lma + o->size > hi) hi = o->lma + o->size;
    }
    if (lo > hi) lo = hi = 0;
    f = fopen(path, "wb");
    if (!f) ldie("cannot write %s", path);
    outpos = 0; nhdr = header ? 16 : 0;
    pos = lo;
    for (i = 0; i < n; i++) {
        outsec_t *o = outs[order[i]];
        if (o->lma < pos) { lerr("load addresses of '%s' and the section before it overlap", o->name); continue; }
        ozeros(f, o->lma - pos);
        ocopy(f, o);
        pos = o->lma + o->size;
    }
    fclose(f);
}

static void p16(uint8_t *p, uint16_t v) { p[0] = v & 0xFF; p[1] = v >> 8; }
static void write_yxe(const char *path, uint32_t entry, uint32_t stack)
{
    uint32_t tlo = 0xFFFF, thi = 0, dlo = 0xFFFF, dhi = 0, dfile = 0, pos;
    int i, n;
    uint8_t h[16];
    FILE *f;
    for (i = 0; i < nout; i++) {
        outsec_t *o = outs[i];
        if (!o->size) continue;
        if (o->flags & SF_WRITE) { if (o->vma < dlo) dlo = o->vma; if (o->vma + o->size > dhi) dhi = o->vma + o->size; }
        else { if (o->vma < tlo) tlo = o->vma; if (o->vma + o->size > thi) thi = o->vma + o->size; }
    }
    if (tlo > thi) tlo = thi = 0;
    if (dlo > dhi) dlo = dhi = 0;
    for (i = 0; i < nout; i++) {
        outsec_t *o = outs[i];
        if (o->size && (o->flags & SF_WRITE) && !(o->flags & SF_BSS) && o->vma + o->size > dlo + dfile) dfile = o->vma + o->size - dlo;
    }
    memset(h, 0, sizeof h);
    h[0] = 'Y'; h[1] = 'X';
    p16(h + 2, entry); p16(h + 4, tlo); p16(h + 6, thi - tlo);
    p16(h + 8, dlo); p16(h + 10, dfile); p16(h + 12, dhi - dlo); p16(h + 14, stack);
    f = fopen(path, "wb");
    if (!f) ldie("cannot write %s", path);
    fwrite(h, 1, 16, f);
    nhdr = 0; outpos = 0;
    n = sorted_secs(0, 0, 1);
    pos = tlo;
    for (i = 0; i < n; i++) { outsec_t *o = outs[order[i]]; ozeros(f, o->vma - pos); ocopy(f, o); pos = o->vma + o->size; }
    ozeros(f, thi - pos);
    n = sorted_secs(0, 1, 0);
    pos = dlo;
    for (i = 0; i < n; i++) { outsec_t *o = outs[order[i]]; ozeros(f, o->vma - pos); ocopy(f, o); pos = o->vma + o->size; }
    ozeros(f, dlo + dfile - pos);
    fclose(f);
}

static void write_map(const char *path)
{
    FILE *f = fopen(path, "w");
    char line[200];
    int i, k;
    if (!f) ldie("cannot write %s", path);
    fputs("# ysd-ld map\n", f);
    for (i = 0; i < nout; i++) {
        a9_snprintf(line, sizeof line, "# section %-10s vma=%04lX lma=%05lX size=%-5lu %s\n", outs[i]->name, (unsigned long)outs[i]->vma, (unsigned long)outs[i]->lma, (unsigned long)outs[i]->size,
                    outs[i]->flags & SF_BSS ? "bss" : outs[i]->flags & SF_EXEC ? "code" : "data");
        fputs(line, f);
    }
    for (k = 0; k < nobj; k++) {
        obj_t *o = &objs[k];
        char *str;
        ysym_t *v = read_syms(o, &str);
        for (i = 0; i < o->nsym; i++) {
            ysym_t *y = &v[i];
            insec_t *in;
            char ty;
            if (y->sect < 0 || str[y->nameoff] == '.') continue;
            in = &o->secs[y->sect];
            ty = outs[in->out]->flags & SF_EXEC ? 'T' : outs[in->out]->flags & SF_BSS ? 'B' : 'D';
            if (y->bind == BIND_LOCAL) ty = tolower(ty);
            a9_snprintf(line, sizeof line, "%04lX %c %s\n", (unsigned long)(outs[in->out]->vma + in->off + y->value), ty, str + y->nameoff);
            fputs(line, f);
        }
        free(v); free(str);
    }
    {
        int n, c;
        gsym_t **v = host_sorted(1, &n);
        for (c = 0; c < n; c++) {
            gsym_t *g = v[c];
            a9_snprintf(line, sizeof line, "%04X %c %s\n", (unsigned)(gsym_address(g) & 0xFFFF), g->common ? 'B' : 'A', g->name);
            fputs(line, f);
        }
        free(v);
    }
    fclose(f);
}

/* the name of the output with another extension (8.3 names) */
static void with_ext(char *dst, size_t n, const char *base, const char *ext)
{
    const char *sl = strrchr(base, '/'), *dot = strrchr(sl ? sl : base, '.');
    int len = dot ? (int)(dot - base) : (int)strlen(base);
    a9_snprintf(dst, n, "%.*s%s", len, base, ext);
}

int main(int argc, char **argv)
{
    a9_args(&argc, &argv);
    const char *out = "a", *fmt = "hex", *script = NULL, *mapf = NULL, *entry_opt = NULL;
    uint32_t stack = 0, entry = 0;
    int have_stack = 0;
    const char *libdirs[4]; int nlibdirs = 0;
    typedef struct { const char *path; uint8_t lib; } inp_t;
    inp_t *inputs; int nin = 0, i;
    char path[120];
    inputs = xm(sizeof(inp_t) * (argc + 1));
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-o") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(a, "-f") && i + 1 < argc) fmt = argv[++i];
        else if (!strcmp(a, "-T") && i + 1 < argc) script = argv[++i];
        else if (!strcmp(a, "-m") && i + 1 < argc) mapf = argv[++i];
        else if (!strcmp(a, "-e") && i + 1 < argc) entry_opt = argv[++i];
        else if (!strcmp(a, "-s") && i + 1 < argc) { stack = strtoul(argv[++i], NULL, 0); have_stack = 1; }
        else if (!strncmp(a, "-L", 2)) { if (nlibdirs < 4) libdirs[nlibdirs++] = a[2] ? a + 2 : argv[++i]; }
        else if (!strncmp(a, "-l", 2)) {
            const char *nm = a[2] ? a + 2 : argv[++i];
            char *found = NULL;
            int k;
            for (k = 0; k < nlibdirs && !found; k++) {
                FILE *t;
                a9_snprintf(path, sizeof path, "%s/lib%s.a", libdirs[k], nm);
                t = fopen(path, "rb");
                if (t) { fclose(t); found = xdup(path); }
            }
            if (!found) ldie("cannot find -l%s", nm);
            inputs[nin].path = found; inputs[nin++].lib = 1;
        }
        else if (!strcmp(a, "-w")) { }
        else if (a[0] == '-' && a[1]) ldie("unknown option %s\nusage: ld [-T script] [-f hex|yxe|bin|mx] [-o out] [-m map] [-e entry] [-s stack] [-Ldir -lname] objs...", a);
        else { inputs[nin].path = a; inputs[nin++].lib = 0; }
    }
    if (!nin) ldie("usage: ld [-T script] [-f hex|yxe|bin|mx] [-o out] [-m map] [-e entry] [-s stack] objs...");
    if (script) parse_script(script);
    /* objects first, then archives (so archives only supply what is needed) */
    for (i = 0; i < nin; i++) {
        obj_t o;
        FILE *f;
        char magic[4];
        uint32_t size;
        int k;
        if (inputs[i].lib) continue;
        f = use_file(inputs[i].path);
        fseek(f, 0, SEEK_END);
        size = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (fread(magic, 1, 4, f) == 4 && !memcmp(magic, "YAR1", 4)) { inputs[i].lib = 1; continue; }
        if (scan_obj(inputs[i].path, 0, size, &o)) ldie("%s: not a YOF object", inputs[i].path);
        k = add_obj(&o, inputs[i].path, 0);
        register_defs(k);
    }
    for (i = 0; i < nin; i++) if (inputs[i].lib) load_archive(inputs[i].path);
    pull_archives();
    if (entry_opt) entry_name = (char *)entry_opt;
    merge_sections();
    place_sections();
    define_section_syms();
    if (nerr) return 1;
    with_ext(imgpath, sizeof imgpath, out, ".tmi");
    make_image();
    apply_relocs();
    if (entry_name) {
        gsym_t *g = g_find(entry_name);
        if (!g || !g->defined) lerr("entry symbol '%s' is not defined", entry_name);
        else entry = gsym_address(g);
    }
    if (nerr) { remove(imgpath); return 1; }
    rimg = fopen(imgpath, "rb");
    if (!rimg) ldie("cannot read %s", imgpath);
    if (!strcmp(fmt, "hex")) { a9_snprintf(path, sizeof path, "%s.hex", out); write_hex(path); }
    else if (!strcmp(fmt, "yxe")) write_yxe(out, entry, have_stack ? stack : 0x1000);
    else if (!strcmp(fmt, "bin")) { a9_snprintf(path, sizeof path, "%s.bin", out); write_bin(path, 0); }
    else if (!strcmp(fmt, "mx")) {
        outsec_t *t = out_find(".text", 0), *b = out_find(".bss", 0);
        if (!t) ldie("mx: no .text section");
        if (entry != t->vma + 16) ldie("mx: _start is not behind the header (crt0app.o must come first)");
        memset(hdr, 0, sizeof hdr);
        hdr[0] = 'M'; hdr[1] = 'K'; hdr[2] = 1; hdr[3] = 0;
        hdr[4] = t->vma >> 8; hdr[5] = t->vma; hdr[6] = entry >> 8; hdr[7] = entry;
        hdr[10] = (b ? b->size : 0) >> 8; hdr[11] = (b ? b->size : 0);
        hdr[12] = (have_stack ? stack : 1024) >> 8; hdr[13] = (have_stack ? stack : 1024);
        write_bin(out, 1);
    }
    else { fclose(rimg); remove(imgpath); ldie("unknown format '%s'", fmt); }
    fclose(rimg);
    remove(imgpath);
    if (mapf) write_map(mapf);
    return nerr ? 1 : 0;
}
