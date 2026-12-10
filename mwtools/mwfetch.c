/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/* mwfetch - is SYN22K fetching the right sample data? Plays one sample on voice 0 and
 * looks for the words in the DSP's DMA landing buffer (DBUF) inside the host copy.
 *   mwfetch SAMPLE [FILLER_KB]   (filler pushes the sample into a later DMA block) */
#include "syneng.h"
int main(int argc, char **argv)
{
	int i, src = -1, b, k, fill = argc > 2 ? atoi(argv[2]) : 0;
	unsigned short db[64], vcb[VCBW];
	nv = 1;
	if (syn_init("/opt/mwave/syn/syni.sym", "/opt/mwave/samples")) { puts(syn_err); return 1; }
	for (i = 0; i < nidx; i++) if (!strcmp(idx[i].name, argv[1])) src = i;
	ndata += fill * 512;	/* skip FILLER_KB */
	b = load_wav(src, 0, 0);
	{
		struct smp *s = &bank[b];
		unsigned short bb[15];
		long start = (s->pft - phys) / 2, dataw = 0;
		printf("%s: bank %d, pft phys %lx, first data phys %lx, %ld words, attack %ld\n", argv[1], b, s->pft,
		       (unsigned long)(unsigned short)buf[start] | (unsigned long)(unsigned short)buf[start + 1] << 16, s->words, s->attack);
		dataw = ndata - s->words;	/* word offset of the sample in buf */
		memset(bb, 0, sizeof bb);
		bb[0] = 0x2000; bb[4] = 0;
		bb[7] = (unsigned short)(s->pft & 0xffff); bb[8] = (unsigned short)(s->pft >> 16); bb[9] = (unsigned short)s->nent;
		bb[10] = (unsigned short)((s->pft + 6 * s->loopent) & 0xffff); bb[11] = (unsigned short)((s->pft + 6 * s->loopent) >> 16);
		bb[12] = (unsigned short)s->loopn; bb[13] = 0x1c; bb[14] = (unsigned short)((dbuf / 2) | 0x8000);
		dwrn(vcb0 + 2, bb, 15); dwr(global + 0xa, 1);
		for (k = 0; k < 6; k++) {
			long hits = 0, at = -1, j, m;
			usleep(k ? 40000 : 20000);
			mw_dread(SYN_BASE, dbuf / 2, db, 64);
			mw_dread(SYN_BASE, vcb0 / 2, vcb, VCBW);
			/* look for any 8 consecutive DBUF words in the sample */
			for (m = 0; m + 8 <= 64 && at < 0; m += 8) {
				int zero = 1;
				for (j = 0; j < 8; j++) if (db[m + j]) zero = 0;
				if (zero) continue;
				for (j = 0; j + 8 <= s->words; j++)
					if (!memcmp(&buf[dataw + j], &db[m], 16)) { at = j; hits++; break; }
			}
			printf("t%d: dbuf %04x %04x %04x %04x %04x %04x ... found in sample at word %ld  (vcb+18 %04x)\n", k,
			       db[0], db[1], db[2], db[3], db[4], db[5], at, vcb[0x18]);
		}
		printf("host sample words 0..5: %04x %04x %04x %04x %04x %04x\n", (unsigned short)buf[dataw], (unsigned short)buf[dataw+1],
		       (unsigned short)buf[dataw+2], (unsigned short)buf[dataw+3], (unsigned short)buf[dataw+4], (unsigned short)buf[dataw+5]);
		dwr(vcb0 + 0x1c, 0); dwr(global + 0xa, 1);
	}
	return 0;
}
