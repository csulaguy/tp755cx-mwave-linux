/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/*
 * mwcap - capture a GPC stream from the running DSP by following its
 * pointer: each time the pointer moves, read the block it just passed.
 *
 *   mwcap BASE PTRADDR RINGSIZE STEP SECONDS OUT.raw
 *
 * PTRADDR: byte address of the pointer word (odd modulo pointer into a
 * RINGSIZE-aligned ring). STEP: bytes the pointer moves per frame.
 * Writes raw 16-bit words; reports frames where the pointer moved by
 * other than STEP (missed or odd moves).
 */
#include <stdio.h>
#include <stdlib.h>
#include <sys/time.h>
#include <sys/io.h>
#include "mwhw.h"

static double now(void)
{
	struct timeval tv;
	gettimeofday(&tv, 0);
	return tv.tv_sec + tv.tv_usec / 1e6;
}

int main(int argc, char **argv)
{
	unsigned short base, p, last, buf[512];
	unsigned long pa, size, step, frames = 0, odd = 0;
	double secs, t0;
	FILE *f;
	if (argc < 7) {
		fprintf(stderr, "usage: %s BASE PTRADDR RINGSIZE STEP SECONDS OUT.raw\n", argv[0]);
		return 1;
	}
	base = strtoul(argv[1], 0, 0);
	pa = strtoul(argv[2], 0, 16);
	size = strtoul(argv[3], 0, 16);
	step = strtoul(argv[4], 0, 16);
	secs = atof(argv[5]);
	f = fopen(argv[6], "wb");
	if (!f) { perror(argv[6]); return 1; }
	if (iopl(3) < 0) { perror("iopl"); return 1; }
	mw_dread(base, pa / 2, &last, 1);
	t0 = now();
	while (now() - t0 < secs) {
		unsigned long ring, pos, from, d;
		mw_dread(base, pa / 2, &p, 1);
		if (p == last) continue;
		d = (p - last) & (size - 1);
		if (d != step) {
			odd++;
			if (odd < 20) fprintf(stderr, "frame %lu: pointer %04x -> %04x (moved %lx)\n", frames, last, p, d);
		}
		ring = p & ~(size - 1);
		pos = (p & ~1UL) - ring;
		from = ring + ((pos - step) & (size - 1));
		mw_dread(base, from / 2, buf, step / 2);
		fwrite(buf, 2, step / 2, f);
		frames++;
		last = p;
	}
	fclose(f);
	fprintf(stderr, "%lu frames, %lu odd moves, %.0f frames/s\n", frames, odd, frames / secs);
	return 0;
}
