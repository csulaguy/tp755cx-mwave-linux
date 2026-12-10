/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/*
 * mwplay - boot the Mwave DSP with our own loader and play a WAV file
 * (or a test tone) through the BIOS CDDAC task, without IBM's manager.
 *
 *   mwplay BASE IMAGE SYMS [--tone HZ] [--seconds N] [--vol PCT] [FILE.WAV]
 *
 * IMAGE and SYMS come from loader/mwlink.py:
 *   mwlink.py -o play.img --syms play.sym \
 *     --reserve VGPC:8:2 --reserve RING:0x8000:0x8000 \
 *     MWOS2780.DSP INIX0430.DSP MWBI0401.DSP
 *
 * Steps (what DOSXAPI does, see docs/DSPINIT.md):
 *  1. reset+halt, load the image, start the OS (control bit 15 off)
 *  2. put INIX0430 on the NRT1 list, wait for DONEINIT
 *  3. install the CDDAC frame manager: build its 0x26-word block, then
 *     ACTLIST = block, ACTIVATE = 1, wait for ACTIVATE = 0
 *  4. point CDDAC000's input list (FIRSTDAC) at our virtual GPC:
 *     NEXT 0, MUTE 0x7fff (Q15 gain), DPTR = ring buffer, SIZE (ignored)
 *  5. set CDDAC000's TCB current entry to MAIN and link it on the frame
 *     manager's task list (block + 0x18)
 *  6. keep the ring ahead of the DSP's read pointer (VGPC DPTR)
 *
 * All D-store addresses in SYMS are BYTE addresses; the port interface
 * takes word addresses.
 */
#include <stdio.h>
#include <sys/time.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>
#include <signal.h>
#include <sched.h>
#include <sys/io.h>
#include "mwhw.h"

#define MAXSYM 2048
static char *symname[MAXSYM];
static unsigned long symval[MAXSYM];
static int nsym;
static unsigned short base;
static volatile int stop;

static int no_task, no_vgpc, hold;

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

/* byte-addressed D-store helpers */
static unsigned short drd(unsigned long b) { unsigned short v; mw_dread(base, b / 2, &v, 1); return v; }
static void dwr(unsigned long b, unsigned short v) { mw_dwrite(base, b / 2, &v, 1); }

static unsigned short rd16(FILE *f) { int a = fgetc(f), b = fgetc(f); return (unsigned short)(a | (b << 8)); }
static unsigned long rd32(FILE *f) { unsigned long a = rd16(f); return a | ((unsigned long)rd16(f) << 16); }

static int load_image(const char *fn)
{
	FILE *f = fopen(fn, "rb");
	char magic[4];
	int k, j, nrec, bad = 0;
	unsigned long total = 0;
	if (!f) { perror(fn); return -1; }
	if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "MWIM", 4)) { fprintf(stderr, "not an MWIM image\n"); return -1; }
	rd16(f);
	nrec = rd16(f);
	for (k = 0; k < nrec; k++) {
		int kind = fgetc(f);
		unsigned short addr, n;
		fgetc(f);
		addr = rd16(f);
		n = rd16(f);
		if (kind == 'I') {
			unsigned long *v = malloc(n * sizeof *v), *g = malloc(n * sizeof *g);
			for (j = 0; j < n; j++) v[j] = rd32(f) & 0xffffffUL;
			mw_iwrite(base, addr, v, n);
			mw_iread(base, addr, g, n);
			for (j = 0; j < n; j++) if ((g[j] & 0xffffffUL) != v[j]) bad++;
			free(v); free(g);
		} else {
			unsigned short *v = malloc(n * sizeof *v), *g = malloc(n * sizeof *g);
			for (j = 0; j < n; j++) v[j] = rd16(f);
			mw_dwrite(base, addr, v, n);
			mw_dread(base, addr, g, n);
			/* the OS codec buffers (bytes 0x200-0x5ff) are written by the
			   codec interfaces even while the core is halted */
			for (j = 0; j < n; j++)
				if (g[j] != v[j] && (addr + j < 0x100 || addr + j >= 0x300)) bad++;
			free(v); free(g);
		}
		total += n;
	}
	fclose(f);
	printf("loaded %lu words, %d verify mismatches\n", total, bad);
	return bad ? -1 : 0;
}

