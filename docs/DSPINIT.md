# How IBM's DOS manager boots the DSP (DOSXAPI.DLL, Mwave 2.24)

Notes from disassembling `MANAGER/DOS/DOSXAPI.DLL` with `analysis/nedis.py`.
Addresses are `segment:offset` in the NE file (52 segments; 51 = DGROUP data).

## Call path

- **Exports** (all in seg2) are thin thunks. Each builds a request block
  {func code, args} and calls the dispatcher at 2:0000 with a far pointer to
  the worker. The dispatcher logs a trace, takes a lock (DOSXUTL #10/#11),
  calls the worker, and stores DX:AX in the block.
- **`DSPINIT`** (2:07AE, func 0x10) → worker **19:0860**:
  1. 21:018D: validate hDsp.
  2. If no file name is given: 22:01CE(hDsp, 0), which returns INI `[mwave] osname`.
  3. **32:00AA(hDsp, osfile, 2)**: the real init, below.
  4. 12:0742, then 10:0116 (not yet read).

## 32:00AA: init and boot handshake
```
44:1813(hDsp)                          ? (also first thing in the module loader)
12:0034(hDsp)                          reset: ctl|=2000; ctl&=7FFF; ctl|=8000; ctl&=DFFF
for each module on hDsp+0x76: 28:0000(mod, 0)   free modules already loaded
44:02AE(hDsp+0x60)                     reset the DSP memory allocator(s)
  check free lists are whole (hDsp+0x14/18, +0x20/24, +0x44/48 ...) else error F098
37:0000(hDsp, osfile, hDsp+0x7A, mode, &h)        LOAD THE OS (MWOS2780)
if hDsp+0x8C == 0:
  29:0382(hDsp, "DONEINIT", &addr)     label -> DSP data address
  22:01CE(hDsp, 7) -> INI [mwave,board] mwosinit  (inix0430.dsp)
  37:0000(hDsp, mwosinit, 0, 0, mode, &h2)        LOAD THE INIT MODULE (runs on the DSP)
  up to 157 times:
     15:004A(0x20)                     delay
     12:0184(&w, 1 word, D-store, addr DONEINIT)   read the D-store word
     until w != 0                      (timeout -> error 0x0034)
  28:0000(h2, 0)                       free the init module once it's done
35:0762(hDsp)                          post-init (not yet read)
```
The flag at ds:83D0 is 1 while the OS is being loaded.

## Hardware layer (seg12)
- 12:0000 halt (clear bit 15). 12:0034 reset+run (above). 12:007B D-store write.
  12:0184 D-store read. All of them use `hDsp+0x10` as the base port.
- If `ds:0BE8 == 2` it calls a resident service instead of touching ports:
  `int 1Ah` with EAX='MDWM' (4D57444D), BX = 0 xfer / 1 halt / 2 reset.
  That's the Windows-hosted path; ignore it.

## Module loader 37:0000 (not yet read in detail)
Calls, in order: 44:1813, 42:004F, 44:0000, 39:0DEF, 30:0120, 16:005C, 39:0000,
24:0000, 27:080F, 23:0000, 16:0039, 28:0000 (error path), 25:0000.
Guesses to check: seg39 (14 KB) parses the .DSP file, seg24 places segments and
relocates, seg23/27 handle tasks/connections, seg31 links to OS symbols, and
seg16 is file I/O.

## Config the manager reads (mwave.ini)
Reconstructed from the InstallShield script on disk 1 (board table line
`MWAT-042 ISA 1150000 mwbi0401.dsp mwos2780.dsp meiw0430.drv meio0430.dsp Mwave ThinkPad`):
```
[mwave]
osname=mwos2780.dsp
bios=mwbi0401.dsp
[Mwave,Board,tag=0430]
mwosinit=inix0430.dsp
memsize=32768          ; matches the 32K words measured on the 755
port=4E30  interrupt=10  chipid=...  (from the BIOS on a ThinkPad)
```
The 22:01CE selectors are 0 osname, 1 "MWAVEOS", 2 bios, 3 dumpdart,
4 %s\DSP, 5 MWPATH, 6 buscapacity, 7 mwosinit.

Other INI keys: `[mwave,board]` port, interrupt, chipid, memsize, mwosinit,
buscapacity. `[mwave]` osname, bios, root, dumpdart, mgrcase.

## OS symbols the manager uses (seg51 strings at 2E88..2FA2)
FMRTN AFMRTN NRTM1RTN NRTM2RTN NRT1 NRT2 SYSTMP0-4 BIOS GPCASCB GPCSCB
**DONEINIT** SCHEDLER ACTIVATE ACTLIST CDINT AICINT1 AICINT2 NRT1FTCB NRT2FTCB
DEACTVAT DONERT REMTFM REMTASK. Frame managers: CDDAC AIC1 AIC2.
Per-task fields: ACTIVATE CINTCNT TCO_CPF SDMA_CYC FMIPS_A/B/C IDMAPKTS STRIDE.

## Placement (confirmed on hardware)
- Board init (47:06C5) builds one free block per memory, both starting at 0:
  data list hDsp+0x44 (memsize*2 bytes), code list hDsp+0x48 (memsize words).
  hDsp+0x14/0x18 is the cycle budget (INI `ips`).
- Allocator 38:03C2 is first-fit in list order with alignment; out of memory
  = error 9 (data) / 0xA (code). So the OS lands at I 0 / D 0.
- PDSEG of the OS MUST be at D 0: the hardware registers are memory-mapped in
  low D-store and PDSEG's symbols overlay them (AIC2SD = TDM2TCW = byte 0x16C).
  Register equates (OS ***EQU_SEGMENT***): DACADD 04, AIC1ADD 06, AIC2ADD 08,
  ISPCNTRL 0A, ADCADD 1E, ISPSTAT 20, CDC16CW3 32, CDC16CW4 34, ACILSW 36,
  ACIMSW 38, MIDIRPTR 3A, MIDITPTR 3C, MIDITCNT 3E, ISPPCR2 40, PMCLKDR 42,
  PMINTER 44, PMHALT 46, ISPPCR3 4A, PORCNFIG 4C, PIOPORT 50, SBCTLR1 60,
  SBCTLR2 62, TDM2TCW 16C, TDM2RCW 16E (byte addresses).
- From the host, writes to that area read back like RAM.

## Module load (37:0000) in detail
open file -> 39:0000 parse -> link into lists (30:0120) -> 24:0000 place:
  allocate code segs then data segs (24:0EE8 -> 38:03C2) ->
  [34:011E if the module has IPC] -> 27:0000 download ->
  for each task: 31:0000 (allocate + zero a per-task data block) ->
  for the OS only: 12:0000 START the DSP, read ACTIVATE, must be 0 (else 0x34)
-> 27:080F -> if mode 1/2: 23:0000 state change -> close -> 25:0000.

27:0000 download: per segment 27:03D9 runs steps 0-5:
buffer, read images (27:0716), relocate (26:031D), write (I via 12:028D,
D via 12:007B), free. Only image chunks are written (BSS is not cleared).
Then GPC control words (+0x40 list) and ITCBs (24:1C69).

## Relocations (verified over all 128 modules, see loader/mwlink.py)
value = base of the target segment (code: instruction address, data: BYTE
address) + addend, or a symbol's address. Code fields: 0 = bits 0-15,
1 = bits 1-15 (bit 0 is a flag), 2 = bits 1-12, 3 = bits 0-11. Data class 129
= whole word. Classes 130/132 point at other modules' tasks (modem/fax only).

## Control register bit 15 = HALT
IBM reset (12:0034) leaves the DSP reset and halted; 12:0000 clears bit 15 and
the DSP runs. Verified: the OS runs on the 755 after exactly that.

## Talking to the running OS: the ACTIVATE mailbox
35:0000 (install a frame manager) shows the handshake:
1. read ACTIVATE (D byte 0x14A); non-zero = busy (error 0x34)
2. write the DSP address of a control block to ACTLIST (byte 0x14C)
3. write 1 to ACTIVATE
4. poll (35:0AEB) until the OS clears it
The frame manager block is 0x26 bytes: +06 interrupt source label
(CDINT/AICINT1/AICINT2 by type), +12 ?, +14 period (from the rate: 44100,
8000 and 9600 are special-cased), +16 SCHEDLER, +1A label at ds:2F15.

## Task state (seg23, seg35)
- 23:0000 module state machine: 0 inactive, 1 standby, 2 active.
  0->2: 23:0B1E (standby setup: 31:0121 BIOS hookup, 36:0000), then 23:027F
  per task -> 23:0592: GPC connections (31:0840), ITCBs (36:04FC), then
  35:081D (outside OS load).
- 35:0483(task, state): the task's control block sits in the last 16 bytes
  of its data area. +06 = standby entry, +08 = active entry; changing state
  copies one of them into +0E, then 35:0762 (DONERT handshake).
- 35:0762 is also dspInit's last step.

## Next
1. Work out the 16-byte TCB fully (what 38:03C2's extra-bytes argument is,
   and 31:0840/36:04FC), then load INIX0430 with a TCB, activate it, and
   watch DONEINIT.
2. 35:0762 / DONERT handshake.
3. Then the BIOS module MWBI0401 and the CDDAC frame manager (35:0000), and
   the playback chain.

## Tasks, frame managers, GPCs (round 3)

### Relocations, corrected
- Code relocation class 1 = absolute, class 2 = PC-relative (value - own
  instruction address). Opcode 64/66/67 are relative jumps, 60/62/63 absolute.
- Symbol relocations: IBM's relocator (26:031D) does NOT add the xtrn addend
  for ordinary symbols (INIX has `10 CDDACBUF+1` that must resolve to CDDACBUF).
  Segment relocations do add it.
- Labels (stnd/actv entries) are per segment: MWBI0401 has a STANDBY and MAIN
  in every code segment.
- SYSTMP0-4 are not absolute: 29:02B4 returns 0x42/44/46/48/4A, and 26:0261
  adds the task's frame-manager block address (or OS label NRT1/NRT2 for NRT
  tasks). Resolving them as absolute bytes 0x42.. made CDDAC000 write its
  scratch into PMCLKDR/PMINTER/PMHALT/ISPPCR3.

