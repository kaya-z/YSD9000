/* ============================================================
 * YSD9000_poc  os/user/fs.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-04  /rom: the ROM program archive as a directory, FS_PROG, ROM exec.
 * ============================================================ */
/* YFS file system server (read-only).  Reads the YFS volume on the SD card through the block driver (sdrv),
 * serves stat / read / readdir to any client and loads executables: FS_EXEC reads a YXE file into this server's
 * heap and asks the kernel (SYS_EXEC) to create a task from it.  Needs F_SPAWN.  Format: docs/FS.md.
 *
 * The program archive (ROM or the copy loaded from the SD card) appears as the directory /rom: one file per program, in the
 * order of the archive (entry rsv0 = the program id).  It needs no card; the kernel only offers the archive's bytes
 * (SYS_ROMREAD), this server parses the directory.  FS_PROG turns a program name into its id, FS_EXEC /rom/<name> starts it.
 *
 * The volume is found at LBA 0 ("YFS1" superblock) or, on an OS disk, at the LBA recorded in the "YOS1" boot block
 * (+64 LBA low, +66 LBA high, +68 sectors).  Clients pass an fs_req_t in their own memory; request, path and data
 * move with SYS_GETDATA / SYS_PUTDATA while the client is blocked in its call. */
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
static unsigned char sec[512];                  /* one-sector cache */
static unsigned long cache_rel;
static int cache_ok;
static unsigned long vol_base, vol_sectors, root_start;
static unsigned root_sectors;
static int mounted = -1;                        /* -1 not tried / retry (I/O error), 0 no YFS volume, 1 mounted */

static int blk_read(unsigned long lba, void *dst)
{
    ysd_msg_t m;
    if (!blk_tid) {
        while ((blk_tid = ysd_getsvc(SVC_BLOCK)) == 0) ysd_sleep(1);
    }
    m.tag = BLK_READ; m.w1 = (int)(unsigned)lba; m.w2 = (int)(unsigned)(lba >> 16); m.w3 = (int)dst;
    if (ysd_call(blk_tid, &m) < 0) return FS_EIO;
    return m.tag < 0 ? FS_EIO : 0;
}

static int read_rel(unsigned long rel)          /* volume-relative sector -> sec[] */
{
    if (cache_ok && cache_rel == rel) return 0;
    cache_ok = 0;
    if (blk_read(vol_base + rel, sec)) return FS_EIO;
    cache_rel = rel; cache_ok = 1;
    return 0;
}

static int mount(void)
{
    unsigned *w = (unsigned *)sec;
    if (mounted >= 0) return mounted ? 0 : FS_ENOFS;
    cache_ok = 0; vol_base = 0;
    if (blk_read(0, sec)) return FS_EIO;                        /* no card: try again on the next request */
    if (w[0] == 0x4F59 && w[1] == 0x3153) {                     /* "YOS1" boot block: the volume follows the OS */
        vol_base = ((unsigned long)w[33] << 16) | w[32];
        if (!w[34] || !vol_base) { mounted = 0; return FS_ENOFS; }
    }
    if (blk_read(vol_base, sec)) return FS_EIO;
    if (w[0] != 0x4659 || w[1] != 0x3153 || w[2] != 1) { mounted = 0; return FS_ENOFS; }     /* "YFS1", version 1 */
    vol_sectors = ((unsigned long)w[5] << 16) | w[4];
    root_start = ((unsigned long)w[7] << 16) | w[6];
    root_sectors = w[8];
    if (!root_sectors || root_start >= vol_sectors) { mounted = 0; return FS_ENOFS; }
    mounted = 1;
    return 0;
}

static unsigned long ent_start(const fs_dirent_t *e) { return ((unsigned long)e->start_hi << 16) | e->start_lo; }
static unsigned long ent_size(const fs_dirent_t *e) { return ((unsigned long)e->size_hi << 16) | e->size_lo; }

static int find_in_dir(unsigned long start, unsigned long bytes, const char *name, fs_dirent_t *out)
{
    unsigned long off;
    for (off = 0; off < bytes; off += 32) {
        fs_dirent_t *e;
        int r = read_rel(start + (off >> 9));
        if (r) return r;
        e = (fs_dirent_t *)(sec + (unsigned)(off & 511));
        if (e->type == 0) return FS_ENOENT;                      /* end of the directory */
        if (strcmp(e->name, name) == 0) { memcpy(out, e, sizeof *out); return 0; }
    }
    return FS_ENOENT;
}

static int lookup(const char *path, fs_dirent_t *out)
{
    unsigned long dstart, dbytes;
    int r;
    if (rom_lookup(path, out, &r)) return r;                  /* /rom needs no card */
    r = mount();
    if (r) return r;
    dstart = root_start; dbytes = (unsigned long)root_sectors * 512;
    while (*path == '/') path++;
    if (!*path) {                                                /* "/" */
        memset(out, 0, sizeof *out);
        out->name[0] = '/'; out->type = FS_TYPE_DIR;
        out->start_lo = (unsigned)root_start; out->start_hi = (unsigned)(root_start >> 16);
        out->size_lo = (unsigned)dbytes; out->size_hi = (unsigned)(dbytes >> 16);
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
        r = find_in_dir(dstart, dbytes, comp, &cur);
        if (r) return r;
        if (!*path) { memcpy(out, &cur, sizeof *out); return 0; }
        if (cur.type != FS_TYPE_DIR) return FS_ENOTDIR;
        dstart = ent_start(&cur); dbytes = ent_size(&cur);
    }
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
        int r = read_rel(ent_start(e) + (off >> 9));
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
    unsigned nsec;
    int r, tid;
    if (e->type != FS_TYPE_FILE) return FS_ENOTDIR;
    if (size < 16 || size > EXEC_MAX) return FS_EBIG;
    nsec = (unsigned)((size + 511) >> 9);
    buf = (unsigned char *)malloc(nsec * 512u);
    if (!buf) return FS_EBIG;
    for (s = 0; s < nsec; s++) {
        r = blk_read(vol_base + ent_start(e) + s, buf + (unsigned)s * 512u);
        if (r) { free(buf); return r; }
    }
    tid = ysd_exec(buf, (unsigned)size, 0, prio, 0x8000);        /* flags 0: programs from the card get no privileges */
    free(buf);
    return tid;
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
        if (op < FS_STAT || op > FS_PROG || op == FS_INFO) { m.tag = -5; goto done; }
        if (get_cstr(from, rq.path, path, PATH_MAX) < 0) { m.tag = FS_ENOENT; goto done; }
        if (op == FS_PROG) {                                       /* program name or /rom/name -> program id */
            char full[PATH_MAX + 8];
            const char *p = path;
            if (!strchr(path, '/')) { strcpy(full, "/rom/"); strcat(full, path); p = full; }
            st = lookup(p, &ent);
            m.tag = st ? st : (is_rom_path(p) && ent.type == FS_TYPE_FILE ? (int)ent.rsv0 : FS_ENOENT);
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
            if ((unsigned long)rq.arg * 32 >= size) { m.tag = 1; break; }
            {
                unsigned long off = (unsigned long)rq.arg * 32;
                st = read_rel(ent_start(&ent) + (off >> 9));
                if (st) { m.tag = st; break; }
                memcpy(&ent, sec + (unsigned)(off & 511), sizeof ent);
                if (ent.type == 0) { m.tag = 1; break; }
                m.tag = ysd_putdata(from, rq.buf, &ent, sizeof ent) < 0 ? FS_EIO : 0;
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
