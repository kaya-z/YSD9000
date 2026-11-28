/* ============================================================
 * YSD9000_poc  src/ld/ld.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* ysd-ld : YSD9000_poc linker.
 *
 * Links YOF1 objects (from ysd-as, ysd-cc, ysd-forth, ...) and YAR1 archives.
 * Output: Intel HEX (physical load image), YXE user executable, flat binary, map file.
 *
 * Linker script (very small language, see docs/TOOLCHAIN.md):
 *     window  0xF0000                       default LMA = window + VMA
 *     entry   _start
 *     define  __stack_top 0xC000
 *     place   .vectors at 0x0000
 *     place   .text    after .vectors
 *     place   .data    at 0x8000 load-after .text
 *     place   .bss     after .data align 2
 */
#include "../common/yof.h"
#include <stdbool.h>
#include <ctype.h>

typedef struct insec {
    yof_t *obj; int idx;
    uint32_t off;                       /* offset inside output section */
    struct outsec *out;
} insec_t;

typedef struct outsec {
    char *name;
    uint32_t flags, align, size;
    uint32_t vma, lma;
    int placed;
    uint8_t *data;
    insec_t **in; int nin;
    /* script */
    int has_at, has_after, has_load, has_loadafter, user_align;
    uint32_t at, load, palign;
    char *after, *loadafter;
} outsec_t;

typedef struct gsym {
    char *name;
    int defined;                        /* 1 defined, 0 undefined */
    int weak;
    yof_t *obj; int symidx;             /* defining symbol */
    int common; uint32_t csize, calign;
    int32_t secidx;                     /* for abs/common */
    uint32_t addr;
    int is_abs;
    insec_t *isec;
    struct gsym *next;
} gsym_t;

typedef struct {
    yof_t *o; int *keep;                /* per-section map into insec */
    insec_t **secmap;
    int from_lib;
} obj_t;

static obj_t *objs; static int nobj;
static outsec_t **outs; static int nout;
static char *window_s; static uint32_t window;
static char *entry_name;
typedef struct { char *name; uint32_t val; } def_t;
static def_t *defs; static int ndefs;
static int nerr;
static int opt_nowarn;

#define HASH 4096
static gsym_t *gtab[HASH];
static unsigned hash(const char *s) { unsigned h = 5381; while (*s) h = h * 33 + (unsigned char)*s++; return h % HASH; }
static gsym_t *g_find(const char *n)
{
    for (gsym_t *g = gtab[hash(n)]; g; g = g->next) if (!strcmp(g->name, n)) return g;
    return NULL;
}
static gsym_t *g_get(const char *n)
{
    gsym_t *g = g_find(n);
    if (g) return g;
    g = xcalloc(1, sizeof *g);
    g->name = xstrdup(n);
    unsigned h = hash(n);
    g->next = gtab[h]; gtab[h] = g;
    return g;
}

static void lerr(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "ysd-ld: error: ");
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    nerr++;
}

static outsec_t *out_find(const char *name, int create)
{
    for (int i = 0; i < nout; i++) if (!strcmp(outs[i]->name, name)) return outs[i];
    if (!create) return NULL;
    outsec_t *o = xcalloc(1, sizeof *o);
    o->name = xstrdup(name);
    o->align = 1;
    outs = xrealloc(outs, sizeof(outsec_t *) * (nout + 1));
    outs[nout++] = o;
    return o;
}

