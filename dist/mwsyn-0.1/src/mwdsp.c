/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/*
 * mwdsp.c - OSS /dev/dsp and /dev/mixer for the IBM Mwave DSP (ThinkPad 755),
 * Linux 2.2 module. Playback only.
 *
 * The DSP side is loaded from user space first (mwpcmctl up): DSP OS, board
 * and codec init, CDDAC000 reading a host-fed ring through a virtual GPC
 * (VGPC), exactly as mwplay --hold leaves it. This module then:
 *   - converts what applications write (U8/S16_LE, mono/stereo, 4-48 kHz)
 *     to 44.1 kHz stereo S16 in a kernel buffer (format changes apply to
 *     data written after them; what is buffered is already converted);
 *   - every jiffy (10 ms), keeps the DSP ring ~46 ms ahead of CDDAC000's read
 *     pointer, by port I/O, with mwplay's ring+mirror scheme (CDDAC000 never
 *     wraps its pointer: the ring is two halves, every write below MIRROR
 *     also goes to the second half, and the pointer is pulled back by half);
 *   - when nobody has /dev/dsp open, unlinks CDDAC000's input
 *     (MWBI0401.FIRSTDAC = 0) and stops the timer: no CPU, no noise.
 *
 *   insmod soundcore
 *   insmod mwdsp.o io=0x4e30 ring=0x8000 ringsz=0x8000 vgpc=0x1548 link=0x13d0
 *   link: the DSP word that points at our input (MWBI0401.FIRSTDAC when PCM
 *   is CDDAC000's only input; the synth input's NEXT word when PCM is chained
 *   after the wavetable synth). Idle = 0 there; playing = vgpc.
 *   synvgpc: the synth's input, if any: /dev/mixer then has a SYNTH control.
 *   (DSP byte addresses from the image's .sym file; mwpcmctl does this)
 *
 * /dev/mixer: VOLUME and PCM, mapped to the VGPC's Q15 gain (MUTEVGPC).
 */
#define __NO_VERSION__
#include <linux/config.h>
#ifdef CONFIG_MODVERSIONS
#define MODVERSIONS
#include <linux/modversions.h>
#endif
#include <linux/module.h>
#include <linux/version.h>
#include <linux/kernel.h>
#include <linux/sched.h>
#include <linux/fs.h>
#include <linux/errno.h>
#include <linux/malloc.h>
#include <linux/vmalloc.h>
#include <linux/string.h>
#include <linux/timer.h>
#include <linux/poll.h>
#include <linux/sound.h>
#include <linux/soundcard.h>
#include <asm/io.h>
#include <asm/uaccess.h>
#include <asm/system.h>

char kernel_version[] = UTS_RELEASE;

static int io = 0x4e30, ring, ringsz, vgpc, link, firstdac, synvgpc;
MODULE_PARM(io, "i");
MODULE_PARM(ring, "i");
MODULE_PARM(ringsz, "i");
MODULE_PARM(vgpc, "i");
MODULE_PARM(firstdac, "i");	/* old name for link */
MODULE_PARM(link, "i");
MODULE_PARM(synvgpc, "i");

#define OUTRATE 44100
/* The whole second half is kept equal to the first, so a late timer tick has
 * the full half (~93 ms) before the DSP's pointer leaves mirrored data. */
#define MIRROR half
#define LEAD 8192		/* bytes to stay ahead of the DSP (~46 ms) */
#define KFRAMES 16384		/* kernel buffer, 44.1 kHz stereo frames (~370 ms) */
#define KMASK (KFRAMES - 1)

