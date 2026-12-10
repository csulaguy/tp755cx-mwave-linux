/* mwsyn - play a MIDI file on IBM's DSP wavetable synth (SYN22K).
 *
 * The DSP does the synthesis; the host only loads samples into a DMA
 * buffer (mwdma module) and writes voice control blocks (VCBs).
 * Run after `mwplay ... syn.img --hold --task SYN22K` and `mwdmat cascade`:
 *
 *   mwsyn [-n VOICES] [-v VOLUME%] [-d SAMPLEDIR] [-s SYMFILE] FILE.MID
 *
 * Samples: IBM's 22050 Hz instrument WAVs, halved to 11025 Hz (SYN22K plays
 * 11025 Hz sources at pitch 0 and fetches at most 12 words a tick, so it
 * can't pitch a source up more than ~7 semitones). Every melodic channel
 * uses the piano set for now; channel 10 is skipped.
 *
 * VCB (0x28 words), word offsets: +0 next VCB (byte addr), +1 level,
 * +3 0x100, +5 pitch (0x1000/octave, 0 = source rate), +8/+9 PFT phys
 * address, +0xA entries before the loop, +0xB/+0xC loop PFT address,
 * +0xD loop entries, +0xE command (0x1C on, 0 off; DSP clears),
 * +0xF DMA buffer word address | 0x8000. GLOBAL+0 = first VCB,
 * GLOBAL+0xA bytes = "commands pending" flag.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/io.h>
#include <sys/mman.h>
#include <sys/time.h>
#include "mwhw.h"

#define BASE 0x4e30
#define MAXV 16
#define VCBW 0x28

static int nsym;
static char symname[4096][48];
static unsigned long symval[4096];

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
	while (nsym < 4096 && fscanf(f, "%127s %lx", n, &v) == 2) {
		strncpy(symname[nsym], n, 47);
		symval[nsym++] = v;
	}
	fclose(f);
}

static void dwr(unsigned long b, unsigned short v) { mw_dwrite(BASE, b / 2, &v, 1); }
static unsigned short drd(unsigned long b) { unsigned short v; mw_dread(BASE, b / 2, &v, 1); return v; }

/* ---------------- DMA buffer and samples ---------------- */
static unsigned long phys, size;
static short *buf;
static unsigned long npft, ndata = 2048;	/* words: PFT pool in page 0, data after */

struct smp { unsigned long pft; int nent, loopent, loopn, root, fine, lo, hi; };
static struct smp bank[64];
static int nbank;

static unsigned long le32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned long)p[3] << 24; }

static int pft_add(long from, long to)	/* data words [from,to) relative to the sample start */
{
	int n = 0;
	while (from < to) {
		unsigned long a = phys + 2 * (ndata + from);
		long w = (4096 - (a & 4095)) / 2;
		if (w > to - from) w = to - from;
		buf[3 * npft] = (short)(a & 0xffff); buf[3 * npft + 1] = (short)(a >> 16); buf[3 * npft + 2] = (short)w;
		npft++; n++; from += w;
	}
	return n;
}

