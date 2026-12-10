# mwdev: build DSP code with IBM's Mwave Developers Toolkit

`mwdos DIR 'CMD' ...` runs the DOS toolkit headless in DOSBox (`apt install dosbox`):
DIR is drive D: (current), the toolkit is C: with MWAVETK/MWINCLUDE/MWLIBS set.
The screen after each command is printed (captured by SCR.COM, a 44-byte DOS
program that saves text video memory). The toolkit is unpacked from
`ibm/mdk/mdkwin_*.zip` into `~/.cache/mwdk` on first use (tools/is3x.py).

    mwdos src 'MWASM -g FOO.MWA' 'MWLINK -g FOO.CTL'       # assembler + linker
    mwdos src 'MWC -g -S C:\INCLUDE FOO.C' 'MWLINK -g FOO.CTL'   # DSP C compiler

Checked: IBM's RAMPGEN example rebuilds to a .DSP that dspdump shows identical to the
shipped one; the file differs only in 8 header bytes (6 are the build date). SINEGEN
(asm) and SQWV (C) build and link.
