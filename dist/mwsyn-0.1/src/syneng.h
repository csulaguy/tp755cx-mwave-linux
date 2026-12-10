/* syneng.h - host side of IBM's DSP wavetable synth (SYN22K), shared by
 * mwsyn (command-line player) and mwtrk (tracker UI). Include once.
 *
 * The DSP does the synthesis; the host loads samples into a DMA buffer
 * (mwdma module) and writes voice control blocks (VCBs).
 *
 * Samples: IBM's 22050 Hz instrument WAVs, halved to 11025 Hz (SYN22K plays
 * 11025 Hz sources at pitch 0 and fetches at most 12 words a tick, so it
 * can't pitch a source up more than ~7 semitones).
 *
 * VCB (0x28 words), word offsets: +0 next VCB (byte addr), +1 level
 * (0..0x7fff), +2 envelope rate (0 hold; key up = +3), +3 release rate
 * (0x100), +5 pitch (0x1000/octave, 0 = source rate), +8/+9 PFT phys
 * address, +0xA entries before the loop, +0xB/+0xC loop PFT address,
 * +0xD loop entries, +0xE command (0x1C on, 0 hard stop), +0xF DMA buffer
 * word address | 0x8000. GLOBAL+0 = first VCB, GLOBAL+0xA bytes = "VCBs
 * changed" flag.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/io.h>
#include <sys/mman.h>
#include <sys/time.h>
#include "mwhw.h"

#define SYN_BASE 0x4e30
#define SYN_MAXV 16
#define VCBW 0x28

static int syn_nodsp;			/* UI testing without hardware */
static char syn_err[160];		/* last error, for callers with a UI */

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

static double now(void) { struct timeval t; gettimeofday(&t, 0); return t.tv_sec + t.tv_usec / 1e6; }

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
	if (ndata + m + 512 + 16 > size / 2 || npft + 64 > 2048 / 3 || nbank >= 64) return -1;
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
	if (!dd) return;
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
static long gain = 0x7fff;		/* master: full-scale voice level */
static int chgain[16] = {100,100,100,100,100,100,100,100,100,100,100,100,100,100,100,100};	/* mixer, % */
static int chmute[16];			/* mixer mute (note-ons dropped) */
static int transpose;			/* semitones */
static unsigned long vcb0, dbuf, global;
struct voice { int on, chan, key, vel, sus; unsigned long age; };
static struct voice vo[SYN_MAXV];
static unsigned long agec;
static unsigned short errident;		/* first nonzero DSP error seen */
static double laststart;
static int chvol[16], chexpr[16], chsus[16];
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

static long voice_level(int c, int vel)
{
	long l = gain * vel / 127 * chvol[c] / 127 * chexpr[c] / 127 * chgain[c] / 100;
	return l > 0x7fff ? 0x7fff : l;
}

/* key up, as IBM's driver does it: envelope field +2 := release rate (+3,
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

static void syn_note_off(int c, int k)
{
	int i;
	k += transpose;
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
	if (c == 9 || chmute[c]) return;
	k += transpose;
	if (k < 0 || k > 127 || !(s = pick(k))) return;
	for (i = 0; i < nv; i++)
		if (vo[i].on && vo[i].chan == c && vo[i].key == k) { v = i; break; }
	if (v < 0) for (i = 0; i < nv; i++) if (!vo[i].on && vo[i].age < oldest) { oldest = vo[i].age; v = i; }
	oldest = ~0UL;
	if (v < 0) for (i = 0; i < nv; i++) if (vo[i].age < oldest) { oldest = vo[i].age; v = i; }
	pc = ((long)(k - s->root) * 100 - s->fine) * 4096 / 1200;
	if (pc > 0x0a00) pc = 0x0a00;	/* SYN22K's fetch limit */
	memset(b, 0, sizeof b);
	b[0] = (unsigned short)voice_level(c, vel);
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
	dwrn(vcb0 + 2 * VCBW * v + 2, b, 15);
	dwr(global + 0xa, 1);
	laststart = now();
	vo[v].on = 1; vo[v].chan = c; vo[v].key = k; vo[v].vel = vel; vo[v].sus = 0; vo[v].age = ++agec;
	notes_played++;
	if (!errident) errident = drd(0x158);
}

/* mixer change: rewrite the level of the channel's sounding voices */
static void syn_relevel(int c)
{
	int i;
	for (i = 0; i < nv; i++)
		if (vo[i].on && vo[i].chan == c) dwr(vcb0 + 2 * VCBW * i + 2, (unsigned short)voice_level(c, vo[i].vel));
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
	for (i = 0; i < 16; i++) { chvol[i] = 100; chexpr[i] = 127; chsus[i] = 0; }
}

static void syn_control(int c, int n, int v)
{
	int i;
	switch (n) {
	case 7: chvol[c] = v; syn_relevel(c); break;
	case 11: chexpr[c] = v; syn_relevel(c); break;
	case 64:
		chsus[c] = v >= 64;
		if (!chsus[c])
			for (i = 0; i < nv; i++)
				if (vo[i].on && vo[i].chan == c && vo[i].sus) voice_release(i);
		break;
	case 120: case 123: syn_release_chan(c); break;
	case 121: chvol[c] = 100; chexpr[c] = 127; chsus[c] = 0; break;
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
		size = 65536; phys = 0x700000;
		buf = calloc(1, size);
		load_bank(dir, "PIANO"); load_bank(dir, "PIAN2");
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
	if (!f || fscanf(f, "%lx %lx", &phys, &size) != 2) { sprintf(syn_err, "mwdma module not loaded"); if (f) fclose(f); return -1; }
	fclose(f);
	fd = open("/dev/mem", O_RDWR);
	buf = fd < 0 ? MAP_FAILED : mmap(0, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, phys);
	if (buf == MAP_FAILED) { sprintf(syn_err, "can't map /dev/mem"); return -1; }
	load_bank(dir, "PIANO");
	load_bank(dir, "PIAN2");
	if (!nbank) { sprintf(syn_err, "no samples in %s", dir); return -1; }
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

/* send one parsed event to the synth */
static void syn_event(const struct mev *e)
{
	int c = e->st & 15;
	switch (e->st & 0xf0) {
	case 0x80: syn_note_off(c, e->a); break;
	case 0x90: syn_note_on(c, e->a, e->b); break;
	case 0xb0: syn_control(c, e->a, e->b); break;
	}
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
