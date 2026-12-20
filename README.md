# tp755cx-mwave-linux

Linux sound for the IBM Mwave DSP in the ThinkPad 755CD/CE/CV/CX (Debian woody,
kernel 2.2): powers the DSP on through the BIOS, loads IBM's DSP code without
IBM's Mwave manager, and gives Linux

- `/dev/dsp` and `/dev/mixer` (OSS PCM playback: mpg123, sox and the like),
- `/dev/sequencer`, `/dev/music`, `/dev/midi00`: a MIDI port played by the
  DSP's wavetable synth,
- `mwtrk`, a tracker-style MIDI player, in three builds (DSP synth, CPU mix
  to `/dev/dsp`, MIDI through `/dev/sequencer`),

all of it at the same time, started at boot with a progress display.

**Supported machines:** ThinkPad 755CD, 755CE, 755CV and 755CX. They're
all the same base machine with the same Mwave DSP sound (the letters mean
CD-ROM, the screen or the processor, not different sound hardware), so this
works on any of them. Developed and tested on a 755CX.

**Install:** on Debian woody, the ready-built package
[`dist/deb/mwsyn_0.1-1_i386.deb`](dist/deb/mwsyn_0.1-1_i386.deb): `dpkg -i` it, or add it as an apt source and
`apt-get install mwsyn`. No compiling: it carries the programs, the kernel modules for woody's 2.2.20 kernel,
the DSP images and IBM's 569 wavetable samples. Other distributions (Slackware and the rest): you're mostly on
your own, build from source. Details and use: [`dist/mwsyn-0.1/README.md`](dist/mwsyn-0.1/README.md); source
package `dist/mwsyn-0.1.tar.gz`.

| Path | What |
|---|---|
| `dist/deb/` | the Debian package (`mwsyn_0.1-1_i386.deb`) and its apt index; `dist/mkdeb.sh` and `dist/mkwoody.sh` build it |
| `dist/mwsyn-0.1/` | the source package: sources, DSP images, install script, boot script |
| `mwtools/` | the C sources (kernel modules, daemon, players, test tools) |
| `loader/` | IBM `.DSP` module parser and the linker (`mwlink.py`) that builds DSP memory images |
| `mwdev/` | `mwdos`: runs IBM's Mwave Developers Toolkit (DSP assembler, C compiler, linker) headless in DOSBox |
| `analysis/`, `tools/` | getting at IBM's files: 8086/DOS emulator for the Sydex disk extractors, FAT12, InstallShield 3 / PKWARE DCL, NE lister |
| `docs/STATUS.md` | findings and progress, in order |
| `ibm/`, `ibm-files/` | IBM's software, DSP code, samples and toolkit (see below) |

## IBM material

This repository includes IBM's Mwave driver disks, DSP microcode, wavetable
samples and developer toolkit, and DSP images built from them. **They are the
property of IBM (and, for the toolkit, Intermetrics), not of this project's
author, and are not covered by this project's license.** They are here only so
this long-abandoned hardware can still be used and preserved. Details, owners
and a takedown contact: [`NOTICE.md`](NOTICE.md).

## License

This project's own code and documentation: Copyright (C) 2026 csulaguy,
licensed under the GNU General Public License, version 2 (`LICENSE`), the
same license as the Linux kernel its modules run in. Each source file
carries an `SPDX-License-Identifier: GPL-2.0-only` line.

The IBM material listed in `NOTICE.md` is **not** covered by this license.