### Frame manager block (35:0000, allocated 0x26 WORDS by 24:0E2F)
+06 interrupt block (CDINT for CD/44.1k, AICINT1, AICINT2 by fm type)
+10 0   +12 frame size (32)   +14 hi(frames/32 * 0x829CBC) = 0x0082 at 44.1k
+16 SCHEDLER   +18 task list head (DDS pointers, linked via TCB+0C)   +1A FM
+42..+4A SYSTMP0-4 scratch. Install: ACTIVATE must be 0; ACTLIST = block;
ACTIVATE = 1; poll until 0 (35:0AEB). FM tasks are put on +18 the same way
as NRT tasks on NRT1FTCB (35:0301): TCB link = head, head = DDS.

### GPCs
`gpc ` sub-chunks of data segments, 42 bytes: +0 name, +2 kind (0 output,
1 input, 3 virtual input), +4 size (words; negative on inputs), +8 offset of
the pointer/control block in the segment, +10 rate, +14/+16 frame sizes,
+20 protocol, +22 u32, +26 u32 control block size in words.
CDDAC000 (BIOS) has one virtual input, CDDAC_INPUT, at PDSEG.6+4 = FIRSTDAC:
a pointer to a list of 4-word virtual GPCs: NEXTVGPC, MUTEVGPC, DPTRVGPC (read
pointer, byte address), SIZEVGPC. CDDAC000 mixes every VGPC on the list into
CDDACBUF (byte 0x200), 64 words (32 stereo frames) per frame, measured on
the 755:
- MUTEVGPC is a Q15 gain, not a flag: 0 = silent, 0x7FFF = unity.
- DPTR advances 128 bytes a frame (176400 bytes/s) and is NEVER wrapped by
  CDDAC000: SIZEVGPC is ignored (tried bytes, words, size-1, negatives). The
  wrap must be the job of whatever feeds the VGPC. mwplay uses a ring plus a
  mirror copy and pulls DPTR back by one ring length from the host.
