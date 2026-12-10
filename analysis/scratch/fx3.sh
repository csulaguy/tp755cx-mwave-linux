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
  --task INT2244 --task FMSYNTH --task FMCALC >/dev/null
}
peak() { $P $1 $2 | tr ' ' '\n' | grep -v ':' | grep -v '^0000$' | grep -v '^$' | head -6 | tr '\n' ' '; echo; }
boot
$P 1900=0120 1901=2001 1902=4010 1903=60f0 1904=8077 1905=2301 1906=4300 1907=63f0 1908=8377 1909=c000 190a=a098 190b=b031 1920=3219 >/dev/null
echo "reg<<8|data: rptr `$P 14ad 1` err `$P ac 1`"
echo " FMBUF nonzero: `peak 1800 0x40`"; echo " IOUT nonzero: `peak 1880 0x80`"; echo " voice1: `$P 1000 0x3c | head -4`"
boot
$P 1900=2001 1901=0120 1902=1040 1903=f060 1904=7780 1905=0123 1906=0043 1907=f063 1908=7783 1909=00c0 190a=98a0 190b=31b0 1920=3219 >/dev/null
echo "data<<8|reg: rptr `$P 14ad 1` err `$P ac 1`"
echo " FMBUF nonzero: `peak 1800 0x40`"; echo " IOUT nonzero: `peak 1880 0x80`"; echo " voice1: `$P 1000 0x3c | head -4`"
sync
