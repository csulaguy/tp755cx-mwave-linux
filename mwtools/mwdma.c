/*
 * mwdma.c - Linux 2.2 module: a physically contiguous buffer below 16 MB for
 * the Mwave DSP's ISA bus-master DMA (SYN22K fetches samples by physical
 * byte address). The pages are marked reserved so a root program can
 * mmap them through /dev/mem. /proc/mwdma prints "PHYS SIZE" in hex.
 *
 *   insmod mwdma.o [order=N]     N = log2(pages), default 4 (64 KB), max 5
 *   rmmod mwdma
 *
 * Several modules' worth of buffers are not needed for the first tests;
 * the sample bank comes later (and probably wants a bigger order or a list).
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
MODULE_PARM(order, "i");

static unsigned long buf;

static int mwdma_read(char *page, char **start, off_t off, int count, int *eof, void *data)
{
	int n = sprintf(page, "%08lx %08lx\n", virt_to_phys((void *)buf), PAGE_SIZE << order);
	*eof = 1;
	return n;
}

int init_module(void)
{
	unsigned long p;
	struct proc_dir_entry *e;
	if (order < 0 || order > 5)
		return -EINVAL;
	buf = __get_free_pages(GFP_KERNEL | GFP_DMA, order);
	if (!buf)
		return -ENOMEM;
	memset((void *)buf, 0, PAGE_SIZE << order);
	for (p = buf; p < buf + (PAGE_SIZE << order); p += PAGE_SIZE)
		set_bit(PG_reserved, &mem_map[MAP_NR(p)].flags);
	e = create_proc_entry("mwdma", 0444, 0);
	if (!e) {
		for (p = buf; p < buf + (PAGE_SIZE << order); p += PAGE_SIZE)
			clear_bit(PG_reserved, &mem_map[MAP_NR(p)].flags);
		free_pages(buf, order);
		return -ENOMEM;
	}
	e->read_proc = mwdma_read;
	printk(KERN_INFO "mwdma: %lu bytes at phys %08lx\n", PAGE_SIZE << order,
	       virt_to_phys((void *)buf));
	return 0;
}

void cleanup_module(void)
{
	unsigned long p;
	remove_proc_entry("mwdma", 0);
	for (p = buf; p < buf + (PAGE_SIZE << order); p += PAGE_SIZE)
		clear_bit(PG_reserved, &mem_map[MAP_NR(p)].flags);
	free_pages(buf, order);
}
