#!/bin/sh
# Play the Blue Danube test tune through the Mwave DSP (no IBM manager).
# Usage: ./test.sh [FILE.WAV]   (default: the Blue Danube snippet)
cd /root/mw2/mwtools || exit 1
WAV=${1:-/root/mw2/danube.wav}
./mwprobe --on > /dev/null 2>&1
sync
./mwplay 0x4e30 /root/mw2/play.img /root/mw2/play.sym "$WAV"
