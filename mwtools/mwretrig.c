/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/* mwretrig - does re-starting a sounding voice switch to the new sample?
 * Dumps VCB 0x10..0x27 after: A started; B started over A (no stop); B started after a hard stop. */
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
static void dump(const char *t)
{
	unsigned short a[VCBW];
	int i;
	mw_dread(SYN_BASE, vcb0 / 2, a, VCBW);
	printf("%-16s", t);
	for (i = 0x5; i < VCBW; i++) if (i != 0x21 && i != 0x26) printf(" %04x", a[i]);
	printf("\n");
}
int main(int argc, char **argv)
{
	int i, A = -1, B = -1;
	nv = 1;
	if (syn_init("/opt/mwave/syn/syni.sym", "/opt/mwave/samples")) { puts(syn_err); return 1; }
	for (i = 0; i < nidx; i++) { if (!strcmp(idx[i].name, "STRENS76")) A = i; if (!strcmp(idx[i].name, "BASFN43")) B = i; }
	load_wav(A, 0, 0); load_wav(B, 0, 0);
	printf("A pft %lx  B pft %lx\n", bank[0].pft, bank[1].pft);
	printf("%-16s", "field"); for (i = 0x5; i < VCBW; i++) if (i != 0x21 && i != 0x26) printf("   %02x", i); printf("\n");
	start(&bank[0], 0); usleep(400000); dump("A playing");
	start(&bank[1], 0x400); usleep(30000); dump("B over A 30ms"); usleep(400000); dump("B over A 430ms");
	dwr(vcb0 + 0x1c, 0); dwr(global + 0xa, 1); usleep(30000); dump("hard stop");
	start(&bank[1], 0x400); usleep(30000); dump("B fresh 30ms"); usleep(400000); dump("B fresh 430ms");
	dwr(vcb0 + 0x1c, 0); dwr(global + 0xa, 1);
	return 0;
}
