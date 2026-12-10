#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# Play a MIDI file on SYN22K:  SYN22K (22.05k stereo) -> SBUF -> INT2244 -> IOUT -> CDDAC000
# SAFE ORDER: load (ch7 masked) -> cascade -> mwsyn -> notes off -> mask ch7 -> mwprobe --off.
MID=${1:-/root/midisamples/cnt.mid}; NV=${2:-8}; VOL=${3:-100}
IMG=/root/mw2/syni.img; SYM=/root/mw2/syni.sym
cd /root/mw2/mwtools
s() { awk -v n="$1" '$1==n {print $2}' $SYM; }
h() { printf %x $((0x$1 + $2)); }
SYN=`s TASK.SYN22K.dds`; INT=`s TASK.INT2244.dds`; VGPC=`s RES.VGPC`; SBUF=`s RES.SBUF`; IOUT=`s RES.IOUT`
./mwdmat mask >/dev/null
ok=0
for try in 1 2 3; do
  ./mwprobe --on >/dev/null
  ./mwplay 0x4e30 $IMG $SYM --hold -q --meio 0000,00ff \
    --poke `h $SYN 0x20`=`h $SBUF 1` \
    --poke `h $INT 0xc4`=`h $SBUF 1` --poke `h $INT 0xc6`=`h $IOUT 1` \
    --poke `h $VGPC 4`=`h $IOUT 1` --poke `h $VGPC 6`=100 \
    --task INT2244 --task SYN22K > /tmp/syn.log 2>&1
  if grep -q "SYN22K linked\|task linked" /tmp/syn.log && ! grep -q "ERRIDENT 0*[1-9a-f]\|STOPPED" /tmp/syn.log; then ok=1; break; fi
  echo "setup try $try failed"; ./mwprobe --off >/dev/null 2>&1; sleep 1
done
[ $ok = 1 ] || { grep -v "^  \[" /tmp/syn.log | tail -4; exit 1; }
sync
(sleep 400; killall mwsyn 2>/dev/null; sleep 2; ./mwdmat mask; ./mwprobe --off >/dev/null 2>&1) &
SAFE=$!
./mwdmat cascade >/dev/null
./mwsyn -n $NV -v $VOL -s $SYM "$MID"
sleep 1
./mwdmat mask >/dev/null
./mwprobe --off >/dev/null 2>&1
pkill -P $SAFE 2>/dev/null; kill $SAFE 2>/dev/null
sync
