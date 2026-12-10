#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# Listen test: IBM's OPL3 emulation on the DSP, driven by our own MIDI player.
# Plays a C major scale + chord, then BLUES1.MID and JAZZ1.MID (from IBM's MIDI32 demo).
# Ctrl-C skips to the next piece.
cd /root/mw2/mwtools
F="./mwfm 0x4e30 /root/mw2/fm2.sym"
echo "setting up the FM graph (codec + switch banks on)..."
sh ./fmsetup.sh /root/mw2/fm2.img /root/mw2/fm2.sym --meio 0000,00ff | tail -1
echo "scale..."; $F --scale
trap 'echo skip' INT
for m in /root/mw2/BLUES1.MID /root/mw2/JAZZ1.MID; do echo "playing $m (Ctrl-C = next)"; $F $m; done
$F --off >/dev/null
echo done
