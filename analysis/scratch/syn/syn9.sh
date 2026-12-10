#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# DMA enabled BEFORE note-on so no request goes unserviced (ERRIDENT 0100).
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
./mwdmat mask; ./mwdmat pat >/dev/null
ok=0
for t in 1 2 3; do
  ./mwprobe --on >/dev/null
  ./mwplay 0x4e30 /root/mw2/syn.img /root/mw2/syn.sym --hold -q --meio 0000,00ff --poke 1578=1701 --poke 1626=1701 --poke 1628=100 --task SYN22K > /tmp/syn.log 2>&1
  if grep -q "task linked" /tmp/syn.log && ! grep -q "ERRIDENT 0*[1-9a-f]" /tmp/syn.log; then ok=1; break; fi
  ./mwprobe --off >/dev/null 2>&1
done
[ $ok = 1 ] || { echo "setup failed, no DMA"; exit 1; }
$P -f c00 0x28 0000 >/dev/null
$P c01=1000 c03=0100 c08=0000 c09=0047 c0a=0800 c0b=0000 c0c=0047 c0d=0400 c0f=8c40 aa4=0223 >/dev/null
$P aac=1800 >/dev/null
echo "before:"; $P ac 1
sync
(sleep 6; ./mwdmat mask) &
./mwdmat cascade
sleep 1
$P c0e=001c ab1=0001 >/dev/null
for i in 1 2 3 4; do $P ac 1; $P c10 3; $P c18 8; done
sleep 5
echo "after mask:"; $P ac 1; $P c10 3; $P c18 8; $P c40 0x10
./mwprobe --off >/dev/null 2>&1
sync
