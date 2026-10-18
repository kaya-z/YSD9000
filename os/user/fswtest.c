/* ============================================================
 * YSD9000_poc  os/user/fswtest.c
 * Version : 0.1.0
 * Date    : 2026-10-18
 * History :
 *   0.1.0  2026-10-18  Initial release.
 * ============================================================ */
/* File system write test (a ROM program).  Expects the test card (make build/disk.img / build/data.img) in a YSD8003A (ysd-sim -sd 8003a)
 * for the write checks; on a card that cannot write (YSD8003) it checks that every change is refused with FS_EROFS.
 *   create / write / append / read back, a file that must move when it grows, truncate, directories that grow, rename, unlink,
 *   rmdir, running out of space and getting it back, running a program that was written to the card.
 * The volume is checked afterwards on the host (tests/yfs_check.py) when the image is kept (-sdw). */
#include <stdio.h>
#include <string.h>
#include "ysdos.h"

static int checks, fails;
static void check(int ok, int line)
{
    checks++;
    if (!ok) { fails++; printf("fswtest: FAIL line %d\n", line); }
}
#define CHECK(c) check((c) != 0, __LINE__)

/* "/prefix" + two digits (no sprintf: this program has to fit on the card in 28 KB) */
static void mkname(char *dst, const char *prefix, int i)
{
    int k = (int)strlen(prefix);
    memcpy(dst, prefix, (unsigned)k);
    dst[k++] = (char)('0' + i / 10);
    dst[k++] = (char)('0' + i % 10);
    dst[k] = 0;
}

static unsigned char buf[2048], rbuf[2048];

static void fill(unsigned char *p, unsigned n, unsigned seed, unsigned long pos0)      /* byte at file position x: a function of seed and x */
{
    unsigned i;
    for (i = 0; i < n; i++) { unsigned x = (unsigned)(pos0 + i); p[i] = (unsigned char)(seed * 31 + x * 7 + (x >> 8)); }
}

/* write n bytes in pieces of `piece`, then read everything back */
static int put_get(const char *path, unsigned long total, unsigned piece, unsigned seed)
{
    unsigned long off;
    int n;
    for (off = 0; off < total; off += n) {
        unsigned want = (unsigned)(total - off > piece ? piece : total - off);
        fill(buf, want, seed, off);
        n = ysd_fs_write(path, off, buf, want);
        if (n != (int)want) return -1;
    }
    for (off = 0; off < total; off += n) {
        unsigned want = (unsigned)(total - off > sizeof rbuf ? sizeof rbuf : total - off);
        n = ysd_fs_read(path, off, rbuf, want);
        if (n != (int)want) return -2;
        fill(buf, want, seed, off);
        if (memcmp(buf, rbuf, want)) return -3;
    }
    return 0;
}

static int count_dir(const char *dir)
{
    fs_dirent_t e;
    int i;
    for (i = 0; ysd_fs_readdir(dir, (unsigned)i, &e) == 0; i++) ;
    return i;
}
static int has_name(const char *dir, const char *name)
{
    fs_dirent_t e;
    int i;
    for (i = 0; ysd_fs_readdir(dir, (unsigned)i, &e) == 0; i++) if (strcmp(e.name, name) == 0) return 1;
    return 0;
}

