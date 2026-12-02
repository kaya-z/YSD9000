/* ============================================================
 * YSD9000_poc  os/user/fs.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-04  /rom: the ROM program archive as a directory, FS_PROG, ROM exec.
 *   0.1.0  2026-10-25  do_exec loads the program with sbrk (its exact size) instead of malloc (pages): a program of 26 KB (jwp) fits.
 *   0.1.0  2026-10-18  YFS version 2: writing (create, write, truncate, unlink, rename, statfs) on a YSD8003A card.
 * ============================================================ */
/* YFS file system server.  Reads the YFS volume on the SD card through the block driver (sdrv),
 * serves stat / read / readdir to any client and loads executables: FS_EXEC reads a YXE file into this server's
 * heap and asks the kernel (SYS_EXEC) to create a task from it.  Needs F_SPAWN.  Format: docs/FS.md.
 *
 * The program archive (ROM or the copy loaded from the SD card) appears as the directory /rom: one file per program, in the
 * order of the archive (entry rsv0 = the program id).  It needs no card; the kernel only offers the archive's bytes
 * (SYS_ROMREAD), this server parses the directory.  FS_PROG turns a program name into its id, FS_EXEC /rom/<name> starts it.
 *
 * The volume is found at LBA 0 ("YFS1" superblock) or, on an OS disk, at the LBA recorded in the "YOS1" boot block
 * (+64 LBA low, +66 LBA high, +68 sectors).  Clients pass an fs_req_t in their own memory; request, path and data
 * move with SYS_GETDATA / SYS_PUTDATA while the client is blocked in its call.
 *
 * Writing (YFS version 2, docs/FS.md): every file and directory is a contiguous run of sectors; a bitmap (1 bit per sector of the
 * volume) says which sectors are in use.  A file that outgrows its run is extended in place when the sectors behind it are free,
 * otherwise it is copied to a bigger free run.  Directory entries are 32 bytes; a deleted entry keeps its slot (type FS_T_DEL).
 * The order of writes keeps the volume usable after a reset: new space is marked in the bitmap first, data next, then the
 * directory entry, and freed space is released last (a crash can leak sectors, it cannot hand one sector to two files).
 * Version 1 volumes and cards that cannot write (YSD8003, write protected) are read only (FS_EROFS). */
#include <stdlib.h>
#include <string.h>
#include "ysdos.h"

#define PATH_MAX 64
#define EXEC_MAX 0x7000UL                       /* largest loadable file: text + data must fit below D000 anyway */

#define ROM_MAX 31
static unsigned char romdir[4 + 16 * ROM_MAX];                   /* the archive directory: 'RF', count, 16-byte entries */
static int rom_ok = -1;                                          /* -1 not read yet, 0 unusable, 1 loaded */
static unsigned rom_n;

static int rom_load(void)
{
    unsigned n;
    if (rom_ok >= 0) return rom_ok ? 0 : FS_ENOENT;
    rom_ok = 0;
    if (ysd_romread(0, 0, romdir, 4) != 4 || romdir[0] != 'R' || romdir[1] != 'F') return FS_ENOENT;
    n = romdir[2] | ((unsigned)romdir[3] << 8);
    if (n > ROM_MAX) n = ROM_MAX;
    if (n && ysd_romread(0, 4, romdir + 4, n * 16) != (int)(n * 16)) return FS_ENOENT;
    rom_n = n; rom_ok = 1;
    return 0;
}
static void rom_entry(unsigned i, fs_dirent_t *e)
{
    const unsigned char *d = romdir + 4 + 16 * i;
    unsigned k;
    memset(e, 0, sizeof *e);
    for (k = 0; k < 8 && d[k]; k++) e->name[k] = (char)d[k];
    e->type = FS_TYPE_FILE; e->flags = 1;                         /* an executable */
    e->start_lo = d[8] | ((unsigned)d[9] << 8);                   /* first frame of its image */
    e->size_lo = d[10] | ((unsigned)d[11] << 8);
    e->rsv0 = i;                                                  /* the program id */
}
#define ROMDIR_MARK 0xFFFE                                        /* rsv0 of the /rom directory entry */

static int is_rom_path(const char *path)
{
    while (*path == '/') path++;
    return strncmp(path, "rom", 3) == 0 && (path[3] == 0 || path[3] == '/');
}

/* /rom or /rom/<name>: 1 = it was a /rom path (out filled or error in *err), 0 = not a /rom path */
static int rom_lookup(const char *path, fs_dirent_t *out, int *err)
{
    unsigned i;
    int r;
    if (!is_rom_path(path)) return 0;
    while (*path == '/') path++;
    path += 3;
    while (*path == '/') path++;
    r = rom_load();
    if (r) { *err = r; return 1; }
    if (!*path) {
        memset(out, 0, sizeof *out);
        strcpy(out->name, "rom"); out->type = FS_TYPE_DIR; out->rsv0 = ROMDIR_MARK;
        out->size_lo = (unsigned)(rom_n * 32);
        *err = 0;
        return 1;
    }
    {
        const char *slash = strchr(path, '/');                      /* /rom/<name>/... : a program is not a directory */
        unsigned len = slash ? (unsigned)(slash - path) : (unsigned)strlen(path);
        for (i = 0; i < rom_n; i++) {
            rom_entry(i, out);
            if (strlen(out->name) == len && strncmp(out->name, path, len) == 0) { *err = slash ? FS_ENOTDIR : 0; return 1; }
        }
    }
    *err = FS_ENOENT;
    return 1;
}

