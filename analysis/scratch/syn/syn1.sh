#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# SYN22K one-voice test, bus master off. Word addresses.
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
./mwprobe --on >/dev/null
./mwplay 0x4e30 /root/mw2/syn.img /root/mw2/syn.sym --hold -q --meio 0000,00ff --poke 1578=1701 --task SYN22K 2>&1 | grep -i "err\|linked"
$P -f 4000 0x4000 0000 >/dev/null
$P -f c00 0x28 0000 >/dev/null
$P -f c40 0x40 5555 >/dev/null
$P c01=7fff c03=0100 c08=3450 c09=0012 c0a=0800 c0b=5670 c0c=0012 c0d=0400 c0f=8c40 aa4=0223 >/dev/null
$P aac=1800 >/dev/null
sleep 1
echo "== after link"; $P aac 19; $P c00 0x28; $P 34a 4
$P c0e=001c ab1=0001 >/dev/null
sleep 1
echo "== after note on"; $P aac 19; $P c00 0x28; $P c40 0x40; $P 34a 4
echo "== DMALIST nonzero"; $P 3d1 0x280 | grep -v "0000 0000 0000 0000 0000 0000 0000 0000"
$P 308 2
sync
