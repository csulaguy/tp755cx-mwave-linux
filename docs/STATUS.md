# Mwave on the 755CX: status (2026-12-09)

Supersedes the "Status" section of `docs/HANDOFF.md`.

## Working on hardware
- **DSP OS boots (2026-12-09):** `loader/mwlink.py` places and relocates
  MWOS2780 (code at I 0, PDSEG at D 0), `mwtools/mwload` writes it (0 verify
  errors), clears control bit 15, and the OS runs: DONERT counts ~198k/s,
  FMPTR/SYSDSPTR cycle through NRT/NRT2, ACTIVATE stays 0, no error words.
- Control bit 15 is HALT (1 = stopped), not RUN. IBM's reset sequence leaves
  the DSP reset and halted; clearing bit 15 starts it (DOSXAPI 12:0000).
- DSP power-on via the BIOS/SMI path: `./mwprobe -v --on` returns CF=0, AH=00;
  chip id **0x29**; config regs 3/4/0x10 written (control reads `a029`).
- DSP memory read/write through the ports: D-store and I-store test ok.
  **D-store 32768 words, I-store 32768 words** (24-bit instructions).

## Bugs fixed in `mwtools/mwbios.c` (handoff's `mwtools-smi` never worked)
1. The top-level `__asm__` switched to `.text` without `.previous`, so gcc put
   `mwbios_verbose` in `.text`: the first write segfaulted.
2. A byte OUT zeroed AH: the SMI handler must see AX=5380.
3. `out imm8` wrote its port into DX and back into the BIOS registers. That
   wiped DH=15h (read from CMOS 0xFF), so the SMI OUT went to 00EE.
4. Flags set by the SMI handler are now passed back to the BIOS code.

`mwprobe` also prints AH as the status (IBM ignores CF), and shows the DSP
state even when the call fails.

## What the BIOS does for CX=1101 (from probe4.txt)
CMOS FF/FE -> SMI port 15EE; `out dx,al` with AX=5380 BX=4901 CX=0000;
the handler returns AH=00; then the BIOS writes port 94h (F7).

## Layout
- `mwtools/`: our code (edit here). `dist/mwtools-smi2.tar.gz`: packaged.
- `bin/tn755.py 'cmd' ...`: runs commands on the 755 as root over telnet.
- On the 755: `/root/mw2/mwtools` (new build + probe4.txt, mem2.txt).
  The old build and logs are in `/home/USER/mwtools`.
- Push to the 755: `python3 -m http.server 8765 --bind DEV_PC_IP --directory dist`,
  then `wget` from the 755.

## Next
Reverse-engineer DOSXAPI `dspInit`: load order MWOS2780 + INIX0430 + MWBI0401,
placement, symbol resolution, and the boot handshake (DONEINIT). Then
STP22S -> INT2244 -> CDDAC playback.

## Milestone: dspInit equivalent works (INIX0430 runs, DONEINIT set)

