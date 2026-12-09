#!/bin/sh
# Play the Blue Danube test tune through the Mwave DSP (no IBM manager).
# Usage: ./test.sh [FILE.WAV]   (default: the Blue Danube snippet)
# Boots the DSP OS and board init (mwplay --no-task), then streams the WAV
# to the AIC1 codec, which is the speaker path on the 755CX (9600 Hz).
cd /root/mw2/mwtools || exit 1
WAV=${1:-/root/mw2/danube.wav}
./mwprobe --on > /dev/null 2>&1
sync
./mwplay 0x4e30 /root/mw2/play.img /root/mw2/play.sym --no-task -q > /tmp/boot.log 2>&1 || { cat /tmp/boot.log; exit 1; }
grep -q DONEINIT /tmp/boot.log || { echo "board init failed:"; cat /tmp/boot.log; exit 1; }
./aicplay 0x4e30 "$WAV"
