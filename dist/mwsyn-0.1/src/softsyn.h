/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/* softsyn.h - host-side wavetable synth with the same interface as syneng.h,
 * for mwtrk-oss: IBM's instrument samples are mixed on the CPU and written to
 * OSS /dev/dsp (any OSS device: mwdsp on the 755, or a real sound card).
 *
 * Mixer from mwwt: 16-bit samples at their native 22050 Hz, linear
 * interpolation, release envelope, held decay for plucked/struck programs,
 * delayed vibrato for sustained ones, equal-power pan, pitch bend (RPN 0).
 * Only the samples a song uses are loaded (the whole library is 7 MB).
 */
#include "mwcommon.h"
#include <sys/ioctl.h>
#include <sys/soundcard.h>

#define SYN_MAXV 32
#define RATE 22050
#define BLOCK 64

static int syn_nodsp;			/* render, but don't open /dev/dsp */
static int dspfd = -1;
static const char *dsp_dev = "/dev/dsp";

/* ---------------- samples ---------------- */
struct smp { short *d; long len, ls, le; int root, fine, src, pg; };	/* loop [ls, le) if le > ls + 1 */
#define MAXBANK 256
static struct smp bank[MAXBANK];
static int nbank;
static unsigned long ndata, size = 4UL << 20;	/* words loaded, limit (words) -- for the status line */
static short zbank[129][128];
static int syn_missing;

static int load16(int src, int pg)
{
	char fn[512];
	FILE *f;
	static unsigned char w[1 << 19];
	unsigned char *p, *c, *d = 0;
	long n, len = 0, ls = 0, le = 0, i;
	struct smp s;
	sprintf(fn, "%s/%s.WAV", sdir, idx[src].name);
	if (!(f = fopen(fn, "rb"))) { sprintf(fn, "%s/%s.wav", sdir, idx[src].name); f = fopen(fn, "rb"); }
	if (!f) return -1;
	n = fread(w, 1, sizeof w, f); fclose(f);
	if (n < 12 || memcmp(w, "RIFF", 4)) return -1;
	for (p = w + 12; p + 8 <= w + n; p = c + le32(p + 4) + (le32(p + 4) & 1)) {
		unsigned long cl = le32(p + 4);
		c = p + 8;
		if (c + cl > w + n) cl = w + n - c;
		if (!memcmp(p, "cue ", 4) && cl >= 4) {
			unsigned long k = le32(c), j;
			for (j = 0; j < k && 4 + 24 * j + 24 <= cl; j++) {
				unsigned char *q = c + 4 + 24 * j;
				if (j == 1) ls = le32(q + 20);
				if (j == 2) le = le32(q + 20) + 1;	/* the end cue is the loop's last sample (inclusive) */
			}
		} else if (!memcmp(p, "data", 4)) { d = c; len = cl / 2; }
	}
	if (!d || len < 2 || nbank >= MAXBANK || ndata + len > size) return -1;
	if (le > len) le = len;
	if (le <= ls + 1) ls = le = 0;
	memset(&s, 0, sizeof s);
	if (!(s.d = malloc((len + 2) * sizeof(short)))) return -1;
	for (i = 0; i < len; i++) s.d[i] = (short)(d[2 * i] | d[2 * i + 1] << 8);
	s.d[len] = s.d[len + 1] = le ? s.d[ls] : 0;	/* interpolation guard */
	if (le) s.d[le] = s.d[ls];
	s.len = len; s.ls = ls; s.le = le;
	s.root = idx[src].root; s.fine = idx[src].fine; s.src = src; s.pg = pg;
	ndata += len;
	bank[nbank] = s;
	return nbank++;
}

