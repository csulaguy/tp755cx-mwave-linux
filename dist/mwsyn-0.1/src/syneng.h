/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/* syneng.h - host side of IBM's DSP wavetable synth (SYN22K), shared by
 * mwsyn (command-line player) and mwtrk (tracker UI). Include once.
 *
 * The DSP does the synthesis; the host loads samples into a DMA buffer
 * (mwdma module) and writes voice control blocks (VCBs).
 *
 * Samples: SYN22K plays SIGNED 8-BIT samples, two per 16-bit word (low byte
 * first), at 22050 Hz for pitch 0 -- measured on the DSP (mwfmt). IBM's
 * 22050 Hz 16-bit WAVs are peak-normalized to 8 bits; the gain is taken back
 * in the level word. The DSP fetches at most 12 words a tick, so a source
 * can't be pitched up more than ~7 semitones: higher notes use decimated
 * copies.
 *
 * Level (+1) is logarithmic: output doubles every 0x1000 (6 dB), 0x7fff max.
 * Word +4 is pan: 0x4000 centre, 0x2000 ~right, 0x6000 ~left (0 inverts L!).
 *
 * VCB (0x28 words), word offsets: +0 next VCB (byte addr), +1 level
 * (0..0x7fff, log), +2 envelope rate (0 hold; key up = +3), +3 release rate
 * (0x100), +4 pan, +5 pitch (0x1000/octave, 0 = source rate), +8/+9 PFT phys
 * address, +0xA entries before the loop, +0xB/+0xC loop PFT address,
 * +0xD loop entries, +0xE command (0x1C on, 0 hard stop), +0xF DMA buffer
 * word address | 0x8000. GLOBAL+0 = first VCB, GLOBAL+0xA bytes = "VCBs
 * changed" flag.
 */
#include "mwcommon.h"
#include <sys/stat.h>
#include <sys/io.h>
#include <sys/mman.h>
#include "mwhw.h"

#define SYN_BASE 0x4e30
#define SYN_MAXV 16
#define VCBW 0x28

static int syn_nodsp;			/* UI testing without hardware */

static int nsym;
static char symname[4096][48];
static unsigned long symval[4096];

static unsigned long sym(const char *n)
{
	int i;
	for (i = 0; i < nsym; i++)
		if (!strcmp(symname[i], n)) return symval[i];
	return 0;
}

static int load_syms(const char *fn)
{
	FILE *f = fopen(fn, "r");
	char n[128];
	unsigned long v;
	if (!f) return -1;
	while (nsym < 4096 && fscanf(f, "%127s %lx", n, &v) == 2) {
		strncpy(symname[nsym], n, 47);
		symval[nsym++] = v;
	}
	fclose(f);
	return 0;
}

static void dwr(unsigned long b, unsigned short v) { if (!syn_nodsp) mw_dwrite(SYN_BASE, b / 2, &v, 1); }
static unsigned short drd(unsigned long b) { unsigned short v = 0; if (!syn_nodsp) mw_dread(SYN_BASE, b / 2, &v, 1); return v; }
static void dwrn(unsigned long b, unsigned short *v, int n) { if (!syn_nodsp) mw_dwrite(SYN_BASE, b / 2, v, n); }


/* ---------------- DMA buffer and samples ---------------- */
static unsigned long phys, size;	/* phys: first block (PFT page) */
static short *buf;			/* all blocks, mapped back to back */
#define MAXBLK 1024
static unsigned long blkphys[MAXBLK], blklen[MAXBLK];
static int nblk;

static unsigned long phys_at(unsigned long off)	/* byte offset in buf -> physical address */
{
	int i;
	for (i = 0; i < nblk; i++) {
		if (off < blklen[i]) return blkphys[i] + off;
		off -= blklen[i];
	}
	return 0;
}
static int pft_pages = 1;		/* PFT pool size in 4 KB pages (a full GM bank needs ~3) */
#define PFTW (2048UL * pft_pages)
static unsigned long npft, ndata = 2048;	/* words: npft = PFT pool fill (3 words an entry), data after the pool */