static int blk_tid;
#define NCACHE 4                                /* sectors cached (directories, file data being read): LRU */
static unsigned char cbuf[NCACHE][512];
static unsigned char *sec = cbuf[0];            /* the sector that read_rel last gave (a cache slot) */
static int pc_ok;                               /* the path cache below is valid */
static unsigned char wbuf[512];                 /* sector being built for a write */
static unsigned long c_rel[NCACHE];             /* the volume-relative sector held by a slot */
static unsigned char c_ok[NCACHE];
static unsigned long c_tick[NCACHE], c_now;     /* last use (LRU) */
static unsigned long vol_base, vol_sectors, root_start;
static unsigned root_sectors;
static int vol_ver;                             /* 1 read only, 2 writable (bitmap) */
static unsigned long bm_start;                  /* version 2: the bitmap (volume-relative sector) */
static unsigned bm_sectors;
static int mounted = -1;                        /* -1 not tried / retry (I/O error), 0 no YFS volume, 1 mounted */

#define FS_T_DEL 3                              /* a deleted directory slot (the name is empty) */
#define LOC_ROOT 0xFFFFFFFFUL                   /* the "location" of the root directory (it has no entry) */
#define FILE_MAX_SECT 65535U                    /* the allocated-sector count is 16 bits */
#define SLACK 8                                 /* extra sectors when a file is moved to a bigger run */

typedef struct { unsigned long sec; unsigned off; } loc_t;            /* where a directory entry lives: volume-relative sector, byte offset */
typedef struct {                                                       /* a directory being changed */
    unsigned long start; unsigned alloc; unsigned long size;           /* run, allocated sectors, bytes in use (root: the whole run) */
    int root; loc_t loc;                                               /* loc: the directory's own entry (not for the root) */
} dir_t;
static loc_t found_loc;                                                /* set by dir_find / lookup */

static int blk_call(int op, unsigned long lba, void *buf, ysd_msg_t *rep)
{
    ysd_msg_t m;
    if (!blk_tid) {
        while ((blk_tid = ysd_getsvc(SVC_BLOCK)) == 0) ysd_sleep(1);
    }
    m.tag = op; m.w1 = (int)(unsigned)lba; m.w2 = (int)(unsigned)(lba >> 16); m.w3 = (int)buf;
    if (ysd_call(blk_tid, &m) < 0) return FS_EIO;
    if (rep) *rep = m;
    return m.tag;
}

static int blk_read(unsigned long lba, void *dst)
{
    return blk_call(BLK_READ, lba, dst, 0) < 0 ? FS_EIO : 0;
}

static unsigned bigbuf[256 * 8];                /* up to 8 sectors from the block driver with one request (BLK_READN); not in the sector cache: file data would push the directories out */

static int blk_readn(unsigned long lba, unsigned n, void *dst)          /* n (1..8) sectors from the card to dst (n * 512 bytes) */
{
    return blk_call(BLK_READN | (int)(n << 8), lba, dst, 0) < 0 ? FS_EIO : 0;
}

static void cache_drop(void)                    /* forget everything (mount) */
{
    int i;
    for (i = 0; i < NCACHE; i++) c_ok[i] = 0;
    sec = cbuf[0]; pc_ok = 0;
}

static int read_rel(unsigned long rel)          /* volume-relative sector -> sec (a cache slot: the least recently used one is reused) */
{
    int i, v = -1;
    c_now++;
    for (i = 0; i < NCACHE; i++)
        if (c_ok[i] && c_rel[i] == rel) { c_tick[i] = c_now; sec = cbuf[i]; return 0; }
    for (i = 0; i < NCACHE; i++) if (!c_ok[i]) { v = i; break; }              /* a free slot, else the least recently used */
    if (v < 0) { v = 0; for (i = 1; i < NCACHE; i++) if (c_tick[i] < c_tick[v]) v = i; }
    c_ok[v] = 0;
    if (blk_read(vol_base + rel, cbuf[v])) return FS_EIO;
    c_rel[v] = rel; c_ok[v] = 1; c_tick[v] = c_now; sec = cbuf[v];
    return 0;
}

/* can this volume be written? 0 or FS_EROFS */
static int can_write(void)
{
    ysd_msg_t r;
    if (vol_ver != 2) return FS_EROFS;
    if (blk_call(BLK_INFO, 0, 0, &r) < 0) return FS_EIO;
    return (r.w3 & 3) == 1 ? 0 : FS_EROFS;                   /* writes supported, not write protected */
}

static int write_rel(unsigned long rel, const void *src)       /* src -> volume-relative sector */
{
    int r, i;
    if (rel >= vol_sectors) return FS_EIO;                    /* never outside the volume */
    pc_ok = 0;                                                /* a write may change any directory entry */
    for (i = 0; i < NCACHE; i++) if (c_ok[i] && c_rel[i] == rel) c_ok[i] = 0;         /* a cached copy would be stale (unless src is that slot: it is then valid again below) */
    r = blk_call(BLK_WRITE, vol_base + rel, (void *)src, 0);
    if (r == 0) for (i = 0; i < NCACHE; i++) if ((const void *)src == (const void *)cbuf[i]) { c_rel[i] = rel; c_ok[i] = 1; c_tick[i] = ++c_now; }   /* write through: the slot holds what the card holds */
    return r == 0 ? 0 : (r == -2 ? FS_EROFS : FS_EIO);
}

/* ---- the free-sector bitmap ---- */
static unsigned char bm[512];
static unsigned long bm_cur;
static int bm_ok, bm_dirty;

