#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
F="./mwfm 0x4e30 /root/mw2/fm2.sym"
pk() { i=0; while [ $i -lt 15 ]; do $P 1880 0x80; i=$((i+1)); done | awk 'function hx(s,  i,n){n=0;for(i=1;i<=length(s);i++)n=n*16+index("0123456789abcdef",substr(s,i,1))-1;return n} {for(k=2;k<=NF;k++){v=hx($k); if(v>32767)v-=65536; if(v<0)v=-v; if(k%2==0){if(v>l)l=v}else{if(v>r)r=v}}} END{print "peak L(even) " l " R(odd) " r}'; }
NOTE="20=01 40=10 60=f0 80=77 23=01 43=00 63=f0 83=77 c0=00 a0=98 b0=31"
sh ./fmsetup.sh >/dev/null; $F --regs $NOTE; echo "A fx4 note: `pk`"
sh ./fmsetup.sh >/dev/null; $F --regs 01=20 08=00 bd=00 $NOTE; echo "B +01/08/bd: `pk`"
sh ./fmsetup.sh >/dev/null; $F --regs $NOTE c0=30; echo "C c0=30: `pk`"
sh ./fmsetup.sh >/dev/null; $F --regs $NOTE c0=10; echo "D c0=10: `pk`"
sh ./fmsetup.sh >/dev/null; $F --regs 20=01 40=10 60=f3 80=54 e0=0 23=01 43=00 63=f2 83=55 e3=0 c0=06 a0=98 b0=31; echo "E piano: `pk`"
sh ./fmsetup.sh >/dev/null; $F --regs 20=01 40=10 60=f3 80=54 e0=0 23=01 43=00 63=f2 83=55 e3=0 c0=36 a0=98 b0=31; echo "F piano c0=36: `pk`"
sync