/* Loaded samples. shift = octaves pre-raised: SYN22K can only pitch a
   source up ~7 semitones, so high notes play from decimated copies. */
struct smp { unsigned long pft; int nent, loopent, loopn, root, fine, src, shift, pg, oneshot, gadj; long words, attack; };	/* gadj: level correction for the 8-bit normalization */
#define MAXBANK 512
static struct smp bank[MAXBANK];
static int nbank;


static int pft_add(long from, long to)	/* data words [from,to) relative to the sample start */
{
	int n = 0;
	while (from < to) {
		unsigned long a = phys_at(2 * (ndata + from));
		long w = (4096 - (a & 4095)) / 2;
		if (w > to - from) w = to - from;
		buf[npft] = (short)(a & 0xffff); buf[npft + 1] = (short)(a >> 16); buf[npft + 2] = (short)w;
		npft += 3; n++; from += w;
	}
	return n;
}

/* one [1 2 1]/4 halving pass over n samples, in place; returns the new length */
static long halve(long *y, long n)
{
	long i, m = n / 2;
	for (i = 0; i < m; i++) {
		long j = 2 * i, l = j > 0 ? y[j - 1] : y[j], r = j + 1 < n ? y[j + 1] : y[j];
		y[i] = (l + 2 * y[j] + r) / 4;
	}
	return m;
}

static long gcdl(long a, long b) { while (b) { long t = a % b; a = b; b = t; } return a; }

/* Load idx[src] into the DMA buffer as 8-bit pairs at 22050 Hz, raised `shift`
   octaves (2^shift fewer samples). Loops stay exactly in tune: a short loop
   of L source samples is repeated K times so that the decimated loop is a
   whole, even number of samples (a word holds two). Returns bank index or -1. */
/* converted samples are cached on disk: converting all of a GM bank takes
   ~36 s on a P75, reading it back about 1 s */
