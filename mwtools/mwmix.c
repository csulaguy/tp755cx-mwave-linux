/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/* mwmix - show or set the /dev/mixer levels (any OSS mixer)
 *   mwmix                     list
 *   mwmix synth 0             set (0-100, both sides)
 *   mwmix pcm 80:60           left:right */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/soundcard.h>

int main(int argc, char **argv)
{
	const char *names[] = SOUND_DEVICE_NAMES;
	int fd = open("/dev/mixer", O_RDWR), mask = 0, i, v;
	if (fd < 0) { perror("/dev/mixer"); return 1; }
	if (ioctl(fd, SOUND_MIXER_READ_DEVMASK, &mask) < 0) { perror("mixer"); return 1; }
	if (argc < 2) {
		for (i = 0; i < SOUND_MIXER_NRDEVICES; i++)
			if (mask & (1 << i) && ioctl(fd, MIXER_READ(i), &v) == 0)
				printf("%-8s %3d:%d\n", names[i], v & 255, (v >> 8) & 255);
		return 0;
	}
	for (i = 0; i < SOUND_MIXER_NRDEVICES; i++) if (mask & (1 << i) && !strcasecmp(argv[1], names[i])) break;
	if (i == SOUND_MIXER_NRDEVICES) { fprintf(stderr, "mwmix: no control '%s'\n", argv[1]); return 2; }
	if (argc < 3) { ioctl(fd, MIXER_READ(i), &v); printf("%d:%d\n", v & 255, (v >> 8) & 255); return 0; }
	{
		int l = atoi(argv[2]), r = strchr(argv[2], ':') ? atoi(strchr(argv[2], ':') + 1) : l;
		v = (l & 255) | (r & 255) << 8;
		if (ioctl(fd, MIXER_WRITE(i), &v) < 0) { perror("mwmix"); return 1; }
	}
	return 0;
}
