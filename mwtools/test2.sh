#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# Codec/speaker bring-up test: plays a tone and steps through the settings
# IBM's MEIO task uses. Listen for which STEP makes the tone audible.
cd /root/mw2/mwtools || exit 1
B=0x4e30
rd()  { ./mwpeek $B $1 1 | awk '{print $2}'; }
wr()  { ./mwpeek $B $1=$2 > /dev/null; }
set_() { wr $1 $(printf %04x $(( 16#$(rd $1) | $2 ))); }
clr_() { wr $1 $(printf %04x $(( 16#$(rd $1) & ~$2 & 0xffff ))); }
show() { echo "    ISPPCR2=$(rd 20) ISPPCR3=$(rd 25) PIOPORT=$(rd 28)"; }

./mwprobe --on > /dev/null 2>&1
sync
./mwplay $B /root/mw2/play.img /root/mw2/play.sym --tone 440 --seconds 60 -q > /tmp/test2.log 2>&1 &
sleep 6
echo "STEP 1: tone playing, codec as board init left it"; show; sleep 5

echo "STEP 2: codec power-up (MEIO sequence: mute, power on, enable, unmute)"
set_ 20 0x04; sleep 1; clr_ 20 0x20; sleep 1; set_ 20 0x08; sleep 1; clr_ 20 0x04
show; sleep 6

echo "STEP 3: + speaker amp (PIOPORT bit 4)"
set_ 28 0x10; show; sleep 6

echo "STEP 4: + ISPPCR3 bit 3"
set_ 25 0x08; show; sleep 6

echo "STEP 5: ISPPCR3 bit 3 off again"
clr_ 25 0x08; show; sleep 6

echo "STEP 6: PIOPORT bit 4 off again (amp off?)"
clr_ 28 0x10; show; sleep 5

echo "done"
kill %1 2>/dev/null
wait
tail -2 /tmp/test2.log
