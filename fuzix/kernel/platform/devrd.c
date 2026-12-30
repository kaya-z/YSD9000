/* SPDX-License-Identifier: GPL-2.0-only */
/* ============================================================
 * YSD9000_poc  fuzix/kernel/platform/devrd.c
 * Version : 0.1.0
 * Date    : 2026-10-09
 * History :
 *   0.1.0  2026-10-09  Initial release (FUZIX port).
 * ============================================================ */
/* Block device 0: the root file system image that the boot loader read from the SD card into RAM frames
   (boot_rdppn, boot_rdframes).  Reads and writes are plain copies through kernel window page D. */
#include <kernel.h>
#include <kdata.h>
#include <printf.h>
#include "ysd.h"
#include "devrd.h"

static uint16_t rd_blocks;

void rd_init(void)
{
	rd_blocks = boot_rdframes * 8;
	kprintf("hd0: %dK RAM disk at frame %x\n", boot_rdframes * 4, boot_rdppn);
}

static int rd_transfer(uint_fast8_t is_read, uint_fast8_t minor, uint_fast8_t rawflag)
{
	uint16_t ct = 0, off;
	uint8_t *win;

	if (minor != 0) {
		udata.u_error = ENXIO;
		return -1;
	}
	if (rawflag == 1 && d_blkoff(9))
		return -1;
	while (ct < udata.u_nblock) {
		if (udata.u_block >= rd_blocks) {
			if (ct == 0) {
				udata.u_error = EIO;
				return -1;
			}
			break;
		}
		ysd_map_window(0, boot_rdppn + (udata.u_block >> 3));
		win = WINDOW_D + ((udata.u_block & 7) << 9);
		if (is_read) {
			if (rawflag == 1)
				_uput(win, udata.u_dptr, 512);
			else
				memcpy(udata.u_dptr, win, 512);
		} else {
			if (rawflag == 1)
				_uget(udata.u_dptr, win, 512);
			else
				memcpy(win, udata.u_dptr, 512);
		}
		ysd_map_window(0, 0);
		udata.u_block++;
		udata.u_dptr += 512;
		ct++;
	}
	return ct << 9;
}

int rd_open(uint_fast8_t minor, uint16_t flag)
{
	if (minor != 0) {
		udata.u_error = ENXIO;
		return -1;
	}
	return 0;
}

int rd_read(uint_fast8_t minor, uint_fast8_t rawflag, uint_fast8_t flag)
{
	return rd_transfer(1, minor, rawflag);
}

int rd_write(uint_fast8_t minor, uint_fast8_t rawflag, uint_fast8_t flag)
{
	return rd_transfer(0, minor, rawflag);
}