#ifndef SYN_CDIR
#define SYN_CDIR "/var/cache/mwsyn"
#endif
#define SMAGIC 0x31534d57L	/* "WMS1" */
static int syn_nocache;
static int load_wav(int src, int shift, int pg)
{
	char fn[512];
	FILE *f;
	static unsigned char w[1 << 19];
	unsigned char *p, *c, *d = 0;
	long nent_max, n, len = 0, ls = 0, le = 0, i, Dd = 1L << shift, D = 2L << shift, ny, S, olen, Lo = 0, nsamp, peak = 1;
	long *y;
	int looped;
	double scale;
	struct smp s;
	unsigned short *o;
	memset(&s, 0, sizeof s);
	s.root = idx[src].root; s.fine = idx[src].fine;
	sprintf(fn, "%s/%s.%d", SYN_CDIR, idx[src].name, shift);
	if (!syn_nocache && (f = fopen(fn, "rb"))) {
		long h[5];
		if (fread(h, sizeof h, 1, f) == 1 && h[0] == SMAGIC) {
			olen = h[1]; S = h[2]; looped = (int)h[3]; s.gadj = (int)h[4];
			nent_max = olen / 2048 + 4;
			if (npft % 2048 + 3 * nent_max > 2048) npft = (npft / 2048 + 1) * 2048;
			if (ndata + olen + 16 > size / 2 || npft + 3 * nent_max > PFTW || nbank >= MAXBANK) { fclose(f); return -1; }
			o = (unsigned short *)(buf + ndata);
			if (fread(o, 2, olen, f) == (size_t)olen) { fclose(f); goto have; }
		}
		fclose(f);
	}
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
	if (!d || len < 2) return -1;
	if (le > len) le = len;
	looped = le > ls + 1;
	/* in output samples (after decimation by Dd); S = loop start, even */
	if (looped) {
		long L = le - ls, K;
		if (L >= 2000 * D) K = 1;			/* long loop: rounding costs < 1 cent */
		else K = D / gcdl(L, D);			/* L*K divisible by 2*Dd: whole words */
		Lo = L * K / D;					/* loop length in words */
		if (Lo < 1) Lo = 1;
		if (Lo < 256) { long r = (256 + Lo - 1) / Lo; Lo *= r; }	/* SYN22K wants >= 256 words */
		S = (ls + 2 * Dd + Dd - 1) / Dd;		/* first sample whose filter taps are all in the loop */
		S = (S + 1) & ~1L;
		nsamp = S + 2 * Lo;
	} else {
		S = ((len + Dd - 1) / Dd + 1) & ~1L;
		nsamp = S + 512;				/* one-shot: then 256 words of silence, looped */
	}
	olen = nsamp / 2;
	ny = (nsamp + 2) * Dd;
	if (ny < len) ny = len;
	/* a sample's PFT run must not cross a page (the pool's pages may be apart) */
	nent_max = olen / 2048 + 4;
	if (npft % 2048 + 3 * nent_max > 2048) npft = (npft / 2048 + 1) * 2048;
	if (ndata + olen + 16 > size / 2 || npft + 3 * nent_max > PFTW || nbank >= MAXBANK) return -1;
	if (!(y = malloc((ny + 8) * sizeof *y))) return -1;
	for (i = 0; i < ny; i++) {
		long j = i;
		if (looped) { if (j >= le) j = ls + (j - ls) % (le - ls); }
		else if (j >= len) { y[i] = 0; continue; }
		y[i] = (short)(d[2 * j] | d[2 * j + 1] << 8);
	}
	{ long m = ny, k; for (k = 0; k < shift; k++) m = halve(y, m); }
	if (!looped) for (i = S; i < nsamp; i++) y[i] = 0;
	for (i = 0; i < nsamp; i++) { long a = y[i] < 0 ? -y[i] : y[i]; if (a > peak) peak = a; }
	scale = 127.0 / peak;
	if (scale > 64) scale = 64;
	o = (unsigned short *)(buf + ndata);
	for (i = 0; i < olen; i++) {
		long a = (long)floor(y[2 * i] * scale + 0.5), b = (long)floor(y[2 * i + 1] * scale + 0.5);
		if (a > 127) a = 127; if (a < -128) a = -128;
		if (b > 127) b = 127; if (b < -128) b = -128;
		o[i] = (unsigned short)((a & 0xff) | (b & 0xff) << 8);
	}
	free(y);
	s.gadj = (int)floor(4096 * log(32767.0 / 127 * scale) / log(2.0) + 0.5);	/* level units to undo the boost */
	if (!syn_nocache) {
		static int mk;
		char tmp[520];
		long h[5];
		if (!mk++) mkdir(SYN_CDIR, 0755);
		sprintf(fn, "%s/%s.%d", SYN_CDIR, idx[src].name, shift);
		sprintf(tmp, "%s.new", fn);
		h[0] = SMAGIC; h[1] = olen; h[2] = S; h[3] = looped; h[4] = s.gadj;
		if ((f = fopen(tmp, "wb"))) {
			int ok = fwrite(h, sizeof h, 1, f) == 1 && fwrite(o, 2, olen, f) == (size_t)olen;
			if (fclose(f) || !ok || rename(tmp, fn)) unlink(tmp);
		}
	}
have:
	s.pft = phys_at(2 * npft);
	s.loopent = pft_add(0, S / 2);
	s.loopn = pft_add(S / 2, olen);
	s.nent = s.loopent + s.loopn;
	s.src = src; s.shift = shift; s.pg = pg;
	s.root += 12 * shift;
	s.words = (olen + 1) & ~1L;
	s.oneshot = !looped;
	s.attack = S / 2;
	ndata += s.words;
	bank[nbank] = s;
	return nbank++;
}

