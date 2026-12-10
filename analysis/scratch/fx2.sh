#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
cd /root/mw2/mwtools
P="./mwpeek 0x4e30"
./mwprobe --on >/dev/null
./mwplay 0x4e30 /root/mw2/fm2.img /root/mw2/fm2.sym --hold -q \
  --poke 1558=3001 --poke 2944=3001 --poke 2946=3101 --poke 2fce=3101 --poke 2fd0=100 \
  --poke 3240=3201 --poke 3242=40 --poke 3244=8 --poke 3246=295a \
  --poke 295a=3201 --poke 2960=3240 --poke 296a=2000 --poke 296c=2438 \
  --task INT2244 --task FMSYNTH --task FMCALC >/dev/null
$P 14de 0x110 > /tmp/m0
$P 1900=a041 1920=3203 >/dev/null
$P 14de 0x110 > /tmp/m1; echo "after a041:"; diff /tmp/m0 /tmp/m1; echo "vars `$P 14b7 4` rptr `$P 14ad 1`"
$P 1901=41a1 1920=3205 >/dev/null
$P 14de 0x110 > /tmp/m2; echo "after 41a1:"; diff /tmp/m1 /tmp/m2; echo "vars `$P 14b7 4` rptr `$P 14ad 1`"
$P 1902=0055 1903=00a2 1920=3209 >/dev/null
$P 14de 0x110 > /tmp/m3; echo "after 0055 00a2:"; diff /tmp/m2 /tmp/m3; echo "vars `$P 14b7 4` rptr `$P 14ad 1`"
echo "SEG2:"; $P 170a 0x20
sync