static int bm_flush(void)
{
    int r;
    if (!bm_ok || !bm_dirty) return 0;
    r = write_rel(bm_start + bm_cur, bm);
    if (r) return r;
    bm_dirty = 0;
    return 0;
}
static int bm_load(unsigned long idx)           /* bitmap sector idx (0 based) */
{
    int r;
    if (bm_ok && bm_cur == idx) return 0;
    r = bm_flush();
    if (r) return r;
    bm_ok = 0;
    if (idx >= bm_sectors) return FS_EIO;
    if (blk_read(vol_base + bm_start + idx, bm)) return FS_EIO;
    bm_cur = idx; bm_ok = 1;
    return 0;
}
static int bit_set(unsigned long n, int v)
{
    int r = bm_load(n >> 12);
    unsigned b = (unsigned)(n & 4095);
    if (r) return r;
    if (v) bm[b >> 3] |= (unsigned char)(1 << (b & 7)); else bm[b >> 3] &= (unsigned char)~(1 << (b & 7));
    bm_dirty = 1;
    return 0;
}
static int mark_run(unsigned long start, unsigned long n, int v)
{
    unsigned long i;
    for (i = 0; i < n; i++) { int r = bit_set(start + i, v); if (r) return r; }
    return 0;
}
/* are the n sectors from start all free and inside the volume? 1 yes, 0 no, <0 error */
static int run_is_free(unsigned long start, unsigned long n)
{
    unsigned long i;
    if (start + n > vol_sectors) return 0;
    for (i = 0; i < n; i++) {
        unsigned long x = start + i;
        unsigned b = (unsigned)(x & 4095);
        int r = bm_load(x >> 12);
        if (r) return r;
        if (bm[b >> 3] & (1 << (b & 7))) return 0;
    }
    return 1;
}
/* first fit: n free contiguous sectors, marked used.  0 / FS_ENOSPC / error */
static int alloc_run(unsigned long n, unsigned long *out)
{
    unsigned long i = 0, run = 0, begin = 0;
    while (i < vol_sectors) {
        unsigned b = (unsigned)(i & 4095);
        int r = bm_load(i >> 12);
        if (r) return r;
        while (b < 4096 && i < vol_sectors) {
            unsigned char by = bm[b >> 3];
            if (run == 0 && (b & 7) == 0 && by == 0xFF) { b += 8; i += 8; continue; }
            if (by & (1 << (b & 7))) run = 0;
            else {
                if (run == 0) begin = i;
                if (++run == n) {
                    r = mark_run(begin, n, 1);
                    if (r) return r;
                    *out = begin;
                    return 0;
                }
            }
            b++; i++;
        }
    }
    return FS_ENOSPC;
}
static int count_free(unsigned long *out)
{
    unsigned long i, n = 0;
    for (i = 0; i < vol_sectors; i += 8) {
        unsigned b = (unsigned)(i & 4095);
        int r = bm_load(i >> 12), k;
        if (r) return r;
        for (k = 0; k < 8 && i + k < vol_sectors; k++) if (!(bm[b >> 3] & (1 << k))) n++;
    }
    *out = n;
    return 0;
}

static unsigned long pf_start;                  /* a run to give back once the directory entry points at the new place */
static unsigned pf_n;
static int commit_free(void)
{
    int r = 0;
    if (pf_n) { r = mark_run(pf_start, pf_n, 0); pf_n = 0; }
    if (!r) r = bm_flush();
    return r;
}

static int zero_run(unsigned long start, unsigned long n)
{
    unsigned long i;
    memset(wbuf, 0, 512);
    for (i = 0; i < n; i++) { int r = write_rel(start + i, wbuf); if (r) return r; }
    return 0;
}

/* make the run (*start, *alloc) at least `want` sectors.  In place when the sectors behind it are free; else a new run (the used part is
   copied, the old run is given back by commit_free).  zero: the added sectors are zero filled (directories). */
static int ext_grow(unsigned long *start, unsigned *alloc, unsigned want, int slack, int zero)
{
    unsigned long ns;
    unsigned n, i;
    int r;
    if (want <= *alloc) return 0;
    if (want > FILE_MAX_SECT) return FS_EBIG;
    if (*alloc) {
        r = run_is_free(*start + *alloc, want - *alloc);
        if (r < 0) return r;
        if (r) {
            r = mark_run(*start + *alloc, want - *alloc, 1);
            if (r) return r;
            r = bm_flush();
            if (r) return r;
            if (zero) { r = zero_run(*start + *alloc, want - *alloc); if (r) return r; }
            *alloc = want;
            return 0;
        }
    }
    n = want;
    r = FS_ENOSPC;
    if (slack && (unsigned)(want + SLACK) > want && want + SLACK <= FILE_MAX_SECT) { r = alloc_run(want + SLACK, &ns); if (!r) n = want + SLACK; }
    if (r == FS_ENOSPC) r = alloc_run(want, &ns);
    if (r) return r;
    r = bm_flush();
    if (r) return r;
    for (i = 0; i < *alloc; i++) {                              /* copy what is there */
        r = blk_read(vol_base + *start + i, wbuf);
        if (!r) r = write_rel(ns + i, wbuf);
        if (r) return r;
    }
    if (zero) { r = zero_run(ns + *alloc, n - *alloc); if (r) return r; }
    if (pf_n) { r = mark_run(pf_start, pf_n, 0); if (r) return r; }
    if (*alloc) { pf_start = *start; pf_n = *alloc; } else pf_n = 0;
    *start = ns; *alloc = n;
    return 0;
}

