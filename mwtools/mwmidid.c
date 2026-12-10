/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/* mwmidid - the user-space half of the OSS MIDI port (mwmidi.o): reads the MIDI
 * bytes that the OSS sequencer, /dev/music or a /dev/midi writer sends, and
 * plays them on IBM's DSP wavetable synth (SYN22K).
 *
 *   mwmidid [-n VOICES] [-k BUFFER_KB] [-d SAMPLEDIR] [-s SYMFILE] [-q QUEUEDEV] [-f]
 *
 * A sequencer program can pick any instrument at any time, so a whole General
 * MIDI bank is loaded up front: first one sample for every program (the zone
 * around middle C), every drum, and a high one per program (a decimated copy)
 * so every note is reachable in tune; then the remaining zones, most-used
 * range first, as far as the DMA buffer (mwdma kb=2048) goes.
 *
 * The synth is shared with mwtrk/mwmidi through mwsynctl's owner lock. After
 * IDLE seconds without MIDI and with every voice silent, mwmidid lets go of
 * it at once if a player asks (mwsynctl sends SIGUSR1), else after IDLE
 * seconds without MIDI and with every voice silent. The next MIDI byte takes
 * it back (and reloads the bank, since a player may have used the buffer
 * meanwhile). While a player owns the synth, MIDI input is dropped.
 * Runs in the background unless -f. Started by mwpcmctl up.
 */
#include <stdarg.h>
#include "syneng.h"
#include <signal.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>

#define SYNCTL "/opt/mwave/syn/mwsynctl"
#define IDLE 10.0

static const char *dir = "/opt/mwave/samples", *symf = "/opt/mwave/syn/syni.sym", *qdev = "/dev/mwmidiq";
static volatile int stop, yield;
static int owned, inited, loaded;
static void onsig(int s) { (void)s; stop = 1; }
static void onusr1(int s) { (void)s; yield = 1; }	/* mwsynctl: a player wants the synth */

static void logm(const char *fmt, ...)
{
	va_list ap;
	FILE *f = fopen("/var/log/mwmidid.log", "a");
	if (!f) return;
	va_start(ap, fmt);
	vfprintf(f, fmt, ap);
	va_end(ap);
	fputc('\n', f);
	fclose(f);
}

static int synctl(const char *what)
{
	char cmd[256];
	sprintf(cmd, "%s %s %d >/dev/null 2>&1", SYNCTL, what, (int)getpid());
	return system(cmd);
}

/* The processed bank (8-bit, decimated, with its PFT) takes ~36 s to build on
 * a P75, so it is cached: valid while mwdma keeps the same blocks. */
#ifndef CACHE
#define CACHE "/var/cache/mwmidid.bank"
#endif
#define CMAGIC 0x4d574d32UL	/* bump when the bank recipe changes */
/* The bank was built in buffer pages that may now sit at other physical
 * addresses (mwdma reloaded, a reboot). Pages map 1:1 by buffer offset, so
 * every PFT entry and sample pointer is moved from the old block list to the
 * current one. */