/* ---------------------------------------------------------------- script */
static void parse_script(const char *path)
{
    char *t = read_file(path, NULL);
    if (!t) die("cannot read linker script %s", path);
    int ln = 0;
    char *sv1;
    for (char *line = strtok_r(t, "\n", &sv1); line; line = strtok_r(NULL, "\n", &sv1)) {
        ln++;
        char *c = strchr(line, '#');
        if (c) *c = 0;
        char *tok[16]; int n = 0;
        char *sv2;
        for (char *p = strtok_r(line, " \t\r", &sv2); p && n < 16; p = strtok_r(NULL, " \t\r", &sv2)) tok[n++] = p;
        if (!n) continue;
        if (!strcmp(tok[0], "window") && n >= 2) window = strtoul(tok[1], NULL, 0);
        else if (!strcmp(tok[0], "entry") && n >= 2) entry_name = xstrdup(tok[1]);
        else if (!strcmp(tok[0], "define") && n >= 3) {
            defs = xrealloc(defs, sizeof(def_t) * (ndefs + 1));
            defs[ndefs].name = xstrdup(tok[1]); defs[ndefs].val = strtoul(tok[2], NULL, 0); ndefs++;
        } else if (!strcmp(tok[0], "place") && n >= 3) {
            outsec_t *o = out_find(tok[1], 1);
            for (int i = 2; i < n; i++) {
                if (!strcmp(tok[i], "at") && i + 1 < n) { o->has_at = 1; o->at = strtoul(tok[++i], NULL, 0); }
                else if (!strcmp(tok[i], "after") && i + 1 < n) { o->has_after = 1; o->after = xstrdup(tok[++i]); }
                else if (!strcmp(tok[i], "load") && i + 1 < n) { o->has_load = 1; o->load = strtoul(tok[++i], NULL, 0); }
                else if (!strcmp(tok[i], "load-after") && i + 1 < n) { o->has_loadafter = 1; o->loadafter = xstrdup(tok[++i]); }
                else if (!strcmp(tok[i], "align") && i + 1 < n) { o->user_align = 1; o->palign = strtoul(tok[++i], NULL, 0); }
                else die("%s:%d: bad place clause '%s'", path, ln, tok[i]);
            }
        } else die("%s:%d: syntax error in linker script", path, ln);
    }
}

/* --------------------------------------------------------------- loading */
static void add_obj(yof_t *o, int lib)
{
    objs = xrealloc(objs, sizeof(obj_t) * (nobj + 1));
    objs[nobj].o = o; objs[nobj].from_lib = lib;
    objs[nobj].secmap = xcalloc(o->nsec + 1, sizeof(insec_t *));
    nobj++;
}

/* register global definitions of object k; returns nothing. Undefined refs are handled later. */
static void register_defs(int k)
{
    yof_t *o = objs[k].o;
    for (int i = 0; i < o->nsym; i++) {
        yof_sym_t *y = &o->sym[i];
        if (y->bind == BIND_LOCAL || y->sect == SYM_UNDEF) continue;
        gsym_t *g = g_get(y->name);
        if (y->sect == SYM_COMMON) {
            if (g->defined && !g->common) continue;           /* real definition wins */
            if (!g->defined) { g->defined = 1; g->common = 1; g->obj = o; g->symidx = i; }
            if (y->size > g->csize) g->csize = y->size;
            if (y->value > g->calign) g->calign = y->value;
            continue;
        }
        int weak = y->bind == BIND_WEAK;
        if (g->defined && !g->common) {
            if (!weak && !g->weak) { lerr("multiple definition of '%s' (%s and %s)", y->name, g->obj->name, o->name); continue; }
            if (weak) continue;                               /* keep existing */
        }
        g->defined = 1; g->common = 0; g->weak = weak; g->obj = o; g->symidx = i;
    }
}

static int is_undef_needed(const char *name)
{
    gsym_t *g = g_find(name);
    return !g || !g->defined;
}

/* archives: pull members that define needed symbols; repeated over all archives until nothing changes */
typedef struct { yar_t *a; yof_t **mo; int *used; const char *path; } arch_t;
static arch_t *archs; static int narch;

static void load_archive(const char *path)
{
    archs = xrealloc(archs, sizeof(arch_t) * (narch + 1));
    arch_t *r = &archs[narch++];
    r->path = path;
    r->a = yar_read_file(path);
    r->used = xcalloc(r->a->n + 1, sizeof(int));
    r->mo = xcalloc(r->a->n + 1, sizeof(yof_t *));
    for (int i = 0; i < r->a->n; i++) r->mo[i] = yof_read_mem(r->a->m[i].data, r->a->m[i].len, xsprintf("%s(%s)", path, r->a->m[i].name));
}

