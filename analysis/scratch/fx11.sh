#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
F="./mwfm 0x4e30 /root/mw2/fm2.sym"
pk() { i=0; while [ $i -lt 15 ]; do $P 100 40; i=$((i+1)); done | awk 'function hx(s,  i,n){n=0;for(i=1;i<=length(s);i++)n=n*16+index("0123456789abcdef",substr(s,i,1))-1;return n} {for(k=2;k<=NF;k++){v=hx($k); if(v>32767)v-=65536; if(v<0)v=-v; if(k%2==0){if(v>l)l=v}else{if(v>r)r=v}}} END{print "peak L " l+0 " R " r+0}'; }
NOTE="20=01 40=10 60=f0 80=77 23=01 43=00 63=f0 83=77 c0=00 a0=98 b0=31"
MONO=1 sh ./fmsetup.sh | tail -1; echo "mono setup err `$P ac 1`"; $F --regs $NOTE; echo "  `pk` err `$P ac 1`"
sh ./fmsetup.sh | tail -1; echo "2-input setup err `$P ac 1`"
MONO=1 sh ./fmsetup.sh >/dev/null; echo "mono again err `$P ac 1`"; $P 1924=0 1925=7fff 1926=3103 1927=100 >/dev/null; sleep 1; echo " vgpc2 filled err `$P ac 1`"; $P 17e5=3248 >/dev/null; sleep 1; echo " linked err `$P ac 1` cddac dds/list `$P 9e8 1`"
sync
