/* ============================================================
 * YSD9000_poc  os/user/fstest.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-04  /rom checks.
 * ============================================================ */
/* File system self-test (a ROM program).  Expects the test card (make build/disk.img / build/data.img):
 *   /etc/motd (text)  /data/pat.bin (3072 bytes, byte x = 7*(x>>9) + (x&511))  /bin/sdhello  /bin/sieve  /empty (dir) */
#include <stdio.h>
#include <string.h>
#include "ysdos.h"

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("fstest: FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static unsigned char pat(unsigned long x) { return (unsigned char)(7 * (unsigned)(x >> 9) + (unsigned)(x & 511)); }

int main(void)
{
    unsigned long size, sectors;
    int type, n, i, tid;
    unsigned char buf[800];
    fs_dirent_t e;
    int found_hello = 0, found_sieve = 0, count = 0;
    unsigned long off;

    CHECK(ysd_fs_info(&sectors) == 0 && sectors > 4);
    CHECK(ysd_fs_stat("/data/pat.bin", &size, &type) == 0 && size == 3072UL && type == FS_TYPE_FILE);
    CHECK(ysd_fs_stat("/data", &size, &type) == 0 && type == FS_TYPE_DIR);
    CHECK(ysd_fs_stat("/", &size, &type) == 0 && type == FS_TYPE_DIR);
    CHECK(ysd_fs_stat("//data//pat.bin", &size, &type) == 0 && size == 3072UL);
    CHECK(ysd_fs_stat("/nonexistent", &size, &type) == FS_ENOENT);
    CHECK(ysd_fs_stat("/data/nope", &size, &type) == FS_ENOENT);
    CHECK(ysd_fs_stat("/etc/motd/x", &size, &type) == FS_ENOTDIR);

    /* whole file in 700-byte reads (crosses sector boundaries), then an unaligned slice, then the end of the file */
    for (off = 0; off < 3072UL; ) {
        n = ysd_fs_read("/data/pat.bin", off, buf, 700);
        CHECK(n > 0);
        if (n <= 0) break;
        for (i = 0; i < n; i++) if (buf[i] != pat(off + i)) { CHECK(0); break; }
        off += n;
    }
    CHECK(off == 3072UL);
    n = ysd_fs_read("/data/pat.bin", 1000, buf, 100);
    CHECK(n == 100);
    for (i = 0; i < 100; i++) if (buf[i] != pat(1000UL + i)) { CHECK(0); break; }
    CHECK(ysd_fs_read("/data/pat.bin", 3000, buf, 500) == 72);
    CHECK(ysd_fs_read("/data/pat.bin", 3072, buf, 10) == 0);
    CHECK(ysd_fs_read("/data/pat.bin", 5000, buf, 10) == 0);
    CHECK(ysd_fs_read("/data", 0, buf, 10) == FS_ENOTDIR);
    CHECK(ysd_fs_read("/missing", 0, buf, 10) == FS_ENOENT);

    n = ysd_fs_read("/etc/motd", 0, buf, 100);
    CHECK(n > 11 && memcmp(buf, "SORA SD card", 12) == 0);

    /* directories */
    for (i = 0; ysd_fs_readdir("/bin", (unsigned)i, &e) == 0; i++) {
        count++;
        if (strcmp(e.name, "sdhello") == 0) { found_hello = 1; CHECK(e.type == FS_TYPE_FILE && (e.flags & 1)); }
        if (strcmp(e.name, "sieve") == 0) found_sieve = 1;
    }
    CHECK(count >= 2 && found_hello && found_sieve);
    CHECK(ysd_fs_readdir("/bin", 100, &e) == 1);
    CHECK(ysd_fs_readdir("/empty", 0, &e) == 1);
    CHECK(ysd_fs_readdir("/etc/motd", 0, &e) == FS_ENOTDIR);
    CHECK(ysd_fs_readdir("/", 0, &e) == 0);

    /* the ROM program archive is the directory /rom (served without any card): names, ids, sizes, FS_PROG */
    {
        int hello = ysd_fs_prog("hello"), n, found_fs = 0, found_pm = 0, ok_ids = 1;
        char nm[9];
        CHECK(ysd_fs_stat("/rom", &size, &type) == 0 && type == FS_TYPE_DIR);
        CHECK(ysd_fs_stat("/rom/hello", &size, &type) == 0 && type == FS_TYPE_FILE && size > 4096UL);
        CHECK(hello >= 3 && ysd_fs_prog("/rom/hello") == hello && ysd_fs_prog("nosuchprog") == FS_ENOENT);
        CHECK(ysd_fs_prog("/bin/sdhello") == FS_ENOENT && ysd_fs_prog("/rom") == FS_ENOENT);
        for (n = 0; ysd_fs_readdir("/rom", (unsigned)n, &e) == 0; n++) {
            if (e.rsv0 != (unsigned)n || !(e.flags & 1)) ok_ids = 0;
            if (strcmp(e.name, "fs") == 0) found_fs = 1;
            if (strcmp(e.name, "pm") == 0) found_pm = 1;
        }
        CHECK(n >= 12 && ok_ids && found_fs && found_pm);
        CHECK(ysd_fs_readdir("/rom", 999, &e) == 1);
        CHECK(ysd_progname(hello, nm) == 0 && strcmp(nm, "hello") == 0 && ysd_findprog("hello") == hello && ysd_findprog("zz") == -1);
        CHECK(ysd_fs_read("/rom/hello", 0, buf, 10) == FS_EIO);          /* program images are not readable as files */
        CHECK(ysd_fs_stat("/rom/nosuch", &size, &type) == FS_ENOENT && ysd_fs_stat("/rom/hello/x", &size, &type) == FS_ENOTDIR);
    }

    /* programs: a data file is not an executable (bad image), a missing file, then the real thing */
    CHECK(ysd_fs_exec("/etc/motd", 1) == -5);
    CHECK(ysd_fs_exec("/bin/bad", 1) == -5);
    CHECK(ysd_fs_exec("/bin/missing", 1) == FS_ENOENT);
    CHECK(ysd_fs_exec("/data", 1) == FS_ENOTDIR);
    tid = ysd_fs_exec("/bin/sdhello", 1);
    CHECK(tid > 0);
    if (tid > 0) {                                           /* wait for it to finish */
        int st, pr, pg;
        for (n = 0; n < 500; n++) { if (ysd_ps(tid, &st, &pr, &pg) < 0 || st == 0) break; ysd_sleep(1); }
        CHECK(n < 500);
    }
    /* the kernel returns every private frame of an exited program: start a program from the card 60 times */
    for (i = 0; i < 60; i++) {
        int st, pr, pg;
        tid = ysd_fs_exec("/bin/sdnop", 1);
        if (tid <= 0) { CHECK(tid > 0); break; }
        for (n = 0; n < 500; n++) { if (ysd_ps(tid, &st, &pr, &pg) < 0 || st == 0) break; ysd_sleep(1); }
        if (n >= 500) { CHECK(n < 500); break; }
    }
    CHECK(i == 60);
    tid = ysd_fs_exec("/bin/sdpriv", 1);                                         /* prints its verdict itself */
    CHECK(tid > 0);
    if (tid > 0) { int st, pr, pg; for (n = 0; n < 500; n++) { if (ysd_ps(tid, &st, &pr, &pg) < 0 || st == 0) break; ysd_sleep(1); } }
    /* bad pointers and privileges: the kernel validates every cross-address-space access */
    {
        ysd_msg_t m;
        m.tag = FS_STAT; m.w1 = 0x6000; m.w2 = m.w3 = 0;                          /* request block in an unmapped page */
        CHECK(ysd_call(ysd_getsvc(SVC_FS), &m) >= 0 && m.tag == -5);
        CHECK(ysd_putdata(1, 0x2000, buf, 4) == -3);                              /* tid 1 is not blocked in a call to us */
        CHECK(ysd_getdata(ysd_gettid(), 0x2000, buf, 4) == -3);                   /* neither are we ourselves */
        CHECK(ysd_exec(buf, 100, 0, 1, 0) == -5);                                 /* we may exec, but this is not an image */
        CHECK(ysd_exec(buf, 1, 0, 1, 0) == -5);
        CHECK(ysd_exec((char *)buf + 1, 100, 0, 1, 0) == -5);                     /* odd address */
    }
    if (fails) printf("fstest: %d of %d checks FAILED\n", fails, checks);
    else printf("fstest: PASS (%d checks)\n", checks);
    return fails != 0;
}
