#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# Play a MIDI file on SYN22K. SAFE ORDER: load (ch7 masked) -> cascade ->
# mwsyn -> notes off -> mask ch7 -> mwprobe --off.
MID=${1:-/root/midisamples/cnt.mid}; NV=${2:-8}
cd /root/mw2/mwtools
./mwdmat mask >/dev/null
ok=0
for try in 1 2 3; do
  ./mwprobe --on >/dev/null
  ./mwplay 0x4e30 /root/mw2/syn16.img /root/mw2/syn16.sym --hold -q --meio 0000,00ff --poke 1578=1701 --poke 1626=1701 --poke 1628=100 --task SYN22K > /tmp/syn.log 2>&1
  if grep -q "task linked" /tmp/syn.log && ! grep -q "ERRIDENT 0*[1-9a-f]" /tmp/syn.log; then ok=1; break; fi
  echo "setup try $try failed"; ./mwprobe --off >/dev/null 2>&1; sleep 1
done
[ $ok = 1 ] || exit 1
sync
(sleep 400; killall mwsyn 2>/dev/null; sleep 2; ./mwdmat mask; ./mwprobe --off >/dev/null 2>&1) &
SAFE=$!
./mwdmat cascade >/dev/null
./mwsyn -n $NV -s /root/mw2/syn16.sym "$MID"
sleep 1
./mwdmat mask >/dev/null
./mwprobe --off >/dev/null 2>&1
pkill -P $SAFE 2>/dev/null; kill $SAFE 2>/dev/null
sync