int main(void)
{
    unsigned long total, free0, free1, size;
    int writable, type, i, n;
    char name[40];
    fs_dirent_t e;

    CHECK(ysd_fs_statfs(&total, &free0, &writable) == 0 && total > 100);
    if (!writable) {                                          /* a card that cannot write: everything is refused, nothing breaks */
        CHECK(ysd_fs_create("/new.txt", FS_TYPE_FILE) == FS_EROFS);
        CHECK(ysd_fs_write("/etc/motd", 0, "x", 1) == FS_EROFS);
        CHECK(ysd_fs_unlink("/etc/motd") == FS_EROFS);
        CHECK(ysd_fs_rename("/etc/motd", "/etc/m2") == FS_EROFS);
        CHECK(ysd_fs_trunc("/etc/motd", 0) == FS_EROFS);
        CHECK(ysd_fs_stat("/etc/motd", &size, &type) == 0 && size > 10);
        printf("fswtest: PASS (read only, %d checks)\n", checks);
        return fails != 0;
    }
    CHECK(free0 > 500);

    /* ---- a new file: create, write, read, stat ---- */
    CHECK(ysd_fs_create("/w1.txt", FS_TYPE_FILE) == 0);
    CHECK(ysd_fs_create("/w1.txt", FS_TYPE_FILE) == FS_EEXIST);
    CHECK(ysd_fs_stat("/w1.txt", &size, &type) == 0 && size == 0 && type == FS_TYPE_FILE);
    CHECK(ysd_fs_write("/w1.txt", 0, "hello, YFS\n", 11) == 11);
    CHECK(ysd_fs_stat("/w1.txt", &size, &type) == 0 && size == 11);
    CHECK(ysd_fs_read("/w1.txt", 0, rbuf, 100) == 11 && memcmp(rbuf, "hello, YFS\n", 11) == 0);
    CHECK(ysd_fs_write("/w1.txt", 11, "second\n", 7) == 7);                /* append */
    CHECK(ysd_fs_read("/w1.txt", 0, rbuf, 100) == 18 && memcmp(rbuf + 11, "second\n", 7) == 0);
    CHECK(ysd_fs_write("/w1.txt", 3, "LO", 2) == 2);                      /* overwrite inside */
    CHECK(ysd_fs_read("/w1.txt", 0, rbuf, 5) == 5 && memcmp(rbuf, "helLO", 5) == 0);
    CHECK(ysd_fs_write("/w1.txt", 100, "x", 1) == FS_EINVAL);             /* no holes */
    CHECK(ysd_fs_write("/nofile", 0, "x", 1) == FS_ENOENT);
    CHECK(ysd_fs_write("/etc", 0, "x", 1) == FS_ENOTDIR);
    CHECK(ysd_fs_create("/no/such/x", FS_TYPE_FILE) == FS_ENOENT);
    CHECK(ysd_fs_create("/etc/motd/x", FS_TYPE_FILE) == FS_ENOTDIR);
    CHECK(ysd_fs_create("/bad name with a very long component", FS_TYPE_FILE) == FS_EINVAL);
    CHECK(ysd_fs_create("/rom/x", FS_TYPE_FILE) == FS_EROFS);
    CHECK(ysd_fs_unlink("/rom/hello") == FS_EROFS);

    /* ---- a file that has to move: two neighbours, the first one grows ---- */
    CHECK(ysd_fs_create("/m1", FS_TYPE_FILE) == 0 && ysd_fs_create("/m2", FS_TYPE_FILE) == 0);
    CHECK(put_get("/m1", 700, 700, 1) == 0);                              /* 2 sectors (+ slack) */
    CHECK(put_get("/m2", 1500, 500, 2) == 0);
    for (i = 0; i < 30; i++) {                                            /* m1 grows by 100 bytes at a time past its slack */
        fill(buf, 100, 3, 0);
        CHECK(ysd_fs_write("/m1", 700UL + 100UL * (unsigned)i, buf, 100) == 100);
    }
    CHECK(ysd_fs_stat("/m1", &size, &type) == 0 && size == 3700UL);
    CHECK(ysd_fs_read("/m1", 0, rbuf, 700) == 700);
    fill(buf, 700, 1, 0);
    CHECK(memcmp(buf, rbuf, 700) == 0);
    CHECK(ysd_fs_read("/m1", 700, rbuf, 1000) == 1000);
    fill(buf, 100, 3, 0);
    CHECK(memcmp(buf, rbuf, 100) == 0 && memcmp(buf, rbuf + 900, 100) == 0);
    CHECK(ysd_fs_read("/m2", 0, rbuf, 1500) == 1500);
    {
        int ok = 1;
        unsigned off;
        for (off = 0; off < 1500; off += 500) { fill(buf, 500, 2, off); if (memcmp(buf, rbuf + off, 500)) ok = 0; }
        CHECK(ok);
    }

    /* ---- a big file written in odd pieces ---- */
    CHECK(ysd_fs_create("/big", FS_TYPE_FILE) == 0);
    CHECK(put_get("/big", 20000UL, 777, 5) == 0);
    CHECK(ysd_fs_stat("/big", &size, &type) == 0 && size == 20000UL);

    /* ---- truncate ---- */
    CHECK(ysd_fs_trunc("/big", 30000UL) == FS_EINVAL);
    CHECK(ysd_fs_trunc("/big", 1000) == 0);
    CHECK(ysd_fs_stat("/big", &size, &type) == 0 && size == 1000);
    CHECK(ysd_fs_read("/big", 0, rbuf, 2000) == 1000);
    CHECK(ysd_fs_trunc("/big", 0) == 0);
    CHECK(ysd_fs_stat("/big", &size, &type) == 0 && size == 0 && ysd_fs_read("/big", 0, rbuf, 10) == 0);
    CHECK(ysd_fs_write("/big", 0, "again", 5) == 5 && ysd_fs_read("/big", 0, rbuf, 10) == 5);

    /* ---- directories ---- */
    CHECK(ysd_fs_create("/d1", FS_TYPE_DIR) == 0);
    CHECK(ysd_fs_stat("/d1", &size, &type) == 0 && type == FS_TYPE_DIR && ysd_fs_readdir("/d1", 0, &e) == 1);
    CHECK(ysd_fs_create("/d1/sub", FS_TYPE_DIR) == 0 && ysd_fs_create("/d1/sub/f", FS_TYPE_FILE) == 0);
    CHECK(ysd_fs_write("/d1/sub/f", 0, "in a subdirectory", 17) == 17);
    CHECK(ysd_fs_read("/d1/sub/f", 0, rbuf, 40) == 17 && memcmp(rbuf, "in a subdirectory", 17) == 0);
    CHECK(ysd_fs_unlink("/d1/sub") == FS_ENOTEMPTY);
    CHECK(ysd_fs_unlink("/d1") == FS_ENOTEMPTY);
    CHECK(ysd_fs_rename("/d1", "/d1/sub/inside") == FS_EINVAL);
    CHECK(ysd_fs_rename("/d1/sub/f", "/d1/g") == 0);
    CHECK(ysd_fs_stat("/d1/sub/f", &size, &type) == FS_ENOENT && ysd_fs_stat("/d1/g", &size, &type) == 0 && size == 17);
    CHECK(ysd_fs_rename("/d1/g", "/d1/sub/g2") == 0 && ysd_fs_read("/d1/sub/g2", 0, rbuf, 40) == 17);
    CHECK(ysd_fs_rename("/d1/sub/g2", "/w1.txt") == FS_EEXIST);
    CHECK(ysd_fs_rename("/d1/sub", "/sub2") == 0);                        /* a directory moves with its contents */
    CHECK(ysd_fs_read("/sub2/g2", 0, rbuf, 40) == 17 && ysd_fs_stat("/d1/sub", &size, &type) == FS_ENOENT);
    CHECK(ysd_fs_unlink("/sub2/g2") == 0 && ysd_fs_unlink("/sub2") == 0 && ysd_fs_unlink("/d1") == 0);
    CHECK(ysd_fs_stat("/d1", &size, &type) == FS_ENOENT && !has_name("/", "d1") && has_name("/", "sub2") == 0);
    CHECK(ysd_fs_unlink("/d1") == FS_ENOENT);
    CHECK(ysd_fs_unlink("/") == FS_EINVAL);

    /* ---- a directory that grows past a sector (16 entries) and moves, a root that does the same ---- */
    CHECK(ysd_fs_create("/many", FS_TYPE_DIR) == 0);
    for (i = 0; i < 40; i++) {
        mkname(name, "/many/file", i);
        CHECK(ysd_fs_create(name, FS_TYPE_FILE) == 0);
        mkname((char *)buf, "content ", i);
        n = 10;
        CHECK(ysd_fs_write(name, 0, buf, (unsigned)n) == n);
    }
    CHECK(count_dir("/many") == 40);
    for (i = 0; i < 40; i++) {
        mkname(name, "/many/file", i);
        n = ysd_fs_read(name, 0, rbuf, 100);
        mkname((char *)buf, "content ", i);
        CHECK(n == 10 && memcmp(buf, rbuf, (unsigned)n) == 0);
    }
    for (i = 0; i < 40; i += 2) { mkname(name, "/many/file", i); CHECK(ysd_fs_unlink(name) == 0); }
    CHECK(count_dir("/many") == 20 && !has_name("/many", "file00") && has_name("/many", "file01"));
    for (i = 0; i < 10; i++) { mkname(name, "/many/new", i); CHECK(ysd_fs_create(name, FS_TYPE_FILE) == 0); }     /* the free slots are reused */
    CHECK(count_dir("/many") == 30);
    for (i = 0; i < 40; i++) {                                           /* the root: more than 16 entries */
        mkname(name, "/r", i);
        CHECK(ysd_fs_create(name, FS_TYPE_FILE) == 0);
    }
    CHECK(has_name("/", "r39") && has_name("/", "etc") && has_name("/", "w1.txt") && has_name("/", "many"));
    for (i = 0; i < 40; i++) { mkname(name, "/r", i); CHECK(ysd_fs_unlink(name) == 0); }
    CHECK(!has_name("/", "r00") && has_name("/", "etc"));
    for (i = 1; i < 40; i += 2) { mkname(name, "/many/file", i); CHECK(ysd_fs_unlink(name) == 0); }
    for (i = 0; i < 10; i++) { mkname(name, "/many/new", i); CHECK(ysd_fs_unlink(name) == 0); }
    CHECK(count_dir("/many") == 0 && ysd_fs_unlink("/many") == 0);

    /* ---- a program written to the card runs ---- */
    {
        unsigned long sz;
        int tid, got;
        CHECK(ysd_fs_stat("/bin/sdhello", &sz, &type) == 0 && sz > 100 && sz < sizeof buf * 8);
        CHECK(ysd_fs_create("/bin/copy", FS_TYPE_FILE) == 0);
        for (i = 0; (unsigned long)i * sizeof buf < sz; i++) {
            got = ysd_fs_read("/bin/sdhello", (unsigned long)i * sizeof buf, buf, sizeof buf);
            CHECK(got > 0 && ysd_fs_write("/bin/copy", (unsigned long)i * sizeof buf, buf, (unsigned)got) == got);
        }
        CHECK(ysd_fs_stat("/bin/copy", &size, &type) == 0 && size == sz);
        tid = ysd_fs_exec("/bin/copy", 1);
        CHECK(tid > 0);
        if (tid > 0) { int st, pr, pg; for (n = 0; n < 500; n++) { if (ysd_ps(tid, &st, &pr, &pg) < 0 || st == 0) break; ysd_sleep(1); } CHECK(n < 500); }
        CHECK(ysd_fs_unlink("/bin/copy") == 0);
    }

    /* ---- the card fills up: the error, and the space comes back ---- */
    CHECK(ysd_fs_create("/fill", FS_TYPE_FILE) == 0);
    {
        unsigned long off = 0;
        int r = 0;
        memset(buf, 0x5A, sizeof buf);
        while (off < 3000000UL) {
            r = ysd_fs_write("/fill", off, buf, sizeof buf);
            if (r != (int)sizeof buf) break;
            off += sizeof buf;
        }
        CHECK(r == FS_ENOSPC || r == FS_EBIG);
        CHECK(off > 100000UL);
        ysd_fs_create("/fill2", FS_TYPE_FILE);                     /* (may or may not fit: a directory slot needs no new sector) */
        ysd_fs_unlink("/fill2");
        CHECK(ysd_fs_unlink("/fill") == 0);
    }

    /* ---- clean up what was made; the free space must be what it was (no sector is lost) ---- */
    CHECK(ysd_fs_unlink("/m1") == 0 && ysd_fs_unlink("/m2") == 0 && ysd_fs_unlink("/big") == 0);
    CHECK(ysd_fs_unlink("/w1.txt") == 0);
    CHECK(ysd_fs_statfs(&total, &free1, &writable) == 0);
    if (free1 != free0) printf("fswtest: free sectors %u -> %u\n", (unsigned)free0, (unsigned)free1);
    CHECK(free1 == free0);
    /* one file left behind for the host check (tests/yfs_check.py) */
    CHECK(ysd_fs_create("/keep", FS_TYPE_FILE) == 0 && ysd_fs_write("/keep", 0, "kept\n", 5) == 5);
    CHECK(ysd_fs_create("/keepdir", FS_TYPE_DIR) == 0 && ysd_fs_create("/keepdir/a", FS_TYPE_FILE) == 0 && ysd_fs_write("/keepdir/a", 0, "A", 1) == 1);

    if (fails) printf("fswtest: %d of %d checks FAILED\n", fails, checks);
    else printf("fswtest: PASS (%d checks, %u sectors free)\n", checks, (unsigned)free0);
    return fails != 0;
}