static bool member_needed(yof_t *m)
{
    for (int s = 0; s < m->nsym; s++) {
        yof_sym_t *y = &m->sym[s];
        if (y->bind == BIND_LOCAL || y->sect == SYM_UNDEF) continue;
        for (int k = 0; k < nobj; k++)
            for (int q = 0; q < objs[k].o->nsym; q++) {
                yof_sym_t *u = &objs[k].o->sym[q];
                if (u->sect == SYM_UNDEF && !strcmp(u->name, y->name) && is_undef_needed(y->name)) return true;
            }
    }
    return false;
}

static void pull_archives(void)
{
    for (bool changed = true; changed;) {
        changed = false;
        for (int x = 0; x < narch; x++)
            for (int i = 0; i < archs[x].a->n; i++) {
                if (archs[x].used[i] || !member_needed(archs[x].mo[i])) continue;
                archs[x].used[i] = 1; changed = true;
                add_obj(archs[x].mo[i], 1);
                register_defs(nobj - 1);
            }
    }
}

/* ---------------------------------------------------------------- layout */
static uint32_t alignup(uint32_t v, uint32_t a) { return a > 1 ? (v + a - 1) / a * a : v; }

static void merge_sections(void)
{
    /* create output sections in order of first appearance (unless declared in script) */
    for (int k = 0; k < nobj; k++) {
        yof_t *o = objs[k].o;
        for (int s = 0; s < o->nsec; s++) {
            yof_sec_t *is = &o->sec[s];
            outsec_t *os = out_find(is->name, 1);
            if (!os->nin && !os->flags) os->flags = is->flags;
            if ((os->flags & SF_BSS) != (is->flags & SF_BSS) && is->size)
                lerr("section '%s' mixes bss and initialised contributions (%s)", is->name, o->name);
            os->flags |= is->flags & (SF_EXEC | SF_WRITE);
            if (is->flags & SF_BSS) os->flags |= SF_BSS;
            if (is->align > os->align) os->align = is->align;
            insec_t *in = xcalloc(1, sizeof *in);
            in->obj = o; in->idx = s; in->out = os;
            in->off = alignup(os->size, is->align ? is->align : 1);
            os->size = in->off + is->size;
            os->in = xrealloc(os->in, sizeof(insec_t *) * (os->nin + 1));
            os->in[os->nin++] = in;
            objs[k].secmap[s] = in;
        }
    }
    /* common symbols go to .bss */
    outsec_t *bss = NULL;
    for (int h = 0; h < HASH; h++)
        for (gsym_t *g = gtab[h]; g; g = g->next) {
            if (!g->defined || !g->common) continue;
            if (!bss) { bss = out_find(".bss", 1); bss->flags |= SF_WRITE | SF_BSS; }
            uint32_t al = g->calign ? g->calign : 2;
            g->addr = alignup(bss->size, al);
            bss->size = g->addr + g->csize;
            if (al > bss->align) bss->align = al;
            g->isec = (insec_t *)bss;              /* marker: common lives in bss at offset addr */
        }
    for (int i = 0; i < nout; i++) {
        outsec_t *o = outs[i];
        o->data = xcalloc(o->size + 1, 1);
        for (int j = 0; j < o->nin; j++) {
            yof_sec_t *is = &o->in[j]->obj->sec[o->in[j]->idx];
            if (!(is->flags & SF_BSS)) memcpy(o->data + o->in[j]->off, is->data, is->size);
        }
    }
}

static void place_sections(void)
{
    uint32_t endv = 0, endl = window;
    int have = 0;
    outsec_t *prev = NULL;
    for (int i = 0; i < nout; i++) {
        outsec_t *o = outs[i];
        uint32_t al = o->align;
        if (o->user_align && o->palign > al) al = o->palign;
        if (o->has_at) { o->vma = alignup(o->at, al); }
        else if (o->has_after) {
            outsec_t *p = out_find(o->after, 0);
            if (!p || !p->placed) { lerr("section '%s': 'after %s' refers to an unplaced section", o->name, o->after); continue; }
            o->vma = alignup(p->vma + p->size, al);
        } else { o->vma = alignup(have ? endv : 0x0100, al); }
        if (o->has_load) o->lma = o->load;
        else if (o->has_loadafter) {
            outsec_t *p = out_find(o->loadafter, 0);
            if (!p || !p->placed) { lerr("section '%s': 'load-after %s' refers to an unplaced section", o->name, o->loadafter); continue; }
            o->lma = alignup(p->lma + (p->flags & SF_BSS ? 0 : p->size), al);
        } else if (o->has_after && !o->has_at) {
            outsec_t *p = out_find(o->after, 0);
            o->lma = alignup(p->lma + (p->flags & SF_BSS ? 0 : p->size), al);
            if (o->vma - p->vma != o->lma - p->lma) o->lma = o->vma + window;
        } else o->lma = o->vma + window;
        o->placed = 1;
        have = 1;
        endv = o->vma + o->size;
        endl = o->lma + o->size;
        prev = o;
        if (o->vma + o->size > 0x10000) lerr("section '%s' exceeds the 64KB logical address space (vma=%04X size=%u)", o->name, o->vma, o->size);
    }
    (void)prev; (void)endl;
}