/* ---------------------------------------------------------------- DSP memory */
static void dwrite(unsigned addr, const unsigned short *b, unsigned n)	/* byte address */
{
	unsigned short c = inw(io), a = inw(io + 4);
	unsigned i;
	outw(c & 0xfb7f, io);
	outw(addr / 2, io + 4);
	for (i = 0; i < n; i++) outw(b[i], io + 8);
	outw(a, io + 4);
	outw(c, io);
}
static void dwr(unsigned addr, unsigned short v) { dwrite(addr, &v, 1); }
static unsigned short drd(unsigned addr)
{
	unsigned short c = inw(io), a = inw(io + 4), v;
	outw(c & 0xfb7f, io);
	outw(addr / 2, io + 4);
	v = inw(io + 8);
	outw(a, io + 4);
	outw(c, io);
	return v;
}

/* ---------------------------------------------------------------- state */
static short *kbuf;				/* stereo frames, L R */
static volatile unsigned khead, ktail;		/* head: writer; tail: timer */
static struct wait_queue *wq;
static struct timer_list timer;
static volatile int running, closing, busy;
static unsigned half, w;			/* ring half size, host write offset (bytes) */
static unsigned long outframes;			/* frames put into the ring (data + silence) */
static unsigned long dataframes;		/* frames of application data put into the ring */
static unsigned long underruns, overruns;
static unsigned long lastj, maxgap, late;	/* timer lateness, in jiffies */

static int idle_ticks;

/* format */
static int rate = 8000, chans = 1, fmt = AFMT_U8;
static unsigned long step, frac;		/* resampler, 16.16 */
static int prevL, prevR;
static unsigned char carry[4];
static int ncarry;
static unsigned long inbytes;			/* bytes accepted from the application */

/* mixer: OSS levels 0..100, L | R << 8 */
static int vol_master = 100 | 100 << 8, vol_pcm = 100 | 100 << 8, vol_syn = 100 | 100 << 8;

static unsigned kspace(void) { return KFRAMES - 1 - ((khead - ktail) & KMASK); }
static unsigned kused(void) { return (khead - ktail) & KMASK; }

static int lvl(int v) { return (v & 0xff) > (v >> 8) ? v & 0xff : v >> 8; }
static unsigned short q15(int a, int b)	/* two OSS levels -> Q15 gain, square law */
{
	unsigned long g = 0x7fffUL * a / 100 * a / 100 * b / 100 * b / 100;
	return (unsigned short)g;
}
static void apply_gain(void)
{
	unsigned long f;
	save_flags(f); cli();
	dwr(vgpc + 2, q15(lvl(vol_master), lvl(vol_pcm)));
	if (synvgpc) dwr(synvgpc + 2, q15(lvl(vol_master), lvl(vol_syn)));
	restore_flags(f);
}

/* ---------------------------------------------------------------- the feeder */
static void put_ring(const unsigned short *b, unsigned bytes)	/* at w, never crossing half */
{
	dwrite(ring + w, b, bytes / 2);
	if (w < MIRROR) {
		unsigned m = bytes > MIRROR - w ? MIRROR - w : bytes;
		dwrite(ring + half + w, b, m / 2);
	}
	w += bytes;
	if (w >= half) w = 0;
}

