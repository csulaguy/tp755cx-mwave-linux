/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/*
 * mwmidi.c - OSS MIDI port for the Mwave DSP wavetable synth (Linux 2.2 module).
 *
 * Registers with the OSS core (sound.o) the way an MPU-401 wavetable board
 * does: a MIDI device (/dev/midi0N, a sequencer MIDI port) whose converter
 * is OSS's standard MIDI synth, so /dev/sequencer and /dev/music also list
 * it as a synth. The synth itself runs in user space: the bytes the
 * sequencer or a /dev/midi writer sends are queued here, and the mwmidid
 * daemon reads them from /dev/mwmidiq (major in /proc/devices) and drives
 * SYN22K. With no daemon attached, the bytes are dropped.
 *
 *   insmod sound; insmod mwmidi.o     (mwpcmctl up does it)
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
#include <linux/string.h>
#include <linux/poll.h>
#include <linux/soundcard.h>
#include <asm/uaccess.h>
#include <asm/system.h>

char kernel_version[] = UTS_RELEASE;

/* ---- from linux-2.2.20/drivers/sound (sound_config.h, dev_table.h, midi_synth.h) ---- */
typedef char *caddr_t_;
#define SYNTH_MAX_VOICES 32
struct voice_alloc_info {
	int max_voice;
	int used_voices;
	int ptr;
	unsigned short map[SYNTH_MAX_VOICES];
	int timestamp;
	int alloc_times[SYNTH_MAX_VOICES];
};
struct channel_info {
	int pgm_num;
	int bender_value;
	int bender_range;
	unsigned char controllers[128];
};
struct synth_operations {
	char *id;
	struct synth_info *info;
	int midi_dev;
	int synth_type;
	int synth_subtype;
	int (*open) (int dev, int mode);
	void (*close) (int dev);
	int (*ioctl) (int dev, unsigned int cmd, caddr_t_ arg);
	int (*kill_note) (int dev, int voice, int note, int velocity);
	int (*start_note) (int dev, int voice, int note, int velocity);
	int (*set_instr) (int dev, int voice, int instr);
	void (*reset) (int dev);
	void (*hw_control) (int dev, unsigned char *event);
	int (*load_patch) (int dev, int format, const char *addr, int offs, int count, int pmgr_flag);
	void (*aftertouch) (int dev, int voice, int pressure);
	void (*controller) (int dev, int voice, int ctrl_num, int value);
	void (*panning) (int dev, int voice, int value);
	void (*volume_method) (int dev, int mode);
	void (*bender) (int dev, int chn, int value);
	int (*alloc_voice) (int dev, int chn, int note, struct voice_alloc_info *alloc);
	void (*setup_voice) (int dev, int voice, int chn);
	int (*send_sysex)(int dev, unsigned char *bytes, int len);
	struct voice_alloc_info alloc;
	struct channel_info chn_info[16];
	int emulation;
	unsigned char sysex_buf[64];
	int sysex_ptr;
};
struct midi_input_info {
	int m_busy;
	unsigned char m_buf[10];
	unsigned char m_prev_status;
	int m_ptr;
	int m_state;
	int m_left;
};
struct midi_operations {
	struct midi_info info;
	struct synth_operations *converter;
	struct midi_input_info in_info;
	int (*open) (int dev, int mode, void (*inputintr)(int dev, unsigned char data), void (*outputintr)(int dev));
	void (*close) (int dev);
	int (*ioctl) (int dev, unsigned int cmd, caddr_t_ arg);
	int (*outputc) (int dev, unsigned char data);
	int (*start_read) (int dev);
	int (*end_read) (int dev);
	void (*kick)(int dev);
	int (*command) (int dev, unsigned char *data);
	int (*buffer_status) (int dev);
	int (*prefix_cmd) (int dev, unsigned char status);
	void *coproc;
	void *devc;
};
extern struct midi_operations *midi_devs[];
extern int sound_alloc_mididev(void);
extern void sound_unload_mididev(int dev);
extern void sequencer_init(void);
extern int midi_synth_ioctl(int dev, unsigned int cmd, caddr_t_ arg);
extern int midi_synth_kill_note(int dev, int channel, int note, int velocity);
extern int midi_synth_set_instr(int dev, int channel, int instr_no);
extern int midi_synth_start_note(int dev, int channel, int note, int volume);
extern void midi_synth_reset(int dev);
extern int midi_synth_open(int dev, int mode);
extern void midi_synth_close(int dev);
extern void midi_synth_hw_control(int dev, unsigned char *event);
extern int midi_synth_load_patch(int dev, int format, const char *addr, int offs, int count, int pmgr_flag);
extern void midi_synth_panning(int dev, int channel, int pressure);
extern void midi_synth_aftertouch(int dev, int channel, int pressure);
extern void midi_synth_controller(int dev, int channel, int ctrl_num, int value);
extern void midi_synth_bender(int dev, int chn, int value);
extern void midi_synth_setup_voice(int dev, int voice, int chn);
extern int midi_synth_send_sysex(int dev, unsigned char *bytes, int len);
/* ---- end of OSS internals ---- */

