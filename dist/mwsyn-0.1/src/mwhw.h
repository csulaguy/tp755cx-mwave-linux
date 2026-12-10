/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/*
 * mwhw.h - port-level access to the IBM Mwave DSP on the ThinkPad 755CE/CX
 *
 * Everything here mirrors IBM's own code in the Mwave 2.24 DOS manager
 * (DOSXAPI.DLL segment 12) and the DOS power driver (MWDP0400.EXE).
 *
 *   BASE+0x0  control/status (16-bit)  [bit 15 = HALT, see mwload.c]
 *               bits 0-6  chip id (IBM's code accepts 0x21 and 0x29)
 *               bit  7    config mode: BASE+4 = config index, BASE+8 = config data
 *               bit  9    alternate run control on some chip types (unused here)
 *               bit 10    I-store mode: memory port accesses instruction store
 *               bit 11    register mode (used by IBM's IRQ handler, index 0xB9)
 *               bit 13    reset
 *               bit 15    clock/run
 *   BASE+0x4  memory address (word address, 16 bits)
 *   BASE+0x8  data: D-store word, or high word of I-store
 *   BASE+0xA  low word of I-store (instructions are 24 bits: high byte via BASE+8)
 *   BASE+0xC  read-and-clear data
 *
 * The offsets match the later 3780i (Linux drivers/char/mwave/3780i.h), but
 * the control register bits do NOT; don't use 3780i.c's control bits here.
 */
#ifndef MWHW_H
#define MWHW_H

#include <sys/io.h>

#define MW_CTRL      0x0
#define MW_ADDR      0x4
#define MW_DATA      0x8
#define MW_ISLOW     0xA
#define MW_RDCLR     0xC

#define MW_C_IDMASK  0x007f
#define MW_C_CONFIG  0x0080
#define MW_C_ALTRUN  0x0200
#define MW_C_ISTORE  0x0400
#define MW_C_REGMODE 0x0800
#define MW_C_RESET   0x2000
#define MW_C_RUN     0x8000

static unsigned short mw_ctrl(unsigned short base) { return inw(base + MW_CTRL); }

/* IBM: and ax,0x7fff ; out  (DSP halt: stop the clock) */
static void mw_halt(unsigned short base)
{
	outw(inw(base) & 0x7fff, base);
}

/* IBM's reset sequence (DOSXAPI seg12 @0x34): assert reset, stop clock,
   start clock, release reset.  Leaves the DSP RUNNING from its reset vector. */
static void mw_reset_run(unsigned short base)
{
	unsigned short c = inw(base) | MW_C_RESET;
	outw(c, base);
	outw(c & 0x7fff, base);
	c = inw(base) | MW_C_RUN;
	outw(c, base);
	outw(c & 0xdfff, base);
}

/* Same as above but stops before releasing the clock: DSP held in reset. */
static void mw_reset_hold(unsigned short base)
{
	unsigned short c = inw(base) | MW_C_RESET;
	outw(c, base);
	outw(c & 0x7fff, base);
}

/* D-store: 16-bit words at word addresses (IBM @0x7b / @0x184) */
static void mw_dwrite(unsigned short base, unsigned short addr,
		      const unsigned short *buf, unsigned n)
{
	unsigned short c = inw(base), a = inw(base + MW_ADDR);
	unsigned i;
	outw(c & 0xfb7f, base);
	/* the data port auto-increments the address (tested 2026-12-10, aitest) */
	outw(addr, base + MW_ADDR);
	for (i = 0; i < n; i++)
		outw(buf[i], base + MW_DATA);
	outw(a, base + MW_ADDR);
	outw(c, base);
}

static void mw_dread(unsigned short base, unsigned short addr,
		     unsigned short *buf, unsigned n)
{
	unsigned short c = inw(base), a = inw(base + MW_ADDR);
	unsigned i;
	outw(c & 0xfb7f, base);
	outw(addr, base + MW_ADDR);
	for (i = 0; i < n; i++)
		buf[i] = inw(base + MW_DATA);
	outw(a, base + MW_ADDR);
	outw(c, base);
}

/* I-store: 24-bit instruction words (opcode bits 16-23, operand bits 0-15);
   low 16 bits via BASE+0xA, top 8 bits via BASE+8
   (IBM @0x28d / @0x394, control bit 10 set) */
static void mw_iwrite(unsigned short base, unsigned short addr,
		      const unsigned long *buf, unsigned n)
{
	unsigned short c = inw(base), a = inw(base + MW_ADDR);
	unsigned i;
	outw((c & 0xfb7f) | MW_C_ISTORE, base);
	for (i = 0; i < n; i++) {
		outw(addr + i, base + MW_ADDR);
		outw((unsigned short)(buf[i] & 0xffff), base + MW_ISLOW);
		outw((unsigned short)(buf[i] >> 16), base + MW_DATA);
	}
	outw(a, base + MW_ADDR);
	outw(c, base);
}

static void mw_iread(unsigned short base, unsigned short addr,
		     unsigned long *buf, unsigned n)
{
	unsigned short c = inw(base), a = inw(base + MW_ADDR);
	unsigned short lo, hi;
	unsigned i;
	outw((c & 0xfb7f) | MW_C_ISTORE, base);
	for (i = 0; i < n; i++) {
		outw(addr + i, base + MW_ADDR);
		lo = inw(base + MW_ISLOW);
		hi = inw(base + MW_DATA);
		buf[i] = ((unsigned long)hi << 16) | lo;
	}
	outw(a, base + MW_ADDR);
	outw(c, base);
}

/* Config registers (MWDP0400 @0x56b): control bit 7 set, BASE+4 = index,
   BASE+8 = 16-bit value. IBM writes indexes 3, 4 and 0x10 on power-up. */
static void mw_cfg_write(unsigned short base, unsigned short idx, unsigned short val)
{
	unsigned short c = (inw(base) | MW_C_CONFIG) & 0xfbff;
	outw(c, base);
	outw(idx, base + MW_ADDR);
	outw(val, base + MW_DATA);
	outw(c & 0xff7f, base);
}

static unsigned short mw_cfg_read(unsigned short base, unsigned short idx)
{
	unsigned short c = (inw(base) | MW_C_CONFIG) & 0xfbff, v;
	outw(c, base);
	outw(idx, base + MW_ADDR);
	v = inw(base + MW_DATA);
	outw(c & 0xff7f, base);
	return v;
}


/* IBM's sequences (DOSXAPI 12:0034 reset, 12:0000 start). Control bit 15
   is HALT: reset leaves the DSP reset-released but halted (8029); start
   clears bit 15 (0029). */
static void mw_ibm_reset_halted(unsigned short base)
{
	unsigned short c = inw(base) | MW_C_RESET;
	outw(c, base);
	outw(c & 0x7fff, base);
	c = inw(base) | 0x8000;
	outw(c, base);
	outw(c & 0xdfff, base);
}

static void mw_ibm_start(unsigned short base) { outw(inw(base) & 0x7fff, base); }
static void mw_ibm_stop(unsigned short base) { outw(inw(base) | 0x8000, base); }

#endif
