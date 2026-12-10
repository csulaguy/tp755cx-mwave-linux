/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/* mwplayoss - play a WAV (PCM 8/16-bit, mono/stereo, any rate) through OSS /dev/dsp,
 * the way ordinary OSS programs do: SETFMT, CHANNELS, SPEED, write, SYNC.
 *   mwplayoss FILE.WAV [DEVICE]
 * Also: mwplayoss --tone HZ SECONDS RATE BITS CHANNELS   (test tone) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/soundcard.h>

static int setup(const char *dev, int rate, int bits, int ch)
{
	int fd = open(dev, O_WRONLY), v;
	audio_buf_info bi;
	if (fd < 0) { perror(dev); exit(1); }
	v = bits == 8 ? AFMT_U8 : AFMT_S16_LE;
	if (ioctl(fd, SNDCTL_DSP_SETFMT, &v) < 0) perror("SETFMT");
	v = ch;
	if (ioctl(fd, SNDCTL_DSP_CHANNELS, &v) < 0) perror("CHANNELS");
	v = rate;
	if (ioctl(fd, SNDCTL_DSP_SPEED, &v) < 0) perror("SPEED");
	if (ioctl(fd, SNDCTL_DSP_GETOSPACE, &bi) == 0)
		fprintf(stderr, "%s: %d Hz %d-bit %d ch, space %d bytes (%d frags of %d)\n", dev, v, bits, ch, bi.bytes, bi.fragstotal, bi.fragsize);
	return fd;
}

int main(int argc, char **argv)
{
	const char *dev = "/dev/dsp";
	unsigned char h[44], buf[4096];
	int fd, rate, bits, ch, n, delay;
	FILE *f;
	if (argc >= 7 && !strcmp(argv[1], "--tone")) {
		double hz = atof(argv[2]), sec = atof(argv[3]);
		long i, total;
		rate = atoi(argv[4]); bits = atoi(argv[5]); ch = atoi(argv[6]);
		fd = setup(dev, rate, bits, ch);
		total = (long)(sec * rate);
		for (i = 0; i < total;) {
			int k = 0;
			while (k < (int)sizeof buf - 4 && i < total) {
				double s = sin(2 * M_PI * hz * i / rate) * 0.5;
				int c;
				for (c = 0; c < ch; c++) {
					if (bits == 8) buf[k++] = (unsigned char)(128 + s * 127);
					else { short v = (short)(s * 32767); buf[k++] = v & 0xff; buf[k++] = (v >> 8) & 0xff; }
				}
				i++;
			}
			if (write(fd, buf, k) != k) { perror("write"); break; }
		}
	} else {
		if (argc < 2) { fprintf(stderr, "usage: mwplayoss FILE.WAV [DEVICE] | --tone HZ SEC RATE BITS CH\n"); return 2; }
		if (argc > 2) dev = argv[2];
		if (!(f = fopen(argv[1], "rb")) || fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4)) { fprintf(stderr, "%s: not a WAV\n", argv[1]); return 1; }
		rate = 0; bits = 16; ch = 2;
		for (;;) {	/* walk chunks to fmt and data */
			unsigned long cl;
			if (fread(h, 1, 8, f) != 8) { fprintf(stderr, "no data chunk\n"); return 1; }
			cl = h[4] | h[5] << 8 | h[6] << 16 | (unsigned long)h[7] << 24;
			if (!memcmp(h, "fmt ", 4)) {
				unsigned char fm[40];
				if (fread(fm, 1, cl > 40 ? 40 : cl, f) < 16) return 1;
				if (cl > 40) fseek(f, cl - 40, SEEK_CUR);
				ch = fm[2]; rate = fm[4] | fm[5] << 8 | fm[6] << 16; bits = fm[14];
			} else if (!memcmp(h, "data", 4)) break;
			else fseek(f, cl + (cl & 1), SEEK_CUR);
		}
		fd = setup(dev, rate, bits, ch);
		while ((n = fread(buf, 1, sizeof buf, f)) > 0)
			if (write(fd, buf, n) != n) { perror("write"); break; }
	}
	if (ioctl(fd, SNDCTL_DSP_GETODELAY, &delay) == 0) fprintf(stderr, "delay at end %d bytes\n", delay);
	ioctl(fd, SNDCTL_DSP_SYNC, 0);
	close(fd);
	return 0;
}
