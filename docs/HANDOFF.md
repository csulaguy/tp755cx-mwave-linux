# Handoff: IBM Mwave DSP on a ThinkPad 755CX under Debian woody

Goal: get Linux on a ThinkPad 755CX to drive the IBM Mwave DSP directly, so it
can load IBM's DSP modules and play a test WAV, without IBM's manager.
Later: better OS/2 or Win3.11 drivers, and a wavetable SF2 from IBM's samples.

## Environment

- **Target:** ThinkPad 755CX, hostname `tp755cx`, Debian
  woody, kernel **2.2.20** (APM built in, off unless booted with `apm=on`),
  gcc 2.95. There's also a Win/DOS partition on `hda1` (LILO entry
  `Win/DOS(hda1)`), which could run IBM's own DOS drivers for comparison.
- **Access:** telnetd and ftpd running. Log in as an ordinary user, then `su`.
  Use binary mode for FTP. The owner sets credentials; Claude doesn't type passwords.
- **Build:** compile C on the 755 itself (`make`). The Python tools need
  Python 3.6+ and run on the dev machine, not on woody.
- **Clock:** the 755's clock was wrong; it's now set. If tar warns about future
  timestamps, ignore it.

## Files (in this archive, `mwave-handoff/`)

| Path | What |
|---|---|
| `ibm-originals/mww224-1/2/3.exe` | IBM Mwave 2.24 for Win 3.1 (Sydex self-extracting floppy images) |
| `ibm-originals/mwmidwin.exe` | IBM Mwave MIDI sample set (PKZIP SFX) |
| `extracted/mwave224/<component>/<group>/` | All 318 files from the 3 disks, already decompressed |
| `extracted/disk_images/disk1-3.img` | The three 1.44 MB floppy images |
| `samples/*.WAV` | All 569 wavetable samples |
| `test-tools/mwtools/` + `mwtools-smi.tar.gz` | **Current** test tools for the 755 (C, builds on woody); upload the tarball |
| `analysis-tools/` | Extraction and analysis tools + key disassembly listings |