static unsigned long oldbp[MAXBLK], oldbl[MAXBLK];
static int oldnb;
static long old_off(unsigned long a)
{
	unsigned long off = 0;
	int i;
	for (i = 0; i < oldnb; i++) {
		if (a >= oldbp[i] && a < oldbp[i] + oldbl[i]) return off + (a - oldbp[i]);
		off += oldbl[i];
	}
	return -1;
}
static int relocate(void)
{
	int i, j;
	for (i = 0; i < nbank; i++) {
		long o = old_off(bank[i].pft);
		if (o < 0 || (unsigned long)o >= size) return -1;
		bank[i].pft = phys_at(o);
		for (j = 0; j < bank[i].nent; j++) {
			unsigned short *e = (unsigned short *)buf + o / 2 + 3 * j;
			long d = old_off(e[0] | (unsigned long)e[1] << 16);
			unsigned long a;
			if (d < 0 || (unsigned long)d >= size) return -1;
			a = phys_at(d);
			e[0] = (unsigned short)(a & 0xffff); e[1] = (unsigned short)(a >> 16);
		}
	}
	return 0;
}
static int cache_save(void)
{
	FILE *f = fopen(CACHE ".new", "wb");
	unsigned long m = CMAGIC;
	int ok;
	if (!f) return -1;
	ok = fwrite(&m, sizeof m, 1, f) == 1 && fwrite(&nblk, sizeof nblk, 1, f) == 1 &&
	     fwrite(blkphys, sizeof blkphys[0], nblk, f) == (size_t)nblk && fwrite(blklen, sizeof blklen[0], nblk, f) == (size_t)nblk &&
	     fwrite(&pft_pages, sizeof pft_pages, 1, f) == 1 && fwrite(&nbank, sizeof nbank, 1, f) == 1 &&
	     fwrite(&npft, sizeof npft, 1, f) == 1 && fwrite(&ndata, sizeof ndata, 1, f) == 1 &&
	     fwrite(bank, sizeof bank[0], nbank, f) == (size_t)nbank && fwrite(zbank, sizeof zbank, 1, f) == 1 &&
	     fwrite(buf, 2, ndata, f) == ndata;
	if (fclose(f) || !ok) { unlink(CACHE ".new"); return -1; }
	return rename(CACHE ".new", CACHE);
}
static int cache_load(void)
{
	FILE *f = fopen(CACHE, "rb");
	unsigned long m, nd;
	int pp, nbk;
	if (!f) return -1;
	if (fread(&m, sizeof m, 1, f) != 1 || m != CMAGIC || fread(&oldnb, sizeof oldnb, 1, f) != 1 || oldnb < 1 || oldnb > MAXBLK ||
	    fread(oldbp, sizeof oldbp[0], oldnb, f) != (size_t)oldnb || fread(oldbl, sizeof oldbl[0], oldnb, f) != (size_t)oldnb ||
	    fread(&pp, sizeof pp, 1, f) != 1 || pp != pft_pages || fread(&nbk, sizeof nbk, 1, f) != 1 || nbk > MAXBANK ||
	    fread(&npft, sizeof npft, 1, f) != 1 || fread(&nd, sizeof nd, 1, f) != 1 || nd * 2 > size ||
	    fread(bank, sizeof bank[0], nbk, f) != (size_t)nbk || fread(zbank, sizeof zbank, 1, f) != 1 ||
	    fread(buf, 2, nd, f) != nd) {
		fclose(f);
		nbank = 0;
		return -1;
	}
	fclose(f);
	nbank = nbk; ndata = nd;
	if ((oldnb != nblk || memcmp(oldbp, blkphys, nblk * sizeof oldbp[0]) || memcmp(oldbl, blklen, nblk * sizeof oldbl[0]))
	    && (relocate() || cache_save())) { nbank = 0; return -1; }
	return 0;
}

/* the general-purpose set: first every program's middle-C sample, then a high
   one (a decimated copy, small) so the whole range is reachable in tune:
   SYN22K pitches down 3 octaves but up only 7 semitones; then every drum;
   then the rest, nearest the middle first */
static void gm_needs(void)
{
	int pg, k;
	memset(syn_need, 0, sizeof syn_need);
	for (pg = 0; pg < 128; pg++)
		for (k = 21; k <= 108; k++) {
			int w = 200 - 4 * (k > 62 ? k - 62 : 62 - k);
			syn_need[pg][k] = w > 1 ? w : 1;
		}
	for (pg = 0; pg < 128; pg++) { syn_need[pg][60] = 1000000; syn_need[pg][96] = 900000; }
	for (k = 27; k <= 87; k++) syn_need[128][k] = 950000;
}

static int acquire(void);
static void ready(int id)
{
	FILE *f = fopen(MW_READY ".new", "w");
	if (!f) return;
	fprintf(f, "%d\n", id);
	if (fclose(f) == 0) rename(MW_READY ".new", MW_READY);
}

/* a player's song preload (see mwcommon.h): its exact samples first, the
   general set after them in what room is left */