- Task control block (TCB): 8 words just below each task's DDS (manager 26:0000):
  +0/+2 cycles+2 (u32), +4 alt entry, +6 standby entry, +8 active entry,
  +A OS return (FMRTN/AFMRTN/NRTM1RTN/NRTM2RTN by task type = thdr byte 0),
  +C list link (next task's DDS), +E current entry. The OS walks lists of DDS
  pointers: SYSRTN does r3=[dds-6], r0=[dds-4], jump r3; NRTM1RTN does
  r3=[dds-2], SYSDSPTR=r0, jump r3.
- NRT list insert (35:0301): link = [head]; [head] = dds. NRT1FTCB (byte 0x626)
  and NRT2FTCB (0x60a) are themselves link fields of OS pseudo-TCBs.
- Code relocation class 2 is PC-relative (opcode 64/66/67 jumps, 05-07,
  14-17); class 1 absolute. Getting this wrong sent INIX into empty I-store,
  which wrapped to vector 0 -> ERRIDENT |= 0x200 and a hang.
- `mwload 0x4e30 osinit.img --run --link 626,cfa` on the 755: DONEINIT=0004,
  DONERT counting, AIC1/AIC2/CD interrupt blocks live, no errors.
- analysis/dsplist.py lists DSP code with symbolic relocations.

## Current blocker (codec)

The first full playback attempt (tone1) ran with SYSTMP resolved to absolute
bytes 0x42-0x4A, so CDDAC000 wrote into the power-management registers and the
OS stopped with ERRIDENT=0002. Since then INIX0430 hangs in its codec handshake
(case CARDINIT+56, polling ADCADD), even after a BIOS DSP power-off of 15 s.
The codec needs a full machine reset (reboot or power cycle of the 755).
SYSTMP is fixed in mwlink.py; the next attempt after the reset is:

    mwprobe --on
    mwplay 0x4e30 /root/mw2/play.img /root/mw2/play.sym --tone 440 --seconds 3
    mwplay 0x4e30 /root/mw2/play.img /root/mw2/play.sym FILE.WAV

## 2026-12-09: audio reaches the DAC buffer

After a reboot of the 755 the codec came back; INIX0430 completes, the CDDAC
frame manager installs, CDDAC000 runs, and mwplay streams a WAV through a
virtual GPC into CDDACBUF (verified by reading the mixed samples back). Not
yet confirmed by ear. `tools/danube.py` synthesizes a Blue Danube snippet
(like IBM's boot test) for that.

## 2026-12-09: WAV PLAYS (heard on the 755CX speaker, loud)

`test.sh` plays the Blue Danube at 44.1 kHz through the 16-bit codec:
mwprobe --on; mwplay --meio 0000,00ff FILE.WAV. The missing piece was MEIO0430
(MANAGER/CARD_DSP), loaded exactly as IBM's MWGAMES/GAMES/SBMEIO01.SCR does for
the ThinkPad 755: MEIO on the AIC1 frame manager, CD_Request = FFFF (codec
power-up state machine, CD_State -> 9), then MEIODATA = 0000 00FF and
MEIO_CMD = 2, which sets the analog switch banks (CDC16CW3 = 00FF).
Without the switch banks the only sound is faint leakage from AIC1.

Next: DSP-side WAV feeding without the mirror trick, MIDI, then drivers.

## Plan: FM (OPL) then wavetable

IBM's module graphs are plain-text scripts in MWGAMES/DIR/*.SCR (SBPRO.SCR:
loadmodule / connectgpc / connectITCB / wds / activate). SB emulation is pure
DSP: SBPBIOS has no host-side externals (OS + ISPSTAT/ISPPCR3, the ISA slave
decode). Plan: a script runner in our loader (GPC connection, ITCB, wds,
activate), run SBPRO.SCR, then drive OPL ports 0x388 from Linux (OSS opl3 /
any Adlib player) or write the OPL register stream into FMCALC_INPUT directly.
Demo songs: MIDI32/WIN/BLUES1.MID, JAZZ1.MID. Wavetable: MIDI32/DIR/SYN22K.DSP
(pulls samples by DMA: DMARQST/SDMARQST).

## 2026-12-10: GPC buffers decoded; FM synth runs on the DSP

- **GPC buffers are hardware modulo rings.** A D-store pointer with bit 0
  set wraps inside its size-aligned block (FM22OPL3's output pointer started
  at 0x297F cycles 0x293F/0x297F; at an even 0x2900 it never wraps and runs
  through memory until the OS dies with ERRIDENT 0002). CDDAC000's virtual
  input wraps its DPTR modulo SIZEVGPC the same way (0x80/0x100/0x400 work,
  0x4000 does not). The "ffff" initial pointers in module data are odd too.
  So connecting a producer to a consumer = point both at one aligned ring
  with the same odd pointer; the mwplay mirror trick is not needed.
- GPCSYNC (OS NRT task, DDS = GPCASCB 0x0CB6) is not on any list after boot:
  the manager links it. Request = 13 words at GPCASCB (DOSXAPI 31:157C):
  {dst-partner slot, src-partner slot, src FM block, dst FM block,
  max(+1C), rate (+20,+22), mask 2*|size|-1, src gpc, dst gpc, src+18,
  dst+18, flag}; the flag (GPCASCB+0x18) is written last and cleared by
  GPCSYNC. It processes the request but does not move pointers we can see;
  we don't need it.
- gpc chunk fields (DOSXAPI 39:2547): name, dir (0 out, 1 in, 3 virtual BIOS
  input), size (words; negative = take the producer's), offset, +18, +1A,
  rate, +1C/+1E per-frame counts, +20/+22, +24, protocol (2 = synchronous
  stream, 4/16 = queue with a 4-word block {ptr, size bytes, per frame,
  partner block}).
- FMCALC3 (OPL register interpreter) takes one queue entry per register
  write, (reg << 8) | data, on its bank 0 input; FMCALC +0x10/+0x12 point at
  FMSYNTH's V_STRUCT_BANK0/1 (the ITCB connection).
- FM22OPL3 writes mono into the odd (right) words of its stereo output;
  IBM puts SBMIX22 after it. We add a second CDDAC virtual input reading the
  same ring one word later. Each CDDAC input costs 0xD5 cycles (gpc +0x40
  of CDDAC_INPUT): CDDAC000's budget at TCB+0 must go from 0xE5 to 0x1BA,
  otherwise the OS stops with ERRIDENT 0002 (cycle overrun). So TCB+0/+2 is
  a per-frame cycle budget the OS enforces, and the manager adds to it.
- `mwtools/fmsetup.sh` builds FMCALC -> FMSYNTH -> INT2244 -> CDDAC000 from
  fm2.img (mwlink.py with FM22OPL3, INT2244S, FMCALC3 and reserves VGPC,
  FMBUF, IOUT, CMDQ, FAKEGPC, VGPC2, RING); `mwtools/mwfm` plays a MIDI file
  (or --scale / --regs RR=VV / --off) by writing OPL2 registers to the queue.
- **Never use SCHED_FIFO with sleeps under 2 ms on the 755** (2.2/2.4
  nanosleep busy-waits for real-time tasks): an mwfm waiting on a dead DSP
  locked up userspace and needed a reboot.
- **Relocation class 4 (0x84) data pointers** (DOSXAPI 26:06D1) are stored
  as WORD addresses with the modulo flag (bit 0 of the byte address) moved
  to bit 15: SINTABD+1 = byte 0x1801 -> 0x8C00. mwlink.py wrote byte
  addresses, so FM22OPL3's oscillators read the wrong memory and produced
  noise. Fixed; the C major scale test now measures 261/293/328/350/393/
  439/493 Hz at CDDAC's input. 122 relocations across IBM's modules use it
  (MWBI0401's PDSEG too: play.img predates the fix).
- `mwtools/mwcap` captures a GPC stream by following its pointer; captures
  go back to the analysis box with `perl up.pl FILE` (HTTP POST).

## 2026-12-10: wavetable on the host (mwwt)

`mwtools/mwwt.c` plays General MIDI files with IBM's 569 instrument samples
(on the 755 at /opt/mwave/samples). Each sample's `inst` chunk gives the root
note, fine tune and key range; FFT checks confirm true pitch = root + fine/100
cents. The `cue ` chunk gives attack, loop start and loop end. The GM program map
is ours, built from the instrument names (IBM's midimap was not found).
Drums on channel 10 come from PERC*, HIHAT2, CRASHCYM and the rest, by `inst`
range. mwwt mixes 32 voices at 22.05 kHz stereo with linear interpolation and
writes a WAV to a file or stdout. `mwplay` now takes `-` and streams from a pipe:

    mwwt FILE.MID | mwplay 0x4e30 play.img play.sym --meio 0000,00ff - -q

On the 755 (Pentium 75) mixing takes about 30% of the CPU. A 15 s pipe run
gave 0 overruns. `wtplay.sh` wraps it. The DSP-side synth (SYN22K.DSP, with
samples fetched by DMA through DMARQST/SDMARQST) is not decoded yet.

## 2026-12-10: wavetable DMA (SYN22K) - host side, first findings

- **Hardware.** The DSP reads host memory itself as an ISA bus master. It
  requests the bus through an ISA DMA channel in cascade mode. On the 755 the
  BIOS config byte +6 = 7, so the DSP's bus-master channel is DMA 7.
  Sound Blaster emulation uses DMA 1 separately. The Linux 3780i driver
  (drivers/char/mwave/3780i.h) has the 3780i bus-master config registers,
  general-config index 9/0xA: Dma:3, NumTransfers:2, ReRequest:2, MEMCS16.
  The 755 has the older 2780, configured through the ThinkPad BIOS
  (mwcfg.h), so that layout is only a guide.
- **Data port auto-increments** (aitest: write and read). mw_dwrite/mw_dread
  now set the address once per block.
- **Page frame table (PFT).** DOSXAPI seg19:0bf3 (request 0x15,
  dspLockMem) splits a locked host buffer into 6-byte entries:
  `{phys addr lo, phys addr hi, length in words}`, each entry ending at a
  4 KB page boundary. It returns 0x2b if the caller's table is too small.
  The Windows driver (MWSYNLSC.DRV) calls DSPCREATEPFT/DSPLOCKMEM twice per
  sample bank: first to size the table (count = bytes/6), then to fill it.
- **MWSYNLSC.DRV.** Strings: mwsynth.ini [Programs] PATCH%d and [Samples]
  (IBM's GM map lived there; the file isn't in our install). Labels it
  resolves in SYN22K: VCBSZM/P, CPFM/P, PACKETM/P, MAXPAKM/P, DMASIZEM/P,
  SYNM_DMA/SYNP_DMA (the two `dma ` chunks), GLOBAL.
  - DSPCHANGEDMA(task, dma handle, PACKET, 0, MAXPAK, 0, 0) is bandwidth
    accounting: it sets the OS's IDMAPKTS/SDMA_CYC, no addresses.
  - Up to 16 voice control blocks (VCBSZ = 0x28 words) are allocated as DSP
    segments and linked. GLOBAL+0xC/+0xE hold list heads. GLOBAL+0x10 is a
    host<->DSP handshake: the host writes 1 or -1 and polls until the DSP
    clears it, up to 100 tries.

## 2026-12-10: SYN22K on our loader, first bus-master DMA

- `syn.img` = OS + INIX0430 + MWBI0401 + MEIO0430 + SYN22K (reserves VGPC,
  SBUF, VCB0, DBUF, RING). SYN22K links and runs (TCB budget 0xAF; +CPFM
  0x174 per voice -> poke TCB+0 = 0x223 for one voice). Its output gpc is
  PDSEG+0x20 (pointer moves 0x40 bytes a frame).
- Voice list: GLOBAL+0 -> first VCB, VCB+0 -> next (IBM's manager writes
  these via ALLOCATESEGMENT fixups). VCB = 0x28 words; host writes 15 words
  at VCB+2 (MWSYNLSC 0x27d2 block): +2 level, +4/+6 instr 0x8e/0x90, +0xA
  pitch ((key<<8 - root)*16/12, 0x1000 per octave), +0x10 dword start
  address, +0x14 count, +0x16 dword loop address, +0x1A ?, +0x1C command
  (0x1C/0x1E note on, 0/2 off; DSP clears it), +0x1E DMA buffer word
  address | 0x8000. Then GLOBAL+0xA = 1.
- **Voice addresses are 32-bit physical byte addresses.** SYN22K queues
  requests in the OS DMALIST (byte 0x7A2, 128 slots x 10 bytes; DMARPTR =
  {slot pointer, 0x000A}): {0, len<<6, addr lo, addr hi, DSP dest word}.
  First requests: 3 words to VCB+0x18, then 5 words to VCB+0x1C.
- `mwtools/mwdma.c`: 2.2 module, GFP_DMA pages (64 KB at phys 0x470000),
  reserved for /dev/mem mmap, /proc/mwdma. `mwdmat`: fill/pat/dump, ch7
  cascade/mask, 8237 status. `mwpeek -f` fill, `-C` config write.
- Bus master: channel from cfg3 bits 14-15 (= 3 -> DMA 7, set by BIOS
  rules). 8237 ch7 cascade (0xD6 = 0xC3, 0xD4 = 0x03) -> **the DSP read the
  first request's 3 words from host memory** (ramp 0,1,2 at VCB+0x18). The
  755 stayed up. The second request never runs; no DREQ seen afterwards;
  SYN22K waits (count stays 0x7FF). 3780i bus-master cfg regs 9/0xA do not
  exist on the 2780 (write 0x3C/0x03, read 0).
- With `--hold` and nothing streaming, CDDAC walks off its ring and plays
  DSP memory (clicks): point VGPC at a modulo ring (SBUF) for tests.
- **DMA streams (syn9.sh):** enable ch7 cascade *before* the note-on. If a
  request is not serviced in its frame the OS sets ERRIDENT (byte 0x158)
  = 0x0100 and stops running the DMA list (only the request already loaded
  in the hardware completes). With the bus enabled first, SYN22K fetches
  continuously: VCB working address/count advance, ERRIDENT stays 0.
  Earlier "ERRIDENT" peeks at word 0x34A were wrong (that is MIPO);
  ERRIDENT is word 0xAC.
- DMA request packets match IBM patents US5404522/US5724583: 5 words
  {control 1, control 2, host addr lo, hi, DSP addr}; partitions end with
  a "wait" packet (direction bits clear); the hardware runs a partition per
  pacing start from the OS. STRIDE (byte 0x100, per slot) = packets |
  maxpak<<11, written by dspChangeDMA / at task load (not needed so far).
- Pitch: with VCB+0xA = 0 the voice consumed ~250-300 samples/s, so the
  field is an absolute log pitch; calibration next.
- **Hangs (2026-12-10, twice; battery+AC had to be pulled, power switch
  dead):** both came from `mwprobe --off` (DSP power off) while ch7 was
  still in cascade. Order: load -> cascade -> note on ... note off -> wait
  for the VCB address to stop -> mask ch7 -> mwprobe --off. The earlier
  "intermittent" ERRIDENT 0100 at setup came from masking ch7 while SYN22K
  was still streaming: the DSP bus-master state (and that error) survive
  mwprobe --off/--on (no hang). Stop the voice first, then mask, then
  power off.
- Pitch sweep (syn10, before the hang): with the pitch field stepped
  0 -> 0x6800 the voice barely advanced (DMA already stalled), so no
  calibration yet.

### SYN22K voice playback works (2026-12-10)
- VCB c08/c09 = phys address of a **page frame table**: 6-byte entries {phys lo, phys hi, len words}
  (`mwdmat pft` builds one: 4 KB pages 1..15 of the mwdma buffer). c0a = entries before loop,
  c0b/c0c = loop PFT address, **c0d = loop length in entries** (too large -> DSP reads sample data as
  addresses, DMAs from junk, and the DSP is wedged until a real power-off).
- Steady tone heard. c18/c19 = current host fetch address, c10..c12 = current PFT entry / remaining.
- c05 pitch: 0x1000 = one octave; pitch 0 = 11025 samples/s. Fetch rate tracks 2^(p/0x1000) up to
  ~16.5k samples/s (~33 KB/s), then saturates; at +1 octave (22050/s) the voice stalls completely
  (ERRIDENT stays 0). Likely the per-frame DMA packet budget (STRIDE table at OS 0x100 is all zero;
  IBM's CHANGEDMA sets STRIDE[slot] = PACKET | MAXPAK<<11).
- `poweroff` over telnet must be `nohup poweroff &`; a plain background job dies with the session.
- **DMA request format (corrected):** {ctl1 = 0x6400 | length in words, ctl2 = 0, host lo, host hi,
  DSP dest}. SYN22K asks for 8 words a tick at pitch 0 and at most 12 (0x640c); dests step 12
  words round the voice's 0x40-word buffer. Frame manager: 32-sample frames at 44.1 kHz =
  1378 ticks/s, so pitch 0 = 11025 samples/s and the cap is ~16.5k/s. STRIDE = 0x1003
  (IBM's PACKET|MAXPAK<<11) changed nothing. So SYN22K is built for 11 kHz samples:
  pitch 0 = 11025 Hz source, usable up to about +0x0a00 (7 semitones). Plan: resample
  IBM's 22 kHz WAVs to 11025 on the host (also halves buffer use).

### mwsyn: MIDI on the DSP synth (2026-12-10)
- `mwtools/mwsyn.c` plays a MIDI file on SYN22K: loads IBM's piano samples (11025 Hz, unrolled
  loops, PFT per sample) into the mwdma buffer, links up to 16 VCBs (image `syn16`: reserve
  VCB0:0x500, DBUF:0x800:0x80), TCB budget 0xAF + 0x174 per voice, writes VCBs per note.
  `analysis/scratch/syn/syn20.sh FILE.MID [VOICES]` does load -> cascade -> mwsyn -> mask -> off.
- cnt.mid: 898 notes, 31.9 s, 8 voices, ERRIDENT 0.
- GLOBAL+0xA is not cleared by the DSP while voices run: don't poll it (usleep = 10 ms on 2.2).
- **Two voices starting in the same DSP frame -> ERRIDENT 0100** (a start queues several DMA
  requests: PFT entry + buffer fill). Space note-ons >= 3 ms (busy-wait). STRIDE = 3n|2<<11 had
  no effect.
- **Note release (from MWSYNLSC 0x4d29):** VCB+2 is the envelope rate (0 = hold, IBM default),
  VCB+3 the release rate (0x100). Key up = write VCB+2 := VCB+3; the voice keeps running and
  the envelope (VCB+0x21) falls to ~0 in about a second. Command 0 is a hard stop (all notes
  off). Note-on rewrites 14 words with command 0x1C over a sounding voice (no stop first).
  Earlier runs ended notes with command 0 -> the voices never released -> one long drone.
- syn20.sh retries a failed setup (the occasional "OS STOPPED" while linking MEIO).
- Not done: per-program samples (all melodic channels use piano), drums, envelopes/release,
  pitch bend, pan.

### mwmidi 0.1: installable DSP wavetable MIDI player (2026-12-10)
- **The drone was the output path:** SYN22K's output gpc is 22050 Hz stereo, 0x40-word ring,
  32 words/frame. CDDAC000 read it as 44.1 kHz through a 0x100-byte ring whose top half
  SYN22K never wrote -> a frozen half-buffer looped 344 times a second. Fix: SYN22K -> SBUF
  (0x80) -> INT2244S (dds+0xC4 in, +0xC6 out) -> IOUT (0x100) -> VGPC -> CDDAC000, as the FM chain.
  Image `syni` (OS, INIX, MWBI, MEIO, INT2244S, SYN22K; reserves VGPC, SBUF, IOUT, VCB0, DBUF, RING).
- Voice level is 0..0x7fff (IBM clamps); default now full scale (was 0x2000: too quiet). mwsyn -v VOL%.
- `dist/mwsyn-0.1.tar.gz`: src + syni.img + install.sh (builds on the 755, installs /opt/mwave/syn
  and /usr/local/bin/mwmidi). `mwmidi FILE.MID [VOICES] [VOLUME%]`. Contains IBM DSP code: private.
- Next: per-GM-program samples + drums (mwwt's map), pan, pitch bend, a tracker-style CLI mixer.

### GM instruments + drums on SYN22K (2026-12-10)
- Per-song sample loading with mwwt's GM map (+ drum set); mwdma now allocates several blocks
  (`kb=512`): the DSP addresses samples page by page, so blocks needn't be adjacent.
- Pitch measured on the DSP (mwpitch): rate = 11025 * 2^(pitch/0x1000), exact from -3 octaves to
  +7 semitones; above ~0x955 the 12-word fetch limit caps it at ~16.8 kHz.
- Halving 22050 -> 11025 rounded loop lengths: 95 of 486 looped samples > 20 cents off, short loops
  up to ~4 semitones. Fixed: short loops repeated K times so L*K divides by the decimation factor.
- Restarting a sounding voice switches samples cleanly (mwretrig). Drums were inaudible because
  their voices were reused immediately; voices now track when they fall silent.
- 16 voices run clean (cnt.mid, 898 notes, ERRIDENT 0000). Default is now 16.

### SYN22K sample format, level and pan: measured (2026-12-10) -- the big fix
Probed by playing synthetic data and reading SYN22K's output ring (RES.SBUF) from the host
(mwfmt.c, mwfetch.c in analysis/scratch/syn):
- **Samples are signed 8-bit, two per word, low byte first, 22050 Hz at pitch 0.** Feeding
  16-bit PCM made every other output sample low-byte noise (the "FM" sound). Linear: byte
  +-127 -> +-738 at level 0x4000. DMA path verified: DBUF holds exactly the host words.
- **Level (+1) is logarithmic:** output doubles per 0x1000 (6 dB); 0x7fff = full scale
  (full-scale byte, centre pan -> 11044 per channel). Notes now use GM square-law dB.
- **Word +4 is pan:** 0x4000 centre, 0x2000 ~one side, 0x6000 ~the other; 0 (what we sent)
  phase-inverts one channel. Words +6/+7 do nothing measurable.
- Samples are peak-normalized to 8 bits; the boost is removed in the level word (smp.gadj).
User verdict on the result: "sounds a FUCKTON better".

### OSS /dev/dsp + /dev/mixer: mwdsp module (2026-12-10)
- `mwpcmctl up` loads play.img (test.sh's chain) with `mwplay --hold`, then soundcore + mwdsp.o
  (params: io, ring, ringsz, vgpc, firstdac from play.sym). Kernel 2.2.20, gcc 2.95.
- write(): U8/S16_LE, mono/stereo, 4-48 kHz -> 44.1 kHz stereo S16 (linear resampler) into a
  64 KB kernel buffer. A jiffy timer keeps the DSP ring 8 KB (~46 ms) ahead of CDDAC000's
  DPTR with mwplay's ring + mirror + pull-back scheme. Idle (closed): FIRSTDAC = 0, timer off.
- /dev/mixer: VOLUME and PCM -> VGPC gain (Q15, square law).
- Exclusive with the synth (lock + module check). `mwpcmctl down` only powers off a DSP that
  mwdsp owns (it once powered the DSP off under a running mwtrk with live DMA; machine survived).
- Verified by the user: test tones, WAV, and mpg123 play. Not done: mmap, capture, mixing
  several streams (esd could), synth + PCM at once (needs a DSP mixer task).

### mwtrk-oss (2026-12-10)
- mwtrk.c built with -DMWTRK_OSS: softsyn.h (mwwt's host mixer: 16-bit samples at 22050 Hz,
  interpolation, release, held decay, vibrato, pitch bend, limiter) writes to OSS /dev/dsp.
  Song clock = frames mixed; 0.25 s kept queued (GETODELAY). Up to 32 voices (default 24).
- Shared code split out of syneng.h into mwcommon.h (MIDI parsing, sample index, GM map,
  mixer state); syneng.h = DSP engine, softsyn.h = host engine, same function names.
- P75: cnt.mid renders 31 s of audio in 5.9 s user CPU; live with UI ~30% CPU.

### Loop end cue is inclusive (2026-12-10)
- The `cue ` loop-end point is the loop's LAST sample: the loop is [start, end], not [start, end).
  At 379 of 486 loops the seam is only continuous that way. Reading it as exclusive made every
  short single-cycle loop sharp by 1200*log2((L+1)/L) cents: 335 samples under 400 frames,
  flute/clarinet 20-100 cents, top piano/organ/celesta/glock notes up to ~4 semitones
  ("a piano that needs tuning"). Fixed in syneng.h, softsyn.h and mwwt.c (le = cue + 1);
  rendered notes now measure within 2 cents.

### OSS sequencer / MIDI port: mwmidi.o + mwmidid (2026-12-10)
- mwmidi.o registers with sound.o like an MPU-401 board: OSS MIDI device (/dev/midi00, a
  /dev/sequencer MIDI port) whose converter is OSS's std MIDI synth (so /dev/music lists a synth
  "Mwave SYN22K"). Bytes are queued to /dev/mwmidiq (dynamic major); mwmidid (user space,
  syneng) parses them and plays SYN22K. Without the daemon bytes are dropped.
- 2.2 quirks: any module init failure shows as EBUSY; the sequencer only adds MIDI converters
  as synths in mode 2 (/dev/music); woody has no /dev/music node (c 14 8).
- GM bank (any program at any time): per program a middle-C zone sample and a high one
  (decimated copy) so every note is reachable (SYN22K: down 3 octaves, up 7 semitones),
  every drum, then other zones by weight. pick() never takes a sample that has to pitch up
  more than 7 semitones if one can pitch down. Needs ~2 MB: mwdma now goes to 1024 blocks
  down to single pages, and mwmemflush (touch most of RAM, exit) first pushes the page cache
  out of the low 16 MB; without it only ~1.4 MB of ISA-reachable memory was free.
- PFT pool may span several pages (pft_pages; a sample's run stays inside one page).
- Bank build 36 s on the P75 -> cached in /var/cache/mwmidid.bank (valid while mwdma keeps
  its blocks), reload 0.3 s. mwsynctl SIGUSR1s mwmidid so mwtrk/mwmidi can take the synth;
  mwmidid also lets go after 10 s idle and takes it back on the next MIDI byte.
- mwseqplay: MIDI file -> /dev/sequencer (SEQ_MIDIOUT, kernel-timed) or /dev/music (-m).

### mwtrk-seq, boot script, relocatable bank cache (2026-12-10)
- mwtrk-seq: third tracker build (-DMWTRK_SEQ, seqsyn.h). Notes go out as MIDI to an OSS
  sequencer MIDI port (SEQ_MIDIOUT, sent as they come due; -o picks the port). Bug found: the
  tracker's seek sets chprog directly, so program changes before the play point never reached
  the port (everything played piano); seqsyn now sends the channel's program before a note
  whenever it differs from the last one sent.
- /etc/init.d/mwave (S95): mwpcmctl up with step output; mwmidid -p shows a progress bar
  while it builds the GM bank and only detaches once the bank is loaded. Hang guard:
  /var/lib/mwave/starting exists while starting; a boot that finds it skips the DSP.
  /etc/mwave.noboot disables it at boot. Full start measured 18 s with a cached bank.
- Bank cache is relocatable: buffer pages map 1:1 by offset, so on load every PFT entry and
  sample pointer is moved from the saved block list to the current one (verified offline:
  relocated == fresh build, byte for byte). Reload 1.4 s after mwdma moved 0x710000 -> 0xc50000.
  The 36 s build is a one-off unless the cache is missing or the recipe (CMAGIC) changes.
- OPEN: the user reports the sequencer path (mwmidid's GM bank) sounding bad even after the
  program fix. Not reproduced by measurement yet; next: a silent capture of the synth output
  (pre-gain) to compare mwtrk and mwtrk-seq on the same song.

### Mwave Developers Toolkit (MDK) for Windows, found 2026-12-10
Source: ardent-tool.com/sound/Brads_MWAVE/MwavDevKit/Windows/ (mdkwin_1..3.zip, mdkw95.zip),
saved in ibm/mdk/ with the CMU paper (mwos.pdf: EDF frame managers, per-task cycle budgets,
8000/9600/1378 Hz interrupt sources, DMA at most 1 cycle in 4). The disks hold InstallShield 3
.Z archives; tools/is3x.py unpacks them (own PKWARE DCL decoder): `python3 tools/is3x.py OUT *.Z`.
All unpack except bin/MEIO.DLL (spans disks). Contents:
- bin: MWASM/MWAS1/MWAS2 (assembler, DOS4GW), MWC/MWCBE/MWCPF (DSP C compiler), MWLINK,
  MWLIB, MWXREF, MWDEBUG (Win 3.1/95 debugger; needs Mwave Manager), MWINTERL.
- include: GPC/VGPC/DMA/ITCB/IPC/MWOS .MWH macro headers, MAXCYCLE.MWH, C headers, MWCDSP.H.
- tw*/: 44 example tasks in source (.MWA), 8 with assembler listings (.LST) giving address,
  24-bit opcode, decoded fields, cycle count and source per line: a reference for decoding
  IBM's DSP code. query/MWQUERY.DOC, dbgdemo C examples, lib (DSP C runtime).
- Toolkit runs: mwdev/mwdos drives it in headless DOSBox. Needs MWAVETK, MWINCLUDE (assembler
  includes) and MWLIBS (linker); MWC needs `-S <include dir>`. RAMPGEN rebuilds to the shipped
  module (only the build date differs); C compiler verified on dbgdemo/SQWV.C.

### Sequencer path fixed: sample choice, not transport (2026-12-10)
- mwtools/seqcheck: records /dev/mwmidiq (daemon stopped) and compares with the MIDI file.
  mwtrk-seq delivers every note/program/controller, timing rms 4 ms. mwseqplay (kernel-timed
  SEQ_WAIT_TIME queue) was 100 ms late on average, up to 470 ms: it now times events itself.
- The bad sound was mwmidid's fixed GM set: only 47-81% of notes got the sample mwtrk would
  use; the rest were stretched from another sample up to 3 octaves. Fix: song preload SysEx
  (F0 7D 'M' 'W' 01 id {pg_hi pg_lo key count}... F7, mwcommon.h). mwtrk-seq and mwseqplay send
  it; mwmidid loads the song's exact samples first, GM set in the rest, and writes the id to
  /var/run/mwmidid.ready. Simulated: 100% exact on intfam/bas/cnt/oldmill.
- Converted samples cached per (sample, octave shift) in /var/cache/mwsyn (bit-identical).
  Real cost was zone_pick (name-list matching, 45000 calls per load): per-program lists made
  it 100x faster. On the 755: GM build 5.5 s (was 36 s), song preload ~2 s.
- mwmix: OSS mixer CLI. Package: ibm/dsp + ibm/samples layout, tools/mkimages.sh (mwlink.py)
  rebuilds dsp/ from IBM's modules: syni.img, all .sym identical; play.img differs (shipped
  copy predates the class-4 relocation fix) - rebuilt one needs a test with --pcm-only.
- Beta TODO noted: mwpcmctl hardcodes DSP base 0x4e30 (this unit's BIOS config).

### IBM's NT, Win95/98 and OS/2 Mwave packages (2026-12-10)
From the pccbbs/mobiles mirror (index: john.ccac.rwth-aachen.de:8000/ftp/mirrors/ps2supersite.homedns.org/pccbbs/mobiles/00index.txt),
saved in ibm/pccbbs/. All are Sydex floppy images: `x86dos FILE.exe out.img $'\r\r\r\rY\r\r\r\r\r'`,
then `analysis/fat12.py out.img DIR`, then `tools/szdd.py DIR/*_` (MS COMPRESS; headers don't keep
the last letter, szdd.py guesses it from the extension).
- NT (mwnt336*, 755CD/CDV/CE/CSE/CV/CX and 760s): small kernel driver MWAVE.SYS (21 KB) + user-mode
  MWAVESRV.EXE/MWAVE.DLL manager, MEIO_*, MWSYNTH.DLL (MIDI synth), MWSOUND.DLL, MWMIXER.DLL, plus
  the DSP modules (*.DSP, incl. SYN22K, INT2244S, MIXERxx). Same split as our Linux driver.
- Win95/98 2.25a: InstallShield 3 .LIB archives per component (MANAGER, MIDI32, ...), not unpacked yet.
- IBM's DOS support is Sound Blaster 1.5 emulation (SET BLASTER=A220 I5 D1; IRQ/DMA set in Windows),
  no MPU-401/General MIDI at 330: matches the user's memory that games don't detect GM. DOS music
  came from the DSP's OPL3 emulation (FM22OPL3).
- MIDIMAP.CFG is the standard Windows MIDI Mapper file; MWWTTBL*.DLL is the modem country table.
  IBM's program-to-sample map is still not found (next places: MWSYNTH.DLL, Win95 MIDI32).

## 2026-12-25: IBM's OS/2 Mwave stack, unpacked (for our own OS/2 driver)
Saved in ibm/pccbbs/: mwo224-1/2.exe (2.24 OS/2 disks, already here), mwaudos2.exe (OS/2 Audio disk),
mwmidos2.exe (OS/2 MIDI package, a zip), mwavefix.exe (a Windows 3.1 patch, despite the NE stub).
Unpack: Sydex images with x86dos + fat12.py, then `tools/is3x.py DEST *.LIB` (mwmidos2 is a plain zip).
- **Hardware side (card disk):** MWBD0400.SYS (board, 6 KB), MEIO0430.SYS (codec/mixer, 31 KB),
  plus the same DSP OS files we load on Linux (MWOS2780, INIX0430, MWBI0401, MEIO0430.DSP).
- **Manager:** MWAVEDD.SYS (10 KB PDD) + MWAVEDM.EXE (ring-3 DSP manager, 83 KB) + MWAVE.DLL/MWDMOS2.DLL
  API, started by MWSTART.EXE. VDDs for DOS sessions: MWAVEVDD, MWAGWVDD, MWIOVDD (SB/OPL in MWGAMES).
- **MMPM/2:** the Audio disk is a VSD, not an audio PDD: DLL/MWAVEVSD.DLL (88 KB) with its DSP set
  (STP/STR players and recorders 11/22/44 kHz, MIXERxx, INTxxxx rate converters, SYN22K wavetable,
  MPEGA = MPEG audio decode on the DSP, REVERB, TONECNTL).
- **MIDI package:** IBM's 569 samples (same as ours) + MWSYNTH.INI / MWSYNTH.BAS (program -> sample map,
  full and basic sets) + MIDIMAP.FUL/BAS.
- mwavefix README confirms the >16 MB failure: ISA bus-master DMA reaches only the first 16 MB; "most
  often shows itself as the inability to play sound". Prime suspect for the 755CX where IBM's OS/2
  driver is silent but our Linux driver plays (ours keeps DMA memory low). OS/2 answer: DevHlp VMAlloc
  with VMDHA_16M (Warp 3+), not AllocPhys (which hands out the top of memory first).
- The pccbbs index has **no >16 MB fix for OS/2** (only mwavefix.exe, Windows 3.1). OS/2 items for Mwave:
  mwo224-1/2, mwaudos2, mwmidos2 (and its parts), mwnotos2 (2.24 suspend/resume fix: replaces
  \MWAVEOS2\BIN\MWNOTOS2.EXE, whose locked DDE4.MSG blocked suspend; saved here), mwos2aud (OS/2 2.1x only,
  not Warp), uttp1os2/uttp2os2 (ThinkPad Utility Features 4.14a for OS/2).
