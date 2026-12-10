#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
cd /root/mw2/mwtools
F="./mwfm 0x4e30 /root/mw2/fm2.sym"
sh ./fmsetup.sh >/dev/null
$F --scale & sleep 0.5 2>/dev/null; ./mwcap 0x4e30 1558 80 40 3 /tmp/fm.raw; wait
$F --scale & ./mwcap 0x4e30 2fce 100 80 3 /tmp/dac.raw; wait
$F --scale & ./mwcap 0x4e30 2944 80 40 3 /tmp/intin.raw; wait
perl /root/mw2/up.pl /tmp/fm.raw /tmp/dac.raw /tmp/intin.raw
sync
