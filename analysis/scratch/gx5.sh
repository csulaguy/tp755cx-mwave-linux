#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
for W in aad aae; do for V in 80 7f 40 3f; do
./mwprobe --on >/dev/null
./mwplay 0x4e30 /root/mw2/fm.img /root/mw2/fm.sym --task FMSYNTH --hold -q >/dev/null
$P $W=$V aac=2900 >/dev/null
echo "$W=$V: `$P aac 4` / `$P aac 1` / `$P aac 1` err `$P ac 1`"
done; done
sync
