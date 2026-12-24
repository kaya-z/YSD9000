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

/* wait for the end of the command that EXEC started.  The controller pulses INTC bit 1 when it is done (SD_IRQCTRL bit 0, set in main), the kernel
 * notifies this task (NFY_DISK) and it wakes up: the other tasks run during the transfer (2 ms for a block, more for a write) instead of
 * this task spinning on SD_STAT.  mk_recv(TID_HW) takes notifications only: a request of a client stays where it is until the reply.
 * (The first read of SD_STAT after EXEC says BUSY: the loop reads it again.  If the notification
 * came early or twice, the loop just waits for READY / ERROR.) */
static u8 sd_wait(void)
{
    msg_t n;
    u8 st;
    mk_recv(TID_HW, &n);                /* (no read of SD_STAT before the interrupt: in flight a read of it can hold the bus) */
    do {
        st = SD_STAT;
    } while (!(st & (SD_ERROR | SD_READY)));
    return st;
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
    st = sd_wait();
    if (st & SD_ERROR) return E_IO;
    if ((SD_ID & 4) && !((u16)p & 1)) {   /* the word port of the YSD8003A: two bytes an access, 8 words a turn */
        u16 *w = (u16 *)p;
        for (i = 0; i < BLKSIZE; i += 16) {
            w[0] = SD_DATAW; w[1] = SD_DATAW; w[2] = SD_DATAW; w[3] = SD_DATAW;
            w[4] = SD_DATAW; w[5] = SD_DATAW; w[6] = SD_DATAW; w[7] = SD_DATAW;
            w += 8;
        }
        return E_OK;
    }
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
    if ((SD_ID & 4) && !((u16)p & 1)) {   /* the word port */
        const u16 *w = (const u16 *)p;
        for (i = 0; i < BLKSIZE; i += 16) {
            SD_DATAW = w[0]; SD_DATAW = w[1]; SD_DATAW = w[2]; SD_DATAW = w[3];
            SD_DATAW = w[4]; SD_DATAW = w[5]; SD_DATAW = w[6]; SD_DATAW = w[7];
            w += 8;
        }
    } else for (i = 0; i < BLKSIZE; i += 8) {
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
    st = sd_wait();
    return (st & SD_ERROR) ? E_IO : E_OK;
}

int main(void)
{
    msg_t m, r;
    u8 to = 0, st2;                     /* the client that r is for */
    u8 st;
    u16 e, i;

    for (i = 0; i < OVL_N; i++) ovl_hi[i] = OVL_EMPTY;
    hw_write = SD_ID & 1;
    SD_IRQCTRL = 1;                     /* IRQ_EN: an interrupt at the end of every command (sd_wait) */
    for (;;) {
        st2 = to ? mk_replyrecv(to, &r, &m) : mk_recv(TID_ANY, &m);
        to = 0;
        if (st2) continue;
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
        to = m.src;                             /* the reply r goes out with the next receive */
    }
    return 0;
}
