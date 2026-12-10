/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/*
 * mwpeek - read or write Mwave D-store words while the DSP runs.
 *   mwpeek BASE WORDADDR [COUNT]        dump COUNT words (hex)
 *   mwpeek BASE WORDADDR=VALUE ...      write words
 *   mwpeek BASE -f WORDADDR COUNT VALUE fill COUNT words with VALUE
 *   mwpeek BASE -i WORDADDR [COUNT]     dump I-store (24-bit)
 *   mwpeek BASE -c                      dump config registers 0..0x1f
 *   mwpeek BASE -C IDX=VAL ...          write config registers (hex)
 * Addresses are WORD addresses (byte address / 2) in hex.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/io.h>
#include "mwhw.h"

int main(int argc, char **argv)
{
	unsigned short base, a;
	int i, n, istore = 0, k = 2;
	if (argc < 3) {
		fprintf(stderr, "usage: %s BASE [-i] ADDR [COUNT] | ADDR=VAL ...\n", argv[0]);
		return 1;
	}
	base = strtoul(argv[1], 0, 0);
	if (iopl(3) < 0) { perror("iopl"); return 1; }
	if (!strcmp(argv[2], "-c")) {
		for (i = 0; i < 0x20; i++)
			printf("%scfg%02x=%04x", i % 8 ? " " : (i ? "\n" : ""), i, mw_cfg_read(base, i));
		printf("\n");
		return 0;
	}
	if (!strcmp(argv[2], "-C")) {
		for (k = 3; k < argc; k++) {
			char *e;
			unsigned short idx = strtoul(argv[k], &e, 16), v = strtoul(e + 1, 0, 16);
			mw_cfg_write(base, idx, v);
			printf("cfg%02x <- %04x, reads %04x\n", idx, v, mw_cfg_read(base, idx));
		}
		return 0;
	}
	if (!strcmp(argv[2], "-f") && argc == 6) {
		unsigned short buf[256];
		unsigned long n2 = strtoul(argv[4], 0, 0), done = 0;
		a = strtoul(argv[3], 0, 16);
		for (i = 0; i < 256; i++) buf[i] = strtoul(argv[5], 0, 16);
		while (done < n2) {
			unsigned long c = n2 - done > 256 ? 256 : n2 - done;
			mw_dwrite(base, a + done, buf, c);
			done += c;
		}
		printf("D%04x..D%04lx <- %s\n", a, a + n2 - 1, argv[5]);
		return 0;
	}
	if (!strcmp(argv[2], "-i")) { istore = 1; k = 3; }
	if (k < argc && strchr(argv[k], '=')) {
		for (; k < argc; k++) {
			char *e;
			unsigned short v;
			a = strtoul(argv[k], &e, 16);
			v = strtoul(e + 1, 0, 16);
			mw_dwrite(base, a, &v, 1);
			printf("D%04x <- %04x\n", a, v);
		}
		return 0;
	}
	a = strtoul(argv[k], 0, 16);
	n = k + 1 < argc ? strtoul(argv[k + 1], 0, 0) : 1;
	for (i = 0; i < n; i++) {
		if (i % 8 == 0) printf("%s%c%04x:", i ? "\n" : "", istore ? 'I' : 'D', a + i);
		if (istore) { unsigned long v; mw_iread(base, a + i, &v, 1); printf(" %06lx", v & 0xffffffUL); }
		else { unsigned short v; mw_dread(base, a + i, &v, 1); printf(" %04x", v); }
	}
	printf("\n");
	return 0;
}
