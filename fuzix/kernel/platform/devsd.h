/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __DEVSD_DOT_H__
#define __DEVSD_DOT_H__
/* YSD9000_poc  fuzix/kernel/platform/devsd.h  0.1.0 2026-10-17 */
#define SD_FS_LBA	2048		/* the FUZIX file system area of the card starts at sector 2048 (1 MB) */
extern void sd_init(void);
extern int hd_open(uint_fast8_t minor, uint16_t flag);
extern int hd_read(uint_fast8_t minor, uint_fast8_t rawflag, uint_fast8_t flag);
extern int hd_write(uint_fast8_t minor, uint_fast8_t rawflag, uint_fast8_t flag);
extern int hd_ioctl(uint_fast8_t minor, uarg_t request, char *data);
#endif
