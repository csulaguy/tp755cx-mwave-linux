/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/*
 * mwdmat - host side of the Mwave bus-master DMA tests (needs the mwdma
 * module loaded; reads /proc/mwdma for the buffer's physical address).
 *   mwdmat info              print phys address and size
 *   mwdmat pft [WORDS]       page frame table at offset 0 for pages 1..N
 *   mwdmat wav FILE [KEY]    IBM sample -> 11025 Hz in pages 1.., PFT at offset 0;
 *                            prints the VCB fields (shell variables) for KEY
 *   mwdmat fill HZ           fill the buffer with a 16-bit sine at 22050 Hz
 *   mwdmat pat               fill with a ramp: word i = i (to spot DMA'd data)
 *   mwdmat dump OFF N        dump N words at byte offset OFF
 *   mwdmat cascade           8237 channel 7: cascade mode, unmasked
 *   mwdmat mask              8237 channel 7: masked (DSP cannot get the bus)
 *   mwdmat stat              second 8237 status byte (0xD0): TC bits 0-3, DREQ 4-7
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/io.h>

static unsigned long phys, size;

static unsigned long le32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned long)p[3] << 24; }

/* add PFT entries for sample words [from, to) stored at buffer word offset dbase,
   split at 4 KB page boundaries; returns the new entry count */
static int pft_add(short *b, int n, unsigned long dbase, long from, long to)
{
	while (from < to) {
		unsigned long a = phys + 2 * (dbase + from);
		long w = (4096 - (a & 4095)) / 2;
		if (w > to - from) w = to - from;
		b[3 * n] = (short)(a & 0xffff); b[3 * n + 1] = (short)(a >> 16); b[3 * n + 2] = (short)w;
		n++; from += w;
	}
	return n;
}

/* SYN22K plays 11025 Hz sources at pitch 0 (and fetches at most 12 words a
   tick), so IBM's 22050 Hz samples are halved with a [1 2 1]/4 filter. */
static int load_wav(short *b, const char *fn, int key)
{
	FILE *f = fopen(fn, "rb");
	static unsigned char w[1 << 20];
	unsigned char *p, *c, *d = 0;
	long n, len = 0, ls = 0, le = 0, i, m;
	int root = 60, fine = 0, np;
	unsigned long dbase = 2048, maxw = size / 2 - dbase - 16;
	if (!f) { perror(fn); return 1; }
	n = fread(w, 1, sizeof w, f); fclose(f);
	if (n < 12 || memcmp(w, "RIFF", 4) || memcmp(w + 8, "WAVE", 4)) { fprintf(stderr, "not a WAV\n"); return 1; }
	for (p = w + 12; p + 8 <= w + n; p = c + le32(p + 4) + (le32(p + 4) & 1)) {
		unsigned long cl = le32(p + 4);
		c = p + 8;
		if (c + cl > w + n) cl = w + n - c;
		if (!memcmp(p, "inst", 4) && cl >= 7) { root = c[0]; fine = (signed char)c[1]; }
		else if (!memcmp(p, "cue ", 4) && cl >= 4) {
			unsigned long k = le32(c), j;
			for (j = 0; j < k && 4 + 24 * j + 24 <= cl; j++) {
				unsigned char *q = c + 4 + 24 * j;
				if (!memcmp(q + 4, "sust", 4) || j == 1) ls = le32(q + 20);
				if (j == 2) le = le32(q + 20);
			}
		} else if (!memcmp(p, "data", 4)) { d = c; len = cl / 2; }
	}
	if (!d) { fprintf(stderr, "no data\n"); return 1; }
	if (le > len) le = len;
	if (le <= ls + 1) ls = le = 0;
	m = (len + 1) / 2;
	if ((unsigned long)m > maxw) { fprintf(stderr, "sample too long\n"); return 1; }
	for (i = 0; i < m; i++) {
		long j = 2 * i, a = (short)(d[2 * j] | d[2 * j + 1] << 8), lft = a, rt = a;
		if (j > 0) lft = (short)(d[2 * j - 2] | d[2 * j - 1] << 8);
		if (j + 1 < len) rt = (short)(d[2 * j + 2] | d[2 * j + 3] << 8);
		b[dbase + i] = (short)((lft + 2 * a + rt) / 4);
	}
	for (i = m; i < m + 16; i++) b[dbase + i] = 0;	/* silent tail = loop for one-shots */
	ls /= 2; le /= 2;
	if (le > ls + 1) {	/* unroll short loops to >= 256 words (IBM keeps guard copies too) */
		long L = le - ls, k = (256 + L - 1) / L, j;
		if ((unsigned long)(ls + k * L + 16) > maxw) { fprintf(stderr, "no room to unroll\n"); return 1; }
		for (j = le; j < ls + k * L; j++) b[dbase + j] = b[dbase + j - L];
		le = ls + k * L;
	}
	{	/* entries for [0, ls) then the loop [ls, le); one-shots loop on the silent tail */
		long a = le > ls + 1 ? ls : m, z = le > ls + 1 ? le : m + 16;
		int n1 = pft_add(b, 0, dbase, 0, a);
		np = pft_add(b, n1, dbase, a, z);
		printf("NENT=%d LOOPENT=%d LOOPN=%d", np, n1, np - n1);
	}
	printf(" ROOT=%d FINE=%d LEN=%ld LS=%ld LE=%ld", root, fine, m, ls, le);
	if (key >= 0) {
		/* 0x1000 per octave; the sample sounds at root + fine cents */
		long pc = ((long)(key - root) * 100 - fine) * 4096 / 1200;
		printf(" PITCH=%04lx", (unsigned long)pc & 0xffff);
	}
	printf("\n");
	return 0;
}

