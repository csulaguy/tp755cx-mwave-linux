/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/*
 * mwdma.c - Linux 2.2 module: a physically contiguous buffer below 16 MB for
 * the Mwave DSP's ISA bus-master DMA (SYN22K fetches samples by physical
 * byte address). The pages are marked reserved so a root program can
 * mmap them through /dev/mem. /proc/mwdma prints "PHYS SIZE" in hex, one
 * line per block; the first block is the one older tools use.
 *
 *   insmod mwdma.o [order=N] [kb=K]
 *     order: first block = 2^N pages (default 4 = 64 KB, max 5)
 *     kb:    total wanted; more blocks (largest free first) are added
 *            until it is reached, down to single pages, up to 1024
 *            blocks. The DSP addresses
 *            samples page by page, so blocks needn't be adjacent.
 *   rmmod mwdma
 */
#define __NO_VERSION__
#include <linux/config.h>
#ifdef CONFIG_MODVERSIONS
#define MODVERSIONS
#include <linux/modversions.h>
#endif
#include <linux/module.h>
#include <linux/version.h>
#include <linux/kernel.h>
#include <linux/mm.h>
#include <linux/proc_fs.h>
#include <asm/io.h>
#include <asm/page.h>

char kernel_version[] = UTS_RELEASE;

static int order = 4;
static int kb = 0;
MODULE_PARM(order, "i");
MODULE_PARM(kb, "i");

#define MAXBLK 1024
static unsigned long blk[MAXBLK];
static int blkord[MAXBLK], nblk;

/* one 18-byte line per block; read in pieces (1024 lines don't fit a page) */
#define LINE 18
static int mwdma_read(char *page, char **start, off_t off, int count, int *eof, void *data)
{
	int i = off / LINE, n = 0;
	for (; i < nblk && n + LINE <= count; i++)
		n += sprintf(page + n, "%08lx %08lx\n", virt_to_phys((void *)blk[i]), PAGE_SIZE << blkord[i]);
	if (i >= nblk) *eof = 1;
	*start = page;
	return n;
}

static void release(void)
{
	unsigned long p;
	int i;
	for (i = 0; i < nblk; i++) {
		for (p = blk[i]; p < blk[i] + (PAGE_SIZE << blkord[i]); p += PAGE_SIZE)
			clear_bit(PG_reserved, &mem_map[MAP_NR(p)].flags);
		free_pages(blk[i], blkord[i]);
	}
	nblk = 0;
}

static int grab(int o)
{
	unsigned long b = __get_free_pages(GFP_KERNEL | GFP_DMA, o), p;
	if (!b)
		return 0;
	memset((void *)b, 0, PAGE_SIZE << o);
	for (p = b; p < b + (PAGE_SIZE << o); p += PAGE_SIZE)
		set_bit(PG_reserved, &mem_map[MAP_NR(p)].flags);
	blk[nblk] = b; blkord[nblk] = o; nblk++;
	return 1;
}

int init_module(void)
{
	struct proc_dir_entry *e;
	unsigned long total;
	int o = 5;
	if (order < 0 || order > 5)
		return -EINVAL;
	if (!grab(order))
		return -ENOMEM;
	total = PAGE_SIZE << order;
	while (total < (unsigned long)kb * 1024 && nblk < MAXBLK && o >= 0) {
		if (grab(o)) total += PAGE_SIZE << o;
		else o--;
	}
	e = create_proc_entry("mwdma", 0444, 0);
	if (!e) {
		release();
		return -ENOMEM;
	}
	e->read_proc = mwdma_read;
	printk(KERN_INFO "mwdma: %lu bytes in %d blocks, first at phys %08lx\n", total, nblk,
	       virt_to_phys((void *)blk[0]));
	return 0;
}

void cleanup_module(void)
{
	remove_proc_entry("mwdma", 0);
	release();
}