static void preload(const unsigned char *p, int n)
{
	int i, missing = 0, pairs = 0, id;
	double t = now();
	if (n < 6 || p[0] != 0x7d || p[1] != 'M' || p[2] != 'W' || p[3] != 1) return;
	id = p[4];
	if (!owned && acquire()) { ready(id); return; }
	for (i = 5; i + 3 < n; i += 4) {
		int pg = p[i] << 7 | p[i + 1];
		if (pg <= 128 && zbank[pg][p[i + 2] & 127] < 0) missing++;
		pairs++;
	}
	if (missing) {
		gm_needs();
		for (i = 5; i + 3 < n; i += 4) {
			int pg = p[i] << 7 | p[i + 1];
			if (pg <= 128) syn_need[pg][p[i + 2] & 127] = 2000000L + p[i + 3];
		}
		syn_all_off();
		syn_load_needed();
		loaded = 2;	/* not the general set: don't save it as that */
		logm("song preload: %d notes (%d not loaded), bank now %d samples, %.1f s", pairs, missing, nbank, now() - t);
	}
	ready(id);
}

/* boot-time progress on the console (mwmidid -p, before it detaches) */
static FILE *prog;
static void show_progress(int done, int total)
{
	int i, w = 30, f = total ? done * w / total : w;
	if (!prog) return;
	fprintf(prog, "\r  wavetable samples: [");
	for (i = 0; i < w; i++) fputc(i < f ? '#' : '.', prog);
	fprintf(prog, "] %3d/%d", done, total);
	fflush(prog);
}

static void load_gm_bank(void)
{
	double t = now();
	syn_all_off();
	if (!cache_load()) {
		loaded = 1;
		if (prog) fprintf(prog, "  wavetable samples: %d (%lu KB) from cache\n", nbank, ndata * 2 / 1024);
		logm("GM bank from cache: %d samples, %lu KB, %.1f s", nbank, ndata * 2 / 1024, now() - t);
		return;
	}
	gm_needs();
	syn_all_off();
	if (prog) fprintf(prog, "  building the General MIDI bank (first start; cached afterwards)\n");
	syn_progress = show_progress;
	syn_load_needed();
	syn_progress = 0;
	if (prog) fprintf(prog, "\n  wavetable samples: %d (%lu KB) in RAM\n", nbank, ndata * 2 / 1024);
	loaded = 1;
	logm("GM bank: %d samples, %lu of %lu KB, %.1f s%s", nbank, ndata * 2 / 1024, size / 1024, now() - t,
	     cache_save() ? " (cache not saved)" : "");
}

/* take the synth (from idle or a finished player); 0 = ours */
static int acquire(void)
{
	if (owned) return 0;
	if (synctl("up")) return -1;
	owned = 1;
	if (!inited) {
		if (syn_init(symf, dir)) { logm("syn_init: %s", syn_err); synctl("down"); owned = 0; return -1; }
		inited = 1;
	} else {
		/* a player relinked the voices and reused the buffer */
		int i;
		unsigned short z[VCBW];
		memset(z, 0, sizeof z);
		for (i = 0; i < nv; i++) {
			z[0] = (unsigned short)(i + 1 < nv ? vcb0 + 2 * VCBW * (i + 1) : 0);
			dwrn(vcb0 + 2 * VCBW * i, z, VCBW);
		}
		dwr(sym("TASK.SYN22K.tcb"), (unsigned short)(0xaf + 0x174 * nv));
		dwr(global, (unsigned short)vcb0);
	}
	syn_reset_chans();
	load_gm_bank();
	logm("synth acquired");
	return 0;
}

static void release(void)
{
	if (!owned) return;
	syn_all_off();
	syn_flush();
	synctl("down");
	owned = 0; loaded = 0;
	logm("synth released (idle)");
}

static int sounding(void)
{
	int i;
	double t = now();
	for (i = 0; i < nv; i++) if (vo[i].on || vo[i].until > t) return 1;
	return 0;
}

/* ---- MIDI byte stream -> events ---- */
static unsigned char run, d[2];
static int nd, need, sysex;
static unsigned char sx[4096];
static int nsx;