static int load_wav(const char *fn)
{
	FILE *f = fopen(fn, "rb");
	static unsigned char w[1 << 18];
	unsigned char *p, *c, *d = 0;
	long n, len = 0, ls = 0, le = 0, i, m, a, z;
	struct smp s;
	short *o;
	if (!f) return -1;
	n = fread(w, 1, sizeof w, f); fclose(f);
	if (n < 12 || memcmp(w, "RIFF", 4)) return -1;
	memset(&s, 0, sizeof s);
	s.root = 60; s.hi = 127;
	for (p = w + 12; p + 8 <= w + n; p = c + le32(p + 4) + (le32(p + 4) & 1)) {
		unsigned long cl = le32(p + 4);
		c = p + 8;
		if (c + cl > w + n) cl = w + n - c;
		if (!memcmp(p, "inst", 4) && cl >= 7) { s.root = c[0]; s.fine = (signed char)c[1]; s.lo = c[3]; s.hi = c[4]; }
		else if (!memcmp(p, "cue ", 4) && cl >= 4) {
			unsigned long k = le32(c), j;
			for (j = 0; j < k && 4 + 24 * j + 24 <= cl; j++) {
				unsigned char *q = c + 4 + 24 * j;
				if (!memcmp(q + 4, "sust", 4) || j == 1) ls = le32(q + 20);
				if (j == 2) le = le32(q + 20);
			}
		} else if (!memcmp(p, "data", 4)) { d = c; len = cl / 2; }
	}
	if (!d) return -1;
	if (le > len) le = len;
	if (le <= ls + 1) ls = le = 0;
	m = (len + 1) / 2;
	ls /= 2; le /= 2;
	if (ndata + m + 512 + 16 > size / 2 || npft + 64 > 2048 / 3 || nbank >= 64) { fprintf(stderr, "bank full at %s\n", fn); return -1; }
	o = buf + ndata;
	for (i = 0; i < m; i++) {
		long j = 2 * i, x = (short)(d[2 * j] | d[2 * j + 1] << 8), l = x, r = x;
		if (j > 0) l = (short)(d[2 * j - 2] | d[2 * j - 1] << 8);
		if (j + 1 < len) r = (short)(d[2 * j + 2] | d[2 * j + 3] << 8);
		o[i] = (short)((l + 2 * x + r) / 4);
	}
	if (le > ls + 1) {	/* unroll short loops to >= 256 words */
		long L = le - ls, k = (256 + L - 1) / L;
		for (i = le; i < ls + k * L; i++) o[i] = o[i - L];
		le = ls + k * L; a = ls; z = le;
	} else {		/* one-shot: loop on 16 words of silence */
		for (i = m; i < m + 16; i++) o[i] = 0;
		a = m; z = m + 16;
	}
	s.pft = phys + 6 * npft;
	s.loopent = pft_add(0, a);
	s.loopn = pft_add(a, z);
	s.nent = s.loopent + s.loopn;
	ndata += (z + 1) & ~1L;
	bank[nbank++] = s;
	return 0;
}

static void load_bank(const char *dir, const char *prefix)
{
	DIR *dd = opendir(dir);
	struct dirent *e;
	char fn[512];
	if (!dd) { perror(dir); exit(1); }
	while ((e = readdir(dd)))
		if (!strncmp(e->d_name, prefix, strlen(prefix))) {
			sprintf(fn, "%s/%s", dir, e->d_name);
			load_wav(fn);
		}
	closedir(dd);
}

static struct smp *pick(int key)
{
	int i, best = -1, bd = 999;
	for (i = 0; i < nbank; i++) {
		int dd;
		if (key >= bank[i].lo && key <= bank[i].hi) return &bank[i];
		dd = key < bank[i].root ? bank[i].root - key : key - bank[i].root;
		if (bank[i].root > key + 7) dd += 100;	/* can't pitch up far: prefer samples above */
		if (dd < bd) { bd = dd; best = i; }
	}
	return best < 0 ? 0 : &bank[best];
}

/* ---------------- voices ---------------- */
static int nv = 8;
static long gain = 0x7fff;	/* full-scale voice level (IBM clamps the level field to 0..0x7fff) */
static unsigned long vcb0, dbuf, global;
struct voice { int on, chan, key, sus; unsigned long age; };
static struct voice vo[MAXV];
static unsigned long agec;
static int errseen;
static double laststart;
static double now(void);
static int chvol[16], chexpr[16], chsus[16];

/* GLOBAL+0xA: "VCBs changed". The DSP doesn't clear it while voices run,
   so don't wait on it (on 2.2 every usleep is a 10 ms tick). */
static int pending;
static void kick(void) { pending = 1; }	/* batched: flush() once per MIDI tick */
static void flush(void)
{
	if (pending) dwr(global + 0xa, 1);
	pending = 0;
}

/* key up, as IBM's driver does it: envelope field +2 := release rate (+4,
   0x100); the voice keeps running and fades. Command 0 is a hard stop. */
static void voice_release(int i)
{
	dwr(vcb0 + 2 * VCBW * i + 4, 0x100);
	vo[i].on = 0;
}

static void voice_off(int i)
{
	dwr(vcb0 + 2 * VCBW * i + 0x1c, 0);
	vo[i].on = 0;
}

static void note_off(int c, int k)
{
	int i;
	for (i = 0; i < nv; i++)
		if (vo[i].on && vo[i].chan == c && vo[i].key == k) {
			if (chsus[c]) vo[i].sus = 1;
			else voice_release(i);
		}
}

