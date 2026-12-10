/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/* mwseqplay - play a MIDI file through the OSS sequencer, timed by the
 * the two ways OSS programs do it:
 *   default: /dev/sequencer, MIDI bytes to a MIDI port (playmidi -e, kmid's
 *            external MIDI);
 *   -m:      /dev/music, note events to a synth device (a MIDI port shows
 *            up there as a synth through OSS's MIDI converter).
 *   mwseqplay [-l] [-m] [-d NAME|NUMBER] FILE.MID     -l lists the devices
 */
#include "mwcommon.h"
#include <sys/ioctl.h>
#include <sys/soundcard.h>

SEQ_DEFINEBUF(2048);
static int seqfd = -1, sdev = -1, music;
void seqbuf_dump(void)
{
	if (_seqbufptr && write(seqfd, _seqbuf, _seqbufptr) == -1) { perror("write /dev/sequencer"); exit(1); }
	_seqbufptr = 0;
}

int main(int argc, char **argv)
{
	struct song s;
	int i, n, nm = 0, list = 0, tick_hz = 100;
	long e;
	double t0;
	char name[64] = "";
	const char *fn = 0, *want = "Mwave";
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-l")) list = 1;
		else if (!strcmp(argv[i], "-m")) music = 1;
		else if (!strcmp(argv[i], "-d") && i + 1 < argc) want = argv[++i];
		else fn = argv[i];
	}
	{
		const char *dev = music ? "/dev/music" : "/dev/sequencer";
		if ((seqfd = open(dev, O_WRONLY)) < 0) { perror(dev); return 1; }
	}
	if (ioctl(seqfd, SNDCTL_SEQ_NRSYNTHS, &n) < 0) n = 0;
	for (i = 0; i < n; i++) {
		struct synth_info si;
		si.device = i;
		if (ioctl(seqfd, SNDCTL_SYNTH_INFO, &si) < 0) continue;
		if (list) printf("synth %d: %s (type %d)\n", i, si.name, si.synth_type);
		if (music && sdev < 0 && (strstr(si.name, want) || (isdigit((unsigned char)want[0]) && atoi(want) == i))) sdev = i;
	}
	if (ioctl(seqfd, SNDCTL_SEQ_NRMIDIS, &nm) < 0) nm = 0;
	for (i = 0; i < nm; i++) {
		struct midi_info mi;
		mi.device = i;
		if (ioctl(seqfd, SNDCTL_MIDI_INFO, &mi) < 0) continue;
		if (list) printf("midi %d: %s\n", i, mi.name);
		if (!music && sdev < 0 && (strstr(mi.name, want) || (isdigit((unsigned char)want[0]) && atoi(want) == i))) { sdev = i; strncpy(name, mi.name, sizeof name - 1); }
	}
	if (list && !fn) return 0;
	if (!fn) { fprintf(stderr, "usage: mwseqplay [-l] [-d SYNTH] FILE.MID\n"); return 2; }
	if (sdev < 0) { fprintf(stderr, "no %s matching '%s' (mwseqplay -l%s)\n", music ? "synth" : "MIDI port", want, music ? " -m" : ""); return 1; }
	if (song_load(&s, fn)) { fprintf(stderr, "%s: %s\n", fn, syn_err); return 1; }
	ioctl(seqfd, SNDCTL_SEQ_CTRLRATE, &tick_hz);	/* query: ticks per second */
	if (tick_hz <= 0) tick_hz = 100;
	fprintf(stderr, "%s: %ld events to %s %d\n", s.name, s.nev, music ? "synth" : "MIDI port", sdev);
	ioctl(seqfd, SNDCTL_SEQ_RESET, 0);
	if (!music && strstr(name, "Mwave")) {	/* load the song's own samples first (see mwcommon.h) */
		static unsigned char pm[8192];
		int id = (int)((getpid() + (long)now()) & 127), np = mw_preload_msg(&s, pm, sizeof pm, id);
		for (i = 0; i < np; i++) SEQ_MIDIOUT(sdev, pm[i]);
		SEQ_DUMPBUF();
		if (mw_preload_wait(id, 90)) fprintf(stderr, "(no preload answer from mwmidid; playing anyway)\n");
	}
	/* Each event is sent when it is due, by our own clock: on this kernel the
	   sequencer's timed queue delivered MIDI bytes up to 0.5 s late. */
	t0 = now();
	for (e = 0; e < s.nev; e++) {
		struct mev *m = &s.ev[e];
		int c = m->st & 15;
		double d = t0 + m->t - now();
		if (d > 0.002) { SEQ_DUMPBUF(); usleep((unsigned long)(d * 1e6)); }
		if (m->st == 0xff) continue;
		if (!music) {	/* raw MIDI bytes to the port */
			SEQ_MIDIOUT(sdev, m->st);
			SEQ_MIDIOUT(sdev, m->a);
			if ((m->st & 0xf0) != 0xc0 && (m->st & 0xf0) != 0xd0) SEQ_MIDIOUT(sdev, m->b);
			continue;
		}
		switch (m->st & 0xf0) {
		case 0x80: SEQ_STOP_NOTE(sdev, c, m->a, m->b); break;
		case 0x90: SEQ_START_NOTE(sdev, c, m->a, m->b); break;
		case 0xa0: SEQ_KEY_PRESSURE(sdev, c, m->a, m->b); break;
		case 0xb0: SEQ_CONTROL(sdev, c, m->a, m->b); break;
		case 0xc0: SEQ_SET_PATCH(sdev, c, m->a); break;
		case 0xd0: SEQ_CHN_PRESSURE(sdev, c, m->a); break;
		case 0xe0: SEQ_BENDER(sdev, c, (m->a | m->b << 7)); break;
		}
	}
	SEQ_DUMPBUF();
	ioctl(seqfd, SNDCTL_SEQ_SYNC, 0);
	usleep(500000);
	close(seqfd);
	return 0;
}