static void syn_load_needed(void)
{
	int pg, k, i;
	for (i = 0; i < nbank; i++) free(bank[i].d);
	nbank = 0; ndata = 0; syn_missing = 0;
	for (pg = 0; pg < 129; pg++) for (k = 0; k < 128; k++) zbank[pg][k] = -1;
	for (pg = 0; pg < 129; pg++)
		for (k = 0; k < 128; k++) {
			int src;
			if (!syn_need[pg][k] || (src = zone_pick(pg, k)) < 0) continue;
			for (i = 0; i < nbank; i++) if (bank[i].src == src) break;
			if (i == nbank && (i = load16(src, pg)) < 0) { syn_missing += syn_need[pg][k]; continue; }
			zbank[pg][k] = (short)i;
		}
}

static struct smp *pick(int pg, int k)
{
	int i, best = -1, bd = 9999;
	if (zbank[pg][k] >= 0) return &bank[zbank[pg][k]];
	if (pg == 128) return 0;
	for (i = 0; i < nbank; i++) {
		int d;
		if (bank[i].pg != pg) continue;
		d = k < bank[i].root ? bank[i].root - k : k - bank[i].root;
		if (d < bd) { bd = d; best = i; }
	}
	return best < 0 ? 0 : &bank[best];
}

static const char *syn_prog_sample(int pg)
{
	int i;
	for (i = 0; i < nbank; i++) if (bank[i].pg == pg) return idx[bank[i].src].name;
	return 0;
}

/* ---------------- voices ---------------- */
static int nv = 24;
struct voice {
	int on, chan, key, vel, sus, drum, rel, looped, vdepth;
	struct smp *s;
	long pos;
	unsigned frac;
	long inc, baseinc, age, vt;
	int gl, gr;
	long env, senv, dk;
};
static struct voice vo[SYN_MAXV];
static long agec;
static unsigned short errident;		/* (DSP engine only) */
static unsigned long notes_played;
static int chvol[16], chexpr[16], chsus[16], chprog[16], chpan[16], chbend[16], chrange[16], rpn[16][2];
static long relk, fastk;

static void syn_flush(void) { }

static double hold_tau(int prog)
{
	if (prog <= 7) return 2.5;
	if (prog <= 15) return 1.5;
	if (prog >= 24 && prog <= 28) return 2.0;
	if (prog == 31) return 1.5;
	if (prog >= 32 && prog <= 39) return 1.5;
	if (prog == 45 || prog == 46 || prog == 47) return 1.2;
	if (prog >= 104 && prog <= 108) return 1.5;
	if (prog == 112 || prog == 114) return 1.5;
	return 0;
}

static int vib_depth(int prog)
{
	if (prog >= 72 && prog <= 79) return 16;
	if (prog >= 40 && prog <= 44) return 12;
	if (prog == 48 || prog == 49 || prog == 110) return 8;
	if (prog >= 52 && prog <= 54) return 10;
	if (prog >= 56 && prog <= 71) return 8;
	if (prog >= 80 && prog <= 87) return 6;
	return 0;
}

static void set_pitch(struct voice *v)
{
	double semis = v->key - (v->s->root + v->s->fine / 100.0);
	if (!v->drum) semis += chbend[v->chan] / 8192.0 * chrange[v->chan];
	v->baseinc = v->inc = (long)(65536.0 * pow(2.0, semis / 12.0) + 0.5);
}

static void set_gain(struct voice *v)
{
	int c = v->chan;
	double g = (v->vel / 127.0) * (v->vel / 127.0) * (chvol[c] / 127.0) * (chexpr[c] / 127.0) * chgain[c] / 100.0;
	double a = ((v->drum ? 64 : chpan[c]) / 127.0) * M_PI / 2;
	v->gl = (int)(4096 * g * cos(a) * 1.41);
	v->gr = (int)(4096 * g * sin(a) * 1.41);
}

static void syn_note_off(int c, int k)
{
	int i;
	if (c != 9) k += transpose;
	for (i = 0; i < nv; i++) {
		struct voice *v = &vo[i];
		if (v->on && !v->rel && v->chan == c && v->key == k) {
			if (v->drum) continue;
			if (chsus[c]) v->sus = 1;
			else v->rel = 1;
		}
	}
}