static int shift_for(int src, int k)
{
	int up = k - idx[src].root, sh = 0;
	while (up - 12 * sh > 7 && sh < 3) sh++;
	return sh;
}

static short zbank[129][128];		/* -> bank index, -1 unloaded */
static int syn_missing;			/* notes whose sample didn't fit */

/* Load the samples syn_need asks for, most-used first, into the DMA buffer.
   Voices must be stopped (syn_all_off) first. */
static void (*syn_progress)(int done, int total);	/* optional, called per sample */
static void syn_load_needed(void)
{
	static struct { int src, shift, pg; long w; } want[2048];
	int nw = 0, pg, k, i, j;
	nbank = 0; npft = 0; ndata = PFTW; syn_missing = 0;
	for (pg = 0; pg < 129; pg++) for (k = 0; k < 128; k++) zbank[pg][k] = -1;
	for (pg = 0; pg < 129; pg++)
		for (k = 0; k < 128; k++) {
			int src, sh;
			if (!syn_need[pg][k] || (src = zone_pick(pg, k)) < 0) continue;
			sh = shift_for(src, k);
			for (i = 0; i < nw; i++) if (want[i].src == src && want[i].shift == sh) break;
			if (i == nw) { if (nw == 2048) continue; want[nw].src = src; want[nw].shift = sh; want[nw].pg = pg; want[nw].w = 0; nw++; }
			want[i].w += syn_need[pg][k];
		}
	for (i = 0; i < nw; i++)	/* sort by use, descending */
		for (j = i + 1; j < nw; j++)
			if (want[j].w > want[i].w) { long t; int u;
				u = want[i].src; want[i].src = want[j].src; want[j].src = u;
				u = want[i].shift; want[i].shift = want[j].shift; want[j].shift = u;
				u = want[i].pg; want[i].pg = want[j].pg; want[j].pg = u;
				t = want[i].w; want[i].w = want[j].w; want[j].w = t; }
	for (i = 0; i < nw; i++) {
		if (load_wav(want[i].src, want[i].shift, want[i].pg) < 0) syn_missing += want[i].w;
		if (syn_progress) syn_progress(i + 1, nw);
	}
	for (pg = 0; pg < 129; pg++)
		for (k = 0; k < 128; k++) {
			int src, sh;
			if (!syn_need[pg][k] || (src = zone_pick(pg, k)) < 0) continue;
			sh = shift_for(src, k);
			for (i = 0; i < nbank; i++) if (bank[i].src == src && bank[i].shift == sh) { zbank[pg][k] = (short)i; break; }
		}
}

/* sample for a note: the planned one, else the nearest loaded sample of
   the same program that can reach the key, else piano */
static struct smp *pick(int pg, int k)
{
	/* the planned sample, else the closest loaded one that can reach k:
	   SYN22K pitches down 3 octaves but up only 7 semitones */
	int i, best = -1, bd = 99999, pass;
	if (zbank[pg][k] >= 0) return &bank[zbank[pg][k]];
	if (pg == 128) return 0;
	for (pass = 0; pass < 2 && best < 0; pass++)
		for (i = 0; i < nbank; i++) {
			int d;
			if (bank[i].pg == 128 || (pass == 0 && bank[i].pg != pg)) continue;
			d = bank[i].root - k;			/* semitones to pitch down (negative: up) */
			if (d < -7) d = 1000 - d;		/* can't reach: last resort, least short */
			else if (d > 36) d = 500 + d;		/* below the 3-octave floor */
			else if (d < 0) d = -d;			/* a little up is fine */
			if (d < bd) { bd = d; best = i; }
		}
	return best < 0 ? 0 : &bank[best];
}

/* name of the sample family a program plays with (for display) */
static const char *syn_prog_sample(int pg)
{
	int i;
	for (i = 0; i < nbank; i++) if (bank[i].pg == pg) return idx[bank[i].src].name;
	return 0;
}

