/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/*
 * aicplay - stream audio to the AIC1 codec (the 755CX speaker path).
 *
 * AIC1BUF (byte 0x400) holds 64 (out, in) word pairs that the codec loops
 * at 9600 Hz; AICINT1+6 counts samples. The host busy-polls the counter and
 * refills the half of the buffer that is not playing. The DSP OS must be
 * running already (mwplay or test.sh boots it).
 *
 *   aicplay BASE [--phase 0|1] [--tone HZ] [--seconds N] [--vol PCT]
 *           [--square] [--amp N] [--capture FILE] [--probe] [FILE.WAV]
 *
 * --capture writes the in-slots (the analog loopback) as raw s16le 9600 Hz.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <signal.h>
#include <sched.h>
#include <sys/time.h>
#include <unistd.h>
#include <sys/io.h>
#include "mwhw.h"

#define RATE    9600
#define BUFW    0x200   /* AIC1BUF word address */
#define CNTW    0x4b    /* AICINT1 + 6 */

static volatile int stop;
static void onsig(int s) { (void)s; stop = 1; }

static short *pcm; static long npcm, pos;
static double tone_hz, gain = 1.0, phase, amp = 12000;
static int square;

static int load_wav(const char *fn)
{
	FILE *f = fopen(fn, "rb");
	unsigned char h[12], ck[8];
	int ch = 0, bits = 0, rate = 0;
	long n, i;
	unsigned char *raw = 0;
	if (!f) { perror(fn); return -1; }
	if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) {
		fprintf(stderr, "%s: not a WAV\n", fn); return -1;
	}
	while (fread(ck, 1, 8, f) == 8) {
		long sz = ck[4] | ck[5] << 8 | ck[6] << 16 | (long)ck[7] << 24;
		if (!memcmp(ck, "fmt ", 4)) {
			unsigned char fm[16];
			fread(fm, 1, 16, f);
			ch = fm[2] | fm[3] << 8;
			rate = fm[4] | fm[5] << 8 | fm[6] << 16;
			bits = fm[14] | fm[15] << 8;
			fseek(f, sz - 16 + (sz & 1), SEEK_CUR);
		} else if (!memcmp(ck, "data", 4)) {
			raw = malloc(sz);
			n = fread(raw, 1, sz, f);
			{
				int bps = bits / 8 * ch;
				long frames = n / bps, out;
				double step = (double)rate / RATE;
				npcm = (long)(frames / step);
				pcm = malloc(npcm * sizeof(short));
				for (out = 0; out < npcm; out++) {
					double src = out * step, v = 0;
					long s0 = (long)src;
					double fr = src - s0;
					int c, k;
					for (k = 0; k < 2; k++) {
						long s = s0 + k < frames ? s0 + k : frames - 1;
						double acc = 0;
						for (c = 0; c < ch; c++) {
							unsigned char *p = raw + s * bps + c * bits / 8;
							acc += bits == 16 ? (short)(p[0] | p[1] << 8) : (p[0] - 128) * 256;
						}
						v += (k ? fr : 1 - fr) * acc / ch;
					}
					pcm[out] = (short)v;
				}
				printf("WAV: %d Hz %d bit %d ch, %.1f s\n", rate, bits, ch, (double)npcm / RATE);
			}
			free(raw);
			fclose(f);
			return 0;
		} else
			fseek(f, sz + (sz & 1), SEEK_CUR);
		(void)i;
	}
	fprintf(stderr, "%s: no data chunk\n", fn);
	return -1;
}

static int next_sample(short *v)
{
	double x;
	if (tone_hz) {
		x = square ? (sin(phase) >= 0 ? amp : -amp) : amp * sin(phase);
		phase += 2 * M_PI * tone_hz / RATE;
	} else {
		if (pos >= npcm) return 0;
		x = pcm[pos++];
	}
	x *= gain;
	if (x > 32767) x = 32767;
	if (x < -32768) x = -32768;
	*v = (short)x;
	return 1;
}

