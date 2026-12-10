/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/* mwfrm - watch a DSP frame counter: frames per second and the longest stall.
 *   mwfrm WORDADDR [SECONDS]      (hex word address of a counter that ticks once a frame)
 */
#include <stdio.h>
#include <stdlib.h>
#include <sys/io.h>
#include <sys/time.h>
#include "mwhw.h"
static double now(void) { struct timeval t; gettimeofday(&t, 0); return t.tv_sec + t.tv_usec / 1e6; }
int main(int argc, char **argv)
{
	unsigned a = strtoul(argv[1], 0, 16);
	double secs = argc > 2 ? atof(argv[2]) : 2, t0, t, last, maxgap = 0;
	unsigned short v, pv;
	unsigned long n = 0, reads = 0;
	if (iopl(3)) { perror("iopl"); return 1; }
	mw_dread(0x4e30, a, &pv, 1);
	t0 = last = now();
	do {
		mw_dread(0x4e30, a, &v, 1);
		t = now(); reads++;
		if (v != pv) {
			n += (unsigned short)(v - pv);
			if (t - last > maxgap) maxgap = t - last;
			last = t; pv = v;
		}
	} while (t - t0 < secs);
	printf("%04x: %.1f counts/s, longest stall %.1f ms (%lu reads)\n", a, n / (t - t0), maxgap * 1000, reads);
	return 0;
}
