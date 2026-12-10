/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/* mwpitch - measure SYN22K's playback rate per pitch value: start one voice on
 * a long looped sample, dump the VCB twice, report which words move and how fast.
 *   mwpitch [-s SYMFILE] [-d SAMPLEDIR] SAMPLE PITCH...   (pitch in hex, signed ok)
 * Run between `mwsynctl up` and `mwsynctl down`.
 */
#include <math.h>
#include "syneng.h"

static void start(struct smp *s, int pc)
{
	unsigned short b[15];
	memset(b, 0, sizeof b);
	b[0] = 0x1000; b[2] = 0; b[4] = (unsigned short)pc;
	b[7] = (unsigned short)(s->pft & 0xffff); b[8] = (unsigned short)(s->pft >> 16);
	b[9] = (unsigned short)s->nent;
	b[10] = (unsigned short)((s->pft + 6 * s->loopent) & 0xffff); b[11] = (unsigned short)((s->pft + 6 * s->loopent) >> 16);
	b[12] = (unsigned short)s->loopn;
	b[13] = 0x1c;
	b[14] = (unsigned short)((dbuf / 2) | 0x8000);
	dwrn(vcb0 + 2, b, 15);
	dwr(global + 0xa, 1);
}

int main(int argc, char **argv)
{
	const char *dir = "/opt/mwave/samples", *symf = "/opt/mwave/syn/syni.sym";
	int i, j, src = -1;
	unsigned short a[VCBW], z[VCBW];
	while (argc > 2 && argv[1][0] == '-') {
		if (!strcmp(argv[1], "-d")) dir = argv[2];
		else if (!strcmp(argv[1], "-s")) symf = argv[2];
		argc -= 2; argv += 2;
	}
	nv = 1;
	if (argc < 3 || syn_init(symf, dir)) { fprintf(stderr, "usage / init: %s\n", syn_err); return 1; }
	for (i = 0; i < nidx; i++) if (!strcmp(idx[i].name, argv[1])) src = i;
	if (src < 0 || load_wav(src, 0, 0) < 0) { fprintf(stderr, "can't load %s\n", argv[1]); return 1; }
	printf("%s: %ld words, pft %lx nent %d loopent %d loopn %d\n", argv[1], bank[0].words, bank[0].pft, bank[0].nent, bank[0].loopent, bank[0].loopn);
	for (j = 2; j < argc; j++) {
		int pc = (int)strtol(argv[j], 0, 16);
		double t0, t1;
		start(&bank[0], pc);
		usleep(300000);
		{	/* +18 = position within the PFT entry (half-words); sample fast, median rate */
			double r[64], tp, tq;
			unsigned short p0, p1;
			int n = 0, k, m;
			mw_dread(SYN_BASE, vcb0 / 2 + 0x18, &p0, 1); tp = now();
			for (k = 0; k < 40; k++) {
				while ((tq = now()) - tp < 0.02) ;
				mw_dread(SYN_BASE, vcb0 / 2 + 0x18, &p1, 1);
				if ((short)(p1 - p0) > 0) r[n++] = (short)(p1 - p0) / (tq - tp);
				p0 = p1; tp = tq;
			}
			for (k = 0; k < n; k++) for (m = k + 1; m < n; m++) if (r[m] < r[k]) { double t = r[k]; r[k] = r[m]; r[m] = t; }
			mw_dread(SYN_BASE, 0x158 / 2, &p1, 1);
			printf("pitch %5x (%+6.2f semis): %3d/40 moving, median %7.0f half-words/s = %6.0f Hz (expect %6.0f)  ERRIDENT %04x\n",
			       pc & 0xffff, (short)pc * 12 / 4096.0, n, n ? r[n / 2] : 0, n ? r[n / 2] / 2 : 0, 11025 * pow(2, (short)pc / 4096.0), p1);
		}
		dwr(vcb0 + 0x1c, 0); dwr(global + 0xa, 1);
		usleep(100000);
	}
	dwr(vcb0 + 0x1c, 0); dwr(global + 0xa, 1);
	return 0;
}
