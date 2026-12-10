#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# GPCSYNC experiment 2: link GPCSYNC on NRT1FTCB, FM out buffer at 0x2900, then the request
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
./mwprobe --on >/dev/null
./mwplay 0x4e30 /root/mw2/fm.img /root/mw2/fm.sym --task FMSYNTH --hold -q | tail -1
$P aac=2900 >/dev/null
echo "FM gpc:"; $P aac 4; $P aac 1; $P aac 1
# link GPCSYNC (DDS cb6, TCB ca6): tcb+c = old head, head = dds
H=`$P 313 1 | awk '{print $2}'`
$P 659=$H 313=cb6 >/dev/null
echo "chain head now:"; $P 313 1; echo "GPCSYNC tcb:"; $P 653 8
echo "block before:"; $P 65b 13
$P 143b=80
$P 65c=cb8 65d=14a4 65e=14a4 65f=40 660=2 661=0 662=7f 663=1558 664=2874 665=0 666=0 >/dev/null
$P 65b=cb6 >/dev/null
$P 667=1 >/dev/null
sleep 1
echo "request block after:"; $P 65b 13
echo "FM gpc after:"; $P aac 4; echo "VGPC after:"; $P 1438 6
for i in 1 2 3 4 5 6; do echo "`$P aac 1` `$P 143a 1`"; done
echo "FM block:"; $P a52 38
echo "ERRIDENT:"; $P ac 1; echo "DONERT x2:"; $P af 1; $P af 1
echo "around 2900:"; $P 1480 0x40
sync