### Analysis tools (`analysis-tools/`)
- `x86dos.c`: small 8086/DOS emulator. It ran IBM's Sydex extractor and captured
  the floppy writes into `.img` files. Usage: `x86dos prog.exe out.img $'\r\r\r\rY\r\r\r\r\r'`
  (4 Enters, then Y to accept IBM's license).
- `fat12.py`: extracts files from a FAT12 image.
- `is3list.py` + `blast.py`: InstallShield 3 `.LIB` archives (PKWARE DCL implode decoder).
- `ne.py`: NE (16-bit Windows/OS2) segment and export lister. Counts port I/O per segment.
- `dspfmt.py`, `dspdump.py`: IBM `.DSP` module decoder (see below). Run with `MWFILES=extracted/mwave224`.
- `MWDP0400_disasm.txt`: IBM's DOS power driver. Has the BIOS calls and config register logic.
- `DOSXAPI_seg12_hw_disasm.txt`: IBM DOS manager's hardware layer. Has the port protocol.

## Hardware facts (from IBM's code, verified by reading it)

### BIOS (ThinkPad APM OEM function, `INT 15h AX=5380h BX=6000h`)
- `CX=1000h`, ES:DI -> buffer: query config. **Works** on the 755. Returns:
  `30 4e c7 00 01 0a 07 00 f8 02 03 01 30 03 ff 01 20 02 05 01`
  - +0 DSP base **0x4E30** (mask low nibble) | +4 enabled=1 | +5 DSP IRQ=**10** | +6=7
  - +7 UART on=0 | +8 UART port 0x2F8 | +A UART IRQ 3 | +B flag=1
  - +C MIDI port 0x330 | +E MIDI IRQ 255 | +10 SB 0x220 | +12 SB IRQ 5 | +13 SB DMA 1
- `CX=1101h`: DSP power **on**; `CX=1100h`: off.
- Power-on works by triggering an **SMI**. The BIOS reads CMOS 0xFE/0xFF to get
  SMI port **0x15EE**, writes 0x80 there, and the SMI handler reads its
  arguments from the live CPU registers.
- After power-on, IBM writes config regs 3, 4 and 0x10 (see `mwcfg.h`). For this
  machine they come out as cfg3=E029, cfg4=9E0A, cfg10=0026.

### DSP ports (base 0x4E30)
| Port | Use |
|---|---|
| +0 | control: chip id bits 0-6 (IBM accepts 0x21/0x29; MWDP also checks 0x39), bit7 config mode, bit9 alt run, bit10 I-store mode, bit11 register mode (IRQ ack via index 0xB9), bit13 reset, bit15 run |
| +4 | memory address (word address) / config index in config mode |
| +8 | D-store data word / top 8 bits of an instruction / config data |
| +A | low 16 bits of an instruction (I-store) |
| +C | read-and-clear |

- Instructions are **24 bits**: opcode bits 16-23, operand bits 0-15.
- IBM's reset: set bit13, clear bit15, set bit15, clear bit13 (leaves the DSP running).
- Halt: clear bit15.
- The port offsets match the later 3780i (`linux/drivers/char/mwave/3780i.h`,
  removed in Linux 7.0), but the **control bits differ**: don't use 3780i.c's.

## Status

1. **Done:** extraction of every IBM file; `.DSP` format decoded and checked
   against all 128 modules (865 segments, 9,885 symbols).
2. **Done, tested on hardware:** the BIOS query runs from Linux via vm86 (`mwprobe`).
3. **In progress: DSP power-on.** The first attempt returned `CF=1 AX=A180`
   with the DSP reading `ffff` (off). Cause: the tool emulated the OUT to
   0x15EE from C, so the SMI handler saw the wrong registers.
   `mwtools-smi.tar.gz` fixes this: the OUT now runs with the vm86 caller's
   registers loaded (`mw_smi_out` asm in `mwbios.c`). **Not yet tested.**
4. **Not started:** DSP memory test, then boot of the DSP OS, then the
   playback chain.

## Next steps

On the 755, as root:
```
cd ~ && rm -rf mwtools && tar xzf mwtools-smi.tar.gz && cd mwtools && make
./mwprobe -v --on 2>&1 | tee probe2.txt; sync
```
Success looks like this: the `INT15 ... CX=1101` line returns `CF=0`, a
`(SMI changed regs ...)` line appears after `outb 15ee`, and
`DSP control @4e30` shows id 21/29/39. Then:
```
./mwmem 0x4e30 --hold --size 2>&1 | tee mem1.txt; sync
```
If the SMI path still fails, consider: running with `apm=off`; whether the
SMI handler needs segment registers or a real-mode context; comparing against
IBM's own `MWDP0400.EXE` under DOS on `hda1` (it does exactly the same calls).

A hard hang needs the owner to power-cycle the 755. Always `sync` after each step.

## `.DSP` module format (RIFF `MSP `)

Top-level chunks: `isp ` (copyright), `toc ` (`tsk`/`iseg`/`dseg`/`biot` entries
with file offsets), `mod ` (`mhdr`, `tins` task instances, `gpcc`/`itcc`
connections, `osin`), `task` (`thdr`: name, type, frame manager e.g. `CDDAC`,
rate 44100; `stnd`/`actv` entry labels; `cs`/`ds`/`dds` segment names;
`hwid`), `os  ` (in MWOS2780), and `code`/`data` segments.

Segment sub-chunks:
- `shdr`: pstring name, u32, u16, u16, u16, u32 size (words).
- `imag`: u32 offset (bytes for data, words for code), u32 count, then
  count x 4 bytes (code) or x 2 bytes (data). There can be several. The image may
  be shorter than the segment (the rest is BSS).
- `pubs`: 8-byte records (u16 nstr offset, u16 value, u32 flags; 0x40000 =
  absolute equate). **Data symbol values are byte addresses**, code values are
  instruction addresses.
- `xtrn`: 28-byte relocation records. +6 u16 index, +8 u16 = offset of the
  name in `dstr`, +10 u32 = target location, +14/+15 kind bytes. Code (1,1) =
  data address in operand; code (0,2)/(0,1) = code address; data (0,129) =
  16-bit pointer. **Relocation = add the resolved address into the low 16 bits**
  (confirmed statistically: the target operand bits are always zero).
- `dstr`: 6-byte header then pstring+NUL names (external symbols, e.g.
  `SYSRTN`, `SYSDSPTR` from the OS).
- `nstr`: pstring+NUL name table for `pubs`.
- Data only: `gpc ` (GPC buffer descriptors), `itcb`, `ipc `, `dma `.

Key modules (paths under `extracted/mwave224/`):
- `MANAGER/CARD/MWOS2780.DSP`: DSP OS (`INITRTN`, `SCHEDLER`, `FM`,
  `SYSRTN`, data `DONEINIT`, `SYSDSPTR`, hardware equates like `PMHALT`). Relocatable.
- `MANAGER/CARD/INIX0430.DSP`: card init (`mwosinit`).
- `MANAGER/CARD/MWBI0401.DSP`: DSP "BIOS" (codec/TAIO).
- `MANAGER/CARD/MEIO0430.DSP`: MEIO.
- Playback chain (from `MWGAMES/DIR/SB.SCR`):
  `STP22S.DSP` (22 kHz stereo player) -> `INT2244.DSP` (22->44 kHz) -> `BIOS CDDAC_INPUT`.
- `.SCR` files are plain-text manager scripts (`loadmodule`, `connectgpc`).

## Where to find the rest in IBM's binaries
- Manager API (named exports): `MANAGER/DLL/MWAVE.DLL` (Windows) and
  `MANAGER/DOS/DOSXAPI.DLL` (DOS, DOS/16M extender). dspInit, dspLoadModule,
  dspConnectGPC, dspReset, dspRun, DSPBIOS_MEMXFER.
- `MWAVE.INI` section `[Mwave,Board,tag=0430]`, keys Port, IRQ, DMA, ChipId,
  MemSize, bios, MWOSInit. Generated at install time; not on the disks.
- Wave driver: `PCMWAVE/DIR/MWSOUND.DRV`. Data mover: `MANAGER/DLL/MWDMW16.DLL`.

Next reverse-engineering target: DOSXAPI `dspInit`. It sets the load order of
MWOS2780 + INIX0430 + MWBI0401, the memory placement, symbol resolution
against the OS, and the boot handshake (watch `DONEINIT`).

## Wavetable samples
`mwmidwin.exe` holds an InstallShield 3 archive spanning WAV.1-WAV.5 (stored
uncompressed): 569 WAVs, 16-bit mono 22050 Hz, with `inst` (key range) and
`cue` (loop) chunks. The program-to-sample map (`midimap.*`) wasn't found yet;
check `MIDI32/DIR/MWSYNLSC.DRV`.

## Rules the owner set
- GitHub push later is fine, but **only our code and notes**: no IBM binaries,
  microcode or samples.
- The owner doesn't care about IBM's 1997 license (no reverse-engineering clause concerns).