static int mount(void)
{
    unsigned *w;
    if (mounted >= 0) return mounted ? 0 : FS_ENOFS;
    cache_drop(); vol_base = 0; bm_ok = 0; bm_dirty = 0; pf_n = 0;
    w = (unsigned *)sec;
    if (blk_read(0, sec)) return FS_EIO;                        /* no card: try again on the next request */
    if (w[0] == 0x4F59 && w[1] == 0x3153) {                     /* "YOS1" boot block: the volume follows the OS */
        vol_base = ((unsigned long)w[33] << 16) | w[32];
        if (!w[34] || !vol_base) { mounted = 0; return FS_ENOFS; }
    }
    if (blk_read(vol_base, sec)) return FS_EIO;
    if (w[0] != 0x4659 || w[1] != 0x3153 || (w[2] != 1 && w[2] != 2)) { mounted = 0; return FS_ENOFS; }     /* "YFS1", version 1 or 2 */
    vol_ver = w[2];
    vol_sectors = ((unsigned long)w[5] << 16) | w[4];
    root_start = ((unsigned long)w[7] << 16) | w[6];
    root_sectors = w[8];
    if (!root_sectors || root_start >= vol_sectors) { mounted = 0; return FS_ENOFS; }
    if (vol_ver == 2) {
        bm_start = ((unsigned long)w[11] << 16) | w[10];
        bm_sectors = w[12];
        if (!bm_sectors || bm_start + bm_sectors > vol_sectors || (unsigned long)bm_sectors * 4096UL < vol_sectors) { mounted = 0; return FS_ENOFS; }
    }
    mounted = 1;
    return 0;
}

static unsigned long ent_start(const fs_dirent_t *e) { return ((unsigned long)e->start_hi << 16) | e->start_lo; }
static unsigned long ent_size(const fs_dirent_t *e) { return ((unsigned long)e->size_hi << 16) | e->size_lo; }
static unsigned ent_alloc(const fs_dirent_t *e)                        /* sectors held: version 2 stores them, version 1 derives them */
{
    unsigned long n;
    if (e->rsv1) return e->rsv1;
    n = (ent_size(e) + 511) >> 9;
    return n > FILE_MAX_SECT ? FILE_MAX_SECT : (unsigned)n;
}
static void ent_set(fs_dirent_t *e, unsigned long start, unsigned long size, unsigned alloc)
{
    e->start_lo = (unsigned)start; e->start_hi = (unsigned)(start >> 16);
    e->size_lo = (unsigned)size; e->size_hi = (unsigned)(size >> 16);
    e->rsv1 = alloc;
}

/* directory descriptors */
static void dir_root(dir_t *d)
{
    d->start = root_start; d->alloc = root_sectors; d->size = (unsigned long)root_sectors * 512UL; d->root = 1;
    d->loc.sec = LOC_ROOT; d->loc.off = 0;
}
static void dir_of(dir_t *d, const fs_dirent_t *e, const loc_t *loc)
{
    if (loc->sec == LOC_ROOT) { dir_root(d); return; }
    d->start = ent_start(e); d->alloc = ent_alloc(e); d->size = ent_size(e); d->root = 0; d->loc = *loc;
}

/* the entry at byte offset off of the directory d -> *e (sec[] holds its sector afterwards) */
static int dir_entry(const dir_t *d, unsigned long off, fs_dirent_t *e)
{
    int r = read_rel(d->start + (off >> 9));
    if (r) return r;
    memcpy(e, sec + (unsigned)(off & 511), sizeof *e);
    return 0;
}
static int put_entry_at(unsigned long secno, unsigned off, const fs_dirent_t *e)     /* write one 32-byte entry */
{
    int r = read_rel(secno);
    if (r) return r;
    memcpy(sec + off, e, sizeof *e);
    return write_rel(secno, sec);
}

static int find_in_dir(const dir_t *d, const char *name, fs_dirent_t *out)
{
    unsigned long off;
    for (off = 0; off < d->size; off += 32) {
        fs_dirent_t e;
        int r = dir_entry(d, off, &e);
        if (r) return r;
        if (e.type == 0) return FS_ENOENT;                       /* end of the directory */
        if (e.type != FS_T_DEL && strcmp(e.name, name) == 0) {
            *out = e;
            found_loc.sec = d->start + (off >> 9); found_loc.off = (unsigned)(off & 511);
            return 0;
        }
    }
    return FS_ENOENT;
}

static int lookup_walk(const char *path, fs_dirent_t *out)
{
    dir_t d;
    int r;
    if (rom_lookup(path, out, &r)) return r;                  /* /rom needs no card */
    r = mount();
    if (r) return r;
    dir_root(&d);
    while (*path == '/') path++;
    if (!*path) {                                                /* "/" */
        memset(out, 0, sizeof *out);
        out->name[0] = '/'; out->type = FS_TYPE_DIR;
        out->start_lo = (unsigned)root_start; out->start_hi = (unsigned)(root_start >> 16);
        out->size_lo = (unsigned)d.size; out->size_hi = (unsigned)(d.size >> 16);
        found_loc.sec = LOC_ROOT; found_loc.off = 0;
        return 0;
    }
    for (;;) {
        char comp[16];
        fs_dirent_t cur;
        int n = 0;
        while (*path && *path != '/') {
            if (n >= 15) return FS_ENOENT;
            comp[n++] = *path++;
        }
        comp[n] = 0;
        while (*path == '/') path++;
        r = find_in_dir(&d, comp, &cur);
        if (r) return r;
        if (!*path) { *out = cur; return 0; }
        if (cur.type != FS_TYPE_DIR) return FS_ENOTDIR;
        dir_of(&d, &cur, &found_loc);
    }
}

