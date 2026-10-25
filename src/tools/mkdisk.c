/* ============================================================
 * YSD9000_poc  src/tools/mkdisk.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-03  YFS volume (-a/-d).
 *   0.1.0  2026-10-09  Kernels up to 120 sectors (FUZIX port).
 *   0.1.0  2026-10-18  YFS version 2 (writable): a free-sector bitmap, allocated-sector count in rsv1, free space at the end (-f).
 * ============================================================ */
/* ysd-mkdisk : build an SD card image for the YSD8003 storage controller.
 *
 *   ysd-mkdisk -o disk.img -k kernel.bin -m kernel.map [-r romfs.bin] [-b PPN] [-K PPN] [-n name]
 *               [-a /path=hostfile]... [-d /dir]... [-f NSECTORS]   add a YFS file system volume (docs/FS.md) after the OS;
 *                                                  -f = free sectors at the end of the volume (default 2048 = 1 MB; 0 = read only, YFS v1)
 *   ysd-mkdisk -o disk.img -a /path=hostfile ...  data card: a YFS volume at LBA 0 (no OS)
 *   ysd-mkdisk -o disk.img -p NSECTORS            test-pattern disk (no OS): byte i of sector n = (7n + i) & 255
 *   ysd-mkdisk -o disk.img -z NSECTORS            all-zero disk (no OS)
 *
 * OS disk layout (512-byte sectors):
 *   LBA 0        boot block ("YOS1" header, see docs/OS.md): kernel/program locations, load frames, 16-bit
 *                word checksums of both images, name, file system volume (+64 LBA, +68 sectors); the header
 *                words sum to 0 (header checksum).
 *   LBA 1..      kernel image: logical addresses 0.. of the SORA kernel (vectors, text, rodata, initial data)
 *   next         program archive (ROMFS 'RF' format built with ysd-mkromfs -b PPN) loaded to RAM frame PPN
 * The boot loader (os/hal/sdboot.s) loads both into RAM, verifies the checksums and starts the kernel in DOS mode.
 */
#include "../common/util.h"

#define SECT 512
#define WIN  0xF0000u
static void p16(uint8_t *p, unsigned v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; }

/* ---- YFS volume builder (docs/FS.md): superblock, contiguous directories and files, 32-byte entries ---- */
typedef struct node {
    char name[16]; int is_dir, exec; struct node *kid[128]; int nkid;
    uint8_t *data; size_t size; unsigned start, dsect;
} node_t;
static node_t root = { .is_dir = 1 };
static node_t *add_node(const char *path, int is_dir)
{
    node_t *cur = &root;
    while (*path) {
        char comp[16]; int n = 0, last, i;
        while (*path == '/') path++;
        if (!*path) break;
        while (*path && *path != '/') { if (n >= 15) die("path component too long: %s", path); comp[n++] = *path++; }
        comp[n] = 0;
        while (*path == '/') path++;
        last = !*path;
        for (i = 0; i < cur->nkid; i++) if (!strcmp(cur->kid[i]->name, comp)) break;
        if (i == cur->nkid) {
            node_t *k = xcalloc(1, sizeof *k);
            if (cur->nkid >= 128) die("directory full");
            strcpy(k->name, comp); k->is_dir = last ? is_dir : 1;
            cur->kid[cur->nkid++] = k;
        }
        cur = cur->kid[i];
        if (!last && !cur->is_dir) die("%s: not a directory", comp);
    }
    return cur;
}
static unsigned yfs_next, yfs_free = 2048;
static void yfs_assign(node_t *d)
{
    d->dsect = d->nkid ? (d->nkid * 32 + 511) / 512 : 1;
    d->start = yfs_next; yfs_next += d->dsect;
    for (int i = 0; i < d->nkid; i++) {
        node_t *k = d->kid[i];
        if (k->is_dir) yfs_assign(k);
        else { k->start = yfs_next; yfs_next += (k->size + 511) / 512; }
    }
}
static void yfs_emit(node_t *d, uint8_t *v)
{
    for (int i = 0; i < d->nkid; i++) {
        node_t *k = d->kid[i];
        uint8_t *e = v + (size_t)d->start * SECT + 32 * i;
        strncpy((char *)e, k->name, 15);
        unsigned size = k->is_dir ? k->nkid * 32 : (unsigned)k->size;
        unsigned alloc = k->is_dir ? k->dsect : (unsigned)((k->size + 511) / 512);
        e[16] = k->is_dir ? 2 : 1;
        e[18] = k->exec ? 1 : 0;
        e[20] = k->start & 0xFF; e[21] = (k->start >> 8) & 0xFF; e[22] = (k->start >> 16) & 0xFF; e[23] = k->start >> 24;
        e[24] = size & 0xFF; e[25] = (size >> 8) & 0xFF; e[26] = (size >> 16) & 0xFF; e[27] = size >> 24;
        if (yfs_free) p16(e + 30, alloc);                       /* v2: allocated sectors */
        if (k->is_dir) yfs_emit(k, v);
        else if (k->size) memcpy(v + (size_t)k->start * SECT, k->data, k->size);
    }
}
/* returns the number of sectors appended to d.  Version 1 (-f 0): superblock, root, files (read only).
   Version 2: superblock, bitmap (1 bit per sector of the volume, 1 = used), root, files, then the free sectors. */
