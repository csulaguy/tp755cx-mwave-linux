#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
F="./mwfm 0x4e30 /root/mw2/fm2.sym"
pk() { i=0; while [ $i -lt 15 ]; do $P 100 40; i=$((i+1)); done | awk 'function hx(s,  i,n){n=0;for(i=1;i<=length(s);i++)n=n*16+index("0123456789abcdef",substr(s,i,1))-1;return n} {for(k=2;k<=NF;k++){v=hx($k); if(v>32767)v-=65536; if(v<0)v=-v; if(k%2==0){if(v>l)l=v}else{if(v>r)r=v}}} END{print "peak L " l+0 " R " r+0}'; }
NOTE="20=01 40=10 60=f0 80=77 23=01 43=00 63=f0 83=77 c0=00 a0=98 b0=31"
t() { sh ./fmsetup.sh >/dev/null; $P $1 >/dev/null; sleep 1; echo "[$1] before note err `$P ac 1`"; $F --regs $NOTE; echo "   `pk` err `$P ac 1`"; }
t 17e5=0
t 1924=0
t 17e5=324c
t 1926=3101
sync
