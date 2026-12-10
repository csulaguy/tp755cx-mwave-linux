/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/*
 * mwbios.c - call the ThinkPad's real-mode BIOS (INT 15h) from Linux/i386
 * using the vm86 system call, the same way LRMI/vbetool do on 2.4 kernels.
 *
 * Low memory 0-0x9FFFF is mapped copy-on-write from /dev/mem (so the BIOS
 * sees the real IVT, BDA and EBDA, but its writes stay private), and
 * 0xA0000-0xFFFFF is mapped shared (ROM).  A two-byte stub "int 15h; hlt" is
 * run in vm86 mode; I/O instructions that fault are emulated here with real
 * port I/O (the process has iopl(3)).
 *
 * Needs root, an i386 kernel with vm86 support (2.2/2.4 are fine).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/io.h>
#include "mwbios.h"

/* i386 kernel ABI (include/asm-i386/vm86.h, 2.2/2.4) */
struct k_vm86_regs {
	long ebx, ecx, edx, esi, edi, ebp, eax;
	long __null_ds, __null_es, __null_fs, __null_gs;
	long orig_eax, eip;
	unsigned short cs, __csh;
	long eflags, esp;
	unsigned short ss, __ssh;
	unsigned short es, __esh;
	unsigned short ds, __dsh;
	unsigned short fs, __fsh;
	unsigned short gs, __gsh;
};
struct k_revectored { unsigned long map[8]; };
struct k_vm86 {
	struct k_vm86_regs regs;
	unsigned long flags, screen_bitmap, cpu_type;
	struct k_revectored int_revectored, int21_revectored;
};
#define VM86_TYPE(r)   ((r) & 0xff)
#define VM86_SIGNAL    0
#define VM86_UNKNOWN   1
#define VM86_INTx      2
#define VM86_STI       3
#define NR_vm86old     113

#define STUB_SEG   0x0800      /* code stub at 0x8000 */
#define STACK_SEG  0x0700      /* stack top at 0x7FFE */
#define BUF_SEG    0x0900      /* data buffer at 0x9000 */

static int mapped = 0;

/* SMI-safe OUT: ThinkPad BIOS calls trigger System Management Mode with an
   OUT to an SMI port (0x15EE here) and the SMI handler reads its arguments
   from, and writes its results into, the CPU registers at that instant.  So
   the OUT has to run with the vm86 caller's registers loaded, and whatever
   the handler leaves in them has to be copied back. */
struct smiregs { unsigned long eax, ebx, ecx, edx, esi, edi, ebp, eflags; };
#if defined(__i386__)
extern void mw_smi_out(struct smiregs *p, int size);
__asm__(
	".text\n"
	".globl mw_smi_out\n"
	"mw_smi_out:\n"
	"	pushl %ebp\n"
	"	pushl %ebx\n"
	"	pushl %esi\n"
	"	pushl %edi\n"
	"	movl 20(%esp),%eax\n"
	"	pushl %eax\n"
	"	cmpl $1,28(%esp)\n"
	"	movl 4(%eax),%ebx\n"
	"	movl 8(%eax),%ecx\n"
	"	movl 12(%eax),%edx\n"
	"	movl 16(%eax),%esi\n"
	"	movl 20(%eax),%edi\n"
	"	movl 24(%eax),%ebp\n"
	"	movl 0(%eax),%eax\n"
	"	je 1f\n"
	"	outw %ax,%dx\n"
	"	jmp 2f\n"
	"1:	outb %al,%dx\n"
	"2:	xchgl %eax,(%esp)\n"
	"	pushfl\n"
	"	popl 28(%eax)\n"
	"	movl %ebx,4(%eax)\n"
	"	movl %ecx,8(%eax)\n"
	"	movl %edx,12(%eax)\n"
	"	movl %esi,16(%eax)\n"
	"	movl %edi,20(%eax)\n"
	"	movl %ebp,24(%eax)\n"
	"	popl %ebx\n"
	"	movl %ebx,0(%eax)\n"
	"	popl %edi\n"
	"	popl %esi\n"
	"	popl %ebx\n"
	"	popl %ebp\n"
	"	ret\n"
	/* go back to gcc's section, or the variables gcc emits next end up
	   in read-only .text (the first write to mwbios_verbose segfaulted) */
	"	.previous\n");
