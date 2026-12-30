/* SPDX-License-Identifier: GPL-2.0-only */
/* ============================================================
 * YSD9000_poc  fuzix/kernel/platform/ysdmm.c
 * Version : 0.1.0
 * Date    : 2026-10-09
 * History :
 *   0.1.0  2026-10-09  Initial release (FUZIX port).
 * ============================================================ */
/* Memory management for FUZIX on the YSD9000_poc: a pool of 4 KB RAM frames.  Every process owns one frame for its
   u_data + kernel stack (mapped at kernel page C when it runs) and as many frames as it needs for the user pages
   0..n-1 (pmap[slot][page]).  p_page = the u_data frame, p_page2 = the saved kernel stack pointer. */
#include <kernel.h>
#include <kdata.h>
#include <printf.h>
#include "ysd.h"

uint16_t boot_kppn, boot_kframes, boot_rdppn, boot_rdframes;

#define NFRAMES		128
static uint8_t freelist[NFRAMES];
static uint8_t nfree;
static uint8_t pool_total;
static uint8_t boot_uframe;			/* the u_data frame the boot context runs on; it becomes init's */
static uint8_t pmap[PTABSIZE][16];

#define KFRAMES		12			/* kernel map pages 0-B */

static uint8_t *slotmap(ptptr p)
{
	return pmap[p - ptab];
}

void ysd_map_window(uint8_t window, uint16_t frame)
{
	ysd_mapw(16 + 13 + window, frame ? (0xC000 | frame) : 0);
}

void ysd_load_umap(ptptr p)
{
	uint8_t *m = slotmap(p);
	uint8_t i;
	for (i = 0; i < 15; i++)
		ysd_mapw(i, m[i] ? (0xE000 | m[i]) : 0);
	ysd_mapw(15, 0);
}

static void copy_frame(uint8_t dst, uint8_t src)
{
	uint16_t q;
	ysd_map_window(0, src);
	ysd_map_window(1, dst);
	for (q = 0; q < 4; q++) {
		ysd_copy1k(q);
		ysd_rx_service();		/* a UART character must not wait for the whole frame */
	}
	ysd_map_window(0, 0);
	ysd_map_window(1, 0);
}

/* ---- boot ---------------------------------------------------------------------------------------------------------- */
void ysd_early(void)
{
	ramsize = 512;
	boot_uframe = boot_kppn + KFRAMES;
	*(volatile uint8_t *)0xFC90 = 0x23;		/* YSD8002 timer: enable, IRQ enable, acknowledge (100 Hz) */
}

void pagemap_init(void)
{
	uint16_t f;
	nfree = 0;
	for (f = 1; f < NFRAMES; f++) {
		if (f >= boot_kppn && f < boot_kppn + KFRAMES + 1)	/* kernel and the boot u_data frame */
			continue;
		if (f >= boot_rdppn && f < boot_rdppn + boot_rdframes)
			continue;
		freelist[nfree++] = f;
	}
	pool_total = nfree;
	procmem = nfree * 4;
}

void map_init(void)
{
	ysd_load_umap(udata.u_ptab);			/* the boot context becomes init */
}

/* ---- allocation ---------------------------------------------------------------------------------------------------- */
int pagemap_alloc(ptptr p)
{
	uint8_t *m = slotmap(p);
	unsigned need = (p->p_top + 0xFFF) >> 12, i;

	if (need > 15)
		return ENOMEM;
	if (nfree < need + (boot_uframe ? 0 : 1))
		return ENOMEM;
	for (i = 0; i < need; i++)
		m[i] = freelist[--nfree];
	for (; i < 16; i++)
		m[i] = 0;
	if (boot_uframe) {
		p->p_page = boot_uframe;
		boot_uframe = 0;
	} else
		p->p_page = freelist[--nfree];
	p->p_page2 = 0;
	return 0;
}

void pagemap_free(ptptr p)
{
	uint8_t *m = slotmap(p);
	uint8_t i;
	for (i = 0; i < 16; i++)
		if (m[i]) {
			freelist[nfree++] = m[i];
			m[i] = 0;
		}
	if (p->p_page) {
		freelist[nfree++] = p->p_page;
		p->p_page = 0;
	}
}

int pagemap_prepare(struct exec *hdr)
{
	return 0;
}

int pagemap_realloc(struct exec *hdr, usize_t size)
{
	ptptr p = udata.u_ptab;
	uint8_t *m = slotmap(p);
	unsigned want = ((unsigned)size + 0xFFF) >> 12, have = 0, i;

	if (want > 15)
		return ENOMEM;
	for (i = 0; i < 15; i++)
		if (m[i])
			have++;
	if (want > have) {
		if (nfree < want - have)
			return ENOMEM;
		for (i = have; i < want; i++)
			m[i] = freelist[--nfree];
	} else {
		for (i = want; i < have; i++) {
			freelist[nfree++] = m[i];
			m[i] = 0;
		}
	}
	p->p_size = want * 4;
	ysd_load_umap(p);
	return 0;
}

usize_t pagemap_mem_used(void)
{
	return (pool_total - nfree) * 4;
}

/* ---- fork ---------------------------------------------------------------------------------------------------------- */
uint16_t ysd_fork_copy(uint16_t sp, ptptr child)
{
	ptptr parent = udata.u_ptab;
	uint8_t *pm = slotmap(parent), *cm = slotmap(child);
	uint8_t i;

	parent->p_page2 = sp;
	udata.u_sp = (void *)sp;
	*(uint16_t *)sp = child->p_pid;			/* the parent resumes with the child's pid in r0 */
	for (i = 0; i < 15; i++)
		if (cm[i] && pm[i])
			copy_frame(cm[i], pm[i]);
	copy_frame(child->p_page, parent->p_page);
	return 0xC000 | child->p_page;
}