/* -------------------------------------------------------------- symbols */
static void define_section_syms(void)
{
    for (int i = 0; i < nout; i++) {
        outsec_t *o = outs[i];
        const char *n = o->name[0] == '.' ? o->name + 1 : o->name;
        char *a = xsprintf("__%s_start", n), *b = xsprintf("__%s_end", n), *c = xsprintf("__%s_load", n), *d = xsprintf("__%s_size", n);
        /* __x_load is the load address as seen through the boot window (lma - window) */
        struct { char *nm; uint32_t v; } l[4] = { { a, o->vma }, { b, o->vma + o->size }, { c, o->lma - window }, { d, o->size } };
        for (int k = 0; k < 4; k++) {
            /* both the assembler spelling (__x_start) and the C spelling (___x_start = C name __x_start) */
            gsym_t *g = g_get(l[k].nm);
            if (!g->defined) { g->defined = 1; g->is_abs = 1; g->addr = l[k].v; }
            gsym_t *g2 = g_get(xsprintf("_%s", l[k].nm));
            if (!g2->defined) { g2->defined = 1; g2->is_abs = 1; g2->addr = l[k].v; }
        }
    }
    for (int i = 0; i < ndefs; i++) {
        gsym_t *g = g_get(defs[i].name);
        g->defined = 1; g->is_abs = 1; g->addr = defs[i].val; g->common = 0;
        g = g_get(xsprintf("_%s", defs[i].name));
        g->defined = 1; g->is_abs = 1; g->addr = defs[i].val; g->common = 0;
    }
}

static uint32_t sym_addr_in_obj(int k, int symidx, int *ok);

static uint32_t gsym_address(gsym_t *g)
{
    if (g->is_abs) return g->addr;
    if (g->common) return ((outsec_t *)g->isec)->vma + g->addr;
    yof_sym_t *y = &g->obj->sym[g->symidx];
    if (y->sect == SYM_ABS) return y->value;
    for (int k = 0; k < nobj; k++) if (objs[k].o == g->obj) {
        insec_t *in = objs[k].secmap[y->sect];
        return in->out->vma + in->off + y->value;
    }
    return 0;
}

static int obj_index(yof_t *o) { for (int k = 0; k < nobj; k++) if (objs[k].o == o) return k; return -1; }

/* resolve symbol 'symidx' of object k to an address */
static uint32_t resolve(int k, int symidx, int *ok)
{
    yof_t *o = objs[k].o;
    yof_sym_t *y = &o->sym[symidx];
    *ok = 1;
    if (y->bind == BIND_LOCAL || (y->sect != SYM_UNDEF && y->sect != SYM_COMMON && 0)) {
        if (y->sect == SYM_ABS) return y->value;
        if (y->sect >= 0) { insec_t *in = objs[k].secmap[y->sect]; return in->out->vma + in->off + y->value; }
    }
    gsym_t *g = g_find(y->name);
    if (!g || !g->defined) {
        if (y->bind == BIND_WEAK) return 0;
        *ok = 0;
        return 0;
    }
    return gsym_address(g);
}