static short *map(void)
{
	int fd = open("/dev/mem", O_RDWR);
	void *p;
	if (fd < 0) { perror("/dev/mem"); exit(1); }
	p = mmap(0, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, phys);
	if (p == MAP_FAILED) { perror("mmap"); exit(1); }
	return p;
}

int main(int argc, char **argv)
{
	FILE *f = fopen("/proc/mwdma", "r");
	unsigned long i;
	short *b;
	if (!f || fscanf(f, "%lx %lx", &phys, &size) != 2) { fprintf(stderr, "mwdma module not loaded\n"); return 1; }
	fclose(f);
	if (argc < 2 || !strcmp(argv[1], "info")) {
		printf("phys %08lx size %lx\n", phys, size);
		return 0;
	}
	if (!strcmp(argv[1], "stat")) {
		if (iopl(3)) { perror("iopl"); return 1; }
		printf("8237b status %02x\n", inb(0xd0));
		return 0;
	}
	if (!strcmp(argv[1], "cascade") || !strcmp(argv[1], "mask")) {
		if (iopl(3)) { perror("iopl"); return 1; }
		if (argv[1][0] == 'c') {
			outb(0x07, 0xd4);	/* mask ch7 while changing mode */
			outb(0xc3, 0xd6);	/* ch7 (3 on the second 8237): cascade */
			outb(0x03, 0xd4);	/* unmask ch7 */
			printf("ch7 cascade, unmasked\n");
		} else {
			outb(0x07, 0xd4);
			printf("ch7 masked\n");
		}
		return 0;
	}
	b = map();
	if (!strcmp(argv[1], "fill") && argc > 2) {
		double hz = atof(argv[2]);
		for (i = 0; i < size / 2; i++)
			b[i] = (short)(12000 * sin(2 * M_PI * hz * i / 22050.0));
		printf("sine %g Hz, %lu samples at %08lx\n", hz, size / 2, phys);
	} else if (!strcmp(argv[1], "pat")) {
		for (i = 0; i < size / 2; i++)
			b[i] = (short)i;
		printf("ramp, %lu words at %08lx\n", size / 2, phys);
	} else if (!strcmp(argv[1], "pft")) {
		/* page frame table at the buffer start: one 6-byte entry {phys lo, phys hi,
		 * length in words} per 4 KB page, pointing at pages 1..N of this buffer */
		unsigned long n = size / 4096 - 1, w = argc > 2 ? strtoul(argv[2], 0, 0) : 2048, a;
		for (i = 0; i < n; i++) {
			a = phys + 4096 * (i + 1);
			b[3 * i] = (short)(a & 0xffff); b[3 * i + 1] = (short)(a >> 16); b[3 * i + 2] = (short)w;
		}
		printf("pft: %lu entries of %lu words at %08lx\n", n, w, phys);
	} else if (!strcmp(argv[1], "wav") && argc > 2) {
		return load_wav(b, argv[2], argc > 3 ? atoi(argv[3]) : -1);
	} else if (!strcmp(argv[1], "dump") && argc > 3) {
		unsigned long o = strtoul(argv[2], 0, 0) / 2, n = strtoul(argv[3], 0, 0);
		for (i = 0; i < n && o + i < size / 2; i++)
			printf("%s%04hx", i % 8 ? " " : (i ? "\n" : ""), b[o + i]);
		printf("\n");
	} else {
		fprintf(stderr, "bad command\n");
		return 1;
	}
	return 0;
}
