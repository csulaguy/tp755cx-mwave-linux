#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# Build the three DSP images (dsp/*.img, *.sym) from IBM's own .DSP modules.
# Needs Python 3, so run it on any modern PC, then copy the package (with
# dsp/) to the ThinkPad. The modules go in ibm/dsp/ first (see README.md).
set -e
cd `dirname $0`/..
I=ibm/dsp
for f in MWOS2780 INIX0430 MWBI0401 MEIO0430 INT2244S SYN22K; do
  [ -f $I/$f.DSP ] || { echo "mkimages: $I/$f.DSP missing (see README.md, 'IBM files')"; exit 1; }
done
L="python3 tools/mwlink.py"
BASE="$I/MWOS2780.DSP $I/INIX0430.DSP $I/MWBI0401.DSP $I/MEIO0430.DSP"
SYN="$I/INT2244S.DSP $I/SYN22K.DSP"
SR="--reserve VGPC:8:2 --reserve SBUF:0x100:0x100 --reserve IOUT:0x100:0x100 --reserve VCB0:0x500:2 --reserve DBUF:0x800:0x80"
mkdir -p dsp
# PCM only (mwpcmctl up --pcm-only)
$L -o dsp/play.img --syms dsp/play.sym $BASE --reserve VGPC:8:2 --reserve RING:0x8000:0x8000 >/dev/null
# wavetable synth alone (mwtrk, mwmidi)
$L -o dsp/syni.img --syms dsp/syni.sym $BASE $SYN $SR --reserve RING:0x8000:0x8000 >/dev/null
# synth + PCM together (mwpcmctl up): same code as syni plus the PCM input block
$L -o dsp/syna.img --syms dsp/syna.sym $BASE $SYN $SR --reserve PVGPC:8:2 --reserve RING:0x8000:0x8000 >/dev/null
echo "mkimages: dsp/ is ready (play.img/.sym, syni.img/.sym, syna.sym)"