static void apply_relocs(void)
{
    for (int k = 0; k < nobj; k++) {
        yof_t *o = objs[k].o;
        for (int i = 0; i < o->nrel; i++) {
            yof_rel_t *r = &o->rel[i];
            insec_t *in = objs[k].secmap[r->sect];
            outsec_t *os = in->out;
            if (os->flags & SF_BSS) { lerr("relocation in bss section '%s' (%s)", os->name, o->name); continue; }
            int ok;
            uint32_t S = resolve(k, r->sym, &ok);
            if (!ok) { lerr("undefined symbol '%s' (referenced from %s)", o->sym[r->sym].name, o->name); continue; }
            int32_t val = (int32_t)S + r->addend;
            uint32_t off = in->off + r->off;
            uint32_t P = os->vma + off;
            uint8_t *d = os->data + off;
            switch (r->type) {
            case R_ABS16:
                if (val < -32768 || val > 65535) lerr("%s: address %d out of 16-bit range (%s)", o->name, val, o->sym[r->sym].name);
                d[0] = val & 0xFF; d[1] = (val >> 8) & 0xFF;
                break;
            case R_ABS8:
                if (val < -128 || val > 255) lerr("%s: value %d does not fit in a byte", o->name, val);
                d[0] = val & 0xFF;
                break;
            case R_PCREL16: {
                int32_t dd = val - (int32_t)(P + 2);
                if (dd < -32768 || dd > 32767) lerr("%s: pc-relative target out of range", o->name);
                d[0] = dd & 0xFF; d[1] = (dd >> 8) & 0xFF;
                break;
            }
            case R_BR9: {
                int32_t dd = val - (int32_t)(P + 2);
                if (dd & 1) lerr("%s: branch to odd address", o->name);
                dd /= 2;
                if (dd < -256 || dd > 255) lerr("%s: short branch out of range (use jmp)", o->name);
                uint16_t w = d[0] | (d[1] << 8);
                w = (w & ~0x1FF) | (dd & 0x1FF);
                d[0] = w & 0xFF; d[1] = w >> 8;
                break;
            }
            default: lerr("unknown relocation type %d", r->type);
            }
        }
    }
}

/* --------------------------------------------------------------- output */
static void hexrec(FILE *f, int type, uint32_t addr, const uint8_t *d, int n)
{
    int sum = n + ((addr >> 8) & 0xFF) + (addr & 0xFF) + type;
    fprintf(f, ":%02X%04X%02X", n, addr & 0xFFFF, type);
    for (int i = 0; i < n; i++) { fprintf(f, "%02X", d[i]); sum += d[i]; }
    fprintf(f, "%02X\n", (-sum) & 0xFF);
}
static int cmp_lma(const void *a, const void *b)
{
    const outsec_t *x = *(outsec_t *const *)a, *y = *(outsec_t *const *)b;
    return x->lma < y->lma ? -1 : x->lma > y->lma;
}
static void write_hex(const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) die("cannot write %s", path);
    outsec_t **v = xmalloc(sizeof(outsec_t *) * (nout + 1));
    int n = 0;
    for (int i = 0; i < nout; i++) if (!(outs[i]->flags & SF_BSS) && outs[i]->size) v[n++] = outs[i];
    qsort(v, n, sizeof *v, cmp_lma);
    for (int i = 1; i < n; i++)
        if (v[i - 1]->lma + v[i - 1]->size > v[i]->lma)
            lerr("load addresses of '%s' and '%s' overlap", v[i - 1]->name, v[i]->name);
    uint32_t curhi = 0xFFFFFFFF;
    for (int i = 0; i < n; i++) {
        outsec_t *o = v[i];
        for (uint32_t a = 0; a < o->size;) {
            uint32_t pa = o->lma + a;
            if ((pa >> 16) != curhi) {
                curhi = pa >> 16;
                uint8_t b[2] = { curhi >> 8, curhi & 0xFF };
                hexrec(f, 4, 0, b, 2);
            }
            uint32_t n2 = o->size - a;
            if (n2 > 16) n2 = 16;
            if (((pa & 0xFFFF) + n2) > 0x10000) n2 = 0x10000 - (pa & 0xFFFF);
            hexrec(f, 0, pa & 0xFFFF, o->data + a, n2);
            a += n2;
        }
    }
    hexrec(f, 1, 0, NULL, 0);
    fclose(f);
}

