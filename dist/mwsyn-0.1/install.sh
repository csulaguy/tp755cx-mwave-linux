#!/bin/sh
# Install mwmidi (Mwave DSP wavetable MIDI player) on a ThinkPad 755 (Debian woody, 2.2.20).
# Needs: gcc, kernel headers in /usr/src/kernel-headers-2.2.20, IBM samples in /opt/mwave/samples.
set -e
cd `dirname $0`
[ `id -u` = 0 ] || { echo "run as root"; exit 1; }
[ -d /opt/mwave/samples ] || echo "warning: /opt/mwave/samples (IBM instrument WAVs) not found"
make -C src
mkdir -p /opt/mwave/syn
for f in mwprobe mwplay mwpeek mwdmat mwsyn mwtrk mwtrk-oss mwtrk-seq mwplayoss mwseqplay mwmidid mwmemflush mwdma.o mwdsp.o mwmidi.o; do rm -f /opt/mwave/syn/$f; cp src/$f /opt/mwave/syn/; done
cp dsp/syni.img dsp/syni.sym dsp/syna.sym dsp/play.img dsp/play.sym /opt/mwave/syn/
install -m 755 mwsynctl /opt/mwave/syn/mwsynctl
install -m 755 mwpcmctl /usr/local/sbin/mwpcmctl
ln -sf /opt/mwave/syn/mwplayoss /usr/local/bin/mwplayoss
ln -sf /opt/mwave/syn/mwseqplay /usr/local/bin/mwseqplay
ln -sf /opt/mwave/syn/mwtrk-oss /usr/local/bin/mwtrk-oss
ln -sf /opt/mwave/syn/mwtrk-seq /usr/local/bin/mwtrk-seq
install -m 755 mwmidi /usr/local/bin/mwmidi
ln -sf /opt/mwave/syn/mwtrk /usr/local/bin/mwtrk
install -m 755 mwave.init /etc/init.d/mwave
[ -x /usr/sbin/update-rc.d ] && update-rc.d mwave defaults 95 >/dev/null
echo "installed: mwmidi, mwtrk (DSP synth), mwtrk-oss (via /dev/dsp), mwtrk-seq (via /dev/sequencer), mwplayoss, mwseqplay; mwpcmctl up first for the last ones"
