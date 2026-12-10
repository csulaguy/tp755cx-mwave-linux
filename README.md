# tp755cx-mwave-linux

Mwave drivers for Linux for the IBM ThinkPad 755CE/CX.

Driving the IBM Mwave DSP on a ThinkPad 755CX directly from Linux (Debian
woody, kernel 2.2): power it on through the BIOS/SMI interface, load IBM's DSP
modules, and play audio, without IBM's Mwave manager.

| Path | What |
|---|---|
| `mwtools/` | C tools that run on the 755: `mwprobe` (BIOS query, DSP power-on), `mwplay` (boot the DSP OS, board init, MEIO codec setup, play WAV), `aicplay`, `mwpeek`, test scripts |
| `loader/` | `.DSP` module parser and linker (`mwlink.py`) that builds the DSP memory image |
| `analysis/` | Tools for getting at IBM's files: 8086/DOS emulator for the Sydex disk extractors, FAT12, InstallShield 3 / PKWARE DCL, NE lister |
| `bin/tn755.py` | Runs shell commands on the 755 over telnet |
| `docs/STATUS.md` | Where things stand |
| `docs/HANDOFF.md` | Hardware notes and the `.DSP` format |

This repository holds only our own code and notes. IBM's software, DSP
microcode and samples are not included; you need your own copy of the Mwave
2.24 for Windows 3.1 disks.

Status: WAV playback works on the 755CX speaker (`mwtools/test.sh`). MIDI (FM, then wavetable) is next. See `docs/STATUS.md`.