static unsigned yfs_build(buf_t *d, const char *label)
{
    unsigned bmsec = 0, used, total;
    yfs_next = 1;
    if (yfs_free) {                                      /* the bitmap covers the volume: its own size depends on the volume size */
        yfs_assign(&root);                               /* (first pass: how many sectors are in use) */
        used = yfs_next;
        total = used + yfs_free;
        bmsec = (total + 4095) / 4096;
        while ((used + bmsec + yfs_free + 4095) / 4096 > bmsec) bmsec++;
        total = used + bmsec + yfs_free;
        yfs_next = 1 + bmsec;
    }
    yfs_assign(&root);
    used = yfs_next;
    total = yfs_free ? used + yfs_free : used;
    size_t at = d->len;
    for (size_t i = 0; i < (size_t)total * SECT; i++) buf_put8(d, 0);
    uint8_t *v = d->p + at;
    memcpy(v, "YFS1", 4);
    p16(v + 4, yfs_free ? 2 : 1);
    p16(v + 8, total & 0xFFFF); p16(v + 10, total >> 16);
    p16(v + 12, root.start & 0xFFFF); p16(v + 14, root.start >> 16);
    p16(v + 16, root.dsect);
    if (yfs_free) {
        p16(v + 20, 1 & 0xFFFF); p16(v + 22, 0);         /* bitmap start (volume relative) and sectors */
        p16(v + 24, bmsec);
    }
    strncpy((char *)v + 32, label, 31);
    yfs_emit(&root, v);
    if (yfs_free) {
        uint8_t *bm = v + SECT;
        for (unsigned i = 0; i < used; i++) bm[i >> 3] |= 1 << (i & 7);
        for (unsigned i = total; i < bmsec * 4096; i++) bm[i >> 3] |= 1 << (i & 7);     /* bits past the end of the volume: used */
    }
    return total;
}

static unsigned sum16(const uint8_t *p, size_t n) { unsigned s = 0; for (size_t i = 0; i + 1 < n; i += 2) s += p[i] | (p[i + 1] << 8); return s & 0xFFFF; }

