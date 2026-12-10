/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/* mwcommon.h - shared by the Mwave tracker/players: MIDI file parsing, IBM's
 * sample-library index and our GM program -> sample map. Include once, before
 * an engine (syneng.h: DSP synth; softsyn.h: host mixer -> /dev/dsp).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <ctype.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/time.h>
#include <math.h>

static char syn_err[160];		/* last error, for callers with a UI */
static double now(void) { struct timeval t; gettimeofday(&t, 0); return t.tv_sec + t.tv_usec / 1e6; }

/* mixer state the UI drives (both engines honour it) */
static long gain = 0x7fff;		/* master: full-scale voice level */
static int chgain[16] = {100,100,100,100,100,100,100,100,100,100,100,100,100,100,100,100};	/* mixer, % */
static int chmute[16];			/* mixer mute (note-ons dropped) */
static int transpose;			/* semitones */

static unsigned long le32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned long)p[3] << 24; }

/* Sample library index (headers only): IBM's 22050 Hz instrument WAVs */
struct sidx { char name[16]; int root, fine, lo, hi; };
static struct sidx idx[1024];
static int nidx;
static char sdir[256];

static short *zl[129];		/* per program: its samples (zone_pick) */
static int nzl[129];
static void index_dir(const char *dir)
{
	DIR *dd = opendir(dir);
	struct dirent *e;
	int z;
	strncpy(sdir, dir, sizeof sdir - 1);
	nidx = 0;
	for (z = 0; z < 129; z++) { free(zl[z]); zl[z] = 0; nzl[z] = 0; }
	if (!dd) return;
	while ((e = readdir(dd)) && nidx < 1024) {
		int l = strlen(e->d_name), i;
		char fn[512];
		unsigned char h[12];
		FILE *f;
		struct sidx x;
		if (l < 5 || l > 15 || strcasecmp(e->d_name + l - 4, ".wav")) continue;
		sprintf(fn, "%s/%s", dir, e->d_name);
		if (!(f = fopen(fn, "rb"))) continue;
		memset(&x, 0, sizeof x);
		x.root = 60; x.hi = 127;
		if (fread(h, 1, 12, f) == 12 && !memcmp(h, "RIFF", 4)) {
			while (fread(h, 1, 8, f) == 8) {
				unsigned long cl = le32(h + 4);
				if (!memcmp(h, "inst", 4) && cl >= 7) {
					unsigned char c[8];
					if (fread(c, 1, 7, f) != 7) break;
					x.root = c[0]; x.fine = (signed char)c[1]; x.lo = c[3]; x.hi = c[4];
					cl -= 7;
				}
				if (fseek(f, cl + (cl & 1), SEEK_CUR)) break;
			}
			for (i = 0; i < l - 4 && i < 15; i++) x.name[i] = (char)toupper((unsigned char)e->d_name[i]);
			x.name[i] = 0;
			idx[nidx++] = x;
		}
		fclose(f);
	}
	closedir(dd);
}

/* GM program -> sample name prefixes (a file matches when its name is the
   prefix followed by digits only). Same map as mwwt. */
