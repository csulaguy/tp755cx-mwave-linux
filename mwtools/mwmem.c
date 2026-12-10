/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/*
 * mwmem - step 2: prove we can read and write DSP memory.
 *
 *   mwmem BASE                 test 64 words of D-store and I-store at address 0x100
 *   mwmem BASE --size          also find how big D-store and I-store are
 *   mwmem BASE --dump d|i ADDR N   hex-dump memory
 *   mwmem BASE --hold          put the DSP into reset (clock stopped) first
 *
 * Original contents are saved and written back.  Refuses to touch memory
 * while the DSP is running unless --hold or --force is given.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/io.h>
#include "mwhw.h"

#define N 64

static int test_d(unsigned short base, unsigned short addr)
{
	unsigned short save[N], pat[N], got[N];
	int i, bad = 0;
	mw_dread(base, addr, save, N);
	for (i = 0; i < N; i++) pat[i] = (unsigned short)(0xA500 ^ (i * 0x0101) ^ addr);
	mw_dwrite(base, addr, pat, N);
	mw_dread(base, addr, got, N);
	for (i = 0; i < N; i++) if (got[i] != pat[i]) {
		if (bad < 8) printf("  D %04x: wrote %04x read %04x\n", addr + i, pat[i], got[i]);
		bad++;
	}
	mw_dwrite(base, addr, save, N);
	printf("D-store %04x..%04x: %s (%d bad)\n", addr, addr + N - 1, bad ? "FAIL" : "ok", bad);
	return bad;
}

static int test_i(unsigned short base, unsigned short addr)
{
	unsigned long save[N], pat[N], got[N];
	int i, bad = 0;
	mw_iread(base, addr, save, N);
	for (i = 0; i < N; i++) pat[i] = (0x5A3C00UL ^ ((unsigned long)i * 0x010101UL) ^ addr) & 0xffffffUL;
	mw_iwrite(base, addr, pat, N);
	mw_iread(base, addr, got, N);
	for (i = 0; i < N; i++) if ((got[i] & 0xffffffUL) != pat[i]) {
		if (bad < 8) printf("  I %04x: wrote %08lx read %08lx\n", addr + i, pat[i], got[i]);
		bad++;
	}
	mw_iwrite(base, addr, save, N);
	printf("I-store %04x..%04x: %s (%d bad)%s\n", addr, addr + N - 1, bad ? "FAIL" : "ok", bad,
	       bad ? "" : "");
	return bad;
}

/* write a marker at 0 and at each power of two; the first address that
   aliases back onto 0 (or doesn't hold the value) is the size */
static void size_d(unsigned short base)
{
	unsigned short s0, m, v, sv;
	unsigned long a;
	mw_dread(base, 0, &s0, 1);
	m = 0x1234; mw_dwrite(base, 0, &m, 1);
	for (a = 0x100; a < 0x10000UL; a <<= 1) {
		mw_dread(base, (unsigned short)a, &sv, 1);
		m = 0xC0DE; mw_dwrite(base, (unsigned short)a, &m, 1);
		mw_dread(base, 0, &v, 1);
		mw_dread(base, (unsigned short)a, &m, 1);
		mw_dwrite(base, (unsigned short)a, &sv, 1);
		if (v != 0x1234 || m != 0xC0DE) break;
	}
	mw_dwrite(base, 0, &s0, 1);
	printf("D-store size: %lu words (%s)\n", a, a >= 0x10000UL ? "no alias below 64K" : "aliases/stops there");
}

static void size_i(unsigned short base)
{
	unsigned long s0, m, v, sv;
	unsigned long a;
	mw_iread(base, 0, &s0, 1);
	m = 0x123456UL; mw_iwrite(base, 0, &m, 1);
	for (a = 0x100; a < 0x10000UL; a <<= 1) {
		mw_iread(base, (unsigned short)a, &sv, 1);
		m = 0xBADC0DUL; mw_iwrite(base, (unsigned short)a, &m, 1);
		mw_iread(base, 0, &v, 1);
		mw_iread(base, (unsigned short)a, &m, 1);
		mw_iwrite(base, (unsigned short)a, &sv, 1);
		if ((v & 0xffffffUL) != 0x123456UL || (m & 0xffffffUL) != 0xBADC0DUL) break;
	}
	mw_iwrite(base, 0, &s0, 1);
	printf("I-store size: %lu words (%s)\n", a, a >= 0x10000UL ? "no alias below 64K" : "aliases/stops there");
}

static void dump(unsigned short base, int istore, unsigned short addr, unsigned n)
{
	unsigned i;
	for (i = 0; i < n; i++) {
		if (i % 8 == 0) printf("%s%c %04x:", i ? "\n" : "", istore ? 'I' : 'D', addr + i);
		if (istore) { unsigned long v; mw_iread(base, addr + i, &v, 1); printf(" %08lx", v); }
		else { unsigned short v; mw_dread(base, addr + i, &v, 1); printf(" %04x", v); }
	}
	printf("\n");
}

int main(int argc, char **argv)
{
	unsigned short base, c;
	int i, hold = 0, force = 0, size = 0, bad = 0;
	if (argc < 2) {
		fprintf(stderr, "usage: %s BASE [--hold] [--force] [--size] [--dump d|i ADDR N]\n", argv[0]);
		return 1;
	}
	base = strtoul(argv[1], 0, 0);
	if (iopl(3) < 0) { perror("iopl"); return 1; }
	c = mw_ctrl(base);
	printf("control %04x id %02x run %d reset %d\n", c, c & 0x7f, !!(c & MW_C_RUN), !!(c & MW_C_RESET));
	if (c == 0xffff) { printf("reads ffff: wrong port or DSP powered off (try mwprobe --on)\n"); return 1; }

	for (i = 2; i < argc; i++) {
		if (!strcmp(argv[i], "--hold")) hold = 1;
		else if (!strcmp(argv[i], "--force")) force = 1;
		else if (!strcmp(argv[i], "--size")) size = 1;
		else if (!strcmp(argv[i], "--dump") && i + 3 < argc) {
			dump(base, argv[i + 1][0] == 'i', strtoul(argv[i + 2], 0, 0), strtoul(argv[i + 3], 0, 0));
			return 0;
		}
	}
	if (hold) {
		mw_reset_hold(base);
		c = mw_ctrl(base);
		printf("held in reset: control %04x\n", c);
	}
	if ((c & MW_C_RUN) && !(c & MW_C_RESET) && !force) {
		printf("DSP is running; use --hold (stop it) or --force (test anyway)\n");
		return 1;
	}
	bad += test_d(base, 0x100);
	bad += test_i(base, 0x100);
	if (size) { size_d(base); size_i(base); }
	printf("%s\n", bad ? "MEMORY TEST FAILED" : "memory access works");
	return bad ? 2 : 0;
}
