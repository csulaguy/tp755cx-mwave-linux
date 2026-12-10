/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/* mwwt - General MIDI wavetable player using IBM's Mwave instrument samples.
 *
 * Mixes on the host and writes a 22.05 kHz stereo 16-bit WAV to a file or a
 * pipe. Pipe it into mwplay to hear it through the Mwave DAC:
 *
 *   mwwt [-d SAMPLEDIR] [-v VOL%] [-o OUT.WAV] [-w TRACK.WAV [-W VOL%]] FILE.MID...
 *
 * -x 73=RECORD plays GM program 73 (0-based) with other sample names.
 * -w mixes a WAV (any PCM rate, resampled) in from the start of the first
 * MIDI file, for demos made as a MIDI score plus a recorded track.
 *   mwwt song.mid | mwplay 0x4e30 play.img play.sym --meio 0000,00ff - -q
 *
 * The samples (16-bit mono 22050 Hz WAVs from IBM's mwmidwin.exe) carry an
 * `inst` chunk (root note, fine tune in cents, key range) and a `cue ` chunk
 * (attack, loop start, loop end). The program map below is ours, built from
 * the instrument names; IBM's own midimap was not found.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dirent.h>
#include <signal.h>

#define RATE 22050
#define NVOICE 32
#define BLOCK 64

/* ---------------- sample bank ---------------- */
struct smp {
	char name[16];
	short *d;
	long len, ls, le;	/* frames; loop [ls, le) if le > ls + 1 */
	int root, fine, lo, hi;
};
static struct smp *bank;
static int nbank;

static unsigned long le32(unsigned char *p) { return p[0] | (p[1] << 8) | ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24); }

static int load_wav(const char *dir, const char *fn)
{
	char path[512];
	FILE *f;
	long n;
	unsigned char *b, *p;
	struct smp s;
	sprintf(path, "%s/%s", dir, fn);
	f = fopen(path, "rb");
	if (!f) return -1;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	b = malloc(n);
	if (!b || fread(b, 1, n, f) != (size_t)n || n < 12 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) {
		fclose(f);
		free(b);
		return -1;
	}
	fclose(f);
	memset(&s, 0, sizeof s);
	strncpy(s.name, fn, sizeof s.name - 1);
	if (strchr(s.name, '.')) *strchr(s.name, '.') = 0;
	s.root = 60; s.lo = 0; s.hi = 127;
	for (p = b + 12; p + 8 <= b + n; ) {
		unsigned long cl = le32(p + 4);
		unsigned char *c = p + 8;
		if (c + cl > b + n) cl = b + n - c;
		if (!memcmp(p, "inst", 4) && cl >= 7) {
			s.root = c[0]; s.fine = (signed char)c[1]; s.lo = c[3]; s.hi = c[4];
		} else if (!memcmp(p, "cue ", 4) && cl >= 4) {
			unsigned long k = le32(c), i;
			for (i = 0; i < k && 4 + 24 * i + 24 <= cl; i++) {
				unsigned char *q = c + 4 + 24 * i;
				if (!memcmp(q + 4, "sust", 4) || i == 1) s.ls = le32(q + 20);
				if (i == 2) s.le = le32(q + 20) + 1;	/* inclusive end cue */
			}
		} else if (!memcmp(p, "data", 4)) {
			long i;
			s.len = cl / 2;
			s.d = malloc((s.len + 2) * sizeof(short));
			for (i = 0; i < s.len; i++) s.d[i] = (short)(c[2 * i] | (c[2 * i + 1] << 8));
			s.d[s.len] = s.d[s.len + 1] = 0;
		}
		p = c + cl + (cl & 1);
	}
	free(b);
	if (!s.d) return -1;
	if (s.le > s.len) s.le = s.len;
	if (s.le <= s.ls + 1) s.ls = s.le = 0;
	else s.d[s.le] = s.d[s.ls];	/* so interpolation across the loop seam is right */
	bank = realloc(bank, (nbank + 1) * sizeof *bank);
	bank[nbank++] = s;
	return 0;
}

