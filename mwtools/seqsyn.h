/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/* seqsyn.h - engine for mwtrk-seq: the tracker's notes go out as MIDI to an OSS
 * sequencer MIDI port (/dev/sequencer, SEQ_MIDIOUT, sent at once: the tracker
 * keeps the time). Default port: the Mwave synth (mwmidi.o + mwmidid, from
 * 'mwpcmctl up'); -o NAME|NUMBER picks another (a real MPU-401, say).
 * The synth does its own sample loading, so there is no bank here; the mixer's
 * channel faders and master volume are sent as CC 7.
 */
#include "mwcommon.h"
#include <sys/ioctl.h>
#include <sys/soundcard.h>

#define SYN_MAXV 32
static int syn_nodsp;
static const char *seq_port = "Mwave";
static int seqfd = -1, mport = -1;
static char port_name[40];
SEQ_DEFINEBUF(1024);
void seqbuf_dump(void)
{
	if (_seqbufptr && seqfd >= 0 && write(seqfd, _seqbuf, _seqbufptr) == -1) { }
	_seqbufptr = 0;
}

/* nothing to load: the status line shows 0 samples */
static int nbank, syn_missing;
static unsigned long ndata, size = 1;
static unsigned short errident;
static unsigned long notes_played;

/* notes held, for the voice display (not a synth: the port allocates voices) */
static int nv = 16;
struct voice { int on, chan, key; unsigned long age; };
static struct voice vo[SYN_MAXV];
static unsigned long agec;
static int chvol[16], chexpr[16], chsus[16], chprog[16], chpan[16];
static int sentprog[16];	/* program last sent; the tracker sets chprog directly when it seeks */

static void out3(int a, int b, int c)
{
	if (seqfd < 0) return;
	SEQ_MIDIOUT(mport, a); SEQ_MIDIOUT(mport, b);
	if ((a & 0xf0) != 0xc0 && (a & 0xf0) != 0xd0) SEQ_MIDIOUT(mport, c);
}
static void syn_flush(void) { SEQ_DUMPBUF(); }

static void send_vol(int c)
{
	long v = (long)chvol[c] * chgain[c] / 100 * gain / 0x7fff;
	out3(0xb0 | c, 7, v > 127 ? 127 : v < 0 ? 0 : (int)v);
}
static void syn_relevel(int c) { send_vol(c); }

static void syn_note_off(int c, int k)
{
	int i;
	if (c != 9) k += transpose;
	if (k < 0 || k > 127) return;
	out3(0x80 | c, k, 0);
	for (i = 0; i < nv; i++) if (vo[i].on && vo[i].chan == c && vo[i].key == k) { vo[i].on = 0; break; }
}

static void syn_note_on(int c, int k, int vel)
{
	int i, j = -1;
	unsigned long oldest = ~0UL;
	if (!vel) { syn_note_off(c, k); return; }
	if (chmute[c]) return;
	if (c != 9) k += transpose;
	if (k < 0 || k > 127) return;
	if (sentprog[c] != chprog[c]) { out3(0xc0 | c, chprog[c], 0); sentprog[c] = chprog[c]; }
	out3(0x90 | c, k, vel);
	notes_played++;
	for (i = 0; i < nv; i++) if (!vo[i].on) { j = i; break; }
	if (j < 0) for (i = 0; i < nv; i++) if (vo[i].age < oldest) { oldest = vo[i].age; j = i; }
	vo[j].on = 1; vo[j].chan = c; vo[j].key = k; vo[j].age = agec++;
}

static void syn_release_chan(int c)
{
	int i, a = c < 0 ? 0 : c, b = c < 0 ? 15 : c;
	for (i = a; i <= b; i++) { out3(0xb0 | i, 64, 0); out3(0xb0 | i, 123, 0); }
	for (i = 0; i < nv; i++) if (c < 0 || vo[i].chan == c) vo[i].on = 0;
}

static void syn_all_off(void)
{
	int c;
	for (c = 0; c < 16; c++) { out3(0xb0 | c, 120, 0); out3(0xb0 | c, 123, 0); out3(0xb0 | c, 64, 0); }
	for (c = 0; c < SYN_MAXV; c++) vo[c].on = 0;
	syn_flush();
}

static void syn_reset_chans(void)
{
	int c;
	for (c = 0; c < 16; c++) {
		chvol[c] = 100; chexpr[c] = 127; chsus[c] = 0; chprog[c] = 0; chpan[c] = 64;
		out3(0xb0 | c, 121, 0);		/* reset all controllers */
		out3(0xc0 | c, 0, 0); sentprog[c] = 0;
		out3(0xe0 | c, 0, 0x40);
		send_vol(c);
	}
}

static void syn_control(int c, int n, int v)
{
	switch (n) {
	case 7: chvol[c] = v; send_vol(c); return;
	case 10: chpan[c] = v; break;
	case 11: chexpr[c] = v; break;
	case 64: chsus[c] = v >= 64; break;
	}
	out3(0xb0 | c, n, v);
}

static void syn_event(const struct mev *e)
{
	int c = e->st & 15;
	switch (e->st & 0xf0) {
	case 0x80: syn_note_off(c, e->a); break;
	case 0x90: syn_note_on(c, e->a, e->b); break;
	case 0xb0: syn_control(c, e->a, e->b); break;
	case 0xc0: chprog[c] = sentprog[c] = e->a & 127; out3(e->st, e->a, 0); break;
	case 0xa0: case 0xd0: case 0xe0: out3(e->st, e->a, e->b); break;
	}
}

/* tell mwmidid the song's notes so it loads exactly those samples (a few
   seconds the first time a sample is used, then about one); other ports
   ignore the SysEx */
static void syn_plan_song(const struct song *sg)
{
	static unsigned char m[8192];
	int n, i, id = (int)((getpid() + (long)now()) & 127);
	syn_all_off(); syn_reset_chans();
	n = mw_preload_msg(sg, m, sizeof m, id);
	for (i = 0; i < n; i++) SEQ_MIDIOUT(mport, m[i]);
	syn_flush();
	if (strstr(port_name, "Mwave")) mw_preload_wait(id, 90);
}
static const char *syn_prog_sample(int pg) { (void)pg; return port_name[0] ? port_name : 0; }

static int syn_init(const char *symf, const char *dir)
{
	int i, n = 0;
	(void)symf;
	index_dir(dir);		/* only for the sample browser; harmless if empty */
	if (nv > SYN_MAXV) nv = SYN_MAXV;
	if (syn_nodsp) return 0;
	if ((seqfd = open("/dev/sequencer", O_WRONLY)) < 0) { sprintf(syn_err, "can't open /dev/sequencer"); return -1; }
	if (ioctl(seqfd, SNDCTL_SEQ_NRMIDIS, &n) < 0) n = 0;
	for (i = 0; i < n && mport < 0; i++) {
		struct midi_info mi;
		mi.device = i;
		if (ioctl(seqfd, SNDCTL_MIDI_INFO, &mi) < 0) continue;
		if (strstr(mi.name, seq_port) || (isdigit((unsigned char)seq_port[0]) && atoi(seq_port) == i)) {
			mport = i;
			strncpy(port_name, mi.name, sizeof port_name - 1);
		}
	}
	if (mport < 0) { sprintf(syn_err, "no sequencer MIDI port matching '%s'", seq_port); close(seqfd); seqfd = -1; return -1; }
	syn_reset_chans();
	syn_flush();
	return 0;
}