/* Wait until byte address A reads (want) or != 0 (want < 0); ms timeout. */
static int wait_for(unsigned long a, int want, int ms)
{
	int t;
	for (t = 0; t < ms; t += 10) {
		unsigned short v = drd(a);
		if (want < 0 ? v != 0 : v == want) return 0;
		usleep(10000);
	}
	return -1;
}

/* Is the OS still cycling? Prints DONERT/ERRIDENT; returns 0 if alive. */
static int health(const char *what)
{
	unsigned short a = drd(sym("DONERT")), b, e;
	usleep(30000);
	b = drd(sym("DONERT"));
	e = drd(sym("ERRIDENT"));
	printf("  [%s] DONERT %04x->%04x ERRIDENT %04x FMPTR %04x SYSDSPTR %04x%s\n", what, a, b, e,
	       drd(sym("FMPTR")), drd(sym("SYSDSPTR")), a == b ? "  ** OS STOPPED **" : "");
	return a == b || e;
}

/* ---------- audio source: WAV file or tone, converted to 44.1k stereo ---------- */
static FILE *wav;
static int wch, wbits, wrate;
static long wleft;		/* bytes of sample data left */
static double tone_hz, phase, srcpos;
static int have_prev;
static double prevL, prevR, curL, curR;
static double gain = 1.0;

static void skip(FILE *f, unsigned long n)
{
	while (n-- && fgetc(f) != EOF)
		;
}

static int wav_open(const char *fn)
{
	char id[4];
	unsigned long n;
	wav = strcmp(fn, "-") ? fopen(fn, "rb") : stdin;	/* "-": stream from a pipe */
	if (!wav) { perror(fn); return -1; }
	if (fread(id, 1, 4, wav) != 4 || memcmp(id, "RIFF", 4)) goto bad;
	rd32(wav);
	if (fread(id, 1, 4, wav) != 4 || memcmp(id, "WAVE", 4)) goto bad;
	while (fread(id, 1, 4, wav) == 4) {
		n = rd32(wav);
		if (!memcmp(id, "fmt ", 4)) {
			int fmt = rd16(wav);
			wch = rd16(wav);
			wrate = rd32(wav);
			rd32(wav); rd16(wav);
			wbits = rd16(wav);
			if (fmt != 1 || (wbits != 8 && wbits != 16) || wch < 1 || wch > 2) {
				fprintf(stderr, "only PCM 8/16-bit mono/stereo WAV (fmt %d, %d bits, %d ch)\n", fmt, wbits, wch);
				return -1;
			}
			skip(wav, n - 16 + (n & 1));
		} else if (!memcmp(id, "data", 4)) {
			if (!wch) goto bad;
			wleft = n;
			printf("WAV: %d Hz, %d bits, %d channel(s), %.1f s\n", wrate, wbits, wch,
			       (double)n / (wrate * wch * (wbits / 8)));
			return 0;
		} else
			skip(wav, n + (n & 1));
	}
bad:
	fprintf(stderr, "%s: not a usable WAV file\n", fn);
	return -1;
}

static int wav_frame(double *l, double *r)
{
	int i;
	double v[2];
	int fb = wch * (wbits / 8);
	if (wleft < fb) return 0;
	for (i = 0; i < wch; i++) {
		if (wbits == 16) v[i] = (short)rd16(wav);
		else v[i] = (fgetc(wav) - 128) * 256.0;
	}
	if (feof(wav)) { wleft = 0; return 0; }
	wleft -= fb;
	*l = v[0];
	*r = wch == 2 ? v[1] : v[0];
	return 1;
}

