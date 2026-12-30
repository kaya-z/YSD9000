/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __DEVRD_DOT_H__
#define __DEVRD_DOT_H__
/* YSD9000_poc  fuzix/kernel/platform/devrd.h  0.1.0 2026-10-09 */
extern void rd_init(void);
extern int rd_open(uint_fast8_t minor, uint16_t flag);
extern int rd_read(uint_fast8_t minor, uint_fast8_t rawflag, uint_fast8_t flag);
extern int rd_write(uint_fast8_t minor, uint_fast8_t rawflag, uint_fast8_t flag);
#endif