- DACGAINL/DACGAINR (DDS +0/+2) default to 0x7FFF.

### INIX0430 on the 755CX
Reaches the hardware jump table at CARDINIT+3E and takes case CARDINIT+56:
CDC16CW3/CW4 = 0, delay, then polls ADCADD until the codec interface runs,
later DACADD, then AIC1/AIC2 setup, then jumps to the OS INITRTN, which waits
for the AIC1/AIC2/CD interrupt blocks to tick before setting DONEINIT.
Progress markers (`01 K / 31 008A / 63 self / 70 0030` patched over INIX)
showed where it stops.

### MEIO0430: codec power and speaker (CARD_DSP/MEIO0430.DSP)
The Windows MEIO driver (MEIW0430.DRV seg 2) powers the codec by writing
CD_Request = 0xFFFF and polling CD_State until 9 (0 to power down). MEIO's
state table (PDSEG+0x26, one code address per state) does, on ISPPCR2:
- up, states 1-9: |=0x04 (mute), wait 3 frames; &=~0x20, wait 0x10;
  |=0x08, wait 0x20; &=~0x04 (unmute), wait 3.
- down, states 10-16: |=0x04; &=~0x08 |=0x20; &=~0x04.
After INIX, ISPPCR2 = BA15 (muted, not enabled): no sound without this.
MEIO command 4 (MEIODATA, +4) writes CDC16CW4/CW3 and mirrors CW3 bit 1 to
PIOPORT (0x8010 vs 0x8000, likely the speaker amp) and CW3 bit 0 to
ISPPCR3 bit 3. mwtools/test2.sh steps through these by hand while a tone plays.

