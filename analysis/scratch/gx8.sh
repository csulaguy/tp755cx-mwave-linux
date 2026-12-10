#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
for S in 80 100 400 4000; do for D in 4001 407f; do
./mwprobe --on >/dev/null
./mwplay 0x4e30 /root/mw2/play.img /root/mw2/play.sym --hold -q >/dev/null

V=`grep '^RES.VGPC ' /root/mw2/play.sym | awk '{print $2}'`
W=`printf %x $((0x$V/2))`
$P `printf %x $((0x$W+3))`=$S `printf %x $((0x$W+2))`=$D >/dev/null
echo "size $S dptr $D: `$P $W 4` / `$P $(printf %x $((0x$W+2))) 1` / `$P $(printf %x $((0x$W+2))) 1` / `$P $(printf %x $((0x$W+2))) 1` err `$P ac 1`"
done; done
sync