#else
static void mw_smi_out(struct smiregs *p, int size)
{
	if (size == 1) outb((unsigned char)p->eax, (unsigned short)p->edx);
	else outw((unsigned short)p->eax, (unsigned short)p->edx);
}
#endif
static struct k_vm86_regs *cur_regs;   /* the vm86 caller's registers */
static int out_done;                   /* an OUT updated cur_regs */
int mwbios_verbose = 0;

static long do_vm86(struct k_vm86 *s)
{
	long r;
#if defined(__i386__)
	__asm__ __volatile__(
		"pushl %%ebx\n\tmovl %2,%%ebx\n\tint $0x80\n\tpopl %%ebx"
		: "=a"(r) : "0"((long)NR_vm86old), "r"(s) : "memory");
#else
	(void)s; r = -1;
#endif
	return r;
}

static int map_low(void)
{
	int fd;
	void *p;
	if (mapped) return 0;
	fd = open("/dev/mem", O_RDWR);
	if (fd < 0) { perror("open /dev/mem"); return -1; }
	p = mmap((void *)0, 0xA0000, PROT_READ | PROT_WRITE | PROT_EXEC,
		 MAP_FIXED | MAP_PRIVATE, fd, 0);
	if (p != (void *)0) { perror("mmap low 640K"); close(fd); return -1; }
	p = mmap((void *)0xA0000, 0x60000, PROT_READ | PROT_WRITE | PROT_EXEC,
		 MAP_FIXED | MAP_SHARED, fd, 0xA0000);
	if (p != (void *)0xA0000) { perror("mmap 0xA0000-0xFFFFF"); close(fd); return -1; }
	close(fd);
	mapped = 1;
	return 0;
}

#define LIN(seg, off) ((unsigned char *)(unsigned long)((((unsigned long)(seg)) << 4) + ((off) & 0xffff)))

/* Emulate the I/O instruction (or HLT) at CS:IP. Returns 1 = handled,
   0 = HLT reached (done), -1 = unknown instruction. */
int mwbios_emulate_io(struct mwbios_cpu *c, unsigned char *code,
		      unsigned short (*rd)(int sz, unsigned short port),
		      void (*wr)(int sz, unsigned short port, unsigned short v))
{
	int n = 0, opsz = 2, rep = 0;
	unsigned char op;
	for (;;) {
		op = code[n];
		if (op == 0x66) { opsz = 4; n++; continue; }
		if (op == 0xf3 || op == 0xf2) { rep = 1; n++; continue; }
		if (op == 0x26 || op == 0x2e || op == 0x36 || op == 0x3e ||
		    op == 0x64 || op == 0x65 || op == 0x67) { n++; continue; }
		break;
	}
	n++;
	switch (op) {
	case 0xf4: return 0;
	case 0xe4: c->eax = (c->eax & ~0xffL) | rd(1, code[n]); n++; break;
	case 0xe5: c->eax = (c->eax & ~0xffffL) | rd(2, code[n]); n++; break;
	case 0xe6: wr(1, code[n], c->eax & 0xff); n++; break;
	case 0xe7: wr(2, code[n], c->eax & 0xffff); n++; break;
	case 0xec: c->eax = (c->eax & ~0xffL) | rd(1, c->edx & 0xffff); break;
	case 0xed:
		if (opsz == 4)
			c->eax = (long)(rd(2, c->edx & 0xffff) |
				((unsigned long)rd(2, (c->edx + 2) & 0xffff) << 16));
		else
			c->eax = (c->eax & ~0xffffL) | rd(2, c->edx & 0xffff);
		break;
	case 0xee: wr(1, c->edx & 0xffff, c->eax & 0xff); break;
	case 0xef:
		wr(2, c->edx & 0xffff, c->eax & 0xffff);
		if (opsz == 4) wr(2, (c->edx + 2) & 0xffff, (c->eax >> 16) & 0xffff);
		break;
	default:
		return -1; /* ins/outs and anything else: not expected from this BIOS call */
	}
	(void)rep;
	c->eip = (c->eip + n) & 0xffff;
	return 1;
}