/* next 44.1 kHz stereo frame; returns 0 at end of source */
/* Fast path for 16-bit 22050 Hz input at unity gain: buffered reads and
   integer 2x interpolation (the double path cost most of a Pentium 75). */
static unsigned char rbuf[4096];
static int rbn, rbp, fph, fhave;
static long fpl, fpr, fcl, fcr;

static int rd_frame16(long *l, long *r)
{
	int fb = wch * 2;
	unsigned char *p;
	if (wleft < fb) return 0;
	if (rbn - rbp < fb) {
		int k = rbn - rbp, got;
		memmove(rbuf, rbuf + rbp, k);
		got = fread(rbuf + k, 1, sizeof rbuf - k, wav);
		rbn = k + (got > 0 ? got : 0);
		rbp = 0;
		if (rbn < fb) { wleft = 0; return 0; }
	}
	p = rbuf + rbp;
	rbp += fb;
	wleft -= fb;
	*l = (short)(p[0] | (p[1] << 8));
	*r = wch == 2 ? (short)(p[2] | (p[3] << 8)) : *l;
	return 1;
}

static int next_frame_fast(short *L, short *R)
{
	if (!fhave) {
		if (!rd_frame16(&fpl, &fpr)) return 0;
		if (!rd_frame16(&fcl, &fcr)) { fcl = fpl; fcr = fpr; }
		fhave = 1;
		fph = 0;
	}
	if (fph == 0) {
		*L = (short)fpl; *R = (short)fpr;
		fph = 1;
		return 1;
	}
	*L = (short)((fpl + fcl) >> 1); *R = (short)((fpr + fcr) >> 1);
	fph = 0;
	fpl = fcl; fpr = fcr;
	if (!rd_frame16(&fcl, &fcr)) {
		if (fhave == 2) return 0;
		fhave = 2;	/* source ended: play out the last frame */
	}
	return 1;
}

static int next_frame(short *L, short *R)
{
	double l, r;
	if (wav && wbits == 16 && wrate == 22050 && gain == 1.0)
		return next_frame_fast(L, R);
	if (!wav) {
		double s = sin(phase) * 12000.0;
		phase += 2 * M_PI * tone_hz / 44100.0;
		if (phase > 2 * M_PI) phase -= 2 * M_PI;
		*L = *R = (short)s;
		return 1;
	}
	if (wrate == 44100) {
		if (!wav_frame(&l, &r)) return 0;
	} else {
		/* linear interpolation from wrate to 44100 */
		if (!have_prev) {
			if (!wav_frame(&prevL, &prevR)) return 0;
			if (!wav_frame(&curL, &curR)) { curL = prevL; curR = prevR; }
			have_prev = 1;
		}
		while (srcpos >= 1.0) {
			prevL = curL; prevR = curR;
			if (!wav_frame(&curL, &curR)) return 0;
			srcpos -= 1.0;
		}
		l = prevL + (curL - prevL) * srcpos;
		r = prevR + (curR - prevR) * srcpos;
		srcpos += (double)wrate / 44100.0;
	}
	l *= gain; r *= gain;
	if (l > 32767) l = 32767;
	if (l < -32768) l = -32768;
	if (r > 32767) r = 32767;
	if (r < -32768) r = -32768;
	*L = (short)l;
	*R = (short)r;
	return 1;
}

static double mtime(void) { struct timeval t; gettimeofday(&t, 0); return t.tv_sec + t.tv_usec / 1e6; }
static double tlast, tfill;
#define MIRROR 8192UL	/* bytes of mirror kept up to date (~46 ms) */
static int capped, ncap;
static unsigned long retries;