static void load_bank(const char *dir)
{
	DIR *d = opendir(dir);
	struct dirent *e;
	long tot = 0;
	int i;
	if (!d) { perror(dir); exit(1); }
	while ((e = readdir(d)) != 0) {
		int l = strlen(e->d_name);
		if (l > 4 && !strcasecmp(e->d_name + l - 4, ".wav")) load_wav(dir, e->d_name);
	}
	closedir(d);
	for (i = 0; i < nbank; i++) tot += bank[i].len;
	fprintf(stderr, "bank: %d samples, %.1f MB\n", nbank, tot * 2 / 1048576.0);
}

/* GM program -> sample name prefixes (a file matches when its name is the
 * prefix followed by digits only). */
static const char *gm[128] = {	/* -x PROG=LIST overrides an entry */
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
static const char *drumset = "PERC,BIGCLAPS,CABASA,CLAVE,CLICK,COWBELL,CRASHCYM,DRSNARE1,HATTIP,"
	"HIHAT2,LOWTUMBA,RIDEBELL,RIDEPING,TAMBORIN,TIMBALE,MEDCRASH";

static int matches(const char *name, const char *list)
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

static struct smp *zone[129][128];	/* [prog or 128 = drums][key] */

static void build_map(void)
{
	int pg, k, i, j, miss = 0;
	struct smp **cand = malloc(nbank * sizeof *cand);
	for (pg = 0; pg < 129; pg++) {
		const char *list = pg < 128 ? gm[pg] : drumset;
		int nc = 0;
		for (i = 0; i < nbank; i++)
			if (matches(bank[i].name, list)) cand[nc++] = &bank[i];
		for (k = 0; k < 128; k++) {
			struct smp *best = 0;
			int bd = 999;
			for (j = 0; j < nc; j++) {
				struct smp *s = cand[j];
				int d, w;
				if (pg == 128 && !strcmp(s->name, "MEDCRASH") && k != 55) continue;
				w = s->hi - s->lo;
				if (k >= s->lo && k <= s->hi) d = w;	/* inside: prefer narrow zones */
				else if (pg == 128) continue;
				else d = 200 + (k < s->lo ? s->lo - k : k - s->hi);
				if (d < bd) { bd = d; best = s; }
			}
			zone[pg][k] = best;
		}
		if (!zone[pg][60] && pg < 128) { fprintf(stderr, "no samples for program %d (%s)\n", pg, gm[pg]); miss++; }
	}
}

/* ---------------- synth ---------------- */
struct voice {
	struct smp *s;
	long pos;		/* integer frame */
	unsigned frac;		/* 16-bit fraction */
	long inc;		/* 16.16 step */
	int chan, key, vel, on, sus, drum;
	long age;
	int gl, gr;		/* current gains, 0..4096 */
	int rel;		/* releasing */
	long env;		/* release envelope, 0..65536 */
	long senv, dk;		/* held decay once looping (plucked/struck), 16.16 per block */
	int looped;
	long baseinc;		/* step without vibrato */
	long vt;		/* blocks since note-on, for the vibrato LFO */
	int vdepth;		/* vibrato depth in cents (0 = none) */
};
static struct voice vo[NVOICE];
static long agec;

struct chan { int prog, vol, expr, pan, bend, sus, range; };
static struct chan ch[16];
static double mastergain = 0.45;

static void reset_chans(void)
{
	int c;
	for (c = 0; c < 16; c++) {
		ch[c].prog = 0; ch[c].vol = 100; ch[c].expr = 127; ch[c].pan = 64;
		ch[c].bend = 0; ch[c].sus = 0; ch[c].range = 2;
	}
}

/* Plucked and struck instruments fade while held once the sample reaches
 * its loop (the loop itself is steady). Seconds to fall 1/e at middle C;
 * 0 = sustain (winds, organs, strings, pads). */
static double hold_tau(int prog)
{
	if (prog <= 7) return 2.5;			/* pianos, EP, harpsichord, clav */
	if (prog <= 15) return 1.5;			/* chromatic percussion */
	if (prog >= 24 && prog <= 28) return 2.0;	/* clean guitars */
	if (prog == 31) return 1.5;			/* harmonics */
	if (prog >= 32 && prog <= 39) return 1.5;	/* basses */
	if (prog == 45 || prog == 46 || prog == 47) return 1.2;	/* pizz, harp, timpani */
	if (prog >= 104 && prog <= 108) return 1.5;	/* sitar..kalimba */
	if (prog == 112 || prog == 114) return 1.5;
	return 0;
}

/* Delayed vibrato, as wavetable synths do for sustained instruments: the
 * samples loop one frozen cycle, which sounds reedy and static without it.
 * Depth in cents. */
static int vib_depth(int prog)
{
	if (prog >= 72 && prog <= 79) return 16;	/* flutes, pipes */
	if (prog >= 40 && prog <= 44) return 12;	/* solo strings */
	if (prog == 48 || prog == 49 || prog == 110) return 8;
	if (prog >= 52 && prog <= 54) return 10;	/* voices */
	if (prog >= 56 && prog <= 71) return 8;		/* brass, reeds */
	if (prog >= 80 && prog <= 87) return 6;		/* leads */
	return 0;
}

static void set_pitch(struct voice *v)
{
	double semis = v->key - (v->s->root + v->s->fine / 100.0);
	if (!v->drum) semis += ch[v->chan].bend / 8192.0 * ch[v->chan].range;
	v->baseinc = v->inc = (long)(65536.0 * pow(2.0, semis / 12.0) + 0.5);
}

static void set_gain(struct voice *v)
{
	struct chan *c = &ch[v->chan];
	double g = (v->vel / 127.0) * (v->vel / 127.0) * (c->vol / 127.0) * (c->expr / 127.0);
	double pan = v->drum ? 64 : c->pan;
	double a = (pan / 127.0) * M_PI / 2;
	v->gl = (int)(4096 * g * cos(a) * 1.41);
	v->gr = (int)(4096 * g * sin(a) * 1.41);
}

static void note_off(int c, int k)
{
	int i;
	for (i = 0; i < NVOICE; i++) {
		struct voice *v = &vo[i];
		if (v->on && !v->rel && v->chan == c && v->key == k) {
			if (v->drum) continue;
			if (ch[c].sus) v->sus = 1;
			else v->rel = 1;
		}
	}
}

static void note_on(int c, int k, int vel)
{
	struct voice *v = 0;
	struct smp *s;
	int i, drum = c == 9;
	long oldest = 0x7fffffff;
	if (!vel) { note_off(c, k); return; }
	s = zone[drum ? 128 : ch[c].prog][k];
	if (!s) return;
	/* retrigger the same drum note: cut the old one */
	for (i = 0; i < NVOICE; i++)
		if (vo[i].on && vo[i].chan == c && vo[i].key == k && (drum || vo[i].rel)) vo[i].rel = 2;
	for (i = 0; i < NVOICE; i++)
		if (!vo[i].on) { v = &vo[i]; break; }
	if (!v) {		/* steal: oldest releasing voice, else oldest */
		for (i = 0; i < NVOICE; i++)
			if (vo[i].rel && vo[i].age < oldest) { oldest = vo[i].age; v = &vo[i]; }
		if (!v)
			for (i = 0; i < NVOICE; i++)
				if (vo[i].age < oldest) { oldest = vo[i].age; v = &vo[i]; }
	}
	memset(v, 0, sizeof *v);
	v->s = s; v->chan = c; v->key = k; v->vel = vel; v->on = 1; v->drum = drum;
	v->age = agec++;
	v->env = 65536;
	v->senv = 65536;
	v->dk = 65536;
	if (!drum) {
		double tau = hold_tau(ch[c].prog);
		if (tau > 0) {
			tau *= pow(2.0, (60 - k) / 24.0);
			v->dk = (long)(65536.0 * exp(-(double)BLOCK / (tau * RATE)));
		}
	}
	v->vdepth = drum ? 0 : vib_depth(ch[c].prog);
	set_pitch(v);
	set_gain(v);
}

static void chan_update(int c, int pitch)
{
	int i;
	for (i = 0; i < NVOICE; i++)
		if (vo[i].on && vo[i].chan == c) {
			if (pitch) set_pitch(&vo[i]);
			else set_gain(&vo[i]);
		}
}

static void all_off(int c, int hard)
{
	int i;
	for (i = 0; i < NVOICE; i++)
		if (vo[i].on && (c < 0 || vo[i].chan == c)) vo[i].rel = hard ? 2 : 1;
}

/* per-block release factors (16.16): normal ~0.12 s, fast ~10 ms */
static long relk, fastk;

static long mg;		/* master gain, mastergain * 256 */

static void mix(long *out, int n)
{
	static long acc[2 * BLOCK];
	int i, j;
	memset(acc, 0, sizeof acc);
	for (j = 0; j < NVOICE; j++) {
		struct voice *v = &vo[j];
		struct smp *s = v->s;
		long gl, gr, end;
		short *d;
		if (!v->on) continue;
		if (v->rel) {
			v->env = (v->env * (v->rel == 2 ? fastk : relk)) >> 16;
			if (v->env < 64) { v->on = 0; continue; }
		}
		if (v->looped && v->dk < 65536) {
			v->senv = (v->senv * v->dk) >> 16;
			if (v->senv < 64) { v->on = 0; continue; }
		}
		gl = (((v->gl * v->env) >> 16) * v->senv) >> 16;
		gr = (((v->gr * v->env) >> 16) * v->senv) >> 16;
		if (v->vdepth) {
			/* 5.5 Hz, fades in from 0.25 s to 0.65 s after note-on */
			long t = v->vt++;
			long d0 = (long)(0.25 * RATE / BLOCK), d1 = (long)(0.65 * RATE / BLOCK);
			if (t > d0) {
				double amt = t >= d1 ? 1.0 : (double)(t - d0) / (d1 - d0);
				double ph = 2 * M_PI * 5.5 * t * BLOCK / RATE;
				v->inc = (long)(v->baseinc * (1.0 + amt * v->vdepth * 0.000578 * sin(ph)));
			}
		}
		d = s->d;
		end = s->le ? s->le : s->len;
		/* position as one 16.16 word (samples are < 64k frames); run in
		   stretches that end exactly where the loop/sample end is hit, so
		   the inner loop has no end test */
		{
			unsigned long p = ((unsigned long)v->pos << 16) | v->frac, pinc = v->inc;
			unsigned long pend = (unsigned long)end << 16;
			long *ap = acc;
			int left = n;
			while (left > 0) {
				int cnt;
				if (p >= pend) {
					if (!s->le) { v->on = 0; break; }
					while (p >= pend) p -= (unsigned long)(s->le - s->ls) << 16;
					v->looped = 1;
				}
				cnt = (pend - p + pinc - 1) / pinc;
				if (cnt > left) cnt = left;
				left -= cnt;
				do {
					short *q = d + (p >> 16);
					long a = q[0];
					long x = a + (((q[1] - a) * (long)((p & 0xffff) >> 1)) >> 15);
					ap[0] += (x * gl) >> 4;
					ap[1] += (x * gr) >> 4;
					ap += 2;
					p += pinc;
				} while (--cnt);
			}
			v->pos = p >> 16; v->frac = p & 0xffff;
		}
	}
	for (i = 0; i < 2 * n; i++) out[i] = (acc[i] * mg) >> 16;
}

/* ---------------- WAV track mixed alongside the MIDI (-w) ---------------- */
static short *wt;		/* stereo frames at RATE */
static long wtlen, wtpos;
static double wtgain = 1.0;
static long wtg = 256;

static int load_track(const char *fn)
{
	FILE *f = fopen(fn, "rb");
	long n, i;
	unsigned char *b, *p, *data = 0;
	unsigned long dlen = 0;
	int chn = 0, bits = 0, rate = 0;
	if (!f) { perror(fn); return -1; }
	fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
	b = malloc(n);
	if (!b || fread(b, 1, n, f) != (size_t)n || n < 12 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) {
		fprintf(stderr, "%s: not a WAV file\n", fn);
		fclose(f);
		return -1;
	}
	fclose(f);
	for (p = b + 12; p + 8 <= b + n; ) {
		unsigned long cl = le32(p + 4);
		if (p + 8 + cl > b + n) cl = b + n - p - 8;
		if (!memcmp(p, "fmt ", 4) && cl >= 16) {
			if ((p[8] | (p[9] << 8)) != 1) { fprintf(stderr, "%s: only PCM WAV\n", fn); return -1; }
			chn = p[10]; rate = le32(p + 12); bits = p[22];
		} else if (!memcmp(p, "data", 4)) { data = p + 8; dlen = cl; }
		p += 8 + cl + (cl & 1);
	}
	if (!data || (chn != 1 && chn != 2) || (bits != 8 && bits != 16) || rate < 4000) {
		fprintf(stderr, "%s: need 8/16-bit mono/stereo PCM\n", fn);
		return -1;
	}
	{
		long src = dlen / (chn * bits / 8);
		double step = (double)rate / RATE;
		wtlen = (long)(src / step);
		wt = malloc(wtlen * 2 * sizeof(short));
		for (i = 0; i < wtlen; i++) {
			double x = i * step;
			long k = (long)x, c;
			double fr = x - k;
			for (c = 0; c < 2; c++) {
				long cc = chn == 2 ? c : 0, k1 = k + 1 < src ? k + 1 : k;
				double a, bb;
				if (bits == 16) {
					unsigned char *q = data + 2 * (k * chn + cc), *q1 = data + 2 * (k1 * chn + cc);
					a = (short)(q[0] | (q[1] << 8)); bb = (short)(q1[0] | (q1[1] << 8));
				} else {
					a = (data[k * chn + cc] - 128) * 256.0; bb = (data[k1 * chn + cc] - 128) * 256.0;
				}
				wt[2 * i + c] = (short)(a + (bb - a) * fr);
			}
		}
		fprintf(stderr, "%s: %d Hz %d-bit %s, %.1f s\n", fn, rate, bits, chn == 2 ? "stereo" : "mono", wtlen / (double)RATE);
	}
	free(b);
	return 0;
}

static void add_track(long *buf, int n)
{
	int i;
	for (i = 0; i < n && wtpos < wtlen; i++, wtpos++) {
		buf[2 * i] += (wt[2 * wtpos] * wtg) >> 8;
		buf[2 * i + 1] += (wt[2 * wtpos + 1] * wtg) >> 8;
	}
}

/* Limiter: instead of hard clipping, pull the gain down to fit the block's
 * peak (ramped across the block), then let it recover over ~0.4 s. */
static long lg = 65536;
static int limited;

static void limit(long *buf, short *out, int n)
{
	long peak = 0, target = lg, g, step;
	int i;
	for (i = 0; i < 2 * n; i++) {
		long x = buf[i] < 0 ? -buf[i] : buf[i];
		if (x > peak) peak = x;
	}
	if (peak > 0 && ((peak >> 4) * (lg >> 4)) >> 8 > 32000) {
		target = (long)(32000.0 * 65536.0 / peak);
		limited++;
	} else
		target = lg + ((65536 - lg) >> 7);
	if (target > 65536) target = 65536;
	if (target < lg) lg = target;	/* attack at once, recover gradually */
	g = lg; step = (target - lg) / n;
	for (i = 0; i < n; i++, g += step) {
		long l = (buf[2 * i] >> 4) * (g >> 4) >> 8, r = (buf[2 * i + 1] >> 4) * (g >> 4) >> 8;
		out[2 * i] = l > 32767 ? 32767 : l < -32768 ? -32768 : l;
		out[2 * i + 1] = r > 32767 ? 32767 : r < -32768 ? -32768 : r;
	}
	lg = target;
}

/* ---------------- output ---------------- */
static FILE *out;
static long frames_out;
static volatile int stop;
static void onsig(int s) { (void)s; stop = 1; }

static void put16(unsigned char *p, unsigned v) { p[0] = v; p[1] = v >> 8; }
static void put32(unsigned char *p, unsigned long v) { put16(p, v & 0xffff); put16(p + 2, v >> 16); }

static void write_header(unsigned long datalen)
{
	unsigned char h[44];
	memcpy(h, "RIFF", 4); put32(h + 4, datalen + 36); memcpy(h + 8, "WAVEfmt ", 8);
	put32(h + 16, 16); put16(h + 20, 1); put16(h + 22, 2); put32(h + 24, RATE);
	put32(h + 28, RATE * 4); put16(h + 32, 4); put16(h + 34, 16);
	memcpy(h + 36, "data", 4); put32(h + 40, datalen);
	fwrite(h, 1, 44, out);
}

static void render(long frames)
{
	long sum[2 * BLOCK];
	short buf[2 * BLOCK];
	unsigned char b[4 * BLOCK];
	while (frames > 0 && !stop) {
		int n = frames > BLOCK ? BLOCK : frames, i;
		mix(sum, n);
		if (wt) add_track(sum, n);
		limit(sum, buf, n);
		for (i = 0; i < 2 * n; i++) put16(b + 2 * i, (unsigned short)buf[i]);
		if (fwrite(b, 4, n, out) != (size_t)n) { stop = 1; return; }
		frames -= n;
		frames_out += n;
	}
}

static int voices_on(void)
{
	int i, n = 0;
	for (i = 0; i < NVOICE; i++) n += vo[i].on;
	return n;
}

/* ---------------- standard MIDI file ---------------- */
struct trk { unsigned char *p, *end; unsigned long next; int run, done; };

static unsigned long vlq(unsigned char **pp)
{
	unsigned long v = 0;
	unsigned char *p = *pp;
	do v = (v << 7) | (*p & 0x7f); while (*p++ & 0x80);
	*pp = p;
	return v;
}

static unsigned long be32(unsigned char *p) { return ((unsigned long)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }

static int rpn[16][2];

static void control(int c, int n, int v)
{
	switch (n) {
	case 7: ch[c].vol = v; chan_update(c, 0); break;
	case 10: ch[c].pan = v; chan_update(c, 0); break;
	case 11: ch[c].expr = v; chan_update(c, 0); break;
	case 64:
		ch[c].sus = v >= 64;
		if (!ch[c].sus) {
			int i;
			for (i = 0; i < NVOICE; i++)
				if (vo[i].on && vo[i].chan == c && vo[i].sus) { vo[i].sus = 0; vo[i].rel = 1; }
		}
		break;
	case 100: rpn[c][0] = v; break;
	case 101: rpn[c][1] = v; break;
	case 6: if (rpn[c][0] == 0 && rpn[c][1] == 0) ch[c].range = v; break;
	case 120: all_off(c, 1); break;
	case 121: ch[c].vol = 100; ch[c].expr = 127; ch[c].pan = 64; ch[c].bend = 0; ch[c].sus = 0; break;
	case 123: all_off(c, 0); break;
	}
}

static int play_midi(const char *fn)
{
	FILE *f = fopen(fn, "rb");
	static unsigned char buf[1 << 20];
	long len;
	int ntrk, div, i;
	struct trk t[64];
	unsigned char *p;
	unsigned long tick = 0, tempo = 500000;
	double tt = 0, done_frames = 0;
	if (!f) { perror(fn); return 1; }
	len = fread(buf, 1, sizeof buf, f);
	fclose(f);
	if (len < 14 || memcmp(buf, "MThd", 4)) { fprintf(stderr, "%s: not a MIDI file\n", fn); return 1; }
	ntrk = (buf[10] << 8) | buf[11];
	div = (buf[12] << 8) | buf[13];
	if (div & 0x8000) { fprintf(stderr, "SMPTE time not supported\n"); return 1; }
	p = buf + 8 + be32(buf + 4);
	if (ntrk > 64) ntrk = 64;
	for (i = 0; i < ntrk && p + 8 <= buf + len; i++) {
		unsigned long l = be32(p + 4);
		t[i].p = p + 8;
		t[i].end = p + 8 + l;
		if (t[i].end > buf + len) t[i].end = buf + len;
		t[i].run = 0;
		t[i].done = 0;
		t[i].next = vlq(&t[i].p);
		p += 8 + l;
	}
	ntrk = i;
	fprintf(stderr, "%s: %d tracks, %d ticks/quarter\n", fn, ntrk, div);
	reset_chans();
	while (!stop) {
		int k = -1, st, c;
		unsigned long best = ~0UL;
		for (i = 0; i < ntrk; i++)
			if (!t[i].done && t[i].next < best) { best = t[i].next; k = i; }
		if (k < 0) break;
		if (best > tick) {
			long n;
			tt += (double)(best - tick) * tempo / 1e6 / div;
			tick = best;
			n = (long)(tt * RATE - done_frames);
			if (n > 0) { render(n); done_frames += n; }
		}
		p = t[k].p;
		if (p >= t[k].end) { t[k].done = 1; continue; }
		st = *p;
		if (st & 0x80) p++; else st = t[k].run;
		c = st & 15;
		if (st == 0xff) {
			int type = *p++;
			unsigned long l = vlq(&p);
			if (type == 0x51 && l == 3) tempo = (p[0] << 16) | (p[1] << 8) | p[2];
			if (type == 0x2f) t[k].done = 1;
			p += l;
		} else if (st == 0xf0 || st == 0xf7) {
			unsigned long l = vlq(&p);
			p += l;
		} else {
			t[k].run = st;
			switch (st & 0xf0) {
			case 0x80: note_off(c, p[0]); p += 2; break;
			case 0x90: note_on(c, p[0], p[1]); p += 2; break;
			case 0xa0: p += 2; break;
			case 0xb0: control(c, p[0], p[1]); p += 2; break;
			case 0xc0: ch[c].prog = p[0] & 127; p += 1; break;
			case 0xd0: p += 1; break;
			case 0xe0: ch[c].bend = ((p[1] << 7) | p[0]) - 8192; chan_update(c, 1); p += 2; break;
			default: p++; break;
			}
		}
		t[k].p = p;
		if (!t[k].done) {
			if (p >= t[k].end) t[k].done = 1;
			else t[k].next += vlq(&t[k].p);
		}
	}
	/* let the tail ring out, at most 3 s */
	all_off(-1, 0);
	for (i = 0; i < 3 * RATE / BLOCK && voices_on() && !stop; i++) render(BLOCK);
	return 0;
}

int main(int argc, char **argv)
{
	const char *dir = "/opt/mwave/samples", *ofn = 0, *wfn = 0;
	int i, nfile = 0;
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-d") && i + 1 < argc) dir = argv[++i];
		else if (!strcmp(argv[i], "-o") && i + 1 < argc) ofn = argv[++i];
		else if (!strcmp(argv[i], "-v") && i + 1 < argc) mastergain = atof(argv[++i]) / 100.0;
		else if (!strcmp(argv[i], "-w") && i + 1 < argc) wfn = argv[++i];
		else if (!strcmp(argv[i], "-x") && i + 1 < argc && strchr(argv[i + 1], '=')) {
			int pg = atoi(argv[++i]);
			if (pg >= 0 && pg < 128) gm[pg] = strchr(argv[i], '=') + 1;
		}
		else if (!strcmp(argv[i], "-W") && i + 1 < argc) wtgain = atof(argv[++i]) / 100.0;
		else if (argv[i][0] == '-') {
			fprintf(stderr, "usage: %s [-d SAMPLEDIR] [-v VOL%%] [-o OUT.WAV] [-w TRACK.WAV [-W VOL%%]] [-x PROG=SAMPLES,..] FILE.MID...\n", argv[0]);
			return 1;
		} else nfile++;
	}
	if (!nfile && !wfn) {
		fprintf(stderr, "usage: %s [-d SAMPLEDIR] [-v VOL%%] [-o OUT.WAV] FILE.MID...\n", argv[0]);
		return 1;
	}
	relk = (long)(65536.0 * exp(-(double)BLOCK / (0.12 * RATE)));
	fastk = (long)(65536.0 * exp(-(double)BLOCK / (0.01 * RATE)));
	mg = (long)(mastergain * 256);
	wtg = (long)(wtgain * 256);
	load_bank(dir);
	if (!nbank) return 1;
	build_map();
	if (wfn && load_track(wfn)) return 1;
	signal(SIGINT, onsig);
	signal(SIGPIPE, onsig);
	out = ofn ? fopen(ofn, "wb") : stdout;
	if (!out) { perror(ofn); return 1; }
	write_header(ofn ? 0 : 0x7ffffff0UL);
	for (i = 1; i < argc && !stop; i++) {
		if (argv[i][0] == '-') { i++; continue; }
		play_midi(argv[i]);
	}
	while (wt && wtpos < wtlen && !stop) render(BLOCK);	/* rest of the WAV track */
	if (ofn) {
		fseek(out, 0, SEEK_SET);
		write_header(frames_out * 4);
		fclose(out);
	} else
		fflush(out);
	fprintf(stderr, "%.1f s rendered, limiter active in %d of %ld blocks\n", frames_out / (double)RATE, limited, frames_out / BLOCK);
	return 0;
}
