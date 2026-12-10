#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
boot() {
./mwprobe --on >/dev/null
./mwplay 0x4e30 /root/mw2/fm2.img /root/mw2/fm2.sym --hold -q \
  --poke 1558=3001 --poke 2944=3001 --poke 2946=3101 --poke 2fce=3101 --poke 2fd0=100 \
  --poke 3240=3201 --poke 3242=40 --poke 3244=8 --poke 3246=295a \
  --poke 295a=3201 --poke 2960=3240 --poke 296a=2000 --poke 296c=2438 \
  --task INT2244 --task FMSYNTH --task FMCALC "$@" >/dev/null
}
peak() { $P $1 $2 | tr ' ' '\n' | grep -v ':' | grep -v '^0000$' | grep -v '^$' | head -8 | tr '\n' ' '; echo; }
note() { $P 1900=0120 1901=2001 1902=4010 1903=60f0 1904=8077 1905=2301 1906=4300 1907=63f0 1908=8377 1909=c000 190a=a098 190b=b031 1920=3219 >/dev/null; }
boot
echo "FMSYNTH pdseg:"; $P aac 0x10; echo "FMCALC 0x30..: `$P 14c5 8`"
for E in "" "--poke 1560=1" "--poke 1560=1 --poke 298e=1" "--poke 1560=ffff --poke 298e=ffff"; do
boot $E; note
echo "[$E] FMBUF: `peak 1800 0x40`"; echo "   again: `peak 1800 0x40`"; echo "   IOUT: `peak 1880 0x80`"
done
sync
