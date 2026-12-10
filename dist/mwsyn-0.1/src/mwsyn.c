/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/* mwsyn - play a MIDI file on IBM's DSP wavetable synth (SYN22K).
 * Run inside mwmidi (DSP loaded, DMA ch7 in cascade):
 *
 *   mwsyn [-n VOICES] [-v VOLUME%] [-d SAMPLEDIR] [-s SYMFILE] FILE.MID
 *
 * Engine (samples, voices, MIDI parsing): syneng.h.
 */
#include <signal.h>
#include "syneng.h"

static volatile int stop;
static void onsig(int s) { (void)s; stop = 1; }

int main(int argc, char **argv)
{
	const char *dir = "/opt/mwave/samples", *symf = "/opt/mwave/syn/syni.sym";
	struct song s;
	long i;
	double t0;
	while (argc > 2 && argv[1][0] == '-') {
		if (!strcmp(argv[1], "-n")) nv = atoi(argv[2]);
		else if (!strcmp(argv[1], "-d")) dir = argv[2];
		else if (!strcmp(argv[1], "-s")) symf = argv[2];
		else if (!strcmp(argv[1], "-v")) gain = 0x7fffL * atoi(argv[2]) / 100;
		argc -= 2; argv += 2;
	}
	if (argc < 2) { fprintf(stderr, "usage: mwsyn [-n VOICES] [-v VOLUME%%] [-d SAMPLEDIR] [-s SYMFILE] FILE.MID\n"); return 2; }
	if (song_load(&s, argv[1])) { fprintf(stderr, "%s: %s\n", argv[1], syn_err); return 1; }
	if (syn_init(symf, dir)) { fprintf(stderr, "mwsyn: %s\n", syn_err); return 1; }
	syn_plan_song(&s);
	fprintf(stderr, "%d samples (library %d), %lu KB of %lu used%s\n", nbank, nidx, ndata * 2 / 1024, size / 1024,
		syn_missing ? ", some samples didn't fit" : "");
	signal(SIGINT, onsig); signal(SIGTERM, onsig);
	t0 = now();
	for (i = 0; i < s.nev && !stop; i++) {
		double w = t0 + s.ev[i].t - now();
		if (w > 0) { syn_flush(); usleep((unsigned long)(w * 1e6)); }
		syn_event(&s.ev[i]);
	}
	syn_flush();
	if (!stop) usleep(1500000);
	syn_all_off();
	fprintf(stderr, "%lu notes, %.1f s, ERRIDENT %04x\n", notes_played, now() - t0, errident ? errident : drd(0x158));
	return 0;
}