/* ---------------- voices ---------------- */
static int nv = 16;
static unsigned long vcb0, dbuf, global;
struct voice { int on, chan, key, vel, sus; unsigned long age; double until; struct smp *s; };	/* until: when it falls silent (on: never) */
static struct voice vo[SYN_MAXV];
static unsigned long agec;
static unsigned short errident;		/* first nonzero DSP error seen */
static double laststart;
static int chvol[16], chexpr[16], chsus[16], chprog[16], chpan[16];
static unsigned long notes_played;

/* GLOBAL+0xA: "VCBs changed". The DSP doesn't clear it while voices run,
   so don't wait on it (on 2.2 every usleep is a 10 ms tick). */
static int pending;
static void kick(void) { pending = 1; }
static void syn_flush(void)
{
	if (pending) dwr(global + 0xa, 1);
	pending = 0;
}

/* Level word for a note. SYN22K's level is logarithmic (0x1000 = 6 dB) and
   0x7fff is full scale for a full-scale 8-bit sample; volume, expression and
   velocity follow GM's square law (40 log10(x/127) dB). gadj removes the
   sample's normalization boost. */
static long voice_level(int c, int vel, const struct smp *s)
{
	double amp = (double)vel * chvol[c] * chexpr[c] / (127.0 * 127 * 127);
	long l;
	amp = amp * amp * chgain[c] / 100.0 * gain / 32767.0;
	if (amp <= 0) return 0;
	l = (long)(0x7fff + 4096 * log(amp) / log(2.0) - (s ? s->gadj : 0) + 0.5);
	return l < 0 ? 0 : l > 0x7fff ? 0x7fff : l;
}

static unsigned short pan_word(int c) { return (unsigned short)(0x6000 - chpan[c] * 0x4000L / 127); }

/* key up, as IBM's driver does it: envelope field +2 := release rate (+3,
   0x100); the voice keeps running and fades. Command 0 is a hard stop. */
static void voice_release(int i)
{
	dwr(vcb0 + 2 * VCBW * i + 4, 0x100);
	vo[i].on = 0;
	vo[i].until = now() + 1.0;	/* the release envelope takes about a second */
}

static void voice_off(int i)
{
	dwr(vcb0 + 2 * VCBW * i + 0x1c, 0);
	vo[i].on = 0;
	vo[i].until = 0;
}

static void syn_note_off(int c, int k)
{
	int i;
	if (c != 9) k += transpose;
	for (i = 0; i < nv; i++)
		if (vo[i].on && vo[i].chan == c && vo[i].key == k) {
			if (chsus[c]) vo[i].sus = 1;
			else voice_release(i);
		}
}

