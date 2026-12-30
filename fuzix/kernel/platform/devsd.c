/* SPDX-License-Identifier: GPL-2.0-only */
/* ============================================================
 * YSD9000_poc  fuzix/kernel/platform/devsd.c
 * Version : 0.1.0
 * Date    : 2026-10-17
 * History :
 *   0.1.0  2026-10-17  Initial release.
 * ============================================================ */
/* Block device 1 (/dev/hd1): the FUZIX file system area of the SD card (YSD8003 / YSD8003A, 512-byte sectors), from sector
   SD_FS_LBA to the end of the card.  Reads work on both controllers; writes need the YSD8003A (SD_ID bit0): without it the
   device can only be opened read-only (so `mount` without MS_RDONLY fails).  The transfer is programmed I/O and the CPU waits
   for the controller (about 2 ms per sector on the board).  hd_* dispatch to this device (minor 1) and to the RAM disk (minor 0). */
#include <kernel.h>
#include <kdata.h>
#include <printf.h>
#include "ysd.h"
#include "devrd.h"
#include "devsd.h"

#define SD_REG(a)	(*(volatile uint8_t *)(a))
#define SD_CMD		SD_REG(0xFCA0)
#define SD_STAT		SD_REG(0xFCA2)
#define SD_LBA(n)	SD_REG(0xFCA4 + (n))
#define SD_BUFPTR_LO	SD_REG(0xFCA8)
#define SD_BUFPTR_HI	SD_REG(0xFCA9)
#define SD_DATA		SD_REG(0xFCAA)
#define SD_ID		SD_REG(0xFCAD)
#define SD_DATAW	(*(volatile uint16_t *)0xFCB6)	/* YSD8003A, SD_ID bit2: two buffer bytes in one 16 bit access, BUF_PTR += 2 */
#define SD_DISK(n)	SD_REG(0xFCAE + (n))
#define ST_ERROR	0x02
#define ST_READY	0x04

static uint32_t sd_blocks;		/* sectors of the file system area (0: no card) */
static uint8_t sd_writable;
static uint8_t sdbuf[512];

void sd_init(void)
{
	uint32_t total = (uint32_t)SD_DISK(0) | ((uint32_t)SD_DISK(1) << 8) | ((uint32_t)SD_DISK(2) << 16) | ((uint32_t)SD_DISK(3) << 24);

	if (total > SD_FS_LBA)
		sd_blocks = total - SD_FS_LBA;
	sd_writable = (SD_ID & 3) == 1;		/* writes supported and the card is not write protected */
	if (sd_blocks)
		kprintf("hd1: SD card, %dM from sector %d, %s\n", (uint16_t)(sd_blocks >> 11), SD_FS_LBA, sd_writable ? "read/write" : "read only");
	else
		kputs("hd1: no SD card file system\n");
}

/* one sector between the card and buf (a kernel address) */
static int sd_sector(uint32_t block, uint8_t *buf, uint_fast8_t is_read)
{
	uint32_t lba = block + SD_FS_LBA;
	uint16_t i;
	uint8_t st;

	SD_LBA(0) = (uint8_t)lba;
	SD_LBA(1) = (uint8_t)(lba >> 8);
	SD_LBA(2) = (uint8_t)(lba >> 16);
	SD_LBA(3) = (uint8_t)(lba >> 24);
	if (!is_read) {
		SD_BUFPTR_LO = 0;
		SD_BUFPTR_HI = 0;
		if ((SD_ID & 4) && !((uint16_t)buf & 1)) {	/* the word port (the buffer needs an even address) */
			const uint16_t *w = (const uint16_t *)buf;
			for (i = 0; i < 256; i += 4) {
				SD_DATAW = w[0]; SD_DATAW = w[1]; SD_DATAW = w[2]; SD_DATAW = w[3];
				w += 4;
			}
		} else
			for (i = 0; i < 512; i++)
				SD_DATA = buf[i];
		SD_CMD = 1;		/* WRITE_SETUP: for the next EXEC only */
	} else
		SD_CMD = 0;
	SD_CMD = 2;			/* EXEC */
	do
		st = SD_STAT;		/* the first read says BUSY */
	while (!(st & (ST_ERROR | ST_READY)));
	if (st & ST_ERROR)
		return -1;
	if (is_read) {
		if ((SD_ID & 4) && !((uint16_t)buf & 1)) {
			uint16_t *w = (uint16_t *)buf;
			for (i = 0; i < 256; i += 4) {
				w[0] = SD_DATAW; w[1] = SD_DATAW; w[2] = SD_DATAW; w[3] = SD_DATAW;
				w += 4;
			}
		} else
			for (i = 0; i < 512; i++)
				buf[i] = SD_DATA;
	}
	return 0;
}

static int sd_transfer(uint_fast8_t is_read, uint_fast8_t rawflag)
{
	uint16_t ct = 0;

	if (!sd_blocks) {
		udata.u_error = ENXIO;
		return -1;
	}
	if (!is_read && !sd_writable) {
		udata.u_error = EROFS;
		return -1;
	}
	if (rawflag == 1 && d_blkoff(9))
		return -1;
	while (ct < udata.u_nblock) {
		if (udata.u_block >= sd_blocks) {
			if (ct == 0) {
				udata.u_error = EIO;
				return -1;
			}
			break;
		}
		if (rawflag == 1) {
			if (!is_read)
				_uget(udata.u_dptr, sdbuf, 512);
			if (sd_sector(udata.u_block, sdbuf, is_read)) {
				udata.u_error = EIO;
				return -1;
			}
			if (is_read)
				_uput(sdbuf, udata.u_dptr, 512);
		} else if (sd_sector(udata.u_block, (uint8_t *)udata.u_dptr, is_read)) {
			udata.u_error = EIO;
			return -1;
		}
		udata.u_block++;
		udata.u_dptr += 512;
		ct++;
	}
	return ct << 9;
}

int hd_open(uint_fast8_t minor, uint16_t flag)
{
	if (minor == 0)
		return rd_open(minor, flag);
	if (minor != 1 || !sd_blocks) {
		udata.u_error = ENXIO;
		return -1;
	}
	if (O_ACCMODE(flag) != O_RDONLY && !sd_writable) {
		udata.u_error = EROFS;
		return -1;
	}
	return 0;
}

int hd_read(uint_fast8_t minor, uint_fast8_t rawflag, uint_fast8_t flag)
{
	if (minor == 0)
		return rd_read(minor, rawflag, flag);
	return sd_transfer(1, rawflag);
}

int hd_write(uint_fast8_t minor, uint_fast8_t rawflag, uint_fast8_t flag)
{
	if (minor == 0)
		return rd_write(minor, rawflag, flag);
	return sd_transfer(0, rawflag);
}

/* SDIO_WRITABLE (0x5301): 1 if the device can be written; BLKFLSBUF: nothing to flush (every write goes straight to the card) */
int hd_ioctl(uint_fast8_t minor, uarg_t request, char *data)
{
	if (request == BLKFLSBUF)
		return 0;
	if (request == 0x5301 && minor == 1)
		return sd_writable;
	return -1;
}
