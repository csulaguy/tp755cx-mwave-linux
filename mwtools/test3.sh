#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# AIC1 speaker test: loops a 64-sample waveform in the AIC1 codec buffer.
cd /root/mw2/mwtools || exit 1
B=0x4e30
fill() {   # fill PERIODS AMPLITUDE_HEX_POS AMPLITUDE_HEX_NEG
	local i w v half=$(( 32 / $1 ))
	for i in $(seq 0 63); do
		if [ $(( (i / half) % 2 )) -eq 0 ]; then v=$2; else v=$3; fi
		w=$(printf %x $((0x200 + 2 * i)))
		./mwpeek $B $w=$v > /dev/null
	done
}
./mwprobe --on > /dev/null 2>&1
sync
./mwplay $B /root/mw2/play.img /root/mw2/play.sym --tone 440 --seconds 1 -q > /tmp/test3.log 2>&1
echo "STEP 1: low buzz";                       fill 1 3000 d000; sleep 5
echo "STEP 2: higher pitch";                   fill 8 3000 d000; sleep 5
echo "STEP 3: higher pitch, louder";           fill 8 6000 a000; sleep 5
echo "STEP 4: + PIOPORT bit 4";                ./mwpeek $B 28=8010 > /dev/null; sleep 5
echo "STEP 5: + codec power-up bits (ISPPCR2)"; ./mwpeek $B 20=ba19 > /dev/null; sleep 5
echo "silence";                                fill 1 0000 0000
echo done