static void syn_note_on(int c, int k, int vel)
{
	struct voice *v = 0;
	struct smp *s;
	int i, drum = c == 9;
	long oldest = 0x7fffffff;
	if (!vel) { syn_note_off(c, k); return; }
	if (chmute[c]) return;
	if (!drum) k += transpose;
	if (k < 0 || k > 127 || !(s = pick(drum ? 128 : chprog[c], k))) return;
	for (i = 0; i < nv; i++)	/* re-hit: cut the old one fast */
		if (vo[i].on && vo[i].chan == c && vo[i].key == k && (drum || vo[i].rel)) vo[i].rel = 2;
	for (i = 0; i < nv; i++) if (!vo[i].on) { v = &vo[i]; break; }
	if (!v) {
		for (i = 0; i < nv; i++) if (vo[i].rel && vo[i].age < oldest) { oldest = vo[i].age; v = &vo[i]; }
		if (!v) for (i = 0; i < nv; i++) if (vo[i].age < oldest) { oldest = vo[i].age; v = &vo[i]; }
	}
	memset(v, 0, sizeof *v);
	v->s = s; v->chan = c; v->key = k; v->vel = vel; v->on = 1; v->drum = drum;
	v->age = agec++;
	v->env = 65536; v->senv = 65536; v->dk = 65536;
	if (!drum) {
		double tau = hold_tau(chprog[c]);
		if (tau > 0) {
			tau *= pow(2.0, (60 - k) / 24.0);
			v->dk = (long)(65536.0 * exp(-(double)BLOCK / (tau * RATE)));
		}
		v->vdepth = vib_depth(chprog[c]);
	}
	set_pitch(v);
	set_gain(v);
	notes_played++;
}

static void syn_relevel(int c)
{
	int i;
	for (i = 0; i < nv; i++) if (vo[i].on && vo[i].chan == c) set_gain(&vo[i]);
}

static void syn_release_chan(int c)
{
	int i;
	for (i = 0; i < nv; i++) if (vo[i].on && (c < 0 || vo[i].chan == c) && !vo[i].rel) vo[i].rel = 1;
}

static void syn_all_off(void)
{
	int i;
	for (i = 0; i < SYN_MAXV; i++) vo[i].on = 0;
}

static void syn_reset_chans(void)
{
	int i;
	for (i = 0; i < 16; i++) {
		chvol[i] = 100; chexpr[i] = 127; chsus[i] = 0; chprog[i] = 0; chpan[i] = 64;
		chbend[i] = 0; chrange[i] = 2; rpn[i][0] = rpn[i][1] = 127;
	}
}

static void syn_control(int c, int n, int v)
{
	int i;
	switch (n) {
	case 7: chvol[c] = v; syn_relevel(c); break;
	case 10: chpan[c] = v; syn_relevel(c); break;
	case 11: chexpr[c] = v; syn_relevel(c); break;
	case 64:
		chsus[c] = v >= 64;
		if (!chsus[c])
			for (i = 0; i < nv; i++) if (vo[i].on && vo[i].chan == c && vo[i].sus) { vo[i].sus = 0; vo[i].rel = 1; }
		break;
	case 101: rpn[c][0] = v; break;
	case 100: rpn[c][1] = v; break;
	case 6: if (rpn[c][0] == 0 && rpn[c][1] == 0) chrange[c] = v; break;
	case 120: for (i = 0; i < nv; i++) if (vo[i].on && vo[i].chan == c) vo[i].rel = 2; break;
	case 123: syn_release_chan(c); break;
	case 121: chexpr[c] = 127; chsus[c] = 0; chbend[c] = 0; break;
	}
}

static void syn_event(const struct mev *e)
{
	int c = e->st & 15, i;
	switch (e->st & 0xf0) {
	case 0x80: syn_note_off(c, e->a); break;
	case 0x90: syn_note_on(c, e->a, e->b); break;
	case 0xb0: syn_control(c, e->a, e->b); break;
	case 0xc0: chprog[c] = e->a & 127; break;
	case 0xe0:
		chbend[c] = (e->a | e->b << 7) - 8192;
		for (i = 0; i < nv; i++) if (vo[i].on && vo[i].chan == c && !vo[i].drum) set_pitch(&vo[i]);
		break;
	}
}