/* the last path that was resolved, with its entry: a program that reads a file in pieces (ysd_fs_read) asks for the same path again and again.  Every write of a sector
 * (write_rel: a file, a directory entry, the bitmap, the superblock) forgets it, as does a mount. */
#define PC_MAX 64
static char pc_path[PC_MAX];
static fs_dirent_t pc_ent;
static loc_t pc_loc;
static int lookup(const char *path, fs_dirent_t *out)
{
    int r;
    if (pc_ok && strcmp(path, pc_path) == 0) { *out = pc_ent; found_loc = pc_loc; return 0; }
    r = lookup_walk(path, out);
    if (r == 0 && strlen(path) < PC_MAX && !is_rom_path(path)) { strcpy(pc_path, path); pc_ent = *out; pc_loc = found_loc; pc_ok = 1; }
    return r;
}

/* copy a NUL-terminated string out of the blocked client, one page-bounded chunk at a time */
static int get_cstr(int from, unsigned addr, char *dst, unsigned max)
{
    unsigned got = 0;
    while (got < max) {
        unsigned n = 4096 - (addr & 4095), i;
        if (n > max - got) n = max - got;
        if (ysd_getdata(from, addr, dst + got, n) < 0) return -1;
        for (i = 0; i < n; i++) if (dst[got + i] == 0) return 0;
        got += n; addr += n;
    }
    return -1;                                                   /* too long */
}

static int do_read(const fs_dirent_t *e, int from, unsigned long off, unsigned dst, unsigned len)
{
    unsigned long size = ent_size(e);
    unsigned total = 0;
    if (off >= size) return 0;
    if ((unsigned long)len > size - off) len = (unsigned)(size - off);
    while (total < len) {
        unsigned o = (unsigned)(off & 511), n = 512 - o;
        int r;
        if (o == 0 && len - total >= 1024) {                          /* two whole sectors or more: up to 8 at once, one request to the driver and one PUTDATA to the client */
            unsigned ns = (len - total) >> 9;
            if (ns > 8) ns = 8;
            r = blk_readn(vol_base + ent_start(e) + (off >> 9), ns, bigbuf);
            if (r) return r;
            n = ns << 9;
            if (ysd_putdata(from, dst + total, bigbuf, n) < 0) return FS_EIO;
            total += n; off += n;
            continue;
        }
        r = read_rel(ent_start(e) + (off >> 9));
        if (r) return r;
        if (n > len - total) n = len - total;
        if (ysd_putdata(from, dst + total, sec + o, n) < 0) return FS_EIO;
        total += n; off += n;
    }
    return (int)total;
}

static int do_exec(const fs_dirent_t *e, int prio)
{
    unsigned long size = ent_size(e), s;
    unsigned char *buf;
    unsigned nsec, nbuf;
    int r, tid;
    if (e->type != FS_TYPE_FILE) return FS_ENOTDIR;
    if (size < 16 || size > EXEC_MAX) return FS_EBIG;
    nsec = (unsigned)((size + 511) >> 9);
    nbuf = ((unsigned)size + 1u) & ~1u;
    buf = (unsigned char *)sbrk((int)nbuf);                       /* (exactly the size, not in pages as malloc does: the heap of this server holds a program of about 26 KB) */
    if (buf == (unsigned char *)-1) return FS_EBIG;
    for (s = 0; s < nsec; s++) {
        if ((s + 1) * 512UL <= size) r = blk_read(vol_base + ent_start(e) + s, buf + (unsigned)s * 512u);
        else {                                                    /* the last, partial sector */
            r = blk_read(vol_base + ent_start(e) + s, wbuf);            /* (wbuf is free between two requests) */
            if (!r) memcpy(buf + (unsigned)s * 512u, wbuf, (unsigned)(size - s * 512UL));
        }
        if (r) { sbrk(-(int)nbuf); return r; }
    }
    tid = ysd_exec(buf, (unsigned)size, 0, prio, 0x8000);        /* flags 0: programs from the card get no privileges */
    sbrk(-(int)nbuf);
    return tid;
}

/* ---- changing the volume ---- */

/* write the directory's own record after its run or size changed: the entry in its parent, or the root fields of the superblock */
static int dir_commit(const dir_t *d)
{
    int r;
    if (d->root) {
        unsigned *w;
        r = read_rel(0);
        if (r) return r;
        w = (unsigned *)sec;
        w[6] = (unsigned)d->start; w[7] = (unsigned)(d->start >> 16); w[8] = d->alloc;
        r = write_rel(0, sec);
        if (r) return r;
        root_start = d->start; root_sectors = d->alloc;
        return 0;
    } else {
        fs_dirent_t e;
        r = read_rel(d->loc.sec);
        if (r) return r;
        memcpy(&e, sec + d->loc.off, sizeof e);
        ent_set(&e, d->start, d->size, d->alloc);
        return put_entry_at(d->loc.sec, d->loc.off, &e);
    }
}

