#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# Make a minimal Debian woody i386 build tree (gcc 2.95, glibc 2.2.5, kernel-headers-2.2.20, dpkg) from
# archive.debian.org, for dist/mkdeb.sh. Needs curl, dpkg-deb, and an x86 host that runs 32-bit programs.
#   dist/mkwoody.sh [DIR]      (default /root/woody)
set -e
D=${1:-/root/woody}; A=http://archive.debian.org/debian
mkdir -p "$D/debs" "$D/root"
curl -sf $A/dists/woody/main/binary-i386/Packages.gz -o "$D/Packages.gz"
for p in base-files base-passwd bash binutils cpp cpp-2.95 diff fileutils findutils gcc gcc-2.95 grep \
         kernel-headers-2.2.20 libc6 libc6-dev libcap1 libdb3 libncurses5 make mawk sed shellutils textutils \
         dpkg libstdc++2.10-glibc2.2 zlib1g; do
  f=$(zcat "$D/Packages.gz" | awk -v p=$p '$1=="Package:"&&$2==p{x=1} x&&$1=="Filename:"{print $2;exit}')
  [ -n "$f" ] || { echo "mkwoody: $p not in woody"; exit 1; }
  [ -f "$D/debs/${f##*/}" ] || curl -sf "$A/$f" -o "$D/debs/${f##*/}"
  dpkg-deb -x "$D/debs/${f##*/}" "$D/root"
done
ln -sf mawk "$D/root/usr/bin/awk"
chroot "$D/root" /bin/sh -c 'gcc --version' && echo "woody build tree ready: $D/root"
