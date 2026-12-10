# mwtools: talking to the IBM Mwave DSP on a ThinkPad 755CE/CX from Linux

Bring-up tools for the Mwave DSP, built from IBM's own Mwave 2.24 DOS code
(`DOSXAPI.DLL`, `MWDP0400.EXE`). Target: Debian woody (gcc 2.95, kernel 2.4, i386).

## Build (on the ThinkPad)

    make

## Step 1: find the DSP

    ./mwprobe            # read-only: ask the BIOS for the Mwave config, read the chip id
    ./mwprobe -v         # same, logging every port the BIOS touches
    ./mwprobe --on       # power the DSP on and program config regs like IBM does
    ./mwprobe --off      # power it off again

`mwprobe` calls the ThinkPad BIOS (`INT 15h AX=5380h BX=6000h`) through the
kernel's vm86 support, the same way `vbetool` does. It prints the config
block (DSP base port, IRQ, UART/MIDI/SB settings), then reads the DSP control
register. Success looks like an id of `21` or `29` (IBM's code accepts those).
A read of `ffff` means the DSP is off or the base port is wrong; try `--on`.

## Step 2: read and write DSP memory

    ./mwmem 0xBASE           # test 64 words of data store and instruction store
    ./mwmem 0xBASE --hold    # put the DSP in reset first (needed if it's running)
    ./mwmem 0xBASE --size    # also find the memory sizes
    ./mwmem 0xBASE --dump d 0 64    # hex dump (d = data store, i = instruction store)

The memory test saves the original contents and writes them back afterwards.

## What to send back

The complete output of `./mwprobe -v`, then `./mwprobe --on` if needed, then
`./mwmem BASE --hold --size`. If the machine freezes, note the last thing printed.

## Hardware notes (from IBM's code)

| Port | Use |
|---|---|
| BASE+0 | control: id in bits 0-6, config mode bit 7, I-store mode bit 10, reset bit 13, run bit 15 |
| BASE+4 | memory address (word address); config index in config mode |
| BASE+8 | data-store word / top 8 bits of an instruction; config data in config mode |
| BASE+A | low 16 bits of an instruction |
| BASE+C | read-and-clear data |

- Instructions are 24 bits: opcode in bits 16-23, operand in bits 0-15.
- Data-store addresses inside DSP modules are byte addresses; the port wants word addresses (>>1).
- The port offsets match the later 3780i (`drivers/char/mwave/3780i.h`), but the control bits are different.

## `.DSP` module format (tools/dspdump.py)

The files are RIFF `MSP ` object files. Each has a table of contents
(`toc`), a module header (`mod`), tasks (`task`: frame manager, sample rate,
STANDBY/MAIN entry points) and segments (`code`/`data`). A segment holds
`shdr`, `imag` (initialised words; the rest of the segment is BSS),
`pubs` (symbols; data symbols are byte addresses), `xtrn` (28-byte relocation
records pointing at names in `dstr`), `nstr`, plus connection descriptors
(`gpc`, `itcb`, `ipc`, `dma`). Relocation adds an address to the low 16 bits
of the target word. `MWOS2780.DSP` is the DSP's OS (scheduler, frame
manager, `INITRTN`, a `DONEINIT` flag) and is relocatable too.

(These need Python 3.6+, so run them on your modern machine, not on woody.)

    python3 tools/dspdump.py FILE.DSP     # dump one module
    MWFILES=path/to/extracted python3 tools/dspdump.py   # check every module
