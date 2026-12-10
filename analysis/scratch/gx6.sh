#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
./mwprobe --on >/dev/null
./mwplay 0x4e30 /root/mw2/fm.img /root/mw2/fm.sym --task FMSYNTH --no-task -q >/dev/null
echo "before link (not running): fm pdseg 0..4 `$P aac 4` 3e: `$P acb 3`"
for A in aaf acb acc; do for V in 7f 80 ff80; do
./mwprobe --on >/dev/null
./mwplay 0x4e30 /root/mw2/fm.img /root/mw2/fm.sym --task FMSYNTH --hold -q >/dev/null
$P $A=$V aac=2900 >/dev/null
echo "$A=$V: `$P aac 4` / `$P aac 1` / `$P aac 1` 3e: `$P acb 2` err `$P ac 1`"
done; done
sync
