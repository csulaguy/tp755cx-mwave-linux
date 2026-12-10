/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/*
 * mwcfg.h - the ThinkPad BIOS Mwave configuration block (INT 15h 5380/6000/1000)
 * and IBM's rules for turning it into DSP config registers 3, 4 and 0x10.
 * Field meanings and every mapping below are taken from MWDP0400.EXE.
 */
#ifndef MWCFG_H
#define MWCFG_H

#define MWCFG_LEN 0x40

struct mwcfg {
	unsigned short dsp_base;   /* +0x00, low nibble masked */
	unsigned char  dsp_on;     /* +0x04 */
	unsigned char  dsp_irq;    /* +0x05 */
	unsigned char  f06;        /* +0x06 -> cfg3 bits 14-15 (DMA?) */
	unsigned char  uart_on;    /* +0x07 */
	unsigned short uart_port;  /* +0x08 */
	unsigned char  uart_irq;   /* +0x0A */
	unsigned char  f0b;        /* +0x0B -> cfg4 bit 9 */
	unsigned short midi_port;  /* +0x0C */
	unsigned char  midi_irq;   /* +0x0E */
	unsigned short sb_port;    /* +0x10 */
	unsigned char  sb_irq;     /* +0x12 */
	unsigned char  sb_dma;     /* +0x13 */
};

static unsigned short rdw(const unsigned char *b, int o) { return b[o] | (b[o + 1] << 8); }

static void mwcfg_parse(const unsigned char *b, struct mwcfg *c)
{
	c->dsp_base = rdw(b, 0) & 0xfff0;
	c->dsp_on = b[4]; c->dsp_irq = b[5]; c->f06 = b[6]; c->uart_on = b[7];
	c->uart_port = rdw(b, 8); c->uart_irq = b[0xa]; c->f0b = b[0xb];
	c->midi_port = rdw(b, 0xc); c->midi_irq = b[0xe];
	c->sb_port = rdw(b, 0x10); c->sb_irq = b[0x12]; c->sb_dma = b[0x13];
}

/* IRQ -> 3-bit code used for both the DSP (bits 13-15) and MIDI (bits 10-12)
   fields of cfg4: 3->1 4->2 5->0 7->3 11->5 15->6, anything else -> dflt */
static unsigned irqcode(unsigned irq, unsigned dflt)
{
	switch (irq) {
	case 3: return 1; case 4: return 2; case 5: return 0; case 7: return 3;
	case 11: return 5; case 15: return 6;
	}
	return dflt;
}

static void mwcfg_regs(const struct mwcfg *c, unsigned short *r3,
		       unsigned short *r4, unsigned short *r10)
{
	unsigned short a = 0xE029, b = 0xD00B, d = 0x002E; /* IBM's built-in bases */
	unsigned v;

	/* cfg3 bits 14-15 from +6: 0->0 1->1 6->2 else->3 */
	v = c->f06 == 0 ? 0 : c->f06 == 1 ? 1 : c->f06 == 6 ? 2 : 3;
	a = (a & 0x3fff) | (v << 14);

	if (c->uart_on) {
		b |= 1;
		switch (c->uart_port) {
		case 0x3f8: v = 0; break; case 0x3e8: v = 2; break;
		case 0x2e8: v = 3; break; default: v = 1; break; /* 0x2f8 */
		}
		b = (b & ~0x06) | (v << 1);
		switch (c->uart_irq) {
		case 3: v = 1; break; case 4: v = 2; break; case 5: v = 0; break;
		case 7: v = 3; break; default: v = 1; break;
		}
		b = (b & ~0x18) | (v << 3);
	} else
		b &= ~1;
	if (c->f0b) b |= 0x200; else b &= ~0x200;
	if (c->midi_port == 0x300) b |= 0x100; else b &= ~0x100;
	/* MIDI IRQ: IBM's table has a fall-through bug for IRQ 10 (ends up 7) */
	b = (b & 0xe3ff) | (irqcode(c->midi_irq, 7) << 10);
	b = (b & 0x1fff) | (irqcode(c->dsp_irq, 4) << 13);

	switch (c->sb_irq) {
	case 5: v = 0; break; case 10: v = 2; break; case 11: v = 3; break;
	default: v = 1; break;
	}
	d = (d & 0xe7) | (v << 3);
	v = c->sb_dma == 0 ? 0 : c->sb_dma == 6 ? 2 : c->sb_dma == 7 ? 3 : 1;
	d = (d & 0x9f) | (v << 5);
	if (c->sb_port == 0x240) d |= 0x80; else d &= 0x7f;

	*r3 = a; *r4 = b; *r10 = d;
}

#endif
