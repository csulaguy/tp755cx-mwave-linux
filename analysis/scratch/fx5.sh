#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
sh ./fmsetup.sh | tail -2
./mwfm 0x4e30 /root/mw2/fm2.sym --scale &
for i in 1 2 3 4 5 6; do sleep 1; echo "q `$P 1920 1` calc `$P 14ad 1` err `$P ac 1` IOUT `$P 1880 0x10 | tr '\n' ' '`"; done
wait
./mwfm 0x4e30 /root/mw2/fm2.sym /root/mw2/BLUES1.MID &
sleep 4; echo "midi: err `$P ac 1` IOUT `$P 1880 8`"; kill -INT $!; wait
echo "after: `$P 1880 8`"
sync