static const char *gm_set[128] = {
	"PNO,PIANO1", "PIANO2,PIAN2", "PIANO2,PIAN2", "HNKPNO", "EP1", "EP2", "HRPCRD", "CLAVIN",
	"CELEST,CELES", "GLOCK", "CELEST,CELES", "VIBES", "MARIMB", "XYLO", "TUBBEL", "DULCIM",
	"DRWORG", "PRCORG", "ROKORG", "CHRORG,CHROR", "REDORG", "ACCORD", "HARMON", "ACCORD",
	"NYLON", "STLGTR", "JAZGTR", "CLNGTR", "MUTGTR", "OVERDR", "DISGTR", "GTRHRM",
	"BASAC", "BASFN", "PICKB", "FRTLES", "SLBASSD", "SLAP2", "SYNBA1", "SYNBA2",
	"VIOLIN", "VIOLA", "SOLCL", "CONTBS", "TREM", "PIZZ", "HARP", "TIMPANI",
	"STRENS", "STRNGA,STRNGC,STRNGD,STRNGG,STRNGSF", "SYNSTR", "SYNSTR", "VOXAAH", "VOXAAH", "VOXAAH", "ORCHIT",
	"TRUMP", "TROMBN", "TUBA", "MUTTRP", "FRHORN", "BRSECT", "BRSECT", "BRSECT",
	"SOPRAN", "ALSAX", "TENSAX", "BARSAX", "OBOE", "ENGHRN", "BASSN", "CLARIN",
	"PICCOL,PICCO", "FLUTE", "RECORD", "PANFLT", "PANFLT", "SHAKU", "WHISTL", "OCARIN",
	"LEAD1", "LEAD2", "LEAD3", "LEAD4", "LEAD5", "LEAD6", "LEAD7", "LEAD8",
	"PAD1", "PAD2", "PAD3", "PAD4", "PAD5", "PAD6", "PAD7", "PAD8",
	"FX1", "FX2", "FX3", "FX4", "FX5", "FX6", "FX7", "FX8",
	"SITAR", "BANJO", "SHAMIS", "KOTO", "KALIMB", "BAGPIP", "VIOLIN", "OBOE",
	"TNKLBL", "COWBELL", "STELDRUM,STELDRA", "CLAVE", "TAIKO", "MELTOM", "SYNDRM", "REVCYM",
	"FRET", "BRTNSE", "SEASHR", "BIRD", "PHNRNG", "HELICP", "APPLAU", "GUNSHT",
};
static const char *drum_set = "PERC,BIGCLAPS,CABASA,CLAVE,CLICK,COWBELL,CRASHCYM,DRSNARE1,HATTIP,"
	"HIHAT2,LOWTUMBA,RIDEBELL,RIDEPING,TAMBORIN,TIMBALE,MEDCRASH";

static int set_match(const char *name, const char *list)
{
	const char *p = list;
	while (*p) {
		int l = strcspn(p, ",");
		if (!strncmp(name, p, l)) {
			const char *r = name + l;
			while (*r >= '0' && *r <= '9') r++;
			if (!*r) return 1;
		}
		p += l;
		if (*p == ',') p++;
	}
	return 0;
}

/* best library sample for program pg (128 = drums) and key, as mwwt chooses */
/* the samples of each program's set, found once: matching names is slow
   on a P75 and a bank load asks ~45000 times */
static void zone_list(int pg)
{
	const char *list = pg < 128 ? gm_set[pg] : drum_set;
	int i;
	if (!(zl[pg] = malloc((nidx + 1) * sizeof *zl[pg]))) return;
	for (i = 0; i < nidx; i++) if (set_match(idx[i].name, list)) zl[pg][nzl[pg]++] = (short)i;
}
static int zone_pick(int pg, int k)
{
	int j, best = -1, bd = 9999;
	if (!zl[pg]) { zone_list(pg); if (!zl[pg]) return -1; }
	for (j = 0; j < nzl[pg]; j++) {
		int i = zl[pg][j];
		struct sidx *x = &idx[i];
		int d;
		if (pg == 128 && !strcmp(x->name, "MEDCRASH") && k != 55) continue;
		if (k >= x->lo && k <= x->hi) d = x->hi - x->lo;	/* inside: prefer narrow zones */
		else if (pg == 128) continue;
		else d = 200 + (k < x->lo ? x->lo - k : k - x->hi);
		if (d < bd) { bd = d; best = i; }
	}
	return best;
}

/* note counts per (program, key) a song needs; engines load samples from it */
static int syn_need[129][128];

/* ---------------- MIDI file: parsed into one time-ordered event list ---------------- */
struct mev { unsigned long tick; double t; unsigned long us; unsigned char st, a, b, trk; };	/* us: tempo, for 0xff/0x51 */
struct song {
	struct mev *ev;
	long nev;
	int div, ntrk;
	unsigned long lasttick;
	double len;
	int prog[16];		/* first program change seen per channel */
	int used[16];		/* notes per channel */
	char name[64];
};

