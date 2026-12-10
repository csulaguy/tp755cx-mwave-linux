#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
"""Expand Microsoft COMPRESS.EXE (SZDD) files, like EXPAND.EXE.
   szdd.py FILE... : writes each next to itself with the real last letter."""
import sys, os, struct
# when the header doesn't keep the last letter: the usual ones
GUESS = {'SY': 'S', 'DL': 'L', 'EX': 'E', 'DS': 'P', 'IN': 'F', 'HL': 'P', 'CP': 'L', 'DR': 'V',
         'TX': 'T', 'CF': 'G', 'IC': 'D', '38': '6', 'VX': 'D', 'CO': 'M', 'BM': 'P', 'IC': 'D'}
def expand(d):
    if d[:8] != b'SZDD\x88\xf0\x27\x33': raise ValueError('not SZDD')
    size = struct.unpack_from('<I', d, 10)[0]
    win = bytearray(b' ' * 4096); wp = 4096 - 16
    out = bytearray(); i = 14
    while i < len(d) and len(out) < size:
        flags = d[i]; i += 1
        for b in range(8):
            if i >= len(d) or len(out) >= size: break
            if flags & (1 << b):
                c = d[i]; i += 1; out.append(c); win[wp] = c; wp = (wp + 1) & 4095
            else:
                if i + 1 >= len(d): break
                lo, hi = d[i], d[i + 1]; i += 2
                p = lo | ((hi & 0xf0) << 4); n = (hi & 15) + 3
                for _ in range(n):
                    c = win[p]; p = (p + 1) & 4095
                    out.append(c); win[wp] = c; wp = (wp + 1) & 4095
    return bytes(out[:size])
if __name__ == '__main__':
    for f in sys.argv[1:]:
        d = open(f, 'rb').read()
        if d[:4] != b'SZDD': continue
        last = chr(d[9]) if d[9] else GUESS.get(os.path.splitext(f)[1][1:-1].upper(), '')
        name = f[:-1] + last if f.endswith('_') else f + '.x'
        open(name, 'wb').write(expand(d))
        os.remove(f)
