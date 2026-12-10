#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# request staged first, then FM ptr + GPCSYNC link in one burst
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
./mwprobe --on >/dev/null
./mwplay 0x4e30 /root/mw2/fm.img /root/mw2/fm.sym --task FMSYNTH --hold -q | tail -1
H=`$P 313 1 | awk '{print $2}'`
$P 143b=80 65b=cb6 65c=cb8 65d=14a4 65e=14a4 65f=40 660=2 661=0 662=7f 663=1558 664=2874 665=0 666=0 667=1 aac=2900 659=$H 313=cb6 >/dev/null
for i in 1 2 3 4 5 6 7 8; do echo "fmgpc `$P aac 4` | vgpc `$P 1438 4` | err `$P ac 1` donert `$P af 1`"; done
echo "block:"; $P 65b 13; echo "FM block:"; $P a52 38
sync
