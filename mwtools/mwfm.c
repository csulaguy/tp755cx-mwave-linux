/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/*
 * mwfm - play a MIDI file on IBM's OPL3 emulation (FMCALC3 + FM22OPL3)
 * running on the Mwave DSP, by writing OPL2 registers into FMCALC's
 * input queue. Our own player: no IBM manager, no SB port trapping.
 *
 *   mwfm BASE SYMS FILE.MID       play a type 0/1 standard MIDI file
 *   mwfm BASE SYMS --scale        play a C major scale (test)
 *   mwfm BASE SYMS --off          key off every voice
 *
 * The DSP must already run the graph set up by fmsetup.sh (mwplay --hold):
 *   FMCALC -> FMSYNTH -> INT2244 -> CDDAC000 (virtual GPC), with FMCALC's
 *   bank 0 input GPC fed from RES.CMDQ through the fake producer
 *   block RES.FAKEGPC.
 *
 * GPC buffers are hardware modulo rings: a pointer with bit 0 set wraps
 * inside its size-aligned block. One queue entry is one OPL register write,
 * (reg << 8) | data. Pointers move 2 bytes per entry; FMCALC's read pointer
 * is word 0 of its DDS, our write pointer is word 0 of RES.FAKEGPC.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/time.h>
#include <sys/io.h>
#include "mwhw.h"

#define MAXSYM 2048
static char *symname[MAXSYM];
static unsigned long symval[MAXSYM];
static int nsym;
static unsigned short base;
static volatile int stop;
static void onsig(int s) { (void)s; stop = 1; }

static unsigned long sym(const char *n)
{
	int i;
	for (i = 0; i < nsym; i++)
		if (!strcmp(symname[i], n)) return symval[i];
	fprintf(stderr, "symbol %s not in symbol file\n", n);
	exit(1);
}

static void load_syms(const char *fn)
{
	FILE *f = fopen(fn, "r");
	char n[128];
	unsigned long v;
	if (!f) { perror(fn); exit(1); }
	while (nsym < MAXSYM && fscanf(f, "%127s %lx", n, &v) == 2) {
		symname[nsym] = strdup(n);
		symval[nsym++] = v;
	}
	fclose(f);
}

static unsigned short drd(unsigned long b) { unsigned short v; mw_dread(base, b / 2, &v, 1); return v; }
static void dwr(unsigned long b, unsigned short v) { mw_dwrite(base, b / 2, &v, 1); }

/* ---- command queue ---- */
static unsigned long qbase, qsize = 0x40, fake, calc;
static unsigned short qw;		/* our write pointer (odd) */
static unsigned short pend[64];
static int npend;

static unsigned short qnext(unsigned short p)
{
	return (unsigned short)(qbase + (((p - qbase) + 2) & (qsize - 1)));
}

/* Never run this at a real-time priority: on 2.2/2.4 kernels a short
   usleep() under SCHED_FIFO busy-waits, and a dead DSP then locks up the
   machine. Sleeps here are >= 3 ms, and a queue that stops draining
   (DSP stopped) ends the program. */
static void flush(void)
{
	int i, tries;
	for (i = 0; i < npend; i++) {
		/* wait for room: keep one entry free */
		for (tries = 0; ; tries++) {
			unsigned short r = drd(calc);
			unsigned used = ((qw - r) & (qsize - 1)) / 2;
			if (used < qsize / 2 - 1) break;
			if (tries > 300) {
				fprintf(stderr, "FMCALC stopped reading its queue (DSP down? ERRIDENT %04x)\n",
					drd(sym("ERRIDENT")));
				exit(2);
			}
			usleep(3000);
		}
		dwr(qw & ~1, pend[i]);
		qw = qnext(qw);
		dwr(fake, qw);
	}
	npend = 0;
}

static unsigned char shadow[256];
static void opl(int reg, int val)
{
	shadow[reg & 0xff] = (unsigned char)val;
	pend[npend++] = (unsigned short)(((reg & 0xff) << 8) | (val & 0xff));
	if (npend == 64) flush();
}

/* ---- OPL2 voices ---- */
static const int slot[9] = { 0, 1, 2, 8, 9, 10, 16, 17, 18 };

struct patch {
	unsigned char m20, m40, m60, m80, me0, c20, c40, c60, c80, ce0, c0;
};