static void feed_tick(unsigned long d)
{
	static unsigned short b[512];
	unsigned short dptr = drd(vgpc + 4);
	long pos = (long)dptr - ring;
	unsigned ahead, consumed = 0;
	if (pos < 0 || pos >= (long)ringsz) {		/* ran off the mirror: resync */
		pos = (((long)dptr - ring) & 0xffff) % half;
		pos &= ~3L;
		dwr(vgpc + 4, (unsigned short)(ring + pos));
		overruns++;
	} else if (pos >= (long)half) {			/* pull back by half; the DSP may undo it, so check */
		int k;
		for (k = 0; k < 8; k++) {
			long p2;
			dwr(vgpc + 4, (unsigned short)(ring + pos - half));
			p2 = (long)drd(vgpc + 4) - ring;
			if (p2 >= 0 && p2 < (long)half) { pos = p2; break; }
			if (p2 >= (long)half && p2 < (long)ringsz) pos = p2;
		}
		if (k == 8) pos -= half;
	}
	{
		unsigned long gap = jiffies - lastj;
		if (lastj && gap > maxgap) maxgap = gap;
		if (lastj && gap >= 4) late++;
		lastj = jiffies;
	}
	ahead = (w + half - pos) % half;
	if (ahead > LEAD + 4096) {			/* the DSP passed us: start again just ahead of it */
		w = (pos + 64) % half;
		ahead = 64;
		overruns++;
	}
	while (ahead < LEAD) {
		unsigned n = (LEAD - ahead) / 4, i, have = kused();
		if (n > 256) n = 256;
		if (w + n * 4 > half) n = (half - w) / 4;
		for (i = 0; i < n; i++) {
			if (i < have) {
				b[2 * i] = (unsigned short)kbuf[2 * (ktail & KMASK)];
				b[2 * i + 1] = (unsigned short)kbuf[2 * (ktail & KMASK) + 1];
				ktail = (ktail + 1) & KMASK;
				consumed++;
			} else b[2 * i] = b[2 * i + 1] = 0;
		}
		if (have < n && !closing) underruns++;
		put_ring(b, n * 4);
		outframes += n;
		dataframes += n < have ? n : have;
		ahead += n * 4;
	}
	if (consumed) wake_up_interruptible(&wq);
	if (!consumed && !kused()) idle_ticks++; else idle_ticks = 0;
	/* nobody playing: once the ring has played out, unhook the DAC input */
	if (closing && !kused() && idle_ticks > LEAD / 1764 + 2) {
		dwr(link, 0);
		running = 0;
		wake_up_interruptible(&wq);
		return;
	}
	timer.expires = jiffies + 1;
	add_timer(&timer);
}

static void start(void)
{
	unsigned long f;
	static unsigned short z[256];
	unsigned i;
	if (running) return;
	save_flags(f); cli();
	dwr(vgpc + 4, (unsigned short)ring);
	w = 0;
	for (i = 0; i < half; i += sizeof z) put_ring(z, sizeof z);	/* the whole ring silent */
	w = 0;
	lastj = 0;
	idle_ticks = 0;
	closing = 0;
	running = 1;
	dwr(link, (unsigned short)vgpc);
	init_timer(&timer);
	timer.function = feed_tick;
	timer.expires = jiffies + 1;
	add_timer(&timer);
	restore_flags(f);
}

/* ---------------------------------------------------------------- format conversion */
static void set_step(void)
{
	step = ((unsigned long)rate << 16) / OUTRATE;
	frac = 0;
}

/* one input frame -> 0..n output frames into kbuf (caller made room) */
static void push_frame(int L, int R)
{
	while (frac < 0x10000) {
		long f = frac;
		unsigned h = khead;
		kbuf[2 * h] = (short)(prevL + ((L - prevL) * f >> 16));
		kbuf[2 * h + 1] = (short)(prevR + ((R - prevR) * f >> 16));
		khead = (h + 1) & KMASK;
		frac += step;
	}
	frac -= 0x10000;
	prevL = L; prevR = R;
}

static int bpf(void) { return (fmt == AFMT_U8 ? 1 : 2) * chans; }

static void convert(const unsigned char *p, int nframes)
{
	int i;
	for (i = 0; i < nframes; i++) {
		int L, R;
		if (fmt == AFMT_U8) {
			L = ((int)p[0] - 128) << 8;
			R = chans == 2 ? ((int)p[1] - 128) << 8 : L;
		} else {
			L = (short)(p[0] | p[1] << 8);
			R = chans == 2 ? (short)(p[2] | p[3] << 8) : L;
		}
		push_frame(L, R);
		p += bpf();
	}
}

