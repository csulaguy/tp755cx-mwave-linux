#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# GPCSYNC experiment 1: FM_SYNTH_OUTPUT -> CDDAC VGPC, request as DOSXAPI 31:157C (13-word GPCASCB form)
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
./mwprobe --on >/dev/null
./mwplay 0x4e30 /root/mw2/fm.img /root/mw2/fm.sym --task FMSYNTH --hold -q | tail -3
echo "NRT1FTCB chain:"; $P 313 1; $P 65b 13
echo "GPCSYNC tcb:"; $P 653 8
echo "FM gpc before:"; $P aac 4; echo "VGPC:"; $P 1438 4
$P 143b=80
$P 65c=cb8 65d=14a4 65e=14a4 65f=40 660=2 661=0 662=7f 663=1558 664=2874 665=0 666=0 >/dev/null
$P 65b=cb6 >/dev/null
$P 667=1 >/dev/null
sleep 1
echo "request block after:"; $P 65b 13
echo "FM gpc after:"; $P aac 4; echo "VGPC after:"; $P 1438 4
for i in 1 2 3 4 5; do $P aac 1; $P 143a 1; done
echo "FM block:"; $P a52 38
echo "ERRIDENT:"; $P ac 1; echo "DONERT x2:"; $P af 1; $P af 1
sync
