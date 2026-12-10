#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# SAFE ORDER: load DSP (ch7 masked) -> cascade -> note on ... note off ->
# DMA idle -> mwprobe --off -> mask ch7. Pitch sweep with a 220.5 Hz sine.
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
HI=`awk '{print substr($1,1,4)}' /proc/mwdma`; LO=`awk '{print substr($1,5,4)}' /proc/mwdma`
echo "buffer $HI$LO"
./mwdmat mask
eval `./mwdmat wav /opt/mwave/samples/PIANO263.WAV 60`; echo "NENT=$NENT LOOPENT=$LOOPENT LOOPN=$LOOPN"; ./mwdmat dump 0 12
./mwprobe --on >/dev/null
./mwplay 0x4e30 /root/mw2/syn.img /root/mw2/syn.sym --hold -q --meio 0000,00ff --poke 1578=1701 --poke 1626=1701 --poke 1628=100 --task SYN22K > /tmp/syn.log 2>&1
if ! grep -q "task linked" /tmp/syn.log || grep -q "ERRIDENT 0*[1-9a-f]" /tmp/syn.log; then
  echo "setup failed:"; grep ERRIDENT /tmp/syn.log | tail -2; ./mwprobe --off >/dev/null 2>&1; exit 1
fi
echo "setup ok"
$P -f c00 0x28 0000 >/dev/null
$P c01=2000 c03=0100 c08=$LO c09=$HI c0a=`printf %04x $NENT` c0b=`printf %04x $((0x$LO + 6*LOOPENT))` c0c=$HI c0d=`printf %04x $LOOPN` c0f=8c40 aa4=0223 >/dev/null
$P aac=1800 >/dev/null
sync
(sleep 30; ./mwdmat mask; ./mwprobe --off >/dev/null 2>&1) &
./mwdmat cascade >/dev/null
sleep 1
$P c0e=001c ab1=0001 >/dev/null
sleep 1
for k in 60 62 64 65 67 64 60; do
  eval `./mwdmat wav /opt/mwave/samples/PIANO263.WAV $k`
  $P c0e=0000 ab1=0001 >/dev/null; perl -e 'select(undef,undef,undef,0.05)'
  $P c05=$PITCH c0e=001c ab1=0001 >/dev/null
  perl -e 'select(undef,undef,undef,0.6)'; echo "key $k pitch $PITCH `$P c10 3` err `$P ac 1`"
done
# note off, then wait for fetching to stop
$P c0e=0000 ab1=0001 >/dev/null
sleep 1
a=`$P c10 3`; sleep 1; b=`$P c10 3`; echo "after note off: $a | $b"
./mwdmat mask
./mwprobe --off >/dev/null 2>&1
sync
