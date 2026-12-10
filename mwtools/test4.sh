#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# Loudness ladder through AIC1 (aicplay). Note the first step you hear.
cd /root/mw2/mwtools || exit 1
./mwprobe --on > /dev/null 2>&1
sync
./mwplay 0x4e30 /root/mw2/play.img /root/mw2/play.sym --no-task -q > /tmp/boot.log 2>&1
grep -q DONEINIT /tmp/boot.log || { echo "board init failed:"; cat /tmp/boot.log; exit 1; }
echo "STEP 1: 150 Hz square, full scale (same as the buzz you heard)"
./aicplay 0x4e30 --tone 150 --square --amp 24000 --seconds 4
echo "STEP 2: 440 Hz square, full scale"
./aicplay 0x4e30 --tone 440 --square --amp 30000 --seconds 4
echo "STEP 3: 440 Hz sine, full scale"
./aicplay 0x4e30 --tone 440 --amp 30000 --seconds 4
echo "STEP 4: Blue Danube (loud version)"
./aicplay 0x4e30 /root/mw2/danube.wav
echo done
