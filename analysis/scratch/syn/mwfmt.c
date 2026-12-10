/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/* mwfmt - what sample format does SYN22K expect? Plays a synthetic 16-bit sine
 * (one cycle = 64 words) and dumps SYN22K's output ring (SBUF). */
#include <math.h>
#include "syneng.h"
int main(int argc, char **argv)
{
	int i, k, mode = argc > 1 ? atoi(argv[1]) : 0;
	unsigned short sb[64], bb[15];
	short *o;
	long L = 4096;
	nv = 1;
	if (syn_init("/opt/mwave/syn/syni.sym", "/opt/mwave/samples")) { puts(syn_err); return 1; }
	o = buf + ndata;
	for (i = 0; i < L; i++) {
		double v = sin(2 * M_PI * i / 64.0);
		if (mode == 0) o[i] = (short)(v * 0x3000);			/* 16-bit sine */
		else if (mode == 1) o[i] = 0x2000;				/* 16-bit DC */
		else if (mode >= 1000) { int v = (mode - 1000) & 0xff; o[i] = (short)(v | v << 8); }	/* byte DC */
		else { int a = (int)(sin(2 * M_PI * (2 * i) / 64.0) * 0x30), b = (int)(sin(2 * M_PI * (2 * i + 1) / 64.0) * 0x30);
			o[i] = (short)(((a & 0xff)) | ((b & 0xff) << 8)); }	/* 8-bit pairs sine, 128 samples/cycle */
	}
	npft = 0;
	{
		struct smp s;
		memset(&s, 0, sizeof s);
		s.pft = phys_at(0);
		s.loopent = 0;
		s.loopn = pft_add(0, L);
		s.nent = s.loopn;
		memset(bb, 0, sizeof bb);
		bb[0] = 0x4000; bb[4] = 0;
		if (argc > 2) bb[5] = (unsigned short)strtol(argv[2], 0, 16);
		if (argc > 3) bb[6] = (unsigned short)strtol(argv[3], 0, 16);
		if (argc > 4) bb[0] = (unsigned short)strtol(argv[4], 0, 16);
		if (argc > 5) bb[3] = (unsigned short)strtol(argv[5], 0, 16);
		bb[7] = (unsigned short)(s.pft & 0xffff); bb[8] = (unsigned short)(s.pft >> 16); bb[9] = (unsigned short)s.nent;
		bb[10] = bb[7]; bb[11] = bb[8]; bb[12] = (unsigned short)s.loopn; bb[13] = 0x1c; bb[14] = (unsigned short)((dbuf / 2) | 0x8000);
		dwrn(vcb0 + 2, bb, 15); dwr(global + 0xa, 1);
	}
	usleep(150000);
	if (mode >= 1000) {
		long acc = 0;
		mw_dread(SYN_BASE, sym("RES.SBUF") / 2, sb, 64);
		for (i = 0; i < 64; i++) acc += (short)sb[i];
		printf("w6 %4s w7 %4s lvl %4s ", argc > 2 ? argv[2] : "0", argc > 3 ? argv[3] : "0", argc > 4 ? argv[4] : "4000");
		printf("w4 %4s ", argc > 5 ? argv[5] : "0");
		printf("byte %4d: mean %7.1f  words %6d %6d %6d %6d\n", (signed char)(mode - 1000), acc / 64.0, (short)sb[0], (short)sb[1], (short)sb[2], (short)sb[3]);
		dwr(vcb0 + 0x1c, 0); dwr(global + 0xa, 1);
		return 0;
	}
	for (k = 0; k < 2; k++) {
		mw_dread(SYN_BASE, sym("RES.SBUF") / 2, sb, 64);
		printf("mode %d SBUF:", mode);
		for (i = 0; i < 64; i++) printf("%s%6d", i % 16 ? "" : "\n  ", (short)sb[i]);
		printf("\n");
		usleep(50000);
	}
	dwr(vcb0 + 0x1c, 0); dwr(global + 0xa, 1);
	return 0;
}