/* ---------------------------------------------------------------- /dev/dsp */
static ssize_t dsp_write(struct file *file, const char *ubuf, size_t count, loff_t *ppos)
{
	static unsigned char tmp[4096 + 4];
	size_t done = 0;
	int fb = bpf();
	if (ppos != &file->f_pos) return -ESPIPE;
	while (done < count) {
		unsigned fr = kspace(), maxin, n, total, nf;
		if (fr < 64) {
			if (!running) start();
			if (file->f_flags & O_NONBLOCK) return done ? done : -EAGAIN;
			interruptible_sleep_on(&wq);
			if (signal_pending(current)) return done ? done : -ERESTARTSYS;
			continue;
		}
		maxin = (unsigned)((unsigned long)(fr - 4) * rate / OUTRATE);	/* input frames that fit */
		if (maxin < 1) maxin = 1;
		n = count - done;
		if (n > 4096) n = 4096;
		if (n > maxin * fb) n = maxin * fb;
		memcpy(tmp, carry, ncarry);
		if (copy_from_user(tmp + ncarry, ubuf + done, n)) return done ? done : -EFAULT;
		total = ncarry + n;
		nf = total / fb;
		convert(tmp, nf);
		ncarry = total - nf * fb;
		memcpy(carry, tmp + nf * fb, ncarry);
		done += n;
		inbytes += n;
		if (!running) start();
	}
	return done;
}

static ssize_t dsp_read(struct file *file, char *buf, size_t count, loff_t *ppos) { return -EINVAL; }

static unsigned int dsp_poll(struct file *file, poll_table *wait)
{
	poll_wait(file, &wq, wait);
	return kspace() >= 1024 ? POLLOUT | POLLWRNORM : 0;
}

/* wait for the application's data to play out */
static int drain(void)
{
	while (running && kused()) {
		interruptible_sleep_on_timeout(&wq, HZ / 10);
		if (signal_pending(current)) return -EINTR;
	}
	return 0;
}

static void reset(void)
{
	unsigned long f;
	save_flags(f); cli();
	khead = ktail = 0;
	ncarry = 0;
	frac = 0;
	prevL = prevR = 0;
	restore_flags(f);
}

/* input bytes per output frame, for space/delay reports */
static int to_in_bytes(unsigned long frames) { return (int)(frames * rate / OUTRATE * bpf()); }

static int dsp_ioctl(struct inode *inode, struct file *file, unsigned int cmd, unsigned long arg)
{
	int val, *p = (int *)arg;
	switch (cmd) {
	case OSS_GETVERSION: return put_user(SOUND_VERSION, p);
	case SNDCTL_DSP_RESET: reset(); return 0;
	case SNDCTL_DSP_SYNC: return drain();
	case SNDCTL_DSP_POST: if (!running && kused()) start(); return 0;
	case SNDCTL_DSP_SPEED:
		if (get_user(val, p)) return -EFAULT;
		if (val > 0) {
			if (val < 4000) val = 4000;
			if (val > 48000) val = 48000;
			rate = val;
			set_step();
		}
		return put_user(rate, p);
	case SOUND_PCM_READ_RATE: return put_user(rate, p);
	case SNDCTL_DSP_STEREO:
		if (get_user(val, p)) return -EFAULT;
		chans = val ? 2 : 1; ncarry = 0;
		return put_user(chans - 1, p);
	case SNDCTL_DSP_CHANNELS:
		if (get_user(val, p)) return -EFAULT;
		if (val > 0) { chans = val >= 2 ? 2 : 1; ncarry = 0; }
		return put_user(chans, p);
	case SOUND_PCM_READ_CHANNELS: return put_user(chans, p);
	case SNDCTL_DSP_GETFMTS: return put_user(AFMT_U8 | AFMT_S16_LE, p);
	case SNDCTL_DSP_SETFMT:
		if (get_user(val, p)) return -EFAULT;
		if (val != AFMT_QUERY) {
			fmt = val == AFMT_U8 ? AFMT_U8 : AFMT_S16_LE;
			ncarry = 0;
		}
		return put_user(fmt, p);
	case SOUND_PCM_READ_BITS: return put_user(fmt == AFMT_U8 ? 8 : 16, p);
	case SNDCTL_DSP_GETBLKSIZE: return put_user(4096, p);
	case SNDCTL_DSP_SETFRAGMENT: return 0;
	case SNDCTL_DSP_SETDUPLEX: return -EINVAL;
	case SNDCTL_DSP_NONBLOCK: file->f_flags |= O_NONBLOCK; return 0;
	case SNDCTL_DSP_GETCAPS: return put_user(DSP_CAP_REALTIME, p);
	case SNDCTL_DSP_GETTRIGGER: return put_user(PCM_ENABLE_OUTPUT, p);
	case SNDCTL_DSP_SETTRIGGER: return 0;
	case SNDCTL_DSP_GETOSPACE: {
		audio_buf_info i;
		i.fragsize = 4096;
		i.fragstotal = to_in_bytes(KFRAMES) / 4096;
		i.bytes = to_in_bytes(kspace());
		i.fragments = i.bytes / 4096;
		return copy_to_user((void *)arg, &i, sizeof i) ? -EFAULT : 0;
	}
	case SNDCTL_DSP_GETODELAY: {
		unsigned long f = kused() + LEAD / 4;
		return put_user(to_in_bytes(f), p);
	}
	case SNDCTL_DSP_GETOPTR: {
		count_info c;
		unsigned long played = dataframes > LEAD / 4 ? dataframes - LEAD / 4 : 0;
		c.bytes = to_in_bytes(played);
		c.blocks = 0;
		c.ptr = c.bytes % (to_in_bytes(KFRAMES) ? to_in_bytes(KFRAMES) : 1);
		return copy_to_user((void *)arg, &c, sizeof c) ? -EFAULT : 0;
	}
	}
	return -EINVAL;
}

