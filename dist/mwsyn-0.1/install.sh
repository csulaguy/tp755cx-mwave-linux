#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# Install mwmidi (Mwave DSP wavetable MIDI player) on a ThinkPad 755 (Debian woody, 2.2.20).
# Needs: gcc, kernel headers in /usr/src/kernel-headers-2.2.20, and IBM's files (README.md).
set -e
cd `dirname $0`
[ `id -u` = 0 ] || { echo "run as root"; exit 1; }
# IBM files: see README.md, "IBM files: what goes where"
for f in syni.img syni.sym syna.sym play.img play.sym; do
  [ -f dsp/$f ] || { echo "install: dsp/$f missing: build the DSP images first (tools/mkimages.sh, README.md)"; exit 1; }
done
if ls ibm/samples/*.[Ww][Aa][Vv] >/dev/null 2>&1; then
  mkdir -p /opt/mwave/samples && cp ibm/samples/*.[Ww][Aa][Vv] /opt/mwave/samples/
fi
n=`ls /opt/mwave/samples 2>/dev/null | grep -ic '\.wav$' || true`
[ "$n" -ge 500 ] || echo "warning: /opt/mwave/samples has $n of IBM's 569 instrument WAVs (README.md)"
make -C src
mkdir -p /opt/mwave/syn
for f in mwprobe mwplay mwpeek mwdmat mwsyn mwtrk mwtrk-oss mwtrk-seq mwplayoss mwseqplay mwmix mwmidid mwmemflush mwdma.o mwdsp.o mwmidi.o; do rm -f /opt/mwave/syn/$f; cp src/$f /opt/mwave/syn/; done
cp dsp/syni.img dsp/syni.sym dsp/syna.sym dsp/play.img dsp/play.sym /opt/mwave/syn/
install -m 755 mwsynctl /opt/mwave/syn/mwsynctl
install -m 755 mwpcmctl /usr/local/sbin/mwpcmctl
ln -sf /opt/mwave/syn/mwplayoss /usr/local/bin/mwplayoss
ln -sf /opt/mwave/syn/mwseqplay /usr/local/bin/mwseqplay
ln -sf /opt/mwave/syn/mwmix /usr/local/bin/mwmix
ln -sf /opt/mwave/syn/mwtrk-oss /usr/local/bin/mwtrk-oss
ln -sf /opt/mwave/syn/mwtrk-seq /usr/local/bin/mwtrk-seq
install -m 755 mwmidi /usr/local/bin/mwmidi
ln -sf /opt/mwave/syn/mwtrk /usr/local/bin/mwtrk
install -m 755 mwave.init /etc/init.d/mwave
[ -x /usr/sbin/update-rc.d ] && update-rc.d mwave defaults 95 >/dev/null
echo "installed: mwmidi, mwtrk (DSP synth), mwtrk-oss (via /dev/dsp), mwtrk-seq (via /dev/sequencer), mwplayoss, mwseqplay; mwpcmctl up first for the last ones"
