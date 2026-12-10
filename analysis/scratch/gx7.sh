#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
for V in 297f 29ff 28ff 2901 293f 2fff; do
./mwprobe --on >/dev/null
./mwplay 0x4e30 /root/mw2/fm.img /root/mw2/fm.sym --task FMSYNTH --hold -q >/dev/null
$P aac=$V >/dev/null
echo "start $V: `$P aac 1` / `$P aac 1` / `$P aac 1` / `$P aac 1` +6 `$P aaf 1` err `$P ac 1`"
done
sync
