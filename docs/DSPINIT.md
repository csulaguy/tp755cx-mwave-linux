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