/* put the entry ne into the directory d: a deleted slot, else behind the last entry (growing the directory when it is full) */
static int dir_add(dir_t *d, const fs_dirent_t *ne)
{
    unsigned long off, pos;
    int r, append = 1;
    pos = d->size;                                                 /* (the root: the end of its run) */
    for (off = 0; off < d->size; off += 32) {
        fs_dirent_t e;
        r = dir_entry(d, off, &e);
        if (r) return r;
        if (e.type == FS_T_DEL) { pos = off; append = 0; break; }
        if (e.type == 0) { pos = off; break; }                     /* the end (the root has no size) */
    }
    if (append && pos + 32 > (unsigned long)d->alloc * 512UL) {    /* full: one more sector */
        r = ext_grow(&d->start, &d->alloc, d->alloc + 1, 0, 1);
        if (r) return r;
        if (d->root) d->size = (unsigned long)d->alloc * 512UL;
        r = dir_commit(d);                                         /* the new place is known before the entry is written */
        if (r) return r;
        r = commit_free();
        if (r) return r;
    }
    r = put_entry_at(d->start + (pos >> 9), (unsigned)(pos & 511), ne);
    if (r) return r;
    if (append && !d->root) {
        d->size = pos + 32;
        r = dir_commit(d);
        if (r) return r;
    }
    return 0;
}

/* give back the empty slots at the end of the directory */
static int dir_trim(dir_t *d)
{
    unsigned long end = d->size, off;
    fs_dirent_t e;
    int r, changed = 0;
    if (d->root) {                                                 /* find the terminator */
        for (off = 0; off < d->size; off += 32) {
            r = dir_entry(d, off, &e);
            if (r) return r;
            if (e.type == 0) break;
        }
        end = off;
    }
    while (end >= 32) {
        r = dir_entry(d, end - 32, &e);
        if (r) return r;
        if (e.type != FS_T_DEL) break;
        memset(&e, 0, sizeof e);
        r = put_entry_at(d->start + ((end - 32) >> 9), (unsigned)((end - 32) & 511), &e);
        if (r) return r;
        end -= 32;
    }
    if (!d->root && end != d->size) { d->size = end; changed = 1; }
    {                                                              /* sectors the directory no longer needs (one stays) */
        unsigned need = (unsigned)((end + 511) >> 9);
        if (need < 1) need = 1;
        if (need < d->alloc) {
            if (pf_n) { r = mark_run(pf_start, pf_n, 0); if (r) return r; }
            pf_start = d->start + need; pf_n = d->alloc - need;
            d->alloc = need;
            if (d->root) d->size = (unsigned long)need * 512UL;
            r = dir_commit(d);
            if (r) return r;
            return commit_free();
        }
    }
    return changed ? dir_commit(d) : 0;
}

static int dir_is_empty(const dir_t *d)
{
    unsigned long off;
    for (off = 0; off < d->size; off += 32) {
        fs_dirent_t e;
        int r = dir_entry(d, off, &e);
        if (r) return r < 0 ? r : 0;
        if (e.type == 0) break;
        if (e.type != FS_T_DEL) return 0;
    }
    return 1;
}

/* path -> the directory that holds it (an open directory) and the last name */
static int split_path(const char *path, char *parent, char *name)
{
    int n = (int)strlen(path), i;
    while (n > 1 && path[n - 1] == '/') n--;                      /* trailing slashes */
    i = n;
    while (i > 0 && path[i - 1] != '/') i--;
    if (n - i < 1 || n - i > 15) return FS_EINVAL;
    memcpy(name, path + i, (unsigned)(n - i)); name[n - i] = 0;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) return FS_EINVAL;
    if (i == 0) { strcpy(parent, "/"); return 0; }
    memcpy(parent, path, (unsigned)i); parent[i] = 0;
    return 0;
}
static int open_parent(const char *path, char *name, dir_t *d)
{
    char parent[PATH_MAX];
    fs_dirent_t pe;
    int r = split_path(path, parent, name);
    if (r) return r;
    if (is_rom_path(parent) || is_rom_path(path)) return FS_EROFS;
    r = lookup(parent, &pe);
    if (r) return r;
    if (pe.type != FS_TYPE_DIR) return FS_ENOTDIR;
    dir_of(d, &pe, &found_loc);
    return 0;
}

static int op_create(const char *path, int type)
{
    dir_t d;
    fs_dirent_t e;
    char name[16];
    unsigned long st = 0;
    int r = mount();
    if (r) return r;
    if (type != FS_TYPE_FILE && type != FS_TYPE_DIR) return FS_EINVAL;
    r = open_parent(path, name, &d);
    if (r) return r;
    r = can_write();
    if (r) return r;
    r = find_in_dir(&d, name, &e);
    if (r == 0) return FS_EEXIST;
    if (r != FS_ENOENT) return r;
    memset(&e, 0, sizeof e);
    strcpy(e.name, name);
    e.type = type;
    if (type == FS_TYPE_DIR) {
        r = alloc_run(1, &st);                                     /* mark first, then the sector, then the entry */
        if (r) return r;
        r = bm_flush();
        if (!r) r = zero_run(st, 1);
        if (r) return r;
        ent_set(&e, st, 0, 1);
    } else ent_set(&e, 0, 0, 0);
    r = dir_add(&d, &e);
    if (r && type == FS_TYPE_DIR) { mark_run(st, 1, 0); bm_flush(); }
    if (r) return r;
    return commit_free();
}

