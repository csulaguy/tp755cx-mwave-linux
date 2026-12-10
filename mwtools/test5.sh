#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# IBM's ThinkPad 755 MEIO setup (SBMEIO scripts) + both output paths.
# Note which STEPs you hear and how loud.
cd /root/mw2/mwtools || exit 1
I="/root/mw2/play.img /root/mw2/play.sym"
./mwprobe --on > /dev/null 2>&1
sync
echo "STEP 1: 16-bit codec, 440 Hz, switches 00FF (IBM: mic + line-in)"
./mwplay 0x4e30 $I --meio 0000,00ff --tone 440 --seconds 5 -q | grep -E "MEIO|not|fail"
echo "STEP 2: AIC1, 440 Hz, same switches"
./aicplay 0x4e30 --tone 440 --amp 30000 --seconds 4 > /dev/null
echo "STEP 3: 16-bit codec, 440 Hz, switches 0377 (IBM: CD-ROM + line-in)"
./mwplay 0x4e30 $I --meio 0000,0377 --tone 440 --seconds 5 -q | grep -E "MEIO|not|fail"
echo "STEP 4: AIC1, 440 Hz, same switches"
./aicplay 0x4e30 --tone 440 --amp 30000 --seconds 4 > /dev/null
echo "STEP 5: 16-bit codec, Blue Danube (44.1 kHz), switches 00FF"
./mwplay 0x4e30 $I --meio 0000,00ff /root/mw2/danube.wav -q | grep -E "MEIO|not|fail"
echo done