static int dsp_open(struct inode *inode, struct file *file)
{
	if ((file->f_mode & FMODE_READ) && !(file->f_mode & FMODE_WRITE)) return -EINVAL;	/* no capture */
	if (busy) return -EBUSY;
	busy = 1;
	MOD_INC_USE_COUNT;
	while (running && closing) interruptible_sleep_on_timeout(&wq, HZ / 20);	/* previous user's tail */
	reset();
	rate = 8000; chans = 1; fmt = AFMT_U8;	/* OSS defaults */
	set_step();
	inbytes = 0; dataframes = 0;
	return 0;
}

static int dsp_release(struct inode *inode, struct file *file)
{
	if (!(file->f_flags & O_NONBLOCK)) drain();
	closing = 1;		/* the timer unhooks the DAC once the ring has played out */
	busy = 0;
	MOD_DEC_USE_COUNT;
	return 0;
}

static struct file_operations dsp_fops = {
	write: dsp_write,
	read: dsp_read,
	poll: dsp_poll,
	ioctl: dsp_ioctl,
	open: dsp_open,
	release: dsp_release,
};

/* ---------------------------------------------------------------- /dev/mixer */
static int mix_ioctl(struct inode *inode, struct file *file, unsigned int cmd, unsigned long arg)
{
	int val, *p = (int *)arg;
	if (cmd == SOUND_MIXER_INFO) {
		mixer_info m;
		memset(&m, 0, sizeof m);
		strcpy(m.id, "MWAVE");
		strcpy(m.name, "IBM Mwave DSP (mwdsp)");
		return copy_to_user((void *)arg, &m, sizeof m) ? -EFAULT : 0;
	}
	if (cmd == OSS_GETVERSION) return put_user(SOUND_VERSION, p);
	if (_IOC_TYPE(cmd) != 'M') return -EINVAL;
	switch (cmd) {
	case SOUND_MIXER_READ_DEVMASK:
	case SOUND_MIXER_READ_STEREODEVS: return put_user(SOUND_MASK_VOLUME | SOUND_MASK_PCM | (synvgpc ? SOUND_MASK_SYNTH : 0), p);
	case SOUND_MIXER_READ_RECMASK:
	case SOUND_MIXER_READ_RECSRC:
	case SOUND_MIXER_READ_CAPS: return put_user(0, p);
	case SOUND_MIXER_READ_VOLUME: return put_user(vol_master, p);
	case SOUND_MIXER_READ_PCM: return put_user(vol_pcm, p);
	case SOUND_MIXER_READ_SYNTH: if (!synvgpc) return -EINVAL; return put_user(vol_syn, p);
	case SOUND_MIXER_WRITE_SYNTH: if (!synvgpc) return -EINVAL;
	case SOUND_MIXER_WRITE_VOLUME:
	case SOUND_MIXER_WRITE_PCM: {
		int l, r;
		if (get_user(val, p)) return -EFAULT;
		l = val & 0xff; r = (val >> 8) & 0xff;
		if (l > 100) l = 100;
		if (r > 100) r = 100;
		val = l | r << 8;
		if (cmd == SOUND_MIXER_WRITE_VOLUME) vol_master = val;
		else if (cmd == SOUND_MIXER_WRITE_SYNTH) vol_syn = val;
		else vol_pcm = val;
		apply_gain();
		return put_user(val, p);
	}
	case SOUND_MIXER_WRITE_RECSRC: return put_user(0, p);
	}
	if ((cmd & 0xff00) == ('M' << 8) && _IOC_DIR(cmd) & _IOC_READ) return put_user(0, p);	/* other channels: 0 */
	return -EINVAL;
}

