#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# A: FM linked, out ptr 2900, GPCSYNC linked, NO request: does the OS die from FM's runaway pointer?
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
./mwprobe --on >/dev/null
./mwplay 0x4e30 /root/mw2/fm.img /root/mw2/fm.sym --task FMSYNTH --hold -q | tail -1
$P aac=2900 >/dev/null
H=`$P 313 1 | awk '{print $2}'`; $P 659=$H 313=cb6 >/dev/null
for i in 1 2 3 4 5 6 7 8; do echo "fmptr `$P aac 1` dptr `$P 143a 1` err `$P ac 1` donert `$P af 1`"; sleep 0.3 2>/dev/null || sleep 1; done
echo "fm gpc:"; $P aac 4
sync
