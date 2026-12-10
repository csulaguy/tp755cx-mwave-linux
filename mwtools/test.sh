#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# Play a WAV through the Mwave DSP on the ThinkPad 755CX, no IBM manager.
# Usage: ./test.sh [FILE.WAV]   (default: the Blue Danube snippet)
# Boots the DSP OS, board init (INIX0430), MEIO codec power-up and switch
# banks as IBM's SBMEIO scripts do, then streams 44.1 kHz through CDDAC000.
cd /root/mw2/mwtools || exit 1
WAV=${1:-/root/mw2/danube.wav}
./mwprobe --on > /dev/null 2>&1
sync
./mwplay 0x4e30 /root/mw2/play.img /root/mw2/play.sym --meio 0000,00ff "$WAV" -q
