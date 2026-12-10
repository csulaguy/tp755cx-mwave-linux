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
  --task INT2244 --task FMSYNTH --task FMCALC | tail -4
show() { echo "fm `$P aac 1` int `$P 14a2 2` dptr `$P 17e7 2` calc `$P 14ad 8` | err `$P ac 1` donert `$P af 1`"; }
show; show
echo "calc vars RegNum.. `$P 14b7 4` ERROR `$P 14c8 1`"
$P 1900=2001 >/dev/null; $P 1920=3203 >/dev/null
show; echo "calc vars `$P 14b7 4` ERROR `$P 14c8 1`"
$P 1901=b0ff 1902=00b0 >/dev/null; $P 1920=3207 >/dev/null
show; echo "calc vars `$P 14b7 4` ERROR `$P 14c8 1`"
echo "FMBUF:"; $P 1800 0x40; echo "IOUT:"; $P 1880 0x20
sync