static unsigned short real_rd(int sz, unsigned short port)
{
	unsigned short v = sz == 1 ? inb(port) : inw(port);
	if (mwbios_verbose) fprintf(stderr, "  bios in%c  %04x -> %04x\n", sz == 1 ? 'b' : 'w', port, v);
	return v;
}
static void real_wr(int sz, unsigned short port, unsigned short v)
{
	struct smiregs p;
	unsigned long oldeax;
	if (mwbios_verbose) fprintf(stderr, "  bios out%c %04x <- %04x\n", sz == 1 ? 'b' : 'w', port, v);
	/* Only "out dx,al/ax" can be an SMI trigger worth passing registers to
	   (SMI ports are above 0xFF).  For "out imm8" leave every register alone:
	   writing the port into DX here wiped DH=15h, and the BIOS's next
	   "out dx,al" went to 00EE instead of 15EE. */
	if (!cur_regs || port != (unsigned short)(cur_regs->edx & 0xffff)) {
		if (sz == 1) outb((unsigned char)v, port); else outw(v, port);
		return;
	}
	/* outb only puts AL on the bus: AH (and the high bits) must stay the
	   caller's, because the SMI handler checks the whole of AX (5380h). */
	p.eax = (cur_regs->eax & (sz == 1 ? ~0xffUL : ~0xffffUL)) | v;
	p.ebx = cur_regs->ebx; p.ecx = cur_regs->ecx;
	p.edx = cur_regs->edx;                 /* DX is the port already */
	p.esi = cur_regs->esi; p.edi = cur_regs->edi; p.ebp = cur_regs->ebp;
	oldeax = p.eax;
	if (mwbios_verbose)
		fprintf(stderr, "  (OUT with eax=%08lx ebx=%08lx ecx=%08lx edx=%08lx esi=%08lx edi=%08lx)\n",
			p.eax, p.ebx, p.ecx, p.edx, p.esi, p.edi);
	mw_smi_out(&p, sz);
	if (mwbios_verbose && (p.eax != oldeax || p.ebx != (unsigned long)cur_regs->ebx || p.ecx != (unsigned long)cur_regs->ecx))
		fprintf(stderr, "  (SMI changed regs: eax=%08lx ebx=%08lx ecx=%08lx edx=%08lx)\n", p.eax, p.ebx, p.ecx, p.edx);
	/* keep the caller's DX high bits; the handler may have changed anything */
	cur_regs->eax = p.eax; cur_regs->ebx = p.ebx; cur_regs->ecx = p.ecx;
	cur_regs->edx = p.edx; cur_regs->esi = p.esi; cur_regs->edi = p.edi; cur_regs->ebp = p.ebp;
	/* The OUT itself leaves flags alone, so any change came from the SMI
	   handler. Just before the OUT, mw_smi_out's "cmp $1,size" left
	   ZF|PF (0x44) for a byte and 0 for a word; copy the arithmetic flags
	   back only if the handler changed them. */
	{
		unsigned long pre = sz == 1 ? 0x44UL : 0UL, ar = 0x8d5UL;
		if ((p.eflags ^ pre) & ar) {
			if (mwbios_verbose)
				fprintf(stderr, "  (SMI changed flags: %03lx -> %03lx)\n", pre, p.eflags & ar);
			cur_regs->eflags = (cur_regs->eflags & ~ar) | (p.eflags & ar);
		}
	}
	out_done = 1;
}

