#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# Play MIDI files with IBM's wavetable samples: mwwt mixes them on the host
# (22.05 kHz stereo) and pipes the result into mwplay, which streams it to
# the Mwave DAC. Ctrl-C stops.
# Usage: ./wtplay.sh [FILE.MID...]   (default: IBM's BLUES1 and JAZZ1)
cd /root/mw2/mwtools || exit 1
[ $# -gt 0 ] || set -- /root/mw2/BLUES1.MID /root/mw2/JAZZ1.MID
./mwprobe --on > /dev/null 2>&1
sync
./mwwt -d /opt/mwave/samples "$@" | ./mwplay 0x4e30 /root/mw2/play.img /root/mw2/play.sym --meio 0000,00ff - -q