static int op_write(const char *path, int from, unsigned long off, unsigned src, unsigned len)
{
    fs_dirent_t e;
    loc_t loc;
    unsigned long size, newsize, start, pos, done = 0;
    unsigned alloc, want;
    int r;
    r = mount();
    if (r) return r;
    if (is_rom_path(path)) return FS_EROFS;
    r = lookup(path, &e);
    if (r) return r;
    loc = found_loc;
    if (e.type != FS_TYPE_FILE) return FS_ENOTDIR;
    r = can_write();
    if (r) return r;
    size = ent_size(&e); start = ent_start(&e); alloc = ent_alloc(&e);
    if (off > size) return FS_EINVAL;
    if (!len) return 0;
    newsize = off + len > size ? off + len : size;
    want = (unsigned)((newsize + 511) >> 9);
    if (newsize > (unsigned long)FILE_MAX_SECT * 512UL) return FS_EBIG;
    r = ext_grow(&start, &alloc, want, 1, 0);
    if (r) return r;
    r = bm_flush();
    if (r) return r;
    pos = off;
    while (done < len) {
        unsigned o = (unsigned)(pos & 511), n = 512 - o;
        unsigned long sn = pos >> 9;
        if (n > len - done) n = len - done;
        if (n < 512) {                                             /* a part of a sector: keep the rest */
            if (sn < ((size + 511) >> 9)) { r = blk_read(vol_base + start + sn, wbuf); if (r) return r; }
            else memset(wbuf, 0, 512);
        }
        if (ysd_getdata(from, src + (unsigned)done, wbuf + o, n) < 0) return FS_EIO;
        r = write_rel(start + sn, wbuf);
        if (r) return r;
        pos += n; done += n;
    }
    if (newsize != size || start != ent_start(&e) || alloc != ent_alloc(&e)) {
        ent_set(&e, start, newsize, alloc);
        r = put_entry_at(loc.sec, loc.off, &e);
        if (r) return r;
    }
    r = commit_free();
    if (r) return r;
    return (int)done;
}

static int op_trunc(const char *path, unsigned long newsize)
{
    fs_dirent_t e;
    loc_t loc;
    unsigned long size, start;
    unsigned alloc, keep;
    int r = mount();
    if (r) return r;
    if (is_rom_path(path)) return FS_EROFS;
    r = lookup(path, &e);
    if (r) return r;
    loc = found_loc;
    if (e.type != FS_TYPE_FILE) return FS_ENOTDIR;
    r = can_write();
    if (r) return r;
    size = ent_size(&e); start = ent_start(&e); alloc = ent_alloc(&e);
    if (newsize > size) return FS_EINVAL;
    keep = (unsigned)((newsize + 511) >> 9);
    if (keep < alloc) {
        if (newsize == 0) { pf_start = start; pf_n = alloc; start = 0; alloc = 0; }
        else { pf_start = start + keep; pf_n = alloc - keep; alloc = keep; }
    }
    ent_set(&e, start, newsize, alloc);
    r = put_entry_at(loc.sec, loc.off, &e);                        /* the entry first, then the space is released */
    if (r) return r;
    return commit_free();
}

static int op_unlink(const char *path)
{
    dir_t d, sub;
    fs_dirent_t e, del;
    char name[16];
    int r = mount();
    if (r) return r;
    r = open_parent(path, name, &d);
    if (r) return r;
    r = can_write();
    if (r) return r;
    r = find_in_dir(&d, name, &e);
    if (r) return r;
    if (e.type == FS_TYPE_DIR) {
        dir_of(&sub, &e, &found_loc);
        r = dir_is_empty(&sub);
        if (r < 0) return r;
        if (!r) return FS_ENOTEMPTY;
        r = find_in_dir(&d, name, &e);
        if (r) return r;
    }
    memset(&del, 0, sizeof del);
    del.type = FS_T_DEL;
    r = put_entry_at(found_loc.sec, found_loc.off, &del);          /* the entry goes first */
    if (r) return r;
    if (ent_alloc(&e)) {
        if (pf_n) { r = mark_run(pf_start, pf_n, 0); if (r) return r; }
        pf_start = ent_start(&e); pf_n = ent_alloc(&e);
    }
    r = commit_free();
    if (r) return r;
    return dir_trim(&d);
}

static int op_rename(const char *from_path, const char *to_path)
{
    dir_t sd, dd;
    fs_dirent_t e, x;
    char sname[16], dname[16];
    int r = mount(), n;
    if (r) return r;
    if (is_rom_path(from_path) || is_rom_path(to_path)) return FS_EROFS;
    r = open_parent(from_path, sname, &sd);
    if (r) return r;
    r = open_parent(to_path, dname, &dd);
    if (r) return r;
    r = can_write();
    if (r) return r;
    r = find_in_dir(&sd, sname, &e);
    if (r) return r;
    if (e.type == FS_TYPE_DIR) {                                   /* not into itself: to_path must not lie below from_path */
        const char *a = from_path, *b = to_path;
        while (*a == '/') a++;
        while (*b == '/') b++;
        n = (int)strlen(a);
        while (n > 0 && a[n - 1] == '/') n--;
        if (strncmp(a, b, (unsigned)n) == 0 && (b[n] == '/' || b[n] == 0)) return FS_EINVAL;
    }
    r = find_in_dir(&dd, dname, &x);
    if (r == 0) return FS_EEXIST;
    if (r != FS_ENOENT) return r;
    memset(e.name, 0, sizeof e.name);
    strcpy(e.name, dname);
    r = dir_add(&dd, &e);                                          /* the new name first (a reset leaves two names, not none) */
    if (r) return r;
    r = commit_free();
    if (r) return r;
    r = open_parent(from_path, sname, &sd);                        /* (the directory may have moved) */
    if (r) return r;
    r = find_in_dir(&sd, sname, &x);
    if (r) return r;
    {
        fs_dirent_t del;
        memset(&del, 0, sizeof del);
        del.type = FS_T_DEL;
        r = put_entry_at(found_loc.sec, found_loc.off, &del);
        if (r) return r;
    }
    return dir_trim(&sd);
}

