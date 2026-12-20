# mwsyn 0.1: sound on the IBM Mwave DSP, ThinkPad 755CD/CE/CV/CX, Linux 2.2 (Debian woody)

**Supported machines:** ThinkPad 755CD, 755CE, 755CV and 755CX. They're
all the same base machine with the same Mwave DSP sound (the letters mean
CD-ROM, the screen or the processor, not different sound hardware), so this
works on any of them. Developed and tested on a 755CX.


Uses IBM's DSP code and instrument samples (see "IBM files" below).

> **Copyright notice.** The DSP microcode (`dsp/*.img`, `*.sym`, built from
> IBM's `.DSP` modules) and the instrument samples are copyright ©
> International Business Machines Corporation. They are not the property of
> this package's author, who claims no ownership of them and no right to
> license them, and they are not covered by this package's license. They are
> provided as is, without warranty, only so this abandoned hardware can still
> be used. IBM, Mwave and ThinkPad are trademarks of IBM (ThinkPad now of
> Lenovo). Rights holders who want them removed: open an issue on the
> project's repository. Full notice: `NOTICE.md` in the repository.

## IBM files: what goes where

Two sets of IBM files are needed. This package already includes the built
DSP images (`dsp/`); the samples you add yourself. Both come from IBM's Mwave 2.24 drivers for Windows 3.1, which archive sites still
carry:

| IBM download | What's in it |
|---|---|
| `mww224-1.exe`, `mww224-2.exe`, `mww224-3.exe` | Mwave 2.24 driver disks (self-extracting floppy images). They hold the DSP modules (`*.DSP`). |
| `mwmidwin.exe` | the wavetable sample set: 569 WAVs (a PKZIP self-extractor holding an InstallShield 3 archive, `WAV.1` to `WAV.5`) |

Put them in the package like this **before** running `sh install.sh`:

    mwsyn-0.1/
      ibm/dsp/        the six DSP modules, from the driver disks:
                        MWOS2780.DSP  INIX0430.DSP  MWBI0401.DSP   (MANAGER\CARD)
                        MEIO0430.DSP                               (MANAGER\CARD_DSP)
                        INT2244S.DSP                               (MANAGER\DSP)
                        SYN22K.DSP                                 (MIDI32\DIR)
      ibm/samples/    all 569 *.WAV files from mwmidwin.exe (ACCORD46.WAV ... )

Then:

1. **Build the DSP images** on any PC with Python 3 (woody doesn't have it):
   `sh tools/mkimages.sh`. This links IBM's modules into `dsp/play.img`,
   `dsp/syni.img` and the symbol maps, the same way IBM's driver lays them
   out in DSP memory. Copy the whole package to the ThinkPad afterwards.
2. **On the ThinkPad, as root:** `sh install.sh`. It builds the programs and
   kernel modules, copies the samples to `/opt/mwave/samples`, and installs
   everything (paths under "Files" below). It stops if `dsp/` is incomplete
   and warns if samples are missing.

You can also copy the WAVs straight to `/opt/mwave/samples` yourself; then
`ibm/samples/` can stay empty.

**Shortcut:** the project's repository already has all of this unpacked:
the 569 WAVs in `ibm/mwave-handoff/samples/` and the DSP modules under
`ibm/mwave-handoff/extracted/mwave224/` (paths as listed above). Copy the
WAVs into `ibm/samples/` and you're done.

A script that unpacks IBM's downloads for you is planned. Until then:
`mwmidwin.exe` opens with `unzip`, and its `WAV.*` archive and the driver
disks need an InstallShield 3 extractor and a floppy-image extractor.

## License

The package's own code: Copyright (C) 2026 csulaguy, GNU General Public
License version 2 (`LICENSE`). The IBM files (DSP images, samples) are not
covered by it; see the copyright notice above and `NOTICE.md`.

## Install

### The easy way: the Debian package (no compiling)

`dist/deb/mwsyn_0.1-1_i386.deb` in the repository has everything built and ready: the programs, the kernel
modules for Debian woody's 2.2.20 kernel, the DSP images and IBM's 569 wavetable samples. It's for **Debian
woody (3.0) with its stock 2.2.20 kernel**. On another distribution or kernel you're on your own: build from
source (below).

Copy the `.deb` to the ThinkPad (FTP, a CD or another PC: it's 6 MB, too big for a floppy), then as root:

    dpkg -i mwsyn_0.1-1_i386.deb
    /etc/init.d/mwave start          # or reboot: it starts at every boot

Or with apt: put the `.deb` and `dist/deb/Packages.gz` in one directory, say `/root/mwave-apt`, then

    echo 'deb file:/root/mwave-apt ./' >> /etc/apt/sources.list
    apt-get update
    apt-get install mwsyn

`apt-get remove mwsyn` takes it off again (`--purge` also deletes its caches and the boot links).
The package installs to `/opt/mwave` (programs, modules, DSP images, samples), `/usr/bin`, `/usr/sbin/mwpcmctl`
and `/etc/init.d/mwave`, and replaces what an earlier `sh install.sh` put in `/usr/local`.

The package is built by `dist/mkdeb.sh`, which compiles everything with woody's own gcc 2.95 and
kernel-headers-2.2.20 in a woody chroot that `dist/mkwoody.sh` builds from archive.debian.org.

### From source

    sh install.sh          # as root, on the 755 (after "IBM files" above): builds,
                           # installs to /opt/mwave/syn, /usr/local/bin,
                           # /usr/local/sbin, /etc/init.d/mwave

## Two ways to run the DSP

**Shared mode (normal): `mwpcmctl up`**, also run at boot by `/etc/init.d/mwave`.
The DSP runs the wavetable synth and a PCM input side by side. The DSP's
DAC task (CDDAC000) adds them together, so everything below can play at once:

| Device | What | Module |
|---|---|---|
| `/dev/dsp` | PCM playback: 8/16-bit, mono/stereo, 4-48 kHz (resampled to 44.1 kHz). No capture, no mmap. | `mwdsp.o` |
| `/dev/mixer` | VOLUME, PCM, SYNTH | `mwdsp.o` |
| `/dev/sequencer` | MIDI port "Mwave SYN22K wavetable" (playmidi -e, kmid external MIDI) | `mwmidi.o` + `sound.o` |
| `/dev/music` | the same port listed as a synth | |
| `/dev/midi00` | raw MIDI bytes | |

The synth half of the MIDI port is the `mwmidid` daemon. It keeps a General
MIDI set in RAM (2 MB, 312 samples), so any program can pick any instrument
at any time. With only one or two samples per instrument, some notes get
stretched far from their sample and sound off. So `mwtrk-seq` and `mwseqplay`
first send a preload (a SysEx message, see `src/mwcommon.h`) listing the
song's notes, and the daemon loads exactly those samples. That takes about 2 s
before the song starts. Other MIDI programs get the general set.

The first start converts IBM's WAVs (with a progress bar on the console)
and caches them in `/var/cache/mwsyn/` and `/var/cache/mwmidid.bank`. After
that a start takes about 1.5 s, even if the buffer lands at other physical
addresses. Its log is `/var/log/mwmidid.log`.

    mwpcmctl up | down | status
    mwpcmctl up --pcm-only     # just /dev/dsp + /dev/mixer, no synth (older, lighter image)

**Standalone synth: `mwtrk` / `mwmidi` with shared mode down.** They bring the
DSP up and down themselves and load only the samples the song uses.

## Players

    mwtrk     [-x] [-n VOICES] [-m utf8|cp437|dec] [FILE.MID | DIR]   # tracker, DSP synth
    mwtrk-oss [same options] [-o /dev/dsp]                            # tracker, CPU-mixed samples to /dev/dsp
    mwtrk-seq [same options] [-o PORT]                                # tracker, MIDI out through /dev/sequencer
    mwmidi FILE.MID [VOICES] [VOLUME%]                                # plain player, DSP synth
    mwseqplay [-l] [-m] [-d PORT] FILE.MID                            # MIDI file through /dev/sequencer (-m: /dev/music)
    mwplayoss FILE.WAV | --tone HZ SECONDS RATE BITS CHANNELS         # WAV through /dev/dsp
    mwmix [CONTROL [LEVEL | LEFT:RIGHT]]                              # show/set /dev/mixer (vol, pcm, synth)

Tracker keys: F1 help, F2 open, F10 menus, Space play/pause, Q quit. Mouse:
PuTTY/xterm mouse reporting, or the TrackPoint on the console through
`/dev/psaux` when gpm isn't running (`MWTRK_NOPS2=1` turns that off).

`mwtrk` and `mwmidi` share the synth with `mwmidid` through an owner lock
(`/var/run/mwsyn.owner`). When a player starts, `mwsynctl` asks the daemon to
step aside. The daemon also lets go after 10 s without MIDI, and takes the
synth back on the next MIDI byte.

## Boot

`/etc/init.d/mwave` (S95) runs `mwpcmctl up` and prints each step:

    Starting Mwave DSP sound:
      DSP: OS, codec, wavetable synth, PCM input...
      /dev/dsp, /dev/mixer: ready
      /dev/sequencer, /dev/midi00: Mwave SYN22K MIDI port
      wavetable samples: 312 (2111 KB) from cache

- `touch /etc/mwave.noboot` stops it starting at boot.
- If a start ever hangs the machine, the next boot skips the DSP and says so.
  To retry: `rm /var/lib/mwave/starting; /etc/init.d/mwave start`.

## Safety

- The synth streams samples by ISA bus-master DMA (channel 7). Powering the
  DSP off while that DMA is live can hard-hang the 755. The scripts always
  mask channel 7 first. Use `mwpcmctl down` or `mwsynctl down`, never
  `mwprobe --off` by hand while the synth runs.
- If a player is ever killed hard: `/opt/mwave/syn/mwsynctl force-down`.

## Files

| Path | What |
|---|---|
| `/opt/mwave/syn/` | binaries, modules (`mwdma.o`, `mwdsp.o`, `mwmidi.o`), DSP images (`syni.img`, `play.img`) and symbol maps (`syni.sym`, `syna.sym`, `play.sym`) |
| `/opt/mwave/samples/` | IBM's instrument WAVs (from mwmidwin.exe) |
| `/var/cache/mwsyn/`, `/var/cache/mwmidid.bank` | converted samples and the daemon's set; safe to delete (rebuilt on the next start) |
| `mwdma.o kb=2048` | sample buffer below 16 MB. `mwmemflush` runs first to push the page cache out of low memory. |
