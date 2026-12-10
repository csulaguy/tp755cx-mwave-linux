#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
F="./mwfm 0x4e30 /root/mw2/fm2.sym"
sh ./fmsetup.sh >/dev/null; $F --regs 20=01 40=10 60=f0 80=77 23=01 43=00 63=f0 83=77 c0=00 a0=98 b0=31
for i in 1 2 3 4 5 6 7 8 9 10; do $P 1800 0x40; done | grep -v ': 0000 0000 0000 0000 0000 0000 0000 0000$' | head -12
echo "INT dds dump:"; $P 1440 0x68
sync