/* our own simple patches, one per GM family (program / 8) */
static const struct patch fam[16] = {
	{ 0x01, 0x10, 0xf3, 0x54, 0, 0x01, 0x00, 0xf2, 0x55, 0, 0x06 },	/* piano */
	{ 0x07, 0x1a, 0xf6, 0x56, 0, 0x01, 0x00, 0xf6, 0x56, 0, 0x04 },	/* chromatic perc */
	{ 0x21, 0x14, 0xf0, 0x05, 0, 0x21, 0x00, 0xf0, 0x05, 0, 0x01 },	/* organ */
	{ 0x01, 0x16, 0xf2, 0x64, 0, 0x03, 0x00, 0xf3, 0x55, 0, 0x08 },	/* guitar */
	{ 0x01, 0x18, 0xf5, 0x26, 0, 0x01, 0x00, 0xf4, 0x26, 0, 0x0a },	/* bass */
	{ 0x21, 0x1c, 0x71, 0x13, 0, 0x21, 0x00, 0x72, 0x14, 0, 0x0e },	/* strings */
	{ 0x21, 0x1e, 0x61, 0x13, 0, 0x21, 0x00, 0x62, 0x15, 0, 0x0c },	/* ensemble */
	{ 0x21, 0x16, 0x82, 0x13, 0, 0x21, 0x00, 0x73, 0x14, 0, 0x0e },	/* brass */
	{ 0x31, 0x18, 0x83, 0x13, 0, 0x21, 0x00, 0x74, 0x14, 0, 0x0a },	/* reed */
	{ 0x22, 0x28, 0x74, 0x15, 0, 0x21, 0x00, 0x74, 0x16, 0, 0x01 },	/* pipe */
	{ 0x22, 0x1a, 0xf1, 0x05, 2, 0x21, 0x00, 0xf1, 0x05, 0, 0x08 },	/* synth lead */
	{ 0x21, 0x20, 0x41, 0x13, 0, 0x21, 0x00, 0x42, 0x14, 0, 0x0c },	/* synth pad */
	{ 0x23, 0x1c, 0x52, 0x14, 0, 0x21, 0x00, 0x62, 0x15, 0, 0x0e },	/* synth fx */
	{ 0x01, 0x14, 0xf4, 0x45, 0, 0x03, 0x00, 0xf3, 0x45, 0, 0x06 },	/* ethnic */
	{ 0x00, 0x08, 0xf8, 0x58, 0, 0x01, 0x00, 0xf7, 0x57, 0, 0x0e },	/* percussive */
	{ 0x0f, 0x00, 0xf4, 0x47, 0, 0x01, 0x08, 0xf6, 0x47, 0, 0x0e },	/* sound fx */
};

/* drums on MIDI channel 10: a patch and a fixed note */
static const struct patch kick  = { 0x00, 0x0b, 0xa8, 0x4c, 0, 0x00, 0x00, 0xd6, 0x4f, 0, 0x08 };
static const struct patch snare = { 0x0c, 0x00, 0xf8, 0xb5, 0, 0x01, 0x00, 0xf8, 0x56, 0, 0x0e };
static const struct patch hat   = { 0x0e, 0x00, 0xf9, 0xf8, 0, 0x0f, 0x00, 0xf9, 0xf8, 0, 0x0e };
static const struct patch tom   = { 0x02, 0x0d, 0xf7, 0x68, 0, 0x01, 0x00, 0xf6, 0x68, 0, 0x06 };
static const struct patch cym   = { 0x0e, 0x00, 0xb5, 0x35, 0, 0x0e, 0x00, 0xb4, 0x45, 0, 0x0e };

struct voice {
	int on, chan, note, age;
	const struct patch *p;
	int bfreg;			/* last B0 value without key-on */
};
static struct voice vo[9];
static int vage;

struct mchan { int prog, vol, expr, bend; };
static struct mchan ch[16];

static void set_patch(int v, const struct patch *p)
{
	int m = slot[v], c = slot[v] + 3;
	opl(0x20 + m, p->m20); opl(0x40 + m, p->m40); opl(0x60 + m, p->m60);
	opl(0x80 + m, p->m80); opl(0xe0 + m, p->me0);
	opl(0x20 + c, p->c20); opl(0x60 + c, p->c60);
	opl(0x80 + c, p->c80); opl(0xe0 + c, p->ce0);
	opl(0xc0 + v, p->c0);
	vo[v].p = p;
}