static void midi_byte(unsigned char c)
{
	struct mev e;
	if (c >= 0xf8) {			/* real time */
		if (c == 0xff) { syn_all_off(); syn_reset_chans(); }
		return;
	}
	if (c == 0xf0) { sysex = 1; nsx = 0; return; }
	if (c == 0xf7) { if (sysex) preload(sx, nsx); sysex = 0; return; }
	if (sysex && !(c & 0x80)) { if (nsx < (int)sizeof sx) sx[nsx++] = c; return; }
	if (c & 0x80) {
		sysex = 0;
		if (c >= 0xf0) { run = 0; return; }	/* system common: ignored */
		run = c; nd = 0;
		need = (c & 0xf0) == 0xc0 || (c & 0xf0) == 0xd0 ? 1 : 2;
		return;
	}
	if (sysex || !run) return;
	d[nd++] = c;
	if (nd < need) return;
	nd = 0;
	if (!owned && acquire()) return;	/* a player has the synth */
	memset(&e, 0, sizeof e);
	e.st = run; e.a = d[0]; e.b = need > 1 ? d[1] : 0;
	syn_event(&e);
}

int main(int argc, char **argv)
{
	int fd, i, fg = 0, kb = 0, verbose = 0, pp[2];
	double last = now();
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-n") && i + 1 < argc) nv = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-d") && i + 1 < argc) dir = argv[++i];
		else if (!strcmp(argv[i], "-s") && i + 1 < argc) symf = argv[++i];
		else if (!strcmp(argv[i], "-q") && i + 1 < argc) qdev = argv[++i];
		else if (!strcmp(argv[i], "-k") && i + 1 < argc) kb = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-f")) fg = 1;
		else if (!strcmp(argv[i], "-p")) verbose = 1;
		else { fprintf(stderr, "usage: mwmidid [-n VOICES] [-d SAMPLEDIR] [-s SYMFILE] [-q QUEUEDEV] [-f] [-p]\n"); return 2; }
	}
	(void)kb;
	pft_pages = 6;
	if ((fd = open(qdev, O_RDONLY)) < 0) { perror(qdev); return 1; }
	/* the child loads the bank (showing progress on our stdout with -p), then
	   tells the parent, which exits: callers see the bank ready */
	if (!fg) {
		pid_t pid;
		if (pipe(pp)) { perror("pipe"); return 1; }
		if ((pid = fork()) > 0) {
			char c = 0;
			close(pp[1]);
			if (read(pp[0], &c, 1) != 1 || c != 'y') return 1;
			return 0;
		}
		close(pp[0]);
		setsid();
	}
	if (verbose) prog = stdout;
	signal(SIGTERM, onsig); signal(SIGINT, onsig); signal(SIGHUP, onsig);
	signal(SIGUSR1, onusr1);
	logm("mwmidid %d started", (int)getpid());
	if (acquire()) {
		logm("synth busy at start; will take it on the first MIDI byte");
		if (prog) fprintf(prog, "  wavetable: synth in use, loads on first MIDI\n");
	}
	prog = 0;
	if (!fg) {
		char c = 'y';
		if (write(pp[1], &c, 1) != 1) { }
		close(pp[1]);
		close(0); close(1); close(2);
	}
	while (!stop) {
		unsigned char b[256];
		fd_set r;
		struct timeval tv;
		int n;
		FD_ZERO(&r); FD_SET(fd, &r);
		tv.tv_sec = 0; tv.tv_usec = 250000;
		if (yield) { yield = 0; release(); }
		n = select(fd + 1, &r, 0, 0, &tv);
		if (n < 0 && errno != EINTR) break;
		if (n > 0) {
			n = read(fd, b, sizeof b);
			if (n <= 0) continue;
			if (yield) { yield = 0; release(); }
			for (i = 0; i < n; i++) midi_byte(b[i]);
			if (owned) syn_flush();
			last = now();
		} else if (owned && now() - last > IDLE && !sounding()) release();
	}
	release();
	logm("mwmidid stopped");
	return 0;
}
