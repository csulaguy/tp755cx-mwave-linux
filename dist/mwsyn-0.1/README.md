# mwsyn 0.1: sound on the IBM Mwave DSP, ThinkPad 755CX/CE, Linux 2.2 (Debian woody)

Contains IBM DSP code (`dsp/*.img`) and works from IBM's instrument samples:
private use only.

## Install

    sh install.sh          # as root, on the 755: builds, installs to /opt/mwave/syn,
                           # /usr/local/bin, /usr/local/sbin, /etc/init.d/mwave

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

The synth half of the MIDI port is the `mwmidid` daemon. It keeps a full
General MIDI set in RAM (2 MB, 312 samples), so a program can pick any
instrument at any time. The set is built once (about 36 s on a P75, with a
progress bar) and cached in `/var/cache/mwmidid.bank`. After that a start
loads it in about 1.5 s, even if the buffer lands at other physical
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
| `mwdma.o kb=2048` | sample buffer below 16 MB. `mwmemflush` runs first to push the page cache out of low memory. |
