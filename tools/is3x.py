#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
"""Extract InstallShield 3 .Z archives (PKWARE DCL implode), self-contained.
blast() is a port of Mark Adler's zlib contrib/blast.c."""
import struct, sys, os

def _construct(lens):
    # canonical huffman: returns (count[], symbol[])
    MAXBITS = 13
    count = [0] * (MAXBITS + 1)
    for l in lens: count[l] += 1
    offs = [0] * (MAXBITS + 1)
    for l in range(1, MAXBITS): offs[l + 1] = offs[l] + count[l]
    sym = [0] * len(lens)
    for s, l in enumerate(lens):
        if l: sym[offs[l]] = s; offs[l] += 1
    return count, sym

def _expand(rep):
    lens = []
    for b in rep:
        n = (b >> 4) + 1; l = b & 15
        lens += [l] * n
    return lens

LITLEN = [11,124,8,7,28,7,188,13,76,4,10,8,12,10,12,10,8,23,8,9,7,6,7,8,7,6,55,8,23,24,12,11,7,9,11,12,6,7,22,5,7,24,6,11,9,6,7,22,7,11,38,7,9,8,25,11,8,11,9,12,8,12,5,38,5,38,5,11,7,5,6,21,6,10,53,8,7,24,10,27,44,253,253,253,252,252,252,13,12,45,12,45,12,61,12,45,44,173]
LENLEN = [2,35,36,53,38,23]
DISTLEN = [2,20,53,230,247,151,248]
BASE = [3,2,4,5,6,7,8,9,10,12,16,24,40,72,136,264]
EXTRA = [0,0,0,0,0,0,0,0,1,2,3,4,5,6,7,8]
LIT = _construct(_expand(LITLEN)); LEN = _construct(_expand(LENLEN)); DIST = _construct(_expand(DISTLEN))

def blast(data):
    pos = 0; bitbuf = 0; bitcnt = 0
    def bits(need):
        nonlocal pos, bitbuf, bitcnt
        v = bitbuf
        while bitcnt < need:
            if pos >= len(data): raise EOFError
            v |= data[pos] << bitcnt; pos += 1; bitcnt += 8
        bitbuf = v >> need; bitcnt -= need
        return v & ((1 << need) - 1)
    def decode(h):
        count, sym = h
        code = first = index = 0
        for l in range(1, 14):
            code |= bits(1) ^ 1          # bits are inverted
            c = count[l]
            if code < first + c: return sym[index + (code - first)]
            index += c; first += c; first <<= 1; code <<= 1
        raise ValueError('bad code')
    lit = bits(8); dictb = bits(8)
    if lit > 1 or not 4 <= dictb <= 6: raise ValueError('bad header')
    out = bytearray()
    while True:
        if bits(1):
            s = decode(LEN); ln = BASE[s] + bits(EXTRA[s])
            if ln == 519: break
            sh = 2 if ln == 2 else dictb
            dist = (decode(DIST) << sh) + bits(sh) + 1
            if dist > len(out): raise ValueError('distance too far')
            for _ in range(ln): out.append(out[-dist])
        else:
            out.append(decode(LIT) if lit else bits(8))
    return bytes(out)

def extract(path, dest):
    d = open(path, 'rb').read()
    if d[:4] != b'\x13\x5d\x65\x8c': raise ValueError(path + ': not an IS3 archive')
    nfiles = struct.unpack_from('<H', d, 12)[0]
    toc = struct.unpack_from('<I', d, 41)[0]; ndirs = struct.unpack_from('<H', d, 49)[0]
    p = toc; dirs = []
    for _ in range(ndirs):
        fc, chunk, nl = struct.unpack_from('<HHH', d, p)
        dirs.append(d[p + 6:p + 6 + nl].decode('latin1').replace('\\', '/')); p += chunk
    out = []
    for _ in range(nfiles):
        di, usz, csz, off = struct.unpack_from('<HIII', d, p + 1)
        chunk = struct.unpack_from('<H', d, p + 0x17)[0]; nl = d[p + 0x1d]
        name = d[p + 0x1e:p + 0x1e + nl].decode('latin1')
        p += chunk
        sub = os.path.join(dest, dirs[di] if di < len(dirs) else '')
        os.makedirs(sub, exist_ok=True)
        try:
            data = blast(d[off:off + csz]); ok = len(data) == usz
        except Exception as e:
            data = b''; ok = False
        open(os.path.join(sub, name), 'wb').write(data)
        out.append((os.path.join(dirs[di] if di < len(dirs) else '', name), usz, ok))
    return out

if __name__ == '__main__':
    dest = sys.argv[1]
    for a in sys.argv[2:]:
        name = os.path.splitext(os.path.basename(a))[0].lower()
        try:
            r = extract(a, os.path.join(dest, name))
            bad = [f for f, s, ok in r if not ok]
            print('%-10s %3d files%s' % (name, len(r), ('  BAD: ' + ' '.join(bad[:5])) if bad else ''))
        except Exception as e:
            print('%-10s ERROR %s' % (name, e))
