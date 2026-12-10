#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# A/B the oldmill lead (GM program 73, Flute) on different IBM samples:
# 25 s each. Ctrl-C skips to the next.
cd /root/mw2/mwtools || exit 1
MID=${1:-/root/midisamples/oldmill.mid}
./mwprobe --on > /dev/null 2>&1
sync
trap 'echo skip' INT
for v in FLUTE RECORD PANFLT OCARIN; do
	echo "=== lead on: $v"
	./mwwt -x 73=$v "$MID" 2>/dev/null | ./mwplay 0x4e30 /root/mw2/play.img /root/mw2/play.sym --meio 0000,00ff --seconds 25 - -q > /dev/null
	sleep 1
done