int main(int argc, char **argv)
{
	unsigned long ring, ringsz, vgpc, fmcd, dds, tcb, w, half, wraps = 0, overruns = 0;
	int tn = 0, meio = 0, nextra = 0;
	const char *extra[8], *pokes[32];
	int npoke = 0;
	unsigned short switch_lo = 0, switch_hi = 0;
	unsigned short c, d0, fb[38];
	int i, seconds = 0, done = 0, tail = 0, verbose = 1;
	const char *wavfn = 0;
	unsigned long frames = 0;
	int ticks = 0;

	if (argc < 4) {
		fprintf(stderr, "usage: %s BASE IMAGE SYMS [--tone HZ] [--seconds N] [--vol PCT] [FILE.WAV | -]\n", argv[0]);
		return 1;
	}
	base = strtoul(argv[1], 0, 0);
	load_syms(argv[3]);
	tone_hz = 0;
	for (i = 4; i < argc; i++) {
		if (!strcmp(argv[i], "--tone") && i + 1 < argc) tone_hz = atof(argv[++i]);
		else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--vol") && i + 1 < argc) gain = atof(argv[++i]) / 100.0;
		else if (!strcmp(argv[i], "-q")) verbose = 0;
		else if (!strcmp(argv[i], "--no-task")) no_task = 1;
		else if (!strcmp(argv[i], "--no-vgpc")) no_vgpc = 1;
		else if (!strcmp(argv[i], "--hold")) hold = 1;
		else if (!strcmp(argv[i], "--task") && i + 1 < argc && nextra < 8) extra[nextra++] = argv[++i];
		else if (!strcmp(argv[i], "--poke") && i + 1 < argc && npoke < 32) pokes[npoke++] = argv[++i];
		else if (!strcmp(argv[i], "--meio") && i + 1 < argc) {
			meio = 1;
			if (sscanf(argv[++i], "%hx,%hx", &switch_lo, &switch_hi) != 2) {
				fprintf(stderr, "--meio LO,HI (hex MEIODATA words, e.g. 0000,00ff)\n");
				return 1;
			}
		}
		else if (argv[i][0] != '-' || !argv[i][1]) wavfn = argv[i];
		else { fprintf(stderr, "bad option %s\n", argv[i]); return 1; }
	}
	if (!wavfn && !tone_hz) tone_hz = 440;
	if (wavfn && wav_open(wavfn)) return 1;
	if (!wavfn && !seconds) seconds = 5;

	if (iopl(3) < 0) { perror("iopl"); return 1; }
	c = mw_ctrl(base);
	if (c == 0xffff) { printf("DSP not there or powered off (mwprobe --on)\n"); return 1; }

	/* 1. load and start */
	mw_ibm_reset_halted(base);
	if (load_image(argv[2])) return 1;
	mw_ibm_start(base);
	d0 = drd(sym("DONERT"));
	usleep(20000);
	if (drd(sym("DONERT")) == d0) { printf("OS not running (DONERT stuck at %04x)\n", d0); return 1; }
	printf("OS running, control %04x\n", mw_ctrl(base));

	/* 2. board init */
	dds = sym("TASK.INIX0430.dds");
	dwr(dds - 4, drd(sym("NRT1FTCB")));
	dwr(sym("NRT1FTCB"), dds);
	if (wait_for(sym("DONEINIT"), -1, 2000)) { printf("INIX0430 did not set DONEINIT (ERRIDENT %04x)\n", drd(sym("ERRIDENT"))); return 1; }
	printf("board init done: DONEINIT %04x\n", drd(sym("DONEINIT")));

	/* 4. virtual GPC for CDDAC000's input, ring buffer silent */
	ring = sym("RES.RING");
	ringsz = sym("RES.RING.size");
	vgpc = sym("RES.VGPC");
	{
		unsigned short z[256];
		memset(z, 0, sizeof z);
		for (w = 0; w < ringsz; w += sizeof z)
			mw_dwrite(base, (ring + w) / 2, z, 256);
	}
	dwr(vgpc + 0, 0);			/* NEXTVGPC */
	dwr(vgpc + 2, 0x7fff);			/* MUTEVGPC: a Q15 gain, not a flag (0 = silent) */
	dwr(vgpc + 4, (unsigned short)ring);	/* DPTRVGPC */
	dwr(vgpc + 6, getenv("MWSIZE") ? (unsigned short)strtol(getenv("MWSIZE"), 0, 0)
	                               : (unsigned short)ringsz);	/* SIZEVGPC */
	if (!no_vgpc)
		dwr(sym("MWBI0401.FIRSTDAC"), (unsigned short)vgpc);
	health("vgpc");

	/* 3. CDDAC frame manager (DOSXAPI 35:0000): a 0x26-WORD block; header
	   below, SYSTMP0-4 scratch for the frame manager's tasks at +0x42 */
	fmcd = sym("RES.FM.CDDAC");
	memset(fb, 0, sizeof fb);
	fb[0x06 / 2] = sym("CDINT");
	fb[0x12 / 2] = 32;			/* frame size */
	fb[0x14 / 2] = 0x0082;			/* hi(32/32 * 0x829cbc) */
	fb[0x16 / 2] = sym("SCHEDLER");
	fb[0x18 / 2] = 0;			/* task list head */
	fb[0x1a / 2] = sym("FM");
	mw_dwrite(base, fmcd / 2, fb, 38);
	if (drd(sym("ACTIVATE"))) { printf("ACTIVATE busy (%04x)\n", drd(sym("ACTIVATE"))); return 1; }
	dwr(sym("ACTLIST"), fmcd);
	dwr(sym("ACTIVATE"), 1);
	if (wait_for(sym("ACTIVATE"), 0, 1000)) { printf("frame manager install not acknowledged\n"); return 1; }
	printf("CDDAC frame manager installed at %04lx\n", fmcd);
	mw_dread(base, fmcd / 2, fb, 38);
	printf("  FM block now:");
	for (i = 0; i < 38; i++) printf("%s%04x", i % 19 ? " " : "\n   ", fb[i]);
	printf("\n  CDINT block:");
	for (i = 0; i < 8; i++) printf(" %04x", drd(sym("CDINT") + 2 * i));
	printf("\n");
	if (health("fm installed")) return 1;

	/* 3b. like IBM's SBMEIO scripts for the ThinkPad 755: MEIO on the AIC1
	   frame manager, codec power-up (CD_Request), switch banks (MEIO cmd 2) */
	if (meio) {
		unsigned long fma = sym("RES.FM.AIC1"), md;
		memset(fb, 0, sizeof fb);
		fb[0x06 / 2] = sym("AICINT1");
		fb[0x12 / 2] = 32;
		fb[0x14 / 2] = 0x0012;		/* hi(32/32 * 0x12c000), 9600 Hz */
		fb[0x16 / 2] = sym("SCHEDLER");
		fb[0x1a / 2] = sym("FM");
		mw_dwrite(base, fma / 2, fb, 38);
		dwr(sym("ACTLIST"), fma);
		dwr(sym("ACTIVATE"), 1);
		if (wait_for(sym("ACTIVATE"), 0, 1000)) { printf("AIC1 frame manager install not acknowledged\n"); return 1; }
		dds = sym("TASK.MEIO.dds");
		tcb = sym("TASK.MEIO.tcb");
		dwr(tcb + 0x0e, sym("TASK.MEIO.actv"));
		dwr(tcb + 0x0c, drd(fma + 0x18));
		dwr(fma + 0x18, dds);
		if (health("meio linked")) return 1;
		dwr(sym("MEIO0430.CD_Request"), 0xffff);
		if (wait_for(sym("MEIO0430.CD_State"), 9, 2000)) {
			printf("MEIO: CD_State %04x, not 9\n", drd(sym("MEIO0430.CD_State")));
			return 1;
		}
		md = sym("MEIO0430.MEIODATA");
		dwr(md, switch_lo);
		dwr(md + 2, switch_hi);
		dwr(sym("MEIO0430.MEIO_CMD"), 2);
		if (wait_for(sym("MEIO0430.MEIO_CMD"), 0, 1000)) { printf("MEIO cmd 2 not taken\n"); return 1; }
		printf("MEIO: codec up, switch banks %04x %04x (CW3 %04x CW4 %04x PIOPORT %04x ISPPCR2 %04x ISPPCR3 %04x)\n",
		       switch_lo, switch_hi, drd(sym("CDC16CW3")), drd(sym("CDC16CW4")), drd(sym("PIOPORT")),
		       drd(sym("ISPPCR2")), drd(sym("ISPPCR3")));
	}
	/* --poke ADDR=VAL (byte address, symbol names allowed) before linking */
	for (i = 0; i < npoke; i++) {
		char nm[80];
		unsigned int v;
		unsigned long a;
		const char *eq = strchr(pokes[i], '=');
		if (!eq || eq - pokes[i] >= (int)sizeof nm) { printf("bad --poke %s\n", pokes[i]); return 1; }
		memcpy(nm, pokes[i], eq - pokes[i]); nm[eq - pokes[i]] = 0;
		a = (nm[0] >= '0' && nm[0] <= '9') ? strtoul(nm, 0, 16) : sym(nm);
		v = strtoul(eq + 1, 0, 16);
		dwr(a, (unsigned short)v);
	}
	/* extra FM tasks on the CDDAC frame manager (--task NAME, repeatable) */
	for (i = 0; i < nextra; i++) {
		char k[80];
		unsigned long xd, xt;
		snprintf(k, sizeof k, "TASK.%s.dds", extra[i]); xd = sym(k);
		snprintf(k, sizeof k, "TASK.%s.tcb", extra[i]); xt = sym(k);
		snprintf(k, sizeof k, "TASK.%s.actv", extra[i]);
		dwr(xt + 0x0e, sym(k));
		dwr(xt + 0x0c, drd(fmcd + 0x18));
		dwr(fmcd + 0x18, xd);
		printf("%s linked (DDS %04lx)\n", extra[i], xd);
		if (health(extra[i])) return 1;
	}
	if (no_task) return 0;

	/* 5. CDDAC000 active on the frame manager */
	dds = sym("TASK.CDDAC000.dds");
	tcb = sym("TASK.CDDAC000.tcb");
	dwr(tcb + 0x0e, sym("TASK.CDDAC000.actv"));
	dwr(tcb + 0x0c, drd(fmcd + 0x18));
	dwr(fmcd + 0x18, dds);
	printf("CDDAC000 linked (DDS %04lx), ring %04lx..%04lx\n", dds, ring, ring + ringsz - 1);
	if (health("task linked")) {
		printf("  TCB:");
		for (i = 0; i < 8; i++) printf(" %04x", drd(tcb + 2 * i));
		printf("\n  FM block:");
		for (i = 0; i < 38; i++) printf(" %04x", drd(fmcd + 2 * i));
		printf("\n  VGPC: %04x %04x %04x %04x\n", drd(vgpc), drd(vgpc + 2), drd(vgpc + 4), drd(vgpc + 6));
		return 1;
	}

	/* --hold: leave everything linked and running, host does no streaming */
	if (hold) return 0;

	/* 6. stream */
	signal(SIGINT, onsig);
	signal(SIGTERM, onsig);
	/* CDDAC000 never wraps DPTR (it ignores SIZEVGPC and just adds 128 bytes
	   a frame), so the reservation is two halves: the ring and a mirror of
	   it. Every sample goes to both; when DPTR enters the mirror the host
	   pulls it back by half. A pull-back lost to a race with the DSP's own
	   update only means the DSP keeps reading identical mirror data until
	   the next poll. */
	{
		/* the mirror covers ~90 ms; keep telnetd and friends from
		   starving the feeder (the loop always sleeps, so FIFO is safe) */
		struct sched_param sp;
		sp.sched_priority = 50;
		if (sched_setscheduler(0, SCHED_FIFO, &sp))
			perror("sched_setscheduler");
	}
	half = ringsz / 2;
	w = 0;
	tlast = tfill = mtime();				/* host write offset in the ring (bytes) */
	while (!stop) {
		unsigned short dptr = drd(vgpc + 4);
		double tpoll = mtime();
		long pos = (long)dptr - (long)ring, freeb;
		unsigned short buf[512];
		int n = 0;
		if (getenv("MWTRACE") && tn < atoi(getenv("MWTRACE")))
			printf("trace %3d dptr %04x w %04lx\n", tn++, dptr, w);
		if (pos < 0 || pos >= (long)ringsz) {
			/* overran the mirror (host stalled): resync, one glitch */
			pos = (((long)dptr - (long)ring) & 0xffff) % (long)half;
			dwr(vgpc + 4, (unsigned short)(ring + pos));
			overruns++;
			if (getenv("MWSTALL"))
				fprintf(stderr, "overrun: %.0f ms since last poll (fill %.0f ms, sleep %.0f ms), dptr %04x\n",
					(tpoll - tlast) * 1000, (tfill - tlast) * 1000, (tpoll - tfill) * 1000, dptr);
		} else
		if (pos >= (long)half) {
			/* pull DPTR back by half. The DSP can overwrite our write
			   with its own update from the old value, so read it back
			   and retry; a lost pull-back used to run off the mirror. */
			int k;
			for (k = 0; k < 8; k++) {
				long p2;
				dwr(vgpc + 4, (unsigned short)(ring + pos - half));
				p2 = (long)drd(vgpc + 4) - (long)ring;
				if (p2 >= 0 && p2 < (long)half) { pos = p2; break; }
				if (p2 >= (long)half && p2 < (long)ringsz) pos = p2;
			}
			if (k == 8) pos -= half;
			else if (k) retries += k;
			wraps++;
		}
		freeb = (pos - (long)w - 4 + (long)half) % (long)half;
		/* refill in pieces of at most ~23 ms so DPTR gets checked often
		   (a full half-ring refill over ISA took up to 70 ms) */
		capped = 0;
		if (freeb > 4096) { freeb = 4096; capped = 1; }
		while (freeb >= 4) {
			short L, R;
			if (done || !next_frame(&L, &R)) {
				done = 1;
				L = R = 0;
				tail += 4;
			}
			buf[n++] = (unsigned short)L;
			buf[n++] = (unsigned short)R;
			freeb -= 4;
			frames++;
			if (w + n * 2 >= half || n == 512 || freeb < 4) {
				mw_dwrite(base, (ring + w) / 2, buf, n);
				/* the DSP only reads the start of the mirror before
				   it is pulled back, so only that part is copied */
				if (w < MIRROR) {
					unsigned long m = n * 2 > MIRROR - w ? MIRROR - w : n * 2;
					mw_dwrite(base, (ring + half + w) / 2, buf, m / 2);
				}
				w += n * 2;
				if (w >= half) w = 0;
				n = 0;
			}
		}
		if (done && tail >= (int)half) break;
		if (seconds && frames >= (unsigned long)seconds * 44100) done = 1;
		tfill = mtime();
		tlast = tpoll;
		if (capped && ++ncap < 8) continue;	/* more to fill: poll again now */
		ncap = 0;
		usleep(5000);
		if (verbose && ++ticks % 100 == 0)
		{
			unsigned short db[64];
			int k, peak = 0;
			mw_dread(base, sym("CDDACBUF") / 2, db, 64);
			for (k = 0; k < 64; k++) {
				int v = (short)db[k];
				if (v < 0) v = -v;
				if (v > peak) peak = v;
			}
			printf("dptr %04x w %04lx wraps %lu overruns %lu DONERT %04x ERRIDENT %04x DACBUF peak %d\n",
			       dptr, w, wraps, overruns, drd(sym("DONERT")), drd(sym("ERRIDENT")), peak);
		}
	}

	/* leave the DSP running, silent: empty CDDAC000's input list */
	dwr(sym("MWBI0401.FIRSTDAC"), 0);
	printf("done, %lu frames written, %lu wraps, %lu overruns, %lu pull-back retries\n", frames, wraps, overruns, retries);
	return 0;
}