int main(int argc, char **argv)
{
	unsigned short base, c, last, buf[64];
	int i, ph = 0, seconds = 0, probe = 0, done = 0;
	long frames = 0, late = 0, maxgap = 0;
	const char *wav = 0, *capfn = 0;
	FILE *cap = 0;
	struct timeval t0, t1;

	if (argc < 2) {
		fprintf(stderr, "usage: %s BASE [--phase 0|1] [--tone HZ] [--seconds N] [--vol PCT] [--capture FILE] [--probe] [FILE.WAV]\n", argv[0]);
		return 1;
	}
	base = strtol(argv[1], 0, 0);
	for (i = 2; i < argc; i++) {
		if (!strcmp(argv[i], "--phase") && i + 1 < argc) ph = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--tone") && i + 1 < argc) tone_hz = atof(argv[++i]);
		else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--vol") && i + 1 < argc) gain = atof(argv[++i]) / 100;
		else if (!strcmp(argv[i], "--capture") && i + 1 < argc) capfn = argv[++i];
		else if (!strcmp(argv[i], "--probe")) probe = 1;
		else if (!strcmp(argv[i], "--square")) square = 1;
		else if (!strcmp(argv[i], "--amp") && i + 1 < argc) amp = atof(argv[++i]);
		else wav = argv[i];
	}
	if (iopl(3)) { perror("iopl"); return 1; }
	if (probe) {
		/* find buffer position vs counter: mark all in-slots, then see
		   how far the DMA has overwritten them */
		int r;
		for (r = 0; r < 10; r++) {
			unsigned short b2[128], c1, c2;
			int k, first = -1, lastw = -1;
			mw_dread(base, BUFW, b2, 128);
			for (k = 1; k < 128; k += 2) b2[k] = 0x7777;
			mw_dwrite(base, BUFW, b2, 128);
			mw_dread(base, CNTW, &c1, 1);
			mw_dread(base, BUFW, b2, 128);
			mw_dread(base, CNTW, &c2, 1);
			for (k = 0; k < 64; k++)
				if (b2[2 * k + 1] != 0x7777) { if (first < 0) first = k; lastw = k; }
			printf("cnt %04x..%04x (c mod 64: %2d..%2d)  overwritten slots %d..%d\n",
			       c1, c2, c1 & 63, c2 & 63, first, lastw);
			usleep(300000);
		}
		return 0;
	}
	if (!tone_hz && !wav) tone_hz = 440;
	if (wav && load_wav(wav)) return 1;
	if (capfn && !(cap = fopen(capfn, "wb"))) { perror(capfn); return 1; }
	signal(SIGINT, onsig);
	signal(SIGTERM, onsig);
	nice(-20);

	/* the codec's buffer position is about 3 samples behind the counter
	   (measured with --probe); --phase adds a further offset */
	mw_dread(base, CNTW, &c, 1);
	last = ((c - 3 + ph) >> 5) & 1;
	gettimeofday(&t0, 0);
	while (!stop) {
		int playing, other;
		long gap;
		mw_dread(base, CNTW, &c, 1);
		playing = ((c - 3 + ph) >> 5) & 1;
		if (playing == last) continue;
		gettimeofday(&t1, 0);
		gap = (t1.tv_sec - t0.tv_sec) * 1000000L + (t1.tv_usec - t0.tv_usec);
		t0 = t1;
		if (frames > 2 && gap > maxgap) maxgap = gap;
		if (frames > 2 && gap > 3333 + 1500) late++;
		last = playing;
		other = playing ^ 1;
		mw_dread(base, BUFW + other * 64, buf, 64);
		if (cap)
			for (i = 1; i < 64; i += 2)
				fwrite(&buf[i], 2, 1, cap);
		for (i = 0; i < 64; i += 2) {
			short v = 0;
			if (!done && !next_sample(&v)) done = 1;
			/* D1-D0 of an AIC DAC word are control bits (11 = send the
			   AIC1SD secondary word): keep them 00 */
			buf[i] = (unsigned short)v & 0xfffc;
		}
		mw_dwrite(base, BUFW + other * 64, buf, 64);
		frames++;
		if (done && frames > 4) {
			if (++done > 4) break;
		}
		if (seconds && frames * 32 >= (long)seconds * RATE) done = done ? done : 1;
	}
	/* silence */
	memset(buf, 0, sizeof buf);
	for (i = 0; i < 2; i++) {
		unsigned short t[64];
		int k;
		mw_dread(base, BUFW + i * 64, t, 64);
		for (k = 0; k < 64; k += 2) t[k] = 0;
		mw_dwrite(base, BUFW + i * 64, t, 64);
	}
	if (cap) fclose(cap);
	printf("done: %ld frames, %ld late, max gap %ld us\n", frames, late, maxgap);
	return 0;
}