static void write_bin(const char *path)
{
    uint32_t lo = 0xFFFFFFFF, hi = 0;
    for (int i = 0; i < nout; i++) if (!(outs[i]->flags & SF_BSS) && outs[i]->size) {
        if (outs[i]->lma < lo) lo = outs[i]->lma;
        if (outs[i]->lma + outs[i]->size > hi) hi = outs[i]->lma + outs[i]->size;
    }
    if (lo > hi) lo = hi = 0;
    uint8_t *img = xcalloc(hi - lo + 1, 1);
    for (int i = 0; i < nout; i++) if (!(outs[i]->flags & SF_BSS)) memcpy(img + outs[i]->lma - lo, outs[i]->data, outs[i]->size);
    FILE *f = fopen(path, "wb");
    if (!f) die("cannot write %s", path);
    fwrite(img, 1, hi - lo, f);
    fclose(f);
}

/* YXE: 16-byte header + text segment bytes + data segment bytes */
static void p16(uint8_t *p, uint16_t v) { p[0] = v & 0xFF; p[1] = v >> 8; }
static void write_yxe(const char *path, uint32_t entry, uint32_t stack)
{
    uint32_t tlo = 0xFFFF, thi = 0, dlo = 0xFFFF, dhi = 0, dfile = 0;
    for (int i = 0; i < nout; i++) {
        outsec_t *o = outs[i];
        if (!o->size) continue;
        if (o->flags & SF_WRITE) { if (o->vma < dlo) dlo = o->vma; if (o->vma + o->size > dhi) dhi = o->vma + o->size; }
        else { if (o->vma < tlo) tlo = o->vma; if (o->vma + o->size > thi) thi = o->vma + o->size; }
    }
    if (tlo > thi) tlo = thi = 0;
    if (dlo > dhi) dlo = dhi = 0;
    for (int i = 0; i < nout; i++) {
        outsec_t *o = outs[i];
        if (o->size && (o->flags & SF_WRITE) && !(o->flags & SF_BSS) && o->vma + o->size > dlo + dfile) dfile = o->vma + o->size - dlo;
    }
    uint8_t *t = xcalloc(thi - tlo + 1, 1), *d = xcalloc(dfile + 1, 1);
    for (int i = 0; i < nout; i++) {
        outsec_t *o = outs[i];
        if (!o->size || (o->flags & SF_BSS)) continue;
        if (o->flags & SF_WRITE) memcpy(d + o->vma - dlo, o->data, o->size);
        else memcpy(t + o->vma - tlo, o->data, o->size);
    }
    uint8_t h[16] = { 'Y', 'X' };
    p16(h + 2, entry); p16(h + 4, tlo); p16(h + 6, thi - tlo);
    p16(h + 8, dlo); p16(h + 10, dfile); p16(h + 12, dhi - dlo); p16(h + 14, stack);
    FILE *f = fopen(path, "wb");
    if (!f) die("cannot write %s", path);
    fwrite(h, 1, 16, f); fwrite(t, 1, thi - tlo, f); fwrite(d, 1, dfile, f);
    fclose(f);
}

static void write_map(const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) die("cannot write %s", path);
    fprintf(f, "# ysd-ld map\n");
    for (int i = 0; i < nout; i++)
        fprintf(f, "# section %-10s vma=%04X lma=%05X size=%-5u %s\n", outs[i]->name, outs[i]->vma, outs[i]->lma, outs[i]->size,
                outs[i]->flags & SF_BSS ? "bss" : outs[i]->flags & SF_EXEC ? "code" : "data");
    for (int k = 0; k < nobj; k++) {
        yof_t *o = objs[k].o;
        for (int i = 0; i < o->nsym; i++) {
            yof_sym_t *y = &o->sym[i];
            if (y->sect < 0 || y->name[0] == '.' ) continue;
            insec_t *in = objs[k].secmap[y->sect];
            char ty = in->out->flags & SF_EXEC ? 'T' : in->out->flags & SF_BSS ? 'B' : 'D';
            if (y->bind == BIND_LOCAL) ty = tolower(ty);
            fprintf(f, "%04X %c %s\n", in->out->vma + in->off + y->value, ty, y->name);
        }
    }
    for (int h = 0; h < HASH; h++)
        for (gsym_t *g = gtab[h]; g; g = g->next)
            if (g->defined && (g->common || g->is_abs)) fprintf(f, "%04X %c %s\n", gsym_address(g) & 0xFFFF, g->common ? 'B' : 'A', g->name);
    fclose(f);
}

