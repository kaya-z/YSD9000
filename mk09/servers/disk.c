/* SPDX-License-Identifier: MIT */
/*
 * disk.c - the disk server (TASK 2)
 *
 * Block device for the SD card (512 byte sectors).  The client sees 512 byte blocks.
 * With a YSD8003A (SD_ID bit0) a block is written to the card (CMD24).  With the read only YSD8003 a block that is
 * written goes to a volatile overlay in the RAM block store of the kernel (mk_xblk, outside the 64 KB of any task)
 * and from then on is read from there; the card itself is never changed and the overlay is lost at power off.
 * A write protected card (SD_ID bit1) refuses writes (E_PERM).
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
static u8 hw_write;                     /* the controller writes (YSD8003A) */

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
    for (i = 0; i < BLKSIZE; i += 8) {  /* DATA advances the buffer pointer, which EXEC set to 0 (eight bytes a turn: the loop costs as much as the bus) */
        p[0] = SD_DATA; p[1] = SD_DATA; p[2] = SD_DATA; p[3] = SD_DATA;
        p[4] = SD_DATA; p[5] = SD_DATA; p[6] = SD_DATA; p[7] = SD_DATA;
        p += 8;
    }
    return E_OK;
}

static u8 sd_write(u16 lo, u16 hi, const u8 *p)
{
    u16 i;
    u8 st;
    SD_BUFPTR_LO = 0;
    SD_BUFPTR_HI = 0;
    for (i = 0; i < BLKSIZE; i += 8) {
        SD_DATA = p[0]; SD_DATA = p[1]; SD_DATA = p[2]; SD_DATA = p[3];
        SD_DATA = p[4]; SD_DATA = p[5]; SD_DATA = p[6]; SD_DATA = p[7];
        p += 8;
    }
    SD_LBA(0) = (u8)lo;
    SD_LBA(1) = (u8)(lo >> 8);
    SD_LBA(2) = (u8)hi;
    SD_LBA(3) = (u8)(hi >> 8);
    SD_CMD = 1;                         /* WRITE_SETUP (for the next EXEC only) */
    SD_CMD = 2;                         /* EXEC */
    do {
        st = SD_STAT;
    } while (!(st & (SD_ERROR | SD_READY)));
    return (st & SD_ERROR) ? E_IO : E_OK;
}

int main(void)
{
    msg_t m, r;
    u8 st;
    u16 e, i;

    for (i = 0; i < OVL_N; i++) ovl_hi[i] = OVL_EMPTY;
    hw_write = SD_ID & 1;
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
            if (st == E_OK && hw_write) {
                st = (SD_ID & 2) ? E_PERM : sd_write(m.a, m.d & 0xFF, buf);
            } else if (st == E_OK) {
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