int mwbios_int15(struct mwbios_cpu *in_out, unsigned char *buf, unsigned buflen)
{
	struct k_vm86 s;
	struct mwbios_cpu c;
	unsigned char *stub;
	long r;
	int guard = 0, k;

	if (iopl(3) < 0) { perror("iopl"); return -1; }
	if (map_low() < 0) return -1;

	stub = LIN(STUB_SEG, 0);
	stub[0] = 0xcd; stub[1] = 0x15; stub[2] = 0xf4;   /* int 15h ; hlt */
	if (buf && buflen) memcpy(LIN(BUF_SEG, 0), buf, buflen);

	memset(&s, 0, sizeof s);
	s.regs.eax = in_out->eax; s.regs.ebx = in_out->ebx;
	s.regs.ecx = in_out->ecx; s.regs.edx = in_out->edx;
	s.regs.esi = 0; s.regs.edi = 0;            /* ES:DI = buffer */
	s.regs.es = BUF_SEG; s.regs.ds = BUF_SEG;
	s.regs.cs = STUB_SEG; s.regs.eip = 0;
	s.regs.ss = STACK_SEG; s.regs.esp = 0xfffe;
	s.regs.eflags = 0x3202;                    /* IF, IOPL3, reserved bit */
	s.cpu_type = 4;                            /* 486 */

	for (;;) {
		if (++guard > 1000000) { fprintf(stderr, "mwbios: too many vm86 exits\n"); return -1; }
		r = do_vm86(&s);
		if (r == -1) { perror("vm86old"); return -1; }
		switch (VM86_TYPE(r)) {
		case VM86_SIGNAL: case VM86_STI: continue;
		case VM86_INTx: {
			/* The kernel won't enter vectors that point into the BIOS
			   segment (F000) and hands them back to us. Do what the CPU
			   would: push FLAGS, CS, IP and jump through the IVT
			   (same as LRMI). EIP already points past the INT. */
			unsigned n = (unsigned)((r >> 8) & 0xff);
			unsigned short *ivt = (unsigned short *)(unsigned long)(n * 4);
			unsigned short sp = (unsigned short)s.regs.esp;
			unsigned char *stk;
			sp -= 2; stk = LIN(s.regs.ss, sp); stk[0] = s.regs.eflags & 0xff; stk[1] = (s.regs.eflags >> 8) & 0xff;
			sp -= 2; stk = LIN(s.regs.ss, sp); stk[0] = s.regs.cs & 0xff;     stk[1] = (s.regs.cs >> 8) & 0xff;
			sp -= 2; stk = LIN(s.regs.ss, sp); stk[0] = s.regs.eip & 0xff;    stk[1] = (s.regs.eip >> 8) & 0xff;
			s.regs.esp = (s.regs.esp & ~0xffffL) | sp;
			s.regs.eip = ivt[0];
			s.regs.cs = ivt[1];
			s.regs.eflags &= ~(0x80000L | 0x100L);   /* clear VIF and TF */
			if (mwbios_verbose) fprintf(stderr, "  bios int %02x -> %04x:%04x\n", n, ivt[1], ivt[0]);
			continue;
		}
		case VM86_UNKNOWN:
			c.eax = s.regs.eax; c.edx = s.regs.edx; c.eip = s.regs.eip;
			cur_regs = &s.regs; out_done = 0;
			k = mwbios_emulate_io(&c, LIN(s.regs.cs, s.regs.eip), real_rd, real_wr);
			cur_regs = 0;
			if (k == 1) {
				if (!out_done) s.regs.eax = c.eax;   /* IN: result in AL/AX */
				s.regs.eip = c.eip;
				continue;
			}
			if (k == 0 && s.regs.cs == STUB_SEG) goto done;
			{
				unsigned char *p = LIN(s.regs.cs, s.regs.eip);
				fprintf(stderr, "mwbios: stopped at %04x:%04lx bytes %02x %02x %02x %02x\n",
					s.regs.cs, s.regs.eip, p[0], p[1], p[2], p[3]);
			}
			return -1;
		default:
			fprintf(stderr, "mwbios: vm86 returned %lx\n", r);
			return -1;
		}
	}
done:
	in_out->eax = s.regs.eax; in_out->ebx = s.regs.ebx;
	in_out->ecx = s.regs.ecx; in_out->edx = s.regs.edx;
	in_out->eflags = s.regs.eflags;
	if (buf && buflen) memcpy(buf, LIN(BUF_SEG, 0), buflen);
	return 0;
}