#define QSZ 8192
static unsigned char q[QSZ];
static volatile unsigned qh, qt;		/* head: kernel writers; tail: daemon */
static struct wait_queue *rq;
static int reader;			/* daemon attached */
static int mdev = -1, qmajor = -1;
static unsigned long dropped;

static void qput(unsigned char c)
{
	unsigned n = (qh + 1) % QSZ;
	if (!reader) return;
	if (n == qt) { dropped++; return; }
	q[qh] = c;
	qh = n;
}

/* ---- OSS MIDI device ---- */
static int mw_open(int dev, int mode, void (*in)(int, unsigned char), void (*out)(int))
{
	MOD_INC_USE_COUNT;
	return 0;
}

static void mw_close(int dev)
{
	unsigned long f;
	int c;
	save_flags(f); cli();
	for (c = 0; c < 16; c++) {	/* don't leave notes hanging */
		qput(0xb0 | c); qput(123); qput(0);
		qput(0xb0 | c); qput(64); qput(0);
	}
	restore_flags(f);
	wake_up_interruptible(&rq);
	MOD_DEC_USE_COUNT;
}

static int mw_out(int dev, unsigned char c)
{
	unsigned long f;
	save_flags(f); cli();
	qput(c);
	restore_flags(f);
	wake_up_interruptible(&rq);
	return 1;
}

static int mw_nop(int dev) { return 0; }
static void mw_kick(int dev) { }

static struct synth_info mw_synth_info = { "Mwave SYN22K", 0, SYNTH_TYPE_MIDI, 0, 0, 128, 0, 128, SYNTH_CAP_INPUT };

static struct synth_operations mw_synth = {
	"MWAVE",
	&mw_synth_info,
	0,
	SYNTH_TYPE_MIDI,
	0,
	midi_synth_open,
	midi_synth_close,
	midi_synth_ioctl,
	midi_synth_kill_note,
	midi_synth_start_note,
	midi_synth_set_instr,
	midi_synth_reset,
	midi_synth_hw_control,
	midi_synth_load_patch,
	midi_synth_aftertouch,
	midi_synth_controller,
	midi_synth_panning,
	NULL,
	midi_synth_bender,
	NULL,
	midi_synth_setup_voice,
	midi_synth_send_sysex
};

static struct midi_operations mw_midi = {
	{ "Mwave SYN22K wavetable", 0, 0, SNDCARD_MPU401 },
	&mw_synth,
	{0},
	mw_open,
	mw_close,
	NULL,
	mw_out,
	mw_nop,
	mw_nop,
	mw_kick,
	NULL,
	mw_nop,
	NULL
};

/* ---- /dev/mwmidiq: the daemon's end ---- */
static ssize_t q_read(struct file *file, char *buf, size_t count, loff_t *ppos)
{
	size_t n = 0;
	unsigned long f;
	while (qh == qt) {
		if (file->f_flags & O_NONBLOCK) return -EAGAIN;
		interruptible_sleep_on(&rq);
		if (signal_pending(current)) return -ERESTARTSYS;
	}
	while (n < count && qh != qt) {
		unsigned char c;
		save_flags(f); cli();
		c = q[qt];
		qt = (qt + 1) % QSZ;
		restore_flags(f);
		if (put_user(c, buf + n)) return n ? n : -EFAULT;
		n++;
	}
	return n;
}

static unsigned int q_poll(struct file *file, poll_table *wait)
{
	poll_wait(file, &rq, wait);
	return qh != qt ? POLLIN | POLLRDNORM : 0;
}

static int q_open(struct inode *inode, struct file *file)
{
	if (reader) return -EBUSY;
	reader = 1;
	qh = qt = 0;
	MOD_INC_USE_COUNT;
	return 0;
}

static int q_release(struct inode *inode, struct file *file)
{
	reader = 0;
	MOD_DEC_USE_COUNT;
	return 0;
}

static struct file_operations q_fops = {
	read: q_read,
	poll: q_poll,
	open: q_open,
	release: q_release,
};

int init_module(void)
{
	qmajor = register_chrdev(0, "mwmidiq", &q_fops);
	if (qmajor < 0) return qmajor;
	mdev = sound_alloc_mididev();
	if (mdev < 0) {
		unregister_chrdev(qmajor, "mwmidiq");
		printk(KERN_ERR "mwmidi: no free OSS MIDI slot (is sound.o loaded?)\n");
		return -EBUSY;
	}
	mw_synth.midi_dev = mdev;
	midi_devs[mdev] = &mw_midi;
	sequencer_init();
	printk(KERN_INFO "mwmidi: Mwave SYN22K on OSS MIDI device %d (/dev/midi0%d), queue major %d\n", mdev, mdev, qmajor);
	return 0;
}

void cleanup_module(void)
{
	sound_unload_mididev(mdev);
	unregister_chrdev(qmajor, "mwmidiq");
	printk(KERN_INFO "mwmidi: unloaded (%lu bytes dropped)\n", dropped);
}