static int op_statfs(int from, unsigned dst)
{
    unsigned w[6];
    unsigned long fr = 0;
    int r = mount();
    if (r) return r;
    if (vol_ver == 2) { r = count_free(&fr); if (r) return r; }
    w[0] = (unsigned)vol_sectors; w[1] = (unsigned)(vol_sectors >> 16);
    w[2] = (unsigned)fr; w[3] = (unsigned)(fr >> 16);
    w[4] = can_write() == 0 ? 1 : 0;
    w[5] = (unsigned)vol_ver;
    return ysd_putdata(from, dst, w, sizeof w) < 0 ? FS_EIO : 0;
}

int main(void)
{
    ysd_msg_t m;
    int from;
    ysd_setsvc(SVC_FS);
    from = ysd_recv(YSD_ANY, &m);
    for (;;) {
        fs_req_t rq;
        fs_dirent_t ent;
        char path[PATH_MAX];
        int st = FS_EIO;
        unsigned long size;
        int op = m.tag;
        if (ysd_getdata(from, (unsigned)m.w1, &rq, sizeof rq) < 0) { m.tag = -5; goto done; }
        m.w1 = m.w2 = m.w3 = 0;
        if (op == FS_INFO) {
            st = mount();
            if (!st) { m.w1 = (int)(unsigned)vol_sectors; m.w2 = (int)(unsigned)(vol_sectors >> 16); }
            m.tag = st;
            goto done;
        }
        if (op == FS_STATFS) { m.tag = op_statfs(from, rq.buf); goto done; }
        if (op < FS_STAT || op > FS_RENAME || op == FS_INFO) { m.tag = -5; goto done; }
        if (get_cstr(from, rq.path, path, PATH_MAX) < 0) { m.tag = FS_ENOENT; goto done; }
        if (op == FS_PROG) {                                       /* program name or /rom/name -> program id */
            char full[PATH_MAX + 8];
            const char *p = path;
            if (!strchr(path, '/')) { strcpy(full, "/rom/"); strcat(full, path); p = full; }
            st = lookup(p, &ent);
            m.tag = st ? st : (is_rom_path(p) && ent.type == FS_TYPE_FILE ? (int)ent.rsv0 : FS_ENOENT);
            goto done;
        }
        if (op == FS_CREATE) { m.tag = op_create(path, (int)rq.arg); goto done; }
        if (op == FS_WRITE) { m.tag = op_write(path, from, ((unsigned long)rq.off_hi << 16) | rq.off_lo, rq.buf, rq.len); goto done; }
        if (op == FS_TRUNC) { m.tag = op_trunc(path, ((unsigned long)rq.off_hi << 16) | rq.off_lo); goto done; }
        if (op == FS_UNLINK) { m.tag = op_unlink(path); goto done; }
        if (op == FS_RENAME) {
            char path2[PATH_MAX];
            if (get_cstr(from, rq.buf, path2, PATH_MAX) < 0) { m.tag = FS_ENOENT; goto done; }
            m.tag = op_rename(path, path2);
            goto done;
        }
        st = lookup(path, &ent);
        if (st) { m.tag = st; goto done; }
        size = ent_size(&ent);
        switch (op) {
        case FS_STAT:
            m.w1 = (int)(unsigned)size; m.w2 = (int)(unsigned)(size >> 16); m.w3 = ent.type;
            m.tag = 0;
            break;
        case FS_READ:
            if (is_rom_path(path)) { m.tag = FS_EIO; break; }     /* program images are not readable as files */
            m.tag = ent.type == FS_TYPE_FILE ? do_read(&ent, from, ((unsigned long)rq.off_hi << 16) | rq.off_lo, rq.buf, rq.len) : FS_ENOTDIR;
            break;
        case FS_READDIR:
            if (ent.type != FS_TYPE_DIR) { m.tag = FS_ENOTDIR; break; }
            if (is_rom_path(path)) {                                /* the program archive */
                fs_dirent_t pe;
                if (rq.arg >= rom_n) { m.tag = 1; break; }
                rom_entry(rq.arg, &pe);
                m.tag = ysd_putdata(from, rq.buf, &pe, sizeof pe) < 0 ? FS_EIO : 0;
                break;
            }
            {
                dir_t d;
                unsigned long off;
                unsigned idx = 0;
                dir_of(&d, &ent, &found_loc);
                m.tag = 1;
                for (off = 0; off < d.size; off += 32) {            /* the arg-th live entry (deleted slots are skipped) */
                    st = dir_entry(&d, off, &ent);
                    if (st) { m.tag = st; break; }
                    if (ent.type == 0) break;
                    if (ent.type == FS_T_DEL) continue;
                    if (idx++ == rq.arg) { m.tag = ysd_putdata(from, rq.buf, &ent, sizeof ent) < 0 ? FS_EIO : 0; break; }
                }
            }
            break;
        case FS_EXEC:
            if (is_rom_path(path)) {
                if (ent.type != FS_TYPE_FILE) { m.tag = FS_ENOTDIR; break; }          /* a ROM program: the kernel spawns it from the archive */
                m.tag = ysd_spawn((int)ent.rsv0, 0, rq.arg == 2 ? 2 : 1);
                break;
            }
            m.tag = do_exec(&ent, rq.arg == 2 ? 2 : 1);
            break;
        }
done:
        from = ysd_replyrecv(from, &m);
    }
}