int main(int argc, char **argv)
{
    ysd_version_check(argc, argv, "ysd-ld");
    const char *out = "a", *fmt = "hex", *script = NULL, *mapf = NULL, *entry_opt = NULL;
    uint32_t stack = 0x2000;          /* YXE header word 14: the stack size in bytes (SORA: 0x1000 = 1 page, 0x2000 = 2 pages: the loader maps that many) */
    char **libdirs = NULL; int nlibdirs = 0;
    typedef struct { char *path; int lib; } inp_t;
    inp_t *inputs = NULL; int nin = 0;
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "-o") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(a, "-f") && i + 1 < argc) fmt = argv[++i];
        else if (!strcmp(a, "-T") && i + 1 < argc) script = argv[++i];
        else if (!strcmp(a, "-m") && i + 1 < argc) mapf = argv[++i];
        else if (!strcmp(a, "-e") && i + 1 < argc) entry_opt = argv[++i];
        else if (!strcmp(a, "-s") && i + 1 < argc) stack = strtoul(argv[++i], NULL, 0);
        else if (!strncmp(a, "-L", 2)) { libdirs = xrealloc(libdirs, sizeof(char *) * (nlibdirs + 1)); libdirs[nlibdirs++] = a[2] ? a + 2 : argv[++i]; }
        else if (!strncmp(a, "-l", 2)) {
            const char *nm = a[2] ? a + 2 : argv[++i];
            char *found = NULL;
            for (int k = 0; k < nlibdirs && !found; k++) {
                char *p = xsprintf("%s/lib%s.a", libdirs[k], nm);
                FILE *t = fopen(p, "rb");
                if (t) { fclose(t); found = p; }
            }
            if (!found) die("cannot find -l%s", nm);
            inputs = xrealloc(inputs, sizeof(inp_t) * (nin + 1)); inputs[nin].path = found; inputs[nin++].lib = 1;
        }
        else if (!strcmp(a, "-w")) opt_nowarn = 1;
        else if (a[0] == '-' && a[1]) die("unknown option %s\nusage: ysd-ld [-V] [-T script] [-f hex|yxe|bin] [-o out] [-m map] [-e entry] [-Ldir -lname] objs...", a);
        else {
            inputs = xrealloc(inputs, sizeof(inp_t) * (nin + 1));
            inputs[nin].path = a; inputs[nin].lib = 0; nin++;
        }
    }
    if (!nin) die("usage: ysd-ld [-V] [-T script] [-f hex|yxe|bin] [-o out] [-m map] [-e entry] objs...");
    if (script) parse_script(script);
    /* objects first, then archives (so archives only supply what is needed) */
    for (int i = 0; i < nin; i++) {
        if (inputs[i].lib) continue;
        size_t n; char *b = read_file(inputs[i].path, &n);
        if (!b) die("cannot read %s", inputs[i].path);
        if (yof_is_archive((uint8_t *)b, n)) { inputs[i].lib = 1; free(b); continue; }
        add_obj(yof_read_mem((uint8_t *)b, n, inputs[i].path), 0);
        register_defs(nobj - 1);
    }
    for (int i = 0; i < nin; i++) if (inputs[i].lib) load_archive(inputs[i].path);
    pull_archives();
    if (entry_opt) entry_name = (char *)entry_opt;
    merge_sections();
    place_sections();
    define_section_syms();
    if (nerr) return 1;
    apply_relocs();
    uint32_t entry = 0;
    if (entry_name) {
        gsym_t *g = g_find(entry_name);
        if (!g || !g->defined) lerr("entry symbol '%s' is not defined", entry_name);
        else entry = gsym_address(g);
    }
    if (nerr) return 1;
    if (!strcmp(fmt, "hex")) write_hex(xsprintf("%s.hex", out));
    else if (!strcmp(fmt, "yxe")) write_yxe(xsprintf("%s", out), entry, stack);
    else if (!strcmp(fmt, "bin")) write_bin(xsprintf("%s.bin", out));
    else die("unknown format '%s'", fmt);
    if (mapf) write_map(mapf);
    return nerr ? 1 : 0;
}