static int mix_open(struct inode *inode, struct file *file) { MOD_INC_USE_COUNT; return 0; }
static int mix_release(struct inode *inode, struct file *file) { MOD_DEC_USE_COUNT; return 0; }

static struct file_operations mix_fops = {
	ioctl: mix_ioctl,
	open: mix_open,
	release: mix_release,
};

/* ---------------------------------------------------------------- module */
static int dsp_unit = -1, mix_unit = -1;

int init_module(void)
{
	if (!link) link = firstdac;
	if (!ring || !ringsz || !vgpc || !link) {
		printk(KERN_ERR "mwdsp: need ring=, ringsz=, vgpc=, link= (mwpcmctl sets them)\n");
		return -EINVAL;
	}
	if ((inw(io) & 0x7f) != 0x21 && (inw(io) & 0x7f) != 0x29) {
		printk(KERN_ERR "mwdsp: no Mwave DSP at %x\n", io);
		return -ENODEV;
	}
	if (drd(link) != (unsigned short)vgpc) {
		printk(KERN_ERR "mwdsp: our input (%x) isn't linked at %x: set the DSP up with mwpcmctl up\n", vgpc, link);
		return -ENODEV;
	}
	half = ringsz / 2;
	kbuf = vmalloc(KFRAMES * 4);	/* not DMA: needn't be contiguous (mwdma takes the big blocks) */
	if (!kbuf) { printk(KERN_ERR "mwdsp: out of memory\n"); return -ENOMEM; }
	dwr(link, 0);	/* idle until someone plays */
	apply_gain();
	dsp_unit = register_sound_dsp(&dsp_fops, -1);
	if (dsp_unit < 0) { printk(KERN_ERR "mwdsp: no free /dev/dsp unit (%d)\n", dsp_unit); vfree(kbuf); return dsp_unit; }
	mix_unit = register_sound_mixer(&mix_fops, -1);
	if (mix_unit < 0) { printk(KERN_ERR "mwdsp: no free /dev/mixer unit (%d)\n", mix_unit); unregister_sound_dsp(dsp_unit); vfree(kbuf); return mix_unit; }
	printk(KERN_INFO "mwdsp: /dev/dsp (unit %d) and /dev/mixer (unit %d) on the Mwave DSP at %x\n", dsp_unit, mix_unit, io);
	return 0;
}

void cleanup_module(void)
{
	if (running) { del_timer(&timer); running = 0; }
	dwr(link, 0);
	unregister_sound_mixer(mix_unit);
	unregister_sound_dsp(dsp_unit);
	vfree(kbuf);
	printk(KERN_INFO "mwdsp: unloaded (%lu underruns, %lu ring resyncs, %lu late ticks, longest %lu jiffies)\n",
	       underruns, overruns, late, maxgap);
}
