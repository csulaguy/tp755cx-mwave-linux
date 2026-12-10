#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# Boot the DSP with the FM graph and leave it running (then use mwfm):
#   FMCALC3 -> FM22OPL3 -> INT2244S (22.05 -> 44.1 kHz) -> CDDAC000
# GPC buffers are hardware modulo rings: a pointer with bit 0 set wraps
# inside its size-aligned block, so connecting = pointing the consumer at
# the producer's ring with the same (odd) pointer.
#   fmsetup.sh [IMG SYM] [mwplay options, e.g. --meio 0000,00ff]
# FM22OPL3 writes mono into the right (odd) words; a second virtual input
# on CDDAC000 reads the same ring one word later, so it plays on the left too.
# Build the image with loader/mwlink.py (see docs/STATUS.md, fm2.img).
IMG=${1:-/root/mw2/fm2.img}; SYM=${2:-/root/mw2/fm2.sym}
[ $# -ge 2 ] && shift 2
cd `dirname $0`
s() { awk -v n="$1" '$1==n {print $2}' $SYM; }
h() { printf %x $((0x$1 + $2)); }
FMOUT=`s TASK.FMSYNTH.dds`; INT=`s TASK.INT2244.dds`; CALC=`s TASK.FMCALC.dds`
VGPC=`s RES.VGPC`; VGPC2=`s RES.VGPC2`; FMBUF=`s RES.FMBUF`; IOUT=`s RES.IOUT`; Q=`s RES.CMDQ`; FAKE=`s RES.FAKEGPC`
B0=`s FM22OPL3.FMSYNTH_BEGIN_DATA_BANK0`; B1=`s FM22OPL3.FMSYNTH_BEGIN_DATA_BANK1`
LEFT="--poke $VGPC2=0 --poke `h $VGPC2 2`=7fff --poke `h $VGPC2 4`=`h $IOUT 3` --poke `h $VGPC2 6`=100 --poke $VGPC=$VGPC2 --poke `s TASK.CDDAC000.tcb`=1ba"
[ -n "$MONO" ] && LEFT=
./mwprobe --on >/dev/null
./mwplay 0x4e30 $IMG $SYM --hold -q "$@" \
  --poke $FMOUT=`h $FMBUF 1` \
  --poke `h $INT 0xc4`=`h $FMBUF 1` --poke `h $INT 0xc6`=`h $IOUT 1` \
  --poke `h $VGPC 4`=`h $IOUT 1` --poke `h $VGPC 6`=100 \
  $LEFT \
  --poke $FAKE=`h $Q 1` --poke `h $FAKE 2`=40 --poke `h $FAKE 4`=8 --poke `h $FAKE 6`=$CALC \
  --poke $CALC=`h $Q 1` --poke `h $CALC 6`=$FAKE \
  --poke `h $CALC 0x10`=$B0 --poke `h $CALC 0x12`=$B1 \
  --task INT2244 --task FMSYNTH --task FMCALC
