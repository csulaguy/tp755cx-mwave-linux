/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
#ifndef MWBIOS_H
#define MWBIOS_H

struct mwbios_cpu {
	long eax, ebx, ecx, edx, eip, eflags;
};

/* Run INT 15h with the given registers; ES:DI points at a copy of buf.
   Returns 0 when the BIOS returned, -1 on failure. Registers and buf are
   updated in place. CF is bit 0 of eflags. */
int mwbios_int15(struct mwbios_cpu *regs, unsigned char *buf, unsigned buflen);

/* exposed for testing */
int mwbios_emulate_io(struct mwbios_cpu *c, unsigned char *code,
		      unsigned short (*rd)(int sz, unsigned short port),
		      void (*wr)(int sz, unsigned short port, unsigned short v));
extern int mwbios_verbose;

/* ThinkPad Mwave BIOS interface (from IBM's MWDP0400.EXE):
     AX=5380h BX=6000h CX=1000h ES:DI->buffer : query Mwave configuration
     AX=5380h BX=6000h CX=1101h               : DSP on
     AX=5380h BX=6000h CX=1100h               : DSP off */
#define MWB_AX      0x5380
#define MWB_BX      0x6000
#define MWB_QUERY   0x1000
#define MWB_ON      0x1101
#define MWB_OFF     0x1100

#endif
