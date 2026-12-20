#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# Build mwsyn_<version>_i386.deb, the installable Debian woody package of the Mwave sound driver
# (programs, kernel modules for 2.2.20, DSP images, IBM's 569 wavetable samples, boot script).
#
#   dist/mkdeb.sh [WOODY_ROOT]
#
# WOODY_ROOT is a Debian woody i386 tree with gcc 2.95 and kernel-headers-2.2.20 (default /root/woody/root,
# made by dist/mkwoody.sh). The programs and modules are compiled in it with chroot, so they match what
# woody itself builds. The .deb is assembled with the host's dpkg-deb (gzip members, which woody's dpkg reads).
# Output: dist/deb/mwsyn_<version>_i386.deb and dist/deb/Packages(.gz) for a local apt source.
set -e
VER=0.1-1
T=$(cd "$(dirname "$0")" && pwd)
P=$T/mwsyn-0.1
W=${1:-/root/woody/root}
SAMPLES=$T/../ibm/mwave-handoff/samples
[ -x "$W/usr/bin/gcc" ] || { echo "mkdeb: no woody tree with gcc at $W (dist/mkwoody.sh makes one)"; exit 1; }
[ "$(ls "$SAMPLES" | grep -ic '\.wav$')" = 569 ] || { echo "mkdeb: need IBM's 569 WAVs in $SAMPLES"; exit 1; }

# 1. compile in the woody chroot
rm -rf "$W/build" && mkdir -p "$W/build" && cp -a "$P/src" "$W/build/"
chroot "$W" /bin/sh -c 'cd /build/src && make' > "$T/deb-build.log" 2>&1 || { tail -20 "$T/deb-build.log"; exit 1; }
B=$W/build/src

# 2. stage the package tree
S=$T/deb-stage; rm -rf "$S"; mkdir -p "$S/DEBIAN"
O=$S/opt/mwave/syn
mkdir -p "$O" "$S/opt/mwave/samples" "$S/usr/bin" "$S/usr/sbin" "$S/etc/init.d" "$S/usr/share/doc/mwsyn"
for f in mwprobe mwplay mwpeek mwdmat mwsyn mwtrk mwtrk-oss mwtrk-seq mwplayoss mwseqplay mwmix mwmidid mwmemflush; do
  install -m 755 "$B/$f" "$O/$f"
