#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
cd /root/mw2/mwtools
F="./mwfm 0x4e30 /root/mw2/fm2.sym"
P="./mwpeek 0x4e30"
sh ./fmsetup.sh >/dev/null
$F --regs 01=20 20=01 40=3f 60=f0 80=0f e0=00 23=01 43=00 63=f0 83=0f e3=00 c0=00 a0=98 b0=31
./mwcap 0x4e30 1558 80 40 1 /tmp/sine1.raw
echo "voice1: `$P 1000 0x1e`"
$F --regs b0=11 a0=98 b0=31
./mwcap 0x4e30 1558 80 40 1 /tmp/sine2.raw
$F --regs b0=11 a0=98 b0=2d
./mwcap 0x4e30 1558 80 40 1 /tmp/sine3.raw
perl /root/mw2/up.pl /tmp/sine1.raw /tmp/sine2.raw /tmp/sine3.raw >/dev/null
