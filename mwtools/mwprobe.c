/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/*
 * mwprobe - step 1: find the Mwave DSP and read its id.
 *
 *   mwprobe                 ask the BIOS for the Mwave config, read the chip id
 *   mwprobe --on            also power the DSP on and program config regs 3/4/0x10
 *   mwprobe --off           power the DSP off
 *   mwprobe --base 0xNNNN   skip the BIOS and use this base port
 *   mwprobe -v              log every port the BIOS touches
 *
 * Read-only unless --on/--off is given.  Run as root.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/io.h>
#include "mwhw.h"
#include "mwbios.h"
#include "mwcfg.h"

static int bios(unsigned cx, unsigned char *buf, unsigned len)
{
	struct mwbios_cpu r;
	memset(&r, 0, sizeof r);
	r.eax = MWB_AX; r.ebx = MWB_BX; r.ecx = cx;
	if (mwbios_int15(&r, buf, len) < 0) return -1;
	/* IBM's MWDP0400 keeps AH as the status and never looks at CF */
	printf("INT15 AX=5380 BX=6000 CX=%04x -> AX=%04lx (AH status %02lx) CF=%ld\n",
	       cx, r.eax & 0xffff, (r.eax >> 8) & 0xff, r.eflags & 1);
	return (r.eflags & 1) ? -2 : 0;
}

static void show_ctrl(unsigned short base)
{
	unsigned short c = mw_ctrl(base);
	unsigned id = c & MW_C_IDMASK;
	printf("DSP control @%04x = %04x  id=%02x (%s)  run=%d reset=%d istore=%d cfgmode=%d regmode=%d bit9=%d\n",
	       base, c, id,
	       id == 0x21 || id == 0x29 ? "known Mwave id" :
	       id == 0x39 ? "id seen in MWDP0400" :
	       c == 0xffff ? "nothing there / powered off" : "unknown",
	       !!(c & MW_C_RUN), !!(c & MW_C_RESET), !!(c & MW_C_ISTORE),
	       !!(c & MW_C_CONFIG), !!(c & MW_C_REGMODE), !!(c & MW_C_ALTRUN));
	printf("  addr reg (+4) = %04x\n", inw(base + MW_ADDR));
}

int main(int argc, char **argv)
{
	unsigned char buf[MWCFG_LEN];
	struct mwcfg cfg;
	unsigned short base = 0, r3, r4, r10;
	int i, on = 0, off = 0, nobios = 0, rc, id;

	setvbuf(stdout, 0, _IONBF, 0);

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--on")) on = 1;
		else if (!strcmp(argv[i], "--off")) off = 1;
		else if (!strcmp(argv[i], "-v")) mwbios_verbose = 1;
		else if (!strcmp(argv[i], "--base") && i + 1 < argc) { base = strtoul(argv[++i], 0, 0); nobios = 1; }
		else { fprintf(stderr, "usage: %s [--on|--off] [--base 0xNNNN] [-v]\n", argv[0]); return 1; }
	}

	if (!nobios) {
		memset(buf, 0, sizeof buf);
		if (bios(MWB_QUERY, buf, sizeof buf) < 0) {
			fprintf(stderr, "BIOS query failed; try --base with a known port\n");
			return 1;
		}
		printf("config block:");
		for (i = 0; i < 0x20; i++) printf("%s%02x", i % 16 ? " " : "\n  ", buf[i]);
		printf("\n");
		mwcfg_parse(buf, &cfg);
		printf("  DSP  base %04x  enabled %d  irq %d  (+6=%d)\n", cfg.dsp_base, cfg.dsp_on, cfg.dsp_irq, cfg.f06);
		printf("  UART %s port %04x irq %d\n", cfg.uart_on ? "on " : "off", cfg.uart_port, cfg.uart_irq);
		printf("  MIDI port %04x irq %d   SB port %04x irq %d dma %d\n",
		       cfg.midi_port, cfg.midi_irq, cfg.sb_port, cfg.sb_irq, cfg.sb_dma);
		mwcfg_regs(&cfg, &r3, &r4, &r10);
		printf("  IBM would program cfg3=%04x cfg4=%04x cfg10=%04x\n", r3, r4, r10);
		base = cfg.dsp_base;
	}
	if (!base) { fprintf(stderr, "no base port\n"); return 1; }
	if (iopl(3) < 0) { perror("iopl"); return 1; }

	printf("before:\n");
	show_ctrl(base);

	if (off) {
		bios(MWB_OFF, 0, 0);
		show_ctrl(base);
	}
	if (on) {
		if (nobios) { fprintf(stderr, "--on needs the BIOS config\n"); return 1; }
		rc = bios(MWB_ON, 0, 0);
		if (rc == -1) return 1;   /* vm86 itself failed */
		printf("after power-on call:\n");
		show_ctrl(base);
		id = mw_ctrl(base) & MW_C_IDMASK;
		if (rc < 0 && id != 0x21 && id != 0x29 && id != 0x39) {
			fprintf(stderr, "power-on failed and no known DSP id: not writing config regs\n");
			return 1;
		}
		mw_cfg_write(base, 3, r3);
		mw_cfg_write(base, 4, r4);
		mw_cfg_write(base, 0x10, r10);
		printf("powered on, config written\n");
		show_ctrl(base);
	}
	return 0;
}