done
for f in mwdma.o mwdsp.o mwmidi.o; do install -m 644 "$B/$f" "$O/$f"; done
for f in syni.img syni.sym syna.sym play.img play.sym; do install -m 644 "$P/dsp/$f" "$O/$f"; done
install -m 755 "$P/mwsynctl" "$O/mwsynctl"
install -m 755 "$P/mwpcmctl" "$S/usr/sbin/mwpcmctl"
install -m 755 "$P/mwmidi" "$S/usr/bin/mwmidi"
for f in mwtrk mwtrk-oss mwtrk-seq mwplayoss mwseqplay mwmix; do ln -s /opt/mwave/syn/$f "$S/usr/bin/$f"; done
install -m 755 "$P/mwave.init" "$S/etc/init.d/mwave"
for f in "$SAMPLES"/*.[Ww][Aa][Vv]; do install -m 644 "$f" "$S/opt/mwave/samples/"; done
install -m 644 "$P/README.md" "$S/usr/share/doc/mwsyn/README.md"
install -m 644 "$T/../NOTICE.md" "$S/usr/share/doc/mwsyn/NOTICE.md"
cat > "$S/usr/share/doc/mwsyn/copyright" <<'EOF'
mwsyn: Linux sound for the IBM Mwave DSP in the ThinkPad 755CD/CE/CV/CX.
Source: https://github.com/csulaguy/tp755cx-mwave-linux

The package's own programs, kernel modules and scripts:
  Copyright (C) 2026 csulaguy
  License: GNU General Public License, version 2 only.
  On Debian systems the license is in /usr/share/common-licenses/GPL-2
  (or /usr/share/common-licenses/GPL on older releases).

NOT covered by that license, and not the property of this package's author:
  /opt/mwave/samples/*.WAV   IBM Mwave wavetable instrument samples (from mwmidwin.exe)
  /opt/mwave/syn/*.img, *.sym DSP memory images linked from IBM's Mwave 2.24 DSP modules
  Copyright (C) International Business Machines Corporation.
  The author claims no ownership of them and no right to license them. They are included
  unmodified (the DSP images mechanically linked), as is, without warranty, only so this
  long-abandoned hardware can still be used and preserved. IBM, Mwave and ThinkPad are
  trademarks of IBM (ThinkPad now of Lenovo).

  TAKEDOWN: rights holders who want this material removed, open an issue at
  https://github.com/csulaguy/tp755cx-mwave-linux/issues and it will be taken down.
  Full notice: /usr/share/doc/mwsyn/NOTICE.md
EOF

# 3. control files
SIZE=$(du -sk "$S" | cut -f1)
cat > "$S/DEBIAN/control" <<EOF
Package: mwsyn
Version: $VER
Section: non-free/sound
Priority: optional
Architecture: i386
Depends: libc6 (>= 2.2.4), modutils
Installed-Size: $SIZE
Maintainer: csulaguy <108566271+csulaguy@users.noreply.github.com>
Description: sound for the IBM Mwave DSP (ThinkPad 755CD/CE/CV/CX)
 Drives the Mwave DSP of the ThinkPad 755CD, 755CE, 755CV and 755CX directly,
 without IBM's Mwave manager, on the Debian woody kernel 2.2.20:
  - /dev/dsp and /dev/mixer (OSS PCM playback)
  - /dev/sequencer, /dev/music, /dev/midi00: a MIDI port played by the DSP's
    wavetable synth with IBM's 569 instrument samples
  - mwtrk, a tracker-style MIDI player, and command-line players
 Started at boot by /etc/init.d/mwave (touch /etc/mwave.noboot to stop that).
 .
 Includes IBM's wavetable samples and DSP code, which are IBM's property and
 not covered by this package's license: see /usr/share/doc/mwsyn/copyright.
EOF
echo /etc/init.d/mwave > "$S/DEBIAN/conffiles"
cat > "$S/DEBIAN/preinst" <<'EOF'
#!/bin/sh
set -e
case "`uname -r`" in
  2.2.20*) ;;
  *) echo "mwsyn: warning: the kernel modules are built for Linux 2.2.20 (Debian woody); this kernel is `uname -r`." ;;
esac
exit 0
EOF
cat > "$S/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = configure ]; then
  # files left by the older "sh install.sh" install: the package now provides them
  for f in mwtrk mwtrk-oss mwtrk-seq mwplayoss mwseqplay mwmix; do
    l=/usr/local/bin/$f
    [ -L $l ] && case "`ls -l $l`" in *"/opt/mwave/syn/"*) rm -f $l;; esac
  done
  [ -f /usr/local/bin/mwmidi ] && cmp -s /usr/local/bin/mwmidi /usr/bin/mwmidi && rm -f /usr/local/bin/mwmidi
  [ -f /usr/local/sbin/mwpcmctl ] && cmp -s /usr/local/sbin/mwpcmctl /usr/sbin/mwpcmctl && rm -f /usr/local/sbin/mwpcmctl
  rm -f /var/cache/mwmidid.bank        # sample bank cache: rebuilt from the new samples at the next start
  update-rc.d mwave defaults 95 >/dev/null
  echo "mwsyn: installed. Start it now with: /etc/init.d/mwave start (it also starts at every boot;"
  echo "       touch /etc/mwave.noboot to stop that). The first start converts the samples (about a minute)."
fi
exit 0
EOF
cat > "$S/DEBIAN/prerm" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = remove ] || [ "$1" = upgrade ]; then
  [ -x /etc/init.d/mwave ] && /etc/init.d/mwave stop >/dev/null 2>&1 || true
fi
exit 0
EOF
cat > "$S/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = purge ]; then
  update-rc.d mwave remove >/dev/null || true
  rm -rf /var/cache/mwsyn /var/cache/mwmidid.bank /var/lib/mwave /var/log/mwmidid.log
fi
exit 0
EOF
chmod 755 "$S/DEBIAN/preinst" "$S/DEBIAN/postinst" "$S/DEBIAN/prerm" "$S/DEBIAN/postrm"

# 4. build (gzip members: woody's dpkg 1.9 knows no xz) and the apt index
mkdir -p "$T/deb"
D=$T/deb/mwsyn_${VER}_i386.deb
dpkg-deb --root-owner-group -Zgzip -b "$S" "$D" >/dev/null
python3 -I - "$D" "$S/DEBIAN/control" "$T/deb/Packages" <<'PY'
import hashlib, os, sys
deb, ctl, out = sys.argv[1:]
c = open(ctl).read().rstrip('\n').split('\n')
d = open(deb, 'rb').read()
i = next(k for k, l in enumerate(c) if l.startswith('Description:'))
c[i:i] = ['Filename: ./' + os.path.basename(deb), 'Size: %d' % len(d), 'MD5sum: ' + hashlib.md5(d).hexdigest()]
open(out, 'w').write('\n'.join(c) + '\n\n')
PY
gzip -9 -n -c "$T/deb/Packages" > "$T/deb/Packages.gz"
rm -rf "$S"
ls -l "$D"; sha256sum "$D"
