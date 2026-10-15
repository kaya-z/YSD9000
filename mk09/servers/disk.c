/* SPDX-License-Identifier: MIT */
/*
 * disk.c - the disk server (TASK 2)
 *
 * Block device for the SD card (YSD8003, 512 byte sectors, read only) behind a volatile write overlay.
 * The client sees 512 byte blocks.  The storage controller can only read, so a block that is written goes to
 * the RAM block store of the kernel (mk_xblk, outside the 64 KB of any task) and from then on is read from
 * there; the card itself is never changed.  The overlay is lost at power off.  (A write capable controller
 * would replace ovl_find / the mk_xblk calls with a sector write.)
 * The data goes through a 512 byte buffer of this server and is copied to / from the client's granted
 * buffer by the kernel.
 */
#include "types.h"
#include "mk09.h"
#include "proto.h"
#include "bsp.h"
#include "memmap.h"

#define OVL_N       512                 /* = XBLK_COUNT: one table entry per block of the store */
#define OVL_EMPTY   0xFFFFu

static u8 buf[BLKSIZE];
static u16 ovl_lo[OVL_N], ovl_hi[OVL_N];
static u16 ovl_used;

static u16 ovl_hash(u16 lo, u16 hi)
{
    return (u16)((lo ^ (hi * 31u) ^ (lo >> 5)) & (OVL_N - 1));
}

/* the entry (= the block of the store) of lba, or 0xFFFF; with 'make' a free entry is taken for a new one */
static u16 ovl_find(u16 lo, u16 hi, u8 make)
{
    u16 i = ovl_hash(lo, hi), n;
    for (n = 0; n < OVL_N; n++) {
        if (ovl_hi[i] == OVL_EMPTY) {
            if (!make) return 0xFFFF;
            ovl_lo[i] = lo;
            ovl_hi[i] = hi;
            ovl_used++;
            return i;
        }
        if (ovl_lo[i] == lo && ovl_hi[i] == hi) return i;
        i = (i + 1) & (OVL_N - 1);
    }
    return 0xFFFF;
}

static u8 sd_read(u16 lo, u16 hi, u8 *p)
{
    u16 i;
    u8 st;
    SD_LBA(0) = (u8)lo;
    SD_LBA(1) = (u8)(lo >> 8);
    SD_LBA(2) = (u8)hi;
    SD_LBA(3) = (u8)(hi >> 8);
    SD_CMD = 0;                         /* READ_SETUP */
    SD_CMD = 2;                         /* EXEC */
    do {
        st = SD_STAT;                   /* the first read says BUSY (1) */
    } while (!(st & (SD_ERROR | SD_READY)));
    if (st & SD_ERROR) return E_IO;
    for (i = 0; i < BLKSIZE; i++)       /* DATA advances the buffer pointer, which EXEC set to 0 */
        p[i] = SD_DATA;
    return E_OK;
}

int main(void)
{
    msg_t m, r;
    u8 st;
    u16 e, i;

    for (i = 0; i < OVL_N; i++) ovl_hi[i] = OVL_EMPTY;
    for (;;) {
        if (mk_recv(TID_ANY, &m)) continue;
        if (m.src == TID_HW) continue;
        r.op = E_NOSYS;
        r.a = r.b = r.c = r.d = 0;
        switch (m.op) {
        case DISK_READ:
            if (m.c != BLKSIZE || (m.d & 0xFF) > 0x7F) { r.op = E_INVAL; break; }
            e = ovl_used ? ovl_find(m.a, m.d & 0xFF, 0) : 0xFFFF;
            if (e != 0xFFFF) st = mk_xblk(0, e, buf);
            else st = sd_read(m.a, m.d & 0xFF, buf);
            if (st == E_OK) st = mk_copyto(m.src, 0, buf, BLKSIZE);
            r.op = st;
            break;
        case DISK_WRITE:
            if (m.c != BLKSIZE || (m.d & 0xFF) > 0x7F) { r.op = E_INVAL; break; }
            st = mk_copyfrom(m.src, 0, buf, BLKSIZE);
            if (st == E_OK) {
                e = ovl_find(m.a, m.d & 0xFF, 1);
                st = (e == 0xFFFF) ? E_NOSPC : mk_xblk(1, e, buf);
            }
            r.op = st;
            break;
        case DISK_SIZE:
            r.op = E_OK;
            r.a = 1;
            break;
        }
        mk_reply(m.src, &r);
    }
    return 0;
}
