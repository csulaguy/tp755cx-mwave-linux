/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/* seqcheck: record the MIDI bytes arriving on /dev/mwmidiq (mwmidid stopped)
 * and compare them with a MIDI file: per-channel note and program events and
 * timing. Silent: nothing reaches the synth.
 *   seqcheck SONG.MID [SECONDS]   (start the player right after) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/time.h>
#include <sys/types.h>
#include "mwcommon.h"

#define MAXR 200000
static struct { double t; unsigned char st, a, b; } r[MAXR];
static int nr;

int main(int argc, char **argv)
{
	struct song s;
	int fd, i, j, c, need = 0, nd = 0, sysex = 0;
	unsigned char run = 0, d[2];
	double t0 = 0, last = 0, lim, start = now();
	long exp_on[16], got_on[16], exp_off[16], got_off[16], exp_pc[16], got_pc[16], got_cc[16], got_other = 0;
	memset(&s, 0, sizeof s);
	if (argc < 2 || song_load(&s, argv[1])) { fprintf(stderr, "usage: seqcheck SONG.MID [SECONDS]\n"); return 2; }
	lim = argc > 2 ? atof(argv[2]) : s.len + 5;
	if ((fd = open("/dev/mwmidiq", O_RDONLY)) < 0) { perror("/dev/mwmidiq"); return 1; }
	fprintf(stderr, "seqcheck: %ld events, %.1f s; waiting for MIDI\n", s.nev, s.len);
	for (;;) {
		unsigned char b[512];
		fd_set f; struct timeval tv; int n;
		FD_ZERO(&f); FD_SET(fd, &f); tv.tv_sec = 1; tv.tv_usec = 0;
		n = select(fd + 1, &f, 0, 0, &tv);
		if (n < 0 && errno == EINTR) continue;
		if (n <= 0) { if (t0 ? (now() - last > 3 || now() - t0 > lim) : now() - start > lim) break; continue; }
		n = read(fd, b, sizeof b);
		if (n <= 0) continue;
		last = now(); if (!t0) t0 = last;
		for (i = 0; i < n; i++) {
			unsigned char x = b[i];
			if (x >= 0xf8) continue;
			if (x == 0xf0) { sysex = 1; continue; }
			if (x == 0xf7) { sysex = 0; continue; }
			if (x & 0x80) { sysex = 0; run = x >= 0xf0 ? 0 : x; nd = 0; need = (x & 0xf0) == 0xc0 || (x & 0xf0) == 0xd0 ? 1 : 2; continue; }
			if (sysex || !run) continue;
			d[nd++] = x;
			if (nd < need) continue;
			nd = 0;
			if (nr < MAXR) { r[nr].t = last - t0; r[nr].st = run; r[nr].a = d[0]; r[nr].b = need > 1 ? d[1] : 0; nr++; }
		}
	}
	memset(exp_on, 0, sizeof exp_on); memset(got_on, 0, sizeof got_on); memset(exp_off, 0, sizeof exp_off);
	memset(got_off, 0, sizeof got_off); memset(exp_pc, 0, sizeof exp_pc); memset(got_pc, 0, sizeof got_pc); memset(got_cc, 0, sizeof got_cc);
	for (i = 0; i < s.nev; i++) {
		struct mev *e = &s.ev[i]; c = e->st & 15;
		switch (e->st & 0xf0) {
		case 0x90: if (e->b) { exp_on[c]++; break; } /* fall through */
		case 0x80: exp_off[c]++; break;
		case 0xc0: exp_pc[c]++; break;
		}
	}
	for (i = 0; i < nr; i++) {
		c = r[i].st & 15;
		switch (r[i].st & 0xf0) {
		case 0x90: if (r[i].b) { got_on[c]++; break; }
		case 0x80: got_off[c]++; break;
		case 0xc0: got_pc[c]++; break;
		case 0xb0: got_cc[c]++; break;
		default: got_other++;
		}
	}
	printf("received %d messages over %.1f s (song %.1f s)\n", nr, nr ? r[nr - 1].t : 0, s.len);
	printf("ch  on(exp/got)    off(exp/got)   prog(exp/got) cc  first-prog-sent\n");
	for (c = 0; c < 16; c++) {
		int fp = -1;
		if (!exp_on[c] && !got_on[c] && !got_pc[c]) continue;
		for (i = 0; i < nr; i++) if (r[i].st == (0xc0 | c) && r[i].a) { fp = r[i].a; break; }
		printf("%2d  %5ld/%-5ld   %5ld/%-5ld   %3ld/%-3ld     %4ld  %d (song %d)\n", c + 1, exp_on[c], got_on[c], exp_off[c], got_off[c], exp_pc[c], got_pc[c], got_cc[c], fp, s.prog[c]);
	}
	/* timing: match note-ons in order per (channel,key); offset = got - expected */
	{
		double sum = 0, sq = 0, mx = 0, base = -1; long m = 0, miss = 0, wrongvel = 0;
		static int used[MAXR];
		memset(used, 0, sizeof used);
		for (i = 0; i < s.nev; i++) {
			struct mev *e = &s.ev[i];
			if ((e->st & 0xf0) != 0x90 || !e->b) continue;
			for (j = 0; j < nr; j++) if (!used[j] && r[j].st == e->st && r[j].a == e->a && r[j].b) break;
			if (j == nr) { miss++; continue; }
			used[j] = 1;
			if (r[j].b != e->b) wrongvel++;
			if (base < 0) base = r[j].t - e->t;
			{ double off = r[j].t - e->t - base; if (getenv("SC_TRACE") && m % 60 == 0) printf("  t=%6.2f off=%+6.0f ms\n", e->t, 1000 * off); sum += off; sq += off * off; if (off > mx) mx = off; if (-off > mx) mx = -off; m++; }
		}
		if (m) printf("note-on timing vs song: mean %+.1f ms, rms %.1f ms, worst %.1f ms over %ld notes; %ld missing, %ld with other velocity\n",
		              1000 * sum / m, 1000 * sqrt(sq / m), 1000 * mx, m, miss, wrongvel);
	}
	if (got_other) printf("%ld other messages (bend/aftertouch)\n", got_other);
	return 0;
}
