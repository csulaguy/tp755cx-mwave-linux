#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
./mwprobe --on >/dev/null
./mwplay 0x4e30 /root/mw2/play.img /root/mw2/play.sym --hold -q | tail -1
# second VGPC at ring+0x7ff0 area? use RING+0x100 region words; VGPC at 0x1548 bytes
V=1548; W=`printf %x $((0x$V/2))`
$P 4100=0 4101=7fff 4102=4001 4103=100 >/dev/null
$P $W=8200 >/dev/null; sleep 1; echo "2 vgpcs, no FM: err `$P ac 1` donert `$P af 1` `$P af 1`"
sync