### Which codec talks: AIC1, not CDC16 (755CX)
- MEIW0430 keeps the codec words at data 0x36A (sent with MEIO cmd 2):
  low word bits 4-8 / 9-13 = R/L output attenuation (0 = loudest, dB/1.5),
  bit 3 = set while a playback connection is open, bit 1 = speaker property,
  bit 0 = set at init; high word = input gains (two nibbles). Default 0x0001.
- Setting CW3/CW4, ISPPCR2 power-up, PIOPORT bit 4: still silent through CDDAC.
- AIC1BUF (byte 0x400) is 64 (out, in) word pairs looped by the AIC1 codec.
  Nothing on the DSP overwrites the out slots once the OS runs: a square wave
  written there comes back AC-coupled on the in slots (analog loopback). So
  AIC1 is a live analog path and a built-in way to measure output.
- DACADD/ADCADD read 00FF/0000 from the host whatever happens: not usable.

### Sound! AIC1 streaming (aicplay)
Heard on the 755CX speaker: a waveform looped in AIC1BUF out-slots (STEP 1
and 3 of test3.sh; it faded when PIOPORT bit 4 / ISPPCR2 power bits were
changed, so leave those alone). AIC1 runs at 9600 Hz. AICINT1+6 is a sample
counter; the codec's buffer position is (counter - 3) mod 64 (measured by
marking the in-slots and watching the DMA overwrite them). aicplay busy-polls
the counter and refills the 32-pair half that is not playing (3.3 ms per
half). A loopback capture of a 440 Hz tone shows no refill glitches.
test.sh = boot (mwplay --no-task) + aicplay.
Next: a DSP-side feeder (TAIO000's PTR_PUTS virtual GPC list, or our own
task) so the host doesn't have to busy-poll.

### Resolved: switch banks (IBM SBMEIO scripts)
CDC16CW3/CW4 are the ThinkPad 755's analog switch banks, set by MEIO cmd 2
(MEIODATA low word -> CW4, high word -> CW3). IBM's scripts use 0000 00FF
(mic + line-in to the ADC) and 0000 0377 (CD-ROM + line-in); with 00FF the
DAC is audible on the speaker at full volume. The AIC1 "loopback" is taken
before the switch banks, so it can't measure them. AIC1 is a TI TLC32044
(AIC2SD = 02A7 decodes as its control register); it has no output volume.

## GPC connections (in progress)
- DSPCONNECTGPC (DOSXAPI 2:03F8) packs its args and dispatches via 19:0355.
- 31:0840 takes (output gpc, input gpc) host records (magic 0x4B54 "TK"):
  output kind must be 0, input kind odd (1, or 3 = virtual BIOS input such as
  CDDAC_INPUT, handled by 31:11D5 / 31:14DB). It walks a list at record +2C
  (unlink 30:01AC, count at +32), and for protocol != 2 writes one DSP word at
  segment base + gpc offset + 6 through 12:007B. Still to decode: which words
  of the output and input control blocks get written for a plain connection.
- Correction: 31:0840 is the DISCONNECT path (unlinks list entries at +2C,
  virtual inputs at +3C via 31:11D5, patches the previous NEXT word in DSP
  memory, DONERT handshake). The connect path is behind 19:0355.

## FM22OPL3 on the CDDAC frame manager (experiment)
- Linked with mwplay --task FMSYNTH (fm.img: OS+INIX+BIOS+MEIO+FM22OPL3,
  RING shrunk to 16K, FMBUF reserved). The task runs and the OS stays up.
- FMSYNTH MAIN reads its DDS: +0 = output data pointer, +6 = second control
  word, +3E, +40 into SYSTMP0-3; mixer writes 64 words (32 stereo frames)
  through +0 and advances it by 0x80 bytes per frame. Like CDDAC's DPTR it is
  never wrapped by the task (seen 2900 -> ... -> FFC0, then stuck).
- So GPC pointers are wrapped/synchronized elsewhere: the OS NRT task GPCSYNC
  (SYNC segment, I 02F1) with control blocks GPCASCB (PDSEG.1+0) and GPCSCB
  (PDSEG.1+4), and the download step writes "GPC control words" from the gpc
  chunk's +0x40 field. Next: decode GPCSYNC and the +0x40 control word list,
  then connect FM_SYNTH_OUTPUT -> CDDAC_INPUT the way the manager does.
- PDSEG+2 = PCCB (PC command block, how the host sends OPL register writes).
