#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
MONO=1 sh ./fmsetup.sh >/dev/null
echo "CDDAC000 tcb: `$P 9de 8`  err `$P ac 1`"
C0=`$P 9de 1 | awk '{print $2}'`
N=`printf %x $((0x$C0 + 0x100))`
$P 1924=0 1925=7fff 1926=3103 1927=100 9de=$N >/dev/null; sleep 1
echo "budget +0x100: tcb `$P 9de 2` err `$P ac 1`"
$P 17e5=3248 >/dev/null; sleep 1; echo "linked: err `$P ac 1` donert `$P af 1` `$P af 1`"
sync