static void syn_plan_song(const struct song *sg) { song_needs(sg); syn_all_off(); syn_load_needed(); }

/* Limiter (mwwt's): rather than clip, pull the gain down to fit the block's
 * peak at once, then let it recover over ~0.4 s. */
static long lg = 65536;
static unsigned long limited;

static void syn_limit(long *buf, short *out, int n)
{
	long peak = 0, target, g, step;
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
	if (target < lg) lg = target;
	g = lg; step = (target - lg) / n;
	for (i = 0; i < n; i++, g += step) {
		long l = (buf[2 * i] >> 4) * (g >> 4) >> 8, r = (buf[2 * i + 1] >> 4) * (g >> 4) >> 8;
		out[2 * i] = (short)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
		out[2 * i + 1] = (short)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
	}
	lg = target;
}

/* mix n <= BLOCK frames, interleaved stereo 16-bit */
static void syn_mix(short *out, int n)
{
	static long acc[2 * BLOCK];
	int i, j;
	long mg = (long)(0.45 * 256 * gain / 32767);
	memset(acc, 0, sizeof acc);
	for (j = 0; j < nv; j++) {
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
		if (v->vdepth) {	/* 5.5 Hz, fading in 0.25..0.65 s after note-on */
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
	for (i = 0; i < 2 * n; i++) acc[i] = (acc[i] * mg) >> 16;
	syn_limit(acc, out, n);
}

/* ---------------- /dev/dsp ---------------- */
static int dsp_open(void)
{
	int v;
	if (syn_nodsp) return 0;
	if ((dspfd = open(dsp_dev, O_WRONLY)) < 0) { sprintf(syn_err, "can't open %s", dsp_dev); return -1; }
	v = AFMT_S16_LE; ioctl(dspfd, SNDCTL_DSP_SETFMT, &v);
	v = 2; ioctl(dspfd, SNDCTL_DSP_CHANNELS, &v);
	v = RATE; ioctl(dspfd, SNDCTL_DSP_SPEED, &v);
	return 0;
}

/* seconds of audio queued in the device */
static double dsp_queued(void)
{
	int d = 0;
	if (dspfd < 0) return 0;
	if (ioctl(dspfd, SNDCTL_DSP_GETODELAY, &d) < 0) {
		audio_buf_info bi;
		if (ioctl(dspfd, SNDCTL_DSP_GETOSPACE, &bi) < 0) return 0;
		d = bi.fragstotal * bi.fragsize - bi.bytes;
	}
	return d / (4.0 * RATE);
}

static int dsp_space(void)	/* bytes writable without blocking */
{
	audio_buf_info bi;
	if (dspfd < 0) return 1 << 20;
	if (ioctl(dspfd, SNDCTL_DSP_GETOSPACE, &bi) < 0) return 4 * BLOCK;
	return bi.bytes;
}

static void dsp_write(const short *b, int frames)
{
	if (dspfd >= 0 && write(dspfd, b, frames * 4) < 0) { }
}

static void dsp_drop(void) { if (dspfd >= 0) ioctl(dspfd, SNDCTL_DSP_RESET, 0); }

static int syn_init(const char *symf, const char *dir)
{
	(void)symf;
	if (nv < 1) nv = 1;
	if (nv > SYN_MAXV) nv = SYN_MAXV;
	syn_reset_chans();
	relk = (long)(65536.0 * exp(-(double)BLOCK / (0.12 * RATE)));
	fastk = (long)(65536.0 * exp(-(double)BLOCK / (0.01 * RATE)));
	index_dir(dir);
	if (!nidx) { sprintf(syn_err, "no samples in %s", dir); return -1; }
	return dsp_open();
}