static void syn_note_on(int c, int k, int vel)
{
	int i, v = -1;
	unsigned long oldest = ~0UL;
	unsigned short b[15];
	struct smp *s;
	long pc;
	if (vel == 0) { syn_note_off(c, k); return; }
	if (chmute[c]) return;
	if (c != 9) k += transpose;
	if (k < 0 || k > 127 || !(s = pick(c == 9 ? 128 : chprog[c], k))) return;
	{	/* voice: same note again (and drums re-hit) > silent > fading out soonest > oldest held */
		double tn = now(), best = 1e30;
		for (i = 0; i < nv; i++)
			if (vo[i].chan == c && vo[i].key == k && (vo[i].on || (c == 9 && vo[i].until > tn))) { v = i; break; }
		if (v < 0) for (i = 0; i < nv; i++) if (!vo[i].on && vo[i].until <= tn && vo[i].age < oldest) { oldest = vo[i].age; v = i; }
		if (v < 0) for (i = 0; i < nv; i++) if (!vo[i].on && vo[i].until < best) { best = vo[i].until; v = i; }
		oldest = ~0UL;
		if (v < 0) for (i = 0; i < nv; i++) if (vo[i].age < oldest) { oldest = vo[i].age; v = i; }
	}
	pc = ((long)(k - s->root) * 100 - s->fine) * 4096 / 1200;
	if (pc > 0x0955) pc = 0x0955;	/* SYN22K's fetch limit: 12 words a tick = +7 semitones */
	if (pc < -0x3000) pc = -0x3000;
	memset(b, 0, sizeof b);
	b[0] = (unsigned short)voice_level(c, vel, s);
	b[2] = 0x100;
	b[3] = pan_word(c);
	b[4] = (unsigned short)pc;
	b[7] = (unsigned short)(s->pft & 0xffff); b[8] = (unsigned short)(s->pft >> 16);
	b[9] = (unsigned short)s->nent;
	b[10] = (unsigned short)((s->pft + 6 * s->loopent) & 0xffff); b[11] = (unsigned short)((s->pft + 6 * s->loopent) >> 16);
	b[12] = (unsigned short)s->loopn;
	b[13] = 0x1c;
	b[14] = (unsigned short)(((dbuf / 2) + 0x40 * v) | 0x8000);
	/* A starting voice queues several DMA requests (PFT entry, buffer fill);
	   two starts in one DSP frame overrun the frame's DMA (ERRIDENT 0100).
	   Space starts >= 3 ms apart (busy-wait: usleep is 10 ms on 2.2). */
	while (now() - laststart < 0.003) ;
	dwrn(vcb0 + 2 * VCBW * v + 2, b, 15);
	dwr(global + 0xa, 1);
	laststart = now();
	vo[v].chan = c; vo[v].key = k; vo[v].vel = vel; vo[v].sus = 0; vo[v].age = ++agec; vo[v].s = s;
	if (c == 9 || s->oneshot) {	/* one-shots ring out by themselves; key-up doesn't matter */
		double rate = 11025.0, f = pc / 4096.0;
		while (f >= 1) { rate *= 2; f -= 1; }
		while (f < 0) { rate /= 2; f += 1; }
		rate *= 1 + f * (0.6931 + f * (0.2402 + f * 0.0555));	/* 2^f */
		vo[v].on = 0;
		vo[v].until = now() + s->attack / rate;
	} else { vo[v].on = 1; vo[v].until = 1e30; }
	notes_played++;
	if (!errident) errident = drd(0x158);
}

/* mixer change: rewrite the level of the channel's sounding voices */
static void syn_relevel(int c)
{
	int i;
	for (i = 0; i < nv; i++)
		if (vo[i].on && vo[i].chan == c) {
			dwr(vcb0 + 2 * VCBW * i + 2, (unsigned short)voice_level(c, vo[i].vel, vo[i].s));
			dwr(vcb0 + 2 * VCBW * i + 8, pan_word(c));
		}
}

static void syn_all_off(void)
{
	int i;
	for (i = 0; i < nv; i++) voice_off(i);
	kick();
	syn_flush();
}

static void syn_release_chan(int c)
{
	int i;
	for (i = 0; i < nv; i++) if (vo[i].on && (c < 0 || vo[i].chan == c)) voice_release(i);
}

static void syn_reset_chans(void)
{
	int i;
	for (i = 0; i < 16; i++) { chvol[i] = 100; chexpr[i] = 127; chsus[i] = 0; chprog[i] = 0; chpan[i] = 64; }
}

static void syn_control(int c, int n, int v)
{
	int i;
	switch (n) {
	case 7: chvol[c] = v; syn_relevel(c); break;
	case 11: chexpr[c] = v; syn_relevel(c); break;
	case 10: chpan[c] = v; syn_relevel(c); break;
	case 64:
		chsus[c] = v >= 64;
		if (!chsus[c])
			for (i = 0; i < nv; i++)
				if (vo[i].on && vo[i].chan == c && vo[i].sus) voice_release(i);
		break;
	case 120: case 123: syn_release_chan(c); break;
	case 121: chexpr[c] = 127; chsus[c] = 0; break;
	}
}

