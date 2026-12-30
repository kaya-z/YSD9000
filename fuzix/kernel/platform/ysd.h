/* SPDX-License-Identifier: GPL-2.0-only */
/* ============================================================
 * YSD9000_poc  fuzix/kernel/platform/ysd.h
 * Version : 0.1.0
 * Date    : 2026-10-09
 * History :
 *   0.1.0  2026-10-09  Initial release (FUZIX port).
 * ============================================================ */
#ifndef YSD_H
#define YSD_H
/* primitives in ysd.s */
extern uint16_t ysd_ldu(uint16_t addr);
extern void ysd_stu(uint16_t addr, uint16_t value);
extern uint16_t ysd_rd_usp(void);
extern void ysd_wr_usp(uint16_t v);
extern void ysd_mapw(uint16_t index, uint16_t entry);
extern uint16_t ysd_faddr(void);
extern void ysd_wait(void);
extern void ysd_reset(void);
extern void ysd_halt(uint16_t code);
extern void ysd_copy1k(uint16_t q);
extern void ysd_rx_service(void);

/* ysdmm.c */
extern uint16_t boot_kppn, boot_kframes, boot_rdppn, boot_rdframes;
extern void ysd_load_umap(ptptr p);
extern void ysd_map_window(uint8_t window, uint16_t frame);	/* window 0 = page D, 1 = page E (frame 0 = unmap) */
#define WINDOW_D	((uint8_t *)0xD000)
#define WINDOW_E	((uint8_t *)0xE000)
extern uint16_t ysd_fork_copy(uint16_t sp, ptptr child);
extern void ysd_early(void);

/* devtty.c */
extern void ysd_tty_tick(void);
extern void ysd_irq1(void);
extern void ysd_timer_ack(void);
#endif