/* MIDI note (+ bend in 1/8192 of 2 semitones) to OPL block/fnum */
static int fnum_for(int note, int bend, int *block)
{
	double f = 440.0, n = note - 69 + bend / 4096.0;
	int b, fn;
	/* 2^(n/12) without libm */
	while (n >= 12) { f *= 2; n -= 12; }
	while (n < 0) { f /= 2; n += 12; }
	{
		/* f *= 2^(n/12), n in [0,12): repeated semitone steps + fraction */
		int i;
		for (i = 0; i < (int)n; i++) f *= 1.0594630943592953;
		f *= 1.0 + (n - (int)n) * 0.0594630943592953;
	}
	for (b = 0; b < 8; b++) {
		fn = (int)(f * (double)(1L << (20 - b)) / 49716.0 + 0.5);
		if (fn < 1024) { *block = b; return fn; }
	}
	*block = 7;
	return 1023;
}

/* attenuation in 0.75 dB steps for MIDI level 0..127 (approx 40log10) */
static int atten(int lvl)
{
	static const unsigned char t[17] = { 63, 48, 37, 30, 25, 21, 18, 15, 12, 10, 8, 6, 5, 3, 2, 1, 0 };
	int i = lvl >> 3, fr = lvl & 7;
	if (lvl >= 127) return 0;
	return t[i] - ((t[i] - t[i + 1]) * fr) / 8;
}

static void note_off(int c, int n)
{
	int v;
	for (v = 0; v < 9; v++)
		if (vo[v].on && vo[v].chan == c && vo[v].note == n) {
			opl(0xb0 + v, vo[v].bfreg);
			vo[v].on = 0;
			vo[v].age = ++vage;
		}
}

static void note_on(int c, int n, int vel)
{
	const struct patch *p;
	int v, best = -1, b, fn, a, tl, pn = n;
	if (vel == 0) { note_off(c, n); return; }
	if (c == 9) {
		if (n == 35 || n == 36) { p = &kick; pn = 36; }
		else if (n == 38 || n == 40 || n == 37 || n == 39) { p = &snare; pn = 60; }
		else if (n == 42 || n == 44 || n == 46) { p = &hat; pn = 84; }
		else if (n == 49 || n == 51 || n == 52 || n == 55 || n == 57 || n == 59) { p = &cym; pn = 80; }
		else { p = &tom; pn = 40 + (n - 41); }
	} else
		p = &fam[(ch[c].prog >> 3) & 15];
	/* free voice, else the oldest */
	for (v = 0; v < 9; v++)
		if (!vo[v].on && (best < 0 || vo[v].age < vo[best].age)) best = v;
	if (best < 0)
		for (v = 0; v < 9; v++)
			if (best < 0 || vo[v].age < vo[best].age) best = v;
	v = best;
	if (vo[v].on) opl(0xb0 + v, vo[v].bfreg);
	if (vo[v].p != p) set_patch(v, p);
	a = atten((vel * ch[c].vol * ch[c].expr) / (127 * 127));
	tl = (p->c40 & 0x3f) + a;
	if (tl > 63) tl = 63;
	opl(0x40 + slot[v] + 3, (p->c40 & 0xc0) | tl);
	if (p->c0 & 1) {		/* additive: scale the modulator too */
		tl = (p->m40 & 0x3f) + a;
		if (tl > 63) tl = 63;
		opl(0x40 + slot[v], (p->m40 & 0xc0) | tl);
	} else
		opl(0x40 + slot[v], p->m40);
	fn = fnum_for(pn, c == 9 ? 0 : ch[c].bend, &b);
	vo[v].bfreg = (b << 2) | (fn >> 8);
	opl(0xa0 + v, fn & 0xff);
	opl(0xb0 + v, 0x20 | vo[v].bfreg);
	vo[v].on = 1; vo[v].chan = c; vo[v].note = n; vo[v].age = ++vage;
}

static void bend_chan(int c)
{
	int v, b, fn;
	for (v = 0; v < 9; v++)
		if (vo[v].on && vo[v].chan == c && c != 9) {
			fn = fnum_for(vo[v].note, ch[c].bend, &b);
			vo[v].bfreg = (b << 2) | (fn >> 8);
			opl(0xa0 + v, fn & 0xff);
			opl(0xb0 + v, 0x20 | vo[v].bfreg);
		}
}

static void all_off(void)
{
	int v;
	for (v = 0; v < 9; v++) {
		opl(0xb0 + v, vo[v].bfreg & 0x1f);
		vo[v].on = 0;
	}
	flush();
}

static void opl_init(void)
{
	int v, c;
	opl(0x01, 0x20);		/* waveform select enable */
	opl(0x08, 0x00);
	opl(0xbd, 0x00);		/* melodic mode */
	for (v = 0; v < 9; v++) {
		opl(0xb0 + v, 0);
		vo[v].p = 0;
		set_patch(v, &fam[0]);
	}
	for (c = 0; c < 16; c++) { ch[c].prog = 0; ch[c].vol = 100; ch[c].expr = 127; ch[c].bend = 0; }
	flush();
}