/* Set up the host side once the DSP image is running (mwmidi/mwsynctl up):
   map the DMA buffer, load samples, link the VCBs, set SYN22K's budget. */
static int syn_init(const char *symf, const char *dir)
{
	FILE *f;
	int i, fd;
	unsigned short z[VCBW];
	if (nv < 1) nv = 1;
	if (nv > SYN_MAXV) nv = SYN_MAXV;
	syn_reset_chans();
	if (syn_nodsp) {	/* fake buffer, fake addresses */
		size = 524288; phys = 0x700000;
		nblk = 1; blkphys[0] = phys; blklen[0] = size;
		buf = calloc(1, size);
		index_dir(dir);
		if (!nidx) { sprintf(syn_err, "no samples in %s", dir); return -1; }
		return 0;
	}
	if (load_syms(symf)) { sprintf(syn_err, "can't read %s", symf); return -1; }
	vcb0 = sym("RES.VCB0"); dbuf = sym("RES.DBUF"); global = sym("SYN22K.GLOBAL");
	if (!vcb0 || !dbuf || !global) { sprintf(syn_err, "%s is not a SYN22K image map", symf); return -1; }
	if (sym("RES.VCB0.size") < 0x50UL * nv || sym("RES.DBUF.size") < 0x80UL * nv) {
		sprintf(syn_err, "image reserves too few VCBs/DMA buffers for %d voices", nv);
		return -1;
	}
	if (iopl(3)) { sprintf(syn_err, "iopl failed (run as root)"); return -1; }
	f = fopen("/proc/mwdma", "r");
	size = 0; nblk = 0;
	while (f && nblk < MAXBLK && fscanf(f, "%lx %lx", &blkphys[nblk], &blklen[nblk]) == 2) size += blklen[nblk++];
	if (f) fclose(f);
	if (!nblk) { sprintf(syn_err, "mwdma module not loaded"); return -1; }
	phys = blkphys[0];
	fd = open("/dev/mem", O_RDWR);
	/* reserve one virtual range, then map each block into it in order */
	buf = fd < 0 ? MAP_FAILED : mmap(0, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (buf != MAP_FAILED) {
		unsigned long off = 0;
		for (i = 0; i < nblk; i++) {
			if (mmap((char *)buf + off, blklen[i], PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, blkphys[i]) == MAP_FAILED) { buf = MAP_FAILED; break; }
			off += blklen[i];
		}
	}
	if (buf == MAP_FAILED) { sprintf(syn_err, "can't map the DMA buffer through /dev/mem"); return -1; }
	index_dir(dir);
	if (!nidx) { sprintf(syn_err, "no samples in %s", dir); return -1; }
	memset(z, 0, sizeof z);
	for (i = 0; i < nv; i++) {
		z[0] = (unsigned short)(i + 1 < nv ? vcb0 + 2 * VCBW * (i + 1) : 0);
		dwrn(vcb0 + 2 * VCBW * i, z, VCBW);
	}
	/* CPU budget: SYN22K = 0xAF + 0x174 a voice */
	dwr(sym("TASK.SYN22K.tcb"), (unsigned short)(0xaf + 0x174 * nv));
	dwr(global, (unsigned short)vcb0);
	return 0;
}

/* load what a song needs (voices must be stopped first) */
static void syn_plan_song(const struct song *sg) { song_needs(sg); syn_load_needed(); }

/* send one parsed event to the synth */
static void syn_event(const struct mev *e)
{
	int c = e->st & 15;
	switch (e->st & 0xf0) {
	case 0x80: syn_note_off(c, e->a); break;
	case 0x90: syn_note_on(c, e->a, e->b); break;
	case 0xc0: chprog[c] = e->a & 127; break;
	case 0xb0: syn_control(c, e->a, e->b); break;
	}
}