int main(int argc, char **argv)
{
    ysd_version_check(argc, argv, "ysd-mkdisk");
    const char *out = "disk.img", *kfile = NULL, *mapf = NULL, *rfile = NULL, *name = "SORA";
    unsigned pppn = 0x50, kppn = 0, pattern = 0, zero = 0, nfiles = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "-k") && i + 1 < argc) kfile = argv[++i];
        else if (!strcmp(argv[i], "-m") && i + 1 < argc) mapf = argv[++i];
        else if (!strcmp(argv[i], "-r") && i + 1 < argc) rfile = argv[++i];
        else if (!strcmp(argv[i], "-b") && i + 1 < argc) pppn = strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "-K") && i + 1 < argc) kppn = strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "-n") && i + 1 < argc) name = argv[++i];
        else if (!strcmp(argv[i], "-p") && i + 1 < argc) pattern = strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "-z") && i + 1 < argc) zero = strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "-a") && i + 1 < argc) {
            char *arg = argv[++i], *eq = strchr(arg, '=');
            size_t n;
            if (!eq) die("-a expects /path=hostfile");
            *eq = 0;
            uint8_t *b = (uint8_t *)read_file(eq + 1, &n);
            if (!b) die("cannot read %s", eq + 1);
            node_t *f = add_node(arg, 0);
            f->data = b; f->size = n; f->exec = n >= 2 && b[0] == 'Y' && b[1] == 'X'; nfiles++;
        }
        else if (!strcmp(argv[i], "-d") && i + 1 < argc) { add_node(argv[++i], 1); nfiles++; }
        else if (!strcmp(argv[i], "-f") && i + 1 < argc) yfs_free = strtoul(argv[++i], NULL, 0);
        else die("usage: ysd-mkdisk -o disk.img -k kernel.bin -m kernel.map [-r romfs.bin] [-b PPN] [-K PPN] [-n name]\n"
                 "       ysd-mkdisk -o disk.img -p NSECTORS | -z NSECTORS");
    }
    buf_t d = {0};
    if (!pattern && !zero && !kfile && nfiles) {                 /* data card: YFS volume at LBA 0 */
        unsigned n = yfs_build(&d, "YFS data card");
        fprintf(stderr, "mkdisk: YFS volume at LBA 0, %u sectors\n", n);
    } else if (pattern || zero) {
        unsigned n = pattern ? pattern : zero;
        for (unsigned s = 0; s < n; s++) for (unsigned i = 0; i < SECT; i++) buf_put8(&d, pattern ? (uint8_t)(7 * s + i) : 0);
    } else {
        if (!kfile || !mapf) die("-k and -m are required for an OS disk");
        size_t kn, mn;
        uint8_t *kb = (uint8_t *)read_file(kfile, &kn);
        char *mt = read_file(mapf, &mn);
        if (!kb || !mt) die("cannot read kernel image or map");
        unsigned kend = 0, entry = 0; int have_entry = 0;
        for (char *l = strtok(mt, "\n"); l; l = strtok(NULL, "\n")) {
            char nm[128], sec[64], ty; unsigned a, vma, lma, size;
            if (sscanf(l, "# section %63s vma=%x lma=%x size=%u", sec, &vma, &lma, &size) == 4) {
                if (strstr(l, " bss") || !strcmp(sec, ".boot") || lma < WIN || lma >= WIN + 0xF000 || !size) continue;
                if (lma - WIN + size > kend) kend = lma - WIN + size;
            } else if (sscanf(l, "%x %c %127s", &a, &ty, nm) == 3 && !strcmp(nm, "__kstart")) { entry = a; have_entry = 1; }
        }
        if (!kend || !have_entry) die("%s: no kernel sections or no __kstart symbol", mapf);
        if (kend > kn) die("kernel image (%u bytes) is longer than %s (%zu)", kend, kfile, kn);
        unsigned ksect = (kend + SECT - 1) / SECT, kfr = (ksect + 7) / 8;
        if (kend > 0xF000) die("kernel too large: %u bytes (limit 0xF000 = 120 sectors; the loader maps frames 0-6, a larger kernel maps the rest itself)", kend);
        uint8_t *rb = NULL; size_t rn = 0; unsigned psect = 0, pfr = 0;
        if (rfile) {
            rb = (uint8_t *)read_file(rfile, &rn);
            if (!rb) die("cannot read %s", rfile);
            psect = (rn + SECT - 1) / SECT; pfr = (psect + 7) / 8;
        }
        if (kppn + kfr > pppn || pppn + pfr > 0x80) die("RAM frames overlap or exceed RAM: kernel %u..%u, programs %u..%u", kppn, kppn + kfr, pppn, pppn + pfr);
        buf_t k = {0}, p = {0};
        buf_put(&k, kb, kend); while (k.len % SECT) buf_put8(&k, 0);
        if (rb) { buf_put(&p, rb, rn); while (p.len % SECT) buf_put8(&p, 0); }
        uint8_t h[SECT]; memset(h, 0, sizeof h);
        memcpy(h, "YOS1", 4);
        p16(h + 4, 1);                                       /* header version */
        p16(h + 8, 1); p16(h + 10, 0);                       /* kernel LBA */
        p16(h + 12, ksect); p16(h + 14, sum16(k.p, k.len));
        p16(h + 16, kppn); p16(h + 18, entry);
        p16(h + 20, 1 + ksect); p16(h + 22, 0);              /* program archive LBA */
        p16(h + 24, psect); p16(h + 26, p.len ? sum16(p.p, p.len) : 0); p16(h + 28, pppn);
        strncpy((char *)h + 32, name, 31);
        buf_t fsv = {0}; unsigned fsn = 0, fslba = 1 + ksect + psect;
        if (nfiles) {
            fsn = yfs_build(&fsv, "YFS on OS card");
            p16(h + 64, fslba & 0xFFFF); p16(h + 66, fslba >> 16); p16(h + 68, fsn);
        }
        p16(h + 510, (0x10000 - sum16(h, SECT)) & 0xFFFF);   /* header words sum to 0 */
        buf_put(&d, h, SECT); buf_put(&d, k.p, k.len); if (p.len) buf_put(&d, p.p, p.len);
        if (fsn) buf_put(&d, fsv.p, fsv.len);
        fprintf(stderr, "mkdisk: kernel %u bytes (%u sectors) -> frames 0x%X..0x%X entry %04X; programs %zu bytes (%u sectors) -> frames 0x%X..0x%X; %zu sectors total\n",
                kend, ksect, kppn, kppn + kfr - 1, entry, rn, psect, pppn, pppn + pfr - 1, d.len / SECT);
    }
    FILE *f = fopen(out, "wb");
    if (!f) die("cannot write %s", out);
    fwrite(d.p, 1, d.len, f);
    fclose(f);
    return 0;
}
