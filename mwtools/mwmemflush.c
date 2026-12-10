/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/* mwmemflush [MB] - touch most of RAM once and exit, so the page cache lets go of
 * low memory: run just before insmod mwdma, whose ISA DMA buffer has to come
 * from the first 16 MB. Default: total RAM minus 10 MB. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
int main(int argc, char **argv)
{
	long mb = argc > 1 ? atol(argv[1]) : sysconf(_SC_PHYS_PAGES) / (1048576 / sysconf(_SC_PAGESIZE)) - 10, i;
	char *p;
	if (mb < 1) return 0;
	if (!(p = malloc(mb << 20))) return 1;
	for (i = 0; i < mb << 20; i += 4096) p[i] = 1;
	return 0;
}