static void note_on(int c, int k, int vel)
{
	int i, v = -1;
	unsigned long oldest = ~0UL;
	unsigned short b[15];
	struct smp *s;
	long pc, lvl;
	if (c == 9) return;
	if (vel == 0) { note_off(c, k); return; }
	if (!(s = pick(k))) return;
	for (i = 0; i < nv; i++)
		if (vo[i].on && vo[i].chan == c && vo[i].key == k) { v = i; break; }
	if (v < 0) for (i = 0; i < nv; i++) if (!vo[i].on && vo[i].age < oldest) { oldest = vo[i].age; v = i; }
	oldest = ~0UL;
	if (v < 0) for (i = 0; i < nv; i++) if (vo[i].age < oldest) { oldest = vo[i].age; v = i; }
	pc = ((long)(k - s->root) * 100 - s->fine) * 4096 / 1200;
	if (pc > 0x0a00) pc = 0x0a00;	/* SYN22K's fetch limit */
	lvl = (long)gain * vel / 127 * chvol[c] / 127 * chexpr[c] / 127;
	if (lvl > 0x7fff) lvl = 0x7fff;
	memset(b, 0, sizeof b);
	b[0] = (unsigned short)lvl;
	b[2] = 0x100;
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
	mw_dwrite(BASE, (vcb0 + 2 * VCBW * v) / 2 + 1, b, 15);
	dwr(global + 0xa, 1);
	laststart = now();
	vo[v].on = 1; vo[v].chan = c; vo[v].key = k; vo[v].sus = 0; vo[v].age = ++agec;
	if (!errseen && drd(0x158)) {
		int n = 0;
		for (i = 0; i < nv; i++) n += vo[i].on;
		errseen = 1;
		fprintf(stderr, "ERRIDENT %04x at note %lu (%d voices on)\n", drd(0x158), agec, n);
	}
}

static void all_off(void)
{
	int i;
	for (i = 0; i < nv; i++) voice_off(i);
	kick();
}

static volatile int stop;
static void onsig(int s) { (void)s; stop = 1; }

/* ---------------- MIDI ---------------- */
struct trk { unsigned char *p, *end; int run, done; unsigned long next; };

