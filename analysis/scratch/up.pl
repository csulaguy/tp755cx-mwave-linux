#!/usr/bin/perl
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# up.pl FILE... : POST files to the analysis box
use IO::Socket::INET;
for my $f (@ARGV) {
  open(F, "<$f") or die "$f: $!"; binmode F; local $/; my $d = <F>; close F;
  my $s = IO::Socket::INET->new(PeerAddr => ($ENV{UPHOST} || 'devbox'), PeerPort => 8766, Proto => 'tcp') or die "connect: $!";
  my $n = $f; $n =~ s{.*/}{};
  print $s "POST /$n HTTP/1.0\r\nContent-Length: " . length($d) . "\r\n\r\n" . $d;
  my $r = <$s>; print "$f: $r"; close $s;
}
