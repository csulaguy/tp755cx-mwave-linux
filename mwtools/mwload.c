/*
 * mwload - load a memory image (from loader/mwlink.py) into the Mwave DSP,
 * verify it, and optionally start the DSP and watch D-store words.
 *
 *   mwload BASE IMAGE [--run] [--watch ADDR[,ADDR...]] [--samples N] [--ms N]
 *          [--halt-after] [--link HEAD,DDS ...]
 *
 * --link HEAD,DDS (hex BYTE addresses, as in the mwlink map): after start,
 * wait for DONERT to tick, then put the task whose data segment is at DDS on
 * the OS task list whose head is at HEAD, the way DOSXAPI 35:0301 does:
 * TCB link (DDS-4) = old head; head = DDS.
 *
 *   ADDR is a D-store WORD address (hex ok).  Default: 3 samples, 100 ms apart.
 *
 * Control register, as read from IBM's DOSXAPI (seg12) and the loader:
 *   IBM reset  (12:0034): ctl|=2000; ctl&=7FFF; ctl|=8000; ctl&=DFFF
 *              -> leaves the DSP reset done and HALTED (bit 15 set)
 *   IBM start  (12:0000): ctl&=7FFF  -> bit 15 clear: DSP runs
 * (After power-on the control register reads A029: reset and bit 15 set.)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/io.h>
#include "mwhw.h"

#define MAXW 64

static void ibm_reset_halted(unsigned short base)
{
	unsigned short c = inw(base) | MW_C_RESET;
	outw(c, base);
	outw(c & 0x7fff, base);
	c = inw(base) | 0x8000;
	outw(c, base);
	outw(c & 0xdfff, base);
}

static void ibm_start(unsigned short base)
{
	outw(inw(base) & 0x7fff, base);
}

static void ibm_stop(unsigned short base)
{
	outw(inw(base) | 0x8000, base);
}

#define DONERT_W 0x00af		/* OS DONERT counter, word address */

static unsigned short rd16(FILE *f) { int a = fgetc(f), b = fgetc(f); return (unsigned short)(a | (b << 8)); }
static unsigned long rd32(FILE *f) { unsigned long a = rd16(f); return a | ((unsigned long)rd16(f) << 16); }

int main(int argc, char **argv)
{
	unsigned short base, c, n, addr, nrec, watch[MAXW];
	unsigned short lhead[MAXW], ldds[MAXW];
	int run = 0, halt_after = 0, samples = 3, ms = 100, nwatch = 0, nlink = 0, i, j, k, bad = 0;
	unsigned long total = 0;
	FILE *f;
	char magic[4];

	if (argc < 3) {
		fprintf(stderr, "usage: %s BASE IMAGE [--run] [--watch A,B,..] [--samples N] [--ms N] [--halt-after]\n", argv[0]);
		return 1;
	}
	base = strtoul(argv[1], 0, 0);
	for (i = 3; i < argc; i++) {
		if (!strcmp(argv[i], "--run")) run = 1;
		else if (!strcmp(argv[i], "--halt-after")) halt_after = 1;
		else if (!strcmp(argv[i], "--samples") && i + 1 < argc) samples = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--ms") && i + 1 < argc) ms = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--link") && i + 1 < argc && nlink < MAXW) {
			char *p = argv[++i];
			lhead[nlink] = strtoul(p, &p, 16);
			if (*p == ',') p++;
			ldds[nlink++] = strtoul(p, &p, 16);
		}
		else if (!strcmp(argv[i], "--watch") && i + 1 < argc) {
			char *p = argv[++i];
			while (*p && nwatch < MAXW) {
				watch[nwatch++] = strtoul(p, &p, 16);
				if (*p == ',') p++;
			}
		} else { fprintf(stderr, "bad option %s\n", argv[i]); return 1; }
	}
	if (iopl(3) < 0) { perror("iopl"); return 1; }
	c = mw_ctrl(base);
	printf("control %04x\n", c);
	if (c == 0xffff) { printf("DSP not there or powered off (mwprobe --on)\n"); return 1; }

	f = fopen(argv[2], "rb");
	if (!f) { perror(argv[2]); return 1; }
	if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "MWIM", 4)) { fprintf(stderr, "not an MWIM image\n"); return 1; }
	rd16(f);
	nrec = rd16(f);

	ibm_reset_halted(base);
	printf("reset, halted: control %04x\n", mw_ctrl(base));

	for (k = 0; k < nrec; k++) {
		int kind = fgetc(f);
		fgetc(f);
		addr = rd16(f);
		n = rd16(f);
		if (kind == 'I') {
			unsigned long *v = malloc(n * sizeof *v), *g = malloc(n * sizeof *g);
			for (j = 0; j < n; j++) v[j] = rd32(f) & 0xffffffUL;
			mw_iwrite(base, addr, v, n);
			mw_iread(base, addr, g, n);
			for (j = 0; j < n; j++) if ((g[j] & 0xffffffUL) != v[j]) {
				if (bad < 10) printf("  verify I %04x: wrote %06lx read %06lx\n", addr + j, v[j], g[j] & 0xffffffUL);
				bad++;
			}
			free(v); free(g);
		} else if (kind == 'D') {
			unsigned short *v = malloc(n * sizeof *v), *g = malloc(n * sizeof *g);
			for (j = 0; j < n; j++) v[j] = rd16(f);
			mw_dwrite(base, addr, v, n);
			mw_dread(base, addr, g, n);
			for (j = 0; j < n; j++) if (g[j] != v[j]) {
				if (bad < 10) printf("  verify D %04x: wrote %04x read %04x\n", addr + j, v[j], g[j]);
				bad++;
			}
			free(v); free(g);
		} else { fprintf(stderr, "bad record kind %d\n", kind); return 1; }
		printf("  %c %04x..%04x (%u words)\n", kind, addr, addr + n - 1, n);
		total += n;
	}
	fclose(f);
	printf("loaded %lu words, %d verify mismatches\n", total, bad);

	if (nwatch) {
		printf("before:");
		for (j = 0; j < nwatch; j++) { unsigned short v; mw_dread(base, watch[j], &v, 1); printf(" D%04x=%04x", watch[j], v); }
		printf("\n");
	}
	if (!run) return bad ? 2 : 0;

	ibm_start(base);
	printf("started: control %04x\n", mw_ctrl(base));
	if (nlink) {
		unsigned short d0, d1, old;
		mw_dread(base, DONERT_W, &d0, 1);
		for (i = 0; i < 100; i++) {
			usleep(1000);
			mw_dread(base, DONERT_W, &d1, 1);
			if (d1 != d0) break;
		}
		printf("DONERT %04x -> %04x%s\n", d0, d1, d1 == d0 ? " (OS NOT RUNNING, no link)" : "");
		if (d1 != d0) for (j = 0; j < nlink; j++) {
			mw_dread(base, lhead[j] / 2, &old, 1);
			mw_dwrite(base, (ldds[j] - 4) / 2, &old, 1);
			mw_dwrite(base, lhead[j] / 2, &ldds[j], 1);
			printf("linked DDS %04x at head %04x (was %04x)\n", ldds[j], lhead[j], old);
		}
	}
	for (i = 0; i < samples; i++) {
		usleep(ms * 1000);
		printf("t+%dms ctl=%04x:", (i + 1) * ms, mw_ctrl(base));
		for (j = 0; j < nwatch; j++) { unsigned short v; mw_dread(base, watch[j], &v, 1); printf(" %04x", v); }
		printf("\n");
	}
	if (halt_after) {
		ibm_stop(base);
		printf("halted: control %04x\n", mw_ctrl(base));
	}
	return 0;
}