static unsigned long vlq(unsigned char **pp)
{
	unsigned long v = 0;
	unsigned char *p = *pp;
	do v = (v << 7) | (*p & 0x7f); while (*p++ & 0x80);
	*pp = p;
	return v;
}
static unsigned long be32(unsigned char *p) { return ((unsigned long)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }

static double now(void) { struct timeval t; gettimeofday(&t, 0); return t.tv_sec + t.tv_usec / 1e6; }

static void control(int c, int n, int v)
{
	int i;
	switch (n) {
	case 7: chvol[c] = v; break;
	case 11: chexpr[c] = v; break;
	case 64:
		chsus[c] = v >= 64;
		if (!chsus[c]) {
			for (i = 0; i < nv; i++)
				if (vo[i].on && vo[i].chan == c && vo[i].sus) voice_release(i);
			kick();
		}
		break;
	case 120: case 123:
		for (i = 0; i < nv; i++) if (vo[i].on && vo[i].chan == c) voice_release(i);
		kick();
		break;
	}
}

static int play_midi(const char *fn)
{
	FILE *f = fopen(fn, "rb");
	static unsigned char mb[1 << 20];
	long len;
	int ntrk, div, i, notes = 0;
	struct trk t[64];
	unsigned char *p;
	unsigned long tick = 0, tempo = 500000;
	double tt = 0, t0;
	if (!f) { perror(fn); return 1; }
	len = fread(mb, 1, sizeof mb, f);
	fclose(f);
	if (len < 14 || memcmp(mb, "MThd", 4)) { fprintf(stderr, "%s: not a MIDI file\n", fn); return 1; }
	ntrk = (mb[10] << 8) | mb[11];
	div = (mb[12] << 8) | mb[13];
	if (div & 0x8000) { fprintf(stderr, "SMPTE time not supported\n"); return 1; }
	p = mb + 8 + be32(mb + 4);
	if (ntrk > 64) ntrk = 64;
	for (i = 0; i < ntrk && p + 8 <= mb + len; i++) {
		unsigned long l = be32(p + 4);
		t[i].p = p + 8; t[i].end = p + 8 + l;
		if (t[i].end > mb + len) t[i].end = mb + len;
		t[i].run = 0; t[i].done = 0;
		t[i].next = vlq(&t[i].p);
		p += 8 + l;
	}
	ntrk = i;
	for (i = 0; i < 16; i++) { chvol[i] = 100; chexpr[i] = 127; chsus[i] = 0; }
	t0 = now();
	while (!stop) {
		int k = -1, st, c;
		unsigned long best = ~0UL;
		for (i = 0; i < ntrk; i++)
			if (!t[i].done && t[i].next < best) { best = t[i].next; k = i; }
		if (k < 0) break;
		if (best > tick) {
			double w;
			flush();
			tt += (double)(best - tick) * tempo / 1e6 / div;
			tick = best;
			w = t0 + tt - now();
			if (w > 0) usleep((unsigned long)(w * 1e6));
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
			p += vlq(&p);
		} else {
			t[k].run = st;
			switch (st & 0xf0) {
			case 0x80: note_off(c, p[0]); p += 2; break;
			case 0x90: note_on(c, p[0], p[1]); if (p[1]) notes++; p += 2; break;
			case 0xa0: case 0xe0: p += 2; break;
			case 0xb0: control(c, p[0], p[1]); p += 2; break;
			case 0xc0: case 0xd0: p += 1; break;
			default: p++; break;
			}
		}
		t[k].p = p;
		if (!t[k].done) {
			if (p >= t[k].end) t[k].done = 1;
			else t[k].next += vlq(&t[k].p);
		}
	}
	flush();
	usleep(1500000);
	all_off();
	flush();
	fprintf(stderr, "%d notes, %.1f s, ERRIDENT %04x\n", notes, now() - t0, drd(0x158));
	return 0;
}

int main(int argc, char **argv)
{
	const char *dir = "/opt/mwave/samples", *symf = "/root/mw2/syn.sym";
	FILE *f;
	int i, fd;
	unsigned short z[VCBW];
	while (argc > 2 && argv[1][0] == '-') {
		if (!strcmp(argv[1], "-n")) nv = atoi(argv[2]);
		else if (!strcmp(argv[1], "-d")) dir = argv[2];
		else if (!strcmp(argv[1], "-s")) symf = argv[2];
		else if (!strcmp(argv[1], "-v")) gain = 0x7fffL * atoi(argv[2]) / 100;
		argc -= 2; argv += 2;
	}
	if (argc < 2) { fprintf(stderr, "usage: mwsyn [-n VOICES] [-v VOLUME%] [-d SAMPLEDIR] [-s SYMFILE] FILE.MID\n"); return 2; }
	if (nv < 1) nv = 1;
	if (nv > MAXV) nv = MAXV;
	load_syms(symf);
	vcb0 = sym("RES.VCB0"); dbuf = sym("RES.DBUF"); global = sym("SYN22K.GLOBAL");
	if (sym("RES.VCB0.size") < 0x50UL * nv || sym("RES.DBUF.size") < 0x80UL * nv) {
		fprintf(stderr, "image reserves too few VCBs/DMA buffers for %d voices\n", nv);
		return 1;
	}
	if (iopl(3)) { perror("iopl"); return 1; }
	f = fopen("/proc/mwdma", "r");
	if (!f || fscanf(f, "%lx %lx", &phys, &size) != 2) { fprintf(stderr, "mwdma module not loaded\n"); return 1; }
	fclose(f);
	fd = open("/dev/mem", O_RDWR);
	buf = mmap(0, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, phys);
	if (fd < 0 || buf == MAP_FAILED) { perror("/dev/mem"); return 1; }
	load_bank(dir, "PIANO");
	load_bank(dir, "PIAN2");
	fprintf(stderr, "%d samples, %lu PFT entries, %lu KB of %lu used\n", nbank, npft, ndata * 2 / 1024, size / 1024);
	/* voices: zeroed and linked, CPU budget for SYN22K = 0xAF + 0x174 a voice */
	memset(z, 0, sizeof z);
	for (i = 0; i < nv; i++) {
		z[0] = (unsigned short)(i + 1 < nv ? vcb0 + 2 * VCBW * (i + 1) : 0);
		mw_dwrite(BASE, (vcb0 + 2 * VCBW * i) / 2, z, VCBW);
	}
	dwr(sym("TASK.SYN22K.tcb"), (unsigned short)(0xaf + 0x174 * nv));
	dwr(global, (unsigned short)vcb0);
	if (getenv("STRIDE")) {	/* DMA packet allowance, as IBM's CHANGEDMA per voice: PACKET*n | MAXPAK<<11 */
		unsigned short st = (unsigned short)((3 * nv) | (2 << 11));
		for (i = 0; i < 3; i++) dwr(sym("STRIDE") + 2 * i, st);
		fprintf(stderr, "STRIDE[0..2] = %04x\n", st);
	}
	signal(SIGINT, onsig); signal(SIGTERM, onsig);
	play_midi(argv[1]);
	all_off();
	flush();
	return 0;
}