static unsigned long vlq(unsigned char **pp, unsigned char *end)
{
	unsigned long v = 0;
	unsigned char *p = *pp;
	do v = (v << 7) | (*p & 0x7f); while (p < end && (*p++ & 0x80));
	*pp = p;
	return v;
}
static unsigned long be32(unsigned char *p) { return ((unsigned long)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }

static void song_free(struct song *s) { free(s->ev); memset(s, 0, sizeof *s); }

/* returns 0 or -1 with syn_err set */
static int song_load(struct song *s, const char *fn)
{
	FILE *f = fopen(fn, "rb");
	static unsigned char mb[1 << 20];
	long len, cap = 4096;
	int ntrk, i;
	struct { unsigned char *p, *end; int run, done; unsigned long next; } t[64];
	unsigned char *p;
	unsigned long tick = 0, tempo = 500000;
	double tt = 0;
	const char *b;
	memset(s, 0, sizeof *s);
	for (i = 0; i < 16; i++) s->prog[i] = -1;
	if (!f) { sprintf(syn_err, "can't open %.120s", fn); return -1; }
	len = fread(mb, 1, sizeof mb, f);
	fclose(f);
	if (len < 14 || memcmp(mb, "MThd", 4)) { sprintf(syn_err, "not a MIDI file"); return -1; }
	ntrk = (mb[10] << 8) | mb[11];
	s->div = (mb[12] << 8) | mb[13];
	if (s->div & 0x8000 || !s->div) { sprintf(syn_err, "SMPTE time not supported"); return -1; }
	p = mb + 8 + be32(mb + 4);
	if (ntrk > 64) ntrk = 64;
	for (i = 0; i < ntrk && p + 8 <= mb + len; i++) {
		unsigned long l = be32(p + 4);
		t[i].p = p + 8; t[i].end = p + 8 + l;
		if (t[i].end > mb + len) t[i].end = mb + len;
		t[i].run = 0; t[i].done = t[i].p >= t[i].end;
		if (!t[i].done) t[i].next = vlq(&t[i].p, t[i].end);
		p += 8 + l;
	}
	s->ntrk = ntrk = i;
	s->ev = malloc(cap * sizeof *s->ev);
	b = strrchr(fn, '/');
	strncpy(s->name, b ? b + 1 : fn, sizeof s->name - 1);
	for (;;) {
		int k = -1, st;
		unsigned long best = ~0UL;
		struct mev e;
		for (i = 0; i < ntrk; i++)
			if (!t[i].done && t[i].next < best) { best = t[i].next; k = i; }
		if (k < 0) break;
		if (best > tick) { tt += (double)(best - tick) * tempo / 1e6 / s->div; tick = best; }
		p = t[k].p;
		if (p >= t[k].end) { t[k].done = 1; continue; }
		st = *p;
		if (st & 0x80) p++; else st = t[k].run;
		memset(&e, 0, sizeof e);
		e.tick = tick; e.t = tt; e.st = (unsigned char)st; e.trk = (unsigned char)k;
		if (st == 0xff) {
			int type = *p++;
			unsigned long l = vlq(&p, t[k].end);
			if (type == 0x51 && l == 3) { tempo = (p[0] << 16) | (p[1] << 8) | p[2]; e.a = 0x51; e.us = tempo; }
			if (type == 0x2f) t[k].done = 1;
			p += l;
			if (e.a != 0x51) e.st = 0;
		} else if (st == 0xf0 || st == 0xf7) {
			p += vlq(&p, t[k].end);
			e.st = 0;
		} else {
			t[k].run = st;
			switch (st & 0xf0) {
			case 0x80: case 0x90: case 0xa0: case 0xb0: case 0xe0: e.a = p[0]; e.b = p[1]; p += 2; break;
			case 0xc0: case 0xd0: e.a = p[0]; p += 1; break;
			default: p++; e.st = 0; break;
			}
			if ((st & 0xf0) == 0xc0 && s->prog[st & 15] < 0) s->prog[st & 15] = e.a;
			if ((st & 0xf0) == 0x90 && e.b) s->used[st & 15]++;
		}
		if (e.st) {
			if (s->nev == cap) { cap *= 2; s->ev = realloc(s->ev, cap * sizeof *s->ev); }
			s->ev[s->nev++] = e;
		}
		t[k].p = p;
		if (!t[k].done) {
			if (p >= t[k].end) t[k].done = 1;
			else t[k].next += vlq(&t[k].p, t[k].end);
		}
	}
	s->lasttick = tick;
	s->len = tt;
	return 0;
}

/* fill syn_need for a song: note counts per (program 0..127 or 128 = drums, key) */
static void song_needs(const struct song *sg)
{
	int prog[16], c;
	long i;
	memset(syn_need, 0, sizeof syn_need);
	for (c = 0; c < 16; c++) prog[c] = 0;
	for (i = 0; i < sg->nev; i++) {
		const struct mev *e = &sg->ev[i];
		c = e->st & 15;
		if ((e->st & 0xf0) == 0xc0) prog[c] = e->a & 127;
		else if ((e->st & 0xf0) == 0x90 && e->b) {
			int k = e->a + (c == 9 ? 0 : transpose);
			if (k >= 0 && k < 128) syn_need[c == 9 ? 128 : prog[c]][k]++;
		}
	}
}

/* Preload: a player that knows the song tells mwmidid which (program, key)
 * pairs it will play, so the daemon loads exactly those samples first instead
 * of stretching its general-purpose set. One SysEx message (non-commercial ID):
 *   F0 7D 'M' 'W' 01 id { prog_hi prog_lo key count } ... F7   (drums: prog 128)
 * mwmidid writes the id to MW_READY once the samples are in. */
#ifndef MW_READY
#define MW_READY "/var/run/mwmidid.ready"
#endif
static int mw_preload_msg(const struct song *sg, unsigned char *m, int max, int id)
{
	int n = 0, pg, k;
	song_needs(sg);
	if (max < 8) return 0;
	m[n++] = 0xf0; m[n++] = 0x7d; m[n++] = 'M'; m[n++] = 'W'; m[n++] = 1; m[n++] = (unsigned char)(id & 127);
	for (pg = 0; pg < 129; pg++)
		for (k = 0; k < 128; k++)
			if (syn_need[pg][k] && n + 5 < max) {
				m[n++] = (unsigned char)(pg >> 7); m[n++] = (unsigned char)(pg & 127); m[n++] = (unsigned char)k;
				m[n++] = (unsigned char)(syn_need[pg][k] > 127 ? 127 : syn_need[pg][k]);
			}
	m[n++] = 0xf7;
	return n;
}
/* wait until mwmidid reports the preload done; 0 = done, -1 = no answer
   (no daemon, or an old one: play anyway) */
static int mw_preload_wait(int id, double secs)
{
	double t = now();
	while (now() - t < secs) {
		FILE *f = fopen(MW_READY, "r");
		int got = -1;
		if (f) { if (fscanf(f, "%d", &got) != 1) got = -1; fclose(f); }
		if (got == id) return 0;
		usleep(50000);
	}
	return -1;
}

static const char *gm_names[128] = {
	"Ac.Grand Piano","Bright Piano","El.Grand Piano","Honky-tonk","E.Piano 1","E.Piano 2","Harpsichord","Clavinet",
	"Celesta","Glockenspiel","Music Box","Vibraphone","Marimba","Xylophone","Tubular Bells","Dulcimer",
	"Drawbar Organ","Perc. Organ","Rock Organ","Church Organ","Reed Organ","Accordion","Harmonica","Tango Accord.",
	"Nylon Guitar","Steel Guitar","Jazz Guitar","Clean Guitar","Muted Guitar","Overdrive Gtr","Distortion Gtr","Gtr Harmonics",
	"Acoustic Bass","Finger Bass","Pick Bass","Fretless Bass","Slap Bass 1","Slap Bass 2","Synth Bass 1","Synth Bass 2",
	"Violin","Viola","Cello","Contrabass","Tremolo Str.","Pizzicato Str","Harp","Timpani",
	"String Ens.1","String Ens.2","Synth Str.1","Synth Str.2","Choir Aahs","Voice Oohs","Synth Voice","Orch. Hit",
	"Trumpet","Trombone","Tuba","Muted Trumpet","French Horn","Brass Section","Synth Brass1","Synth Brass2",
	"Soprano Sax","Alto Sax","Tenor Sax","Baritone Sax","Oboe","English Horn","Bassoon","Clarinet",
	"Piccolo","Flute","Recorder","Pan Flute","Blown Bottle","Shakuhachi","Whistle","Ocarina",
	"Square Lead","Saw Lead","Calliope","Chiff Lead","Charang","Voice Lead","Fifths Lead","Bass+Lead",
	"New Age Pad","Warm Pad","Polysynth","Choir Pad","Bowed Pad","Metallic Pad","Halo Pad","Sweep Pad",
	"Rain","Soundtrack","Crystal","Atmosphere","Brightness","Goblins","Echoes","Sci-fi",
	"Sitar","Banjo","Shamisen","Koto","Kalimba","Bagpipe","Fiddle","Shanai",
	"Tinkle Bell","Agogo","Steel Drums","Woodblock","Taiko Drum","Melodic Tom","Synth Drum","Reverse Cymbal",
	"Gtr Fret Noise","Breath Noise","Seashore","Bird Tweet","Telephone","Helicopter","Applause","Gunshot"};