/* ---- timing ---- */
static double now(void)
{
	struct timeval tv;
	gettimeofday(&tv, 0);
	return tv.tv_sec + tv.tv_usec / 1e6;
}

static void wait_until(double t)
{
	for (;;) {
		double d = t - now();
		if (d <= 0 || stop) return;
		if (d < 0.003) return;	/* MIDI timing is fine at 3 ms */
		usleep(d > 0.02 ? 10000 : (unsigned)(d * 1e6));
	}
}

/* ---- standard MIDI file ---- */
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

static int play_midi(const char *fn)
{
	FILE *f = fopen(fn, "rb");
	static unsigned char buf[1 << 20];
	long len;
	int ntrk, div, i;
	struct trk t[64];
	unsigned char *p;
	unsigned long tick = 0, tempo = 500000;
	double t0, tt = 0;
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
	printf("%s: %d tracks, %d ticks/quarter\n", fn, ntrk, div);
	t0 = now();
	while (!stop) {
		int k = -1, st, c;
		unsigned long best = ~0UL;
		for (i = 0; i < ntrk; i++)
			if (!t[i].done && t[i].next < best) { best = t[i].next; k = i; }
		if (k < 0) break;
		if (best > tick) {
			flush();
			tt += (double)(best - tick) * tempo / 1e6 / div;
			tick = best;
			wait_until(t0 + tt);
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
			case 0xb0:
				if (p[0] == 7) ch[c].vol = p[1];
				else if (p[0] == 11) ch[c].expr = p[1];
				else if (p[0] == 120 || p[0] == 123) {
					int v;
					for (v = 0; v < 9; v++)
						if (vo[v].on && vo[v].chan == c) note_off(c, vo[v].note);
				}
				p += 2;
				break;
			case 0xc0: ch[c].prog = p[0]; p += 1; break;
			case 0xd0: p += 1; break;
			case 0xe0: ch[c].bend = ((p[1] << 7) | p[0]) - 8192; bend_chan(c); p += 2; break;
			default: p++; break;
			}
		}
		t[k].p = p;
		if (!t[k].done) {
			if (p >= t[k].end) t[k].done = 1;
			else t[k].next += vlq(&t[k].p);
		}
	}
	all_off();
	return 0;
}

int main(int argc, char **argv)
{
	if (argc < 4) {
		fprintf(stderr, "usage: %s BASE SYMS FILE.MID | --scale | --off\n", argv[0]);
		return 1;
	}
	base = strtoul(argv[1], 0, 0);
	load_syms(argv[2]);
	if (iopl(3) < 0) { perror("iopl"); return 1; }
	qbase = sym("RES.CMDQ");
	qsize = sym("RES.CMDQ.size");
	fake = sym("RES.FAKEGPC");
	calc = sym("TASK.FMCALC.dds");
	qw = drd(fake);
	if (!(qw & 1) || qw < qbase || qw >= qbase + qsize || drd(calc + 6) != fake) {
		fprintf(stderr, "FM graph not set up (queue pointer %04x, FMCALC partner %04x): run fmsetup.sh\n",
			qw, drd(calc + 6));
		return 1;
	}
	signal(SIGINT, onsig);
	signal(SIGTERM, onsig);
	if (!strcmp(argv[3], "--regs")) {	/* raw: --regs RR=VV ... (hex), no init */
		int i;
		unsigned r, v;
		for (i = 4; i < argc; i++)
			if (sscanf(argv[i], "%x=%x", &r, &v) == 2) opl(r, v);
		flush();
		return 0;
	}
	opl_init();
	if (!strcmp(argv[3], "--off")) { all_off(); return 0; }
	if (!strcmp(argv[3], "--scale")) {
		static const int sc[8] = { 60, 62, 64, 65, 67, 69, 71, 72 };
		int i;
		double t0 = now();
		for (i = 0; i < 8 && !stop; i++) {
			note_on(0, sc[i], 110);
			flush();
			wait_until(t0 + i * 0.4 + 0.35);
			note_off(0, sc[i]);
			flush();
			wait_until(t0 + (i + 1) * 0.4);
		}
		note_on(0, 60, 110); note_on(0, 64, 110); note_on(0, 67, 110); note_on(0, 72, 110);
		flush();
		wait_until(t0 + 3.2 + 1.5);
		all_off();
		return 0;
	}
	return play_midi(argv[3]);
}
