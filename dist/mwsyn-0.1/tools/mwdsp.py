#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
"""mwdsp.py - parse IBM Mwave .DSP modules (RIFF 'MSP ') into Python objects.

  python3 mwdsp.py FILE.DSP [...]      print a summary of each module

Format notes (see docs/HANDOFF.md and docs/DSPINIT.md):
  segment = shdr + nstr/pubs (public symbols) + dstr/xtrn (relocations) + imag
  shdr    : pstring name, u32 flags, u16 ?, u16 align, u16 ?, u32 size (words)
  imag    : u32 offset (words for code, BYTES for data), u32 count, payload
            (count x u32 for code, count x u16 for data)
  pubs    : 8-byte records: u16 name offset in nstr, u16 value, u32 flags
            (0x40000 = absolute equate). Data values are byte addresses.
  dstr    : 6-byte header, then pstring+NUL names; offsets are from dstr start
  xtrn    : 28-byte relocation records
            +6  u16 target segment name (dstr offset; small values = external)
            +8  u16 target symbol name  (dstr offset; 0 = segment + addend)
            +10 u32 location (instruction index for code, byte address for data)
            +14 u8  field   (code: 0-3, which operand form)
            +15 u8  class   (code: 1 = data address, 2 = code address;
                             data: 129 = 16-bit pointer word)
            +18 u32 addend
"""
import struct
import sys


def subchunks(b):
    p, out = 0, []
    while p + 8 <= len(b):
        cid = b[p:p + 4].decode("latin-1")
        n = struct.unpack_from("<I", b, p + 4)[0]
        out.append((cid, b[p + 8:p + 8 + n]))
        p += 8 + n + (n & 1)
    return out


def pstr(b, p):
    n = b[p]
    return b[p + 1:p + 1 + n].decode("latin-1"), p + 1 + n


def name_table(b, start):
    out, p = {}, start
    while p < len(b):
        if b[p] == 0:
            p += 1
            continue
        s, q = pstr(b, p)
        out[p] = s
        p = q
    return out


class Reloc:
    __slots__ = ("segname", "symname", "loc", "field", "cls", "addend", "raw")

    def __repr__(self):
        t = self.symname or self.segname
        return "<R @%04x %s%+d f%d c%d>" % (self.loc, t, self.addend, self.field, self.cls)


class Segment:
    def __init__(self, kind, b):
        self.kind = kind                     # 'code' or 'data'
        sc = subchunks(b)
        self.chunks = sc
        d = {}
        for c, x in sc:
            d.setdefault(c, x)
        h = d["shdr"]
        self.name, p = pstr(h, 0)
        self.flags, self.h1, self.align, self.h3, self.size = struct.unpack_from("<IHHHI", h, p)
        self.width = 4 if kind == "code" else 2
        # image: dict word index -> value
        self.image = {}
        for c, x in sc:
            if c != "imag" or len(x) < 8:
                continue
            o, n = struct.unpack_from("<II", x, 0)
            if kind == "data":
                o //= 2
                vals = struct.unpack_from("<%dH" % n, x, 8)
            else:
                vals = struct.unpack_from("<%dI" % n, x, 8)
            for i, v in enumerate(vals):
                self.image[o + i] = v
        nst = d.get("nstr", b"")
        nm = name_table(nst, 0)
        self.pubs = []                       # (name, value, flags)
        pb = d.get("pubs", b"")
        for i in range(0, len(pb) - 7, 8):
            no, val, fl = struct.unpack_from("<HHI", pb, i)
            self.pubs.append((nm.get(no, "?%x" % no), val, fl))
        ds = d.get("dstr", b"")
        self.dnames = name_table(ds, 6) if ds else {}
        self.relocs = []
        xt = d.get("xtrn", b"")
        for i in range(0, len(xt) - 27, 28):
            r = Reloc()
            r.raw = xt[i:i + 28]
            sg, sy, r.loc, r.field, r.cls = struct.unpack_from("<HHIBB", xt, i + 6)
            r.addend = struct.unpack_from("<i", xt, i + 18)[0]
            r.segname = self.dnames.get(sg, "#%d" % sg)
            r.symname = self.dnames.get(sy) if sy else None
            self.relocs.append(r)
        self.extra = {c: x for c, x in sc if c in ("gpc ", "itcb", "ipc ", "dma ")}

    @property
    def is_equ(self):
        return self.name.startswith("***EQU")

    def __repr__(self):
        return "<%s %s %d words align %d flags %x>" % (self.kind, self.name, self.size,
                                                       self.align, self.flags)


class Task:
    def __init__(self, b):
        sc = subchunks(b)
        self.chunks = sc
        d = dict(sc)
        th = d["thdr"]
        self.name, p = pstr(th, 0)
        self.type = struct.unpack_from("<H", th, p)[0]
        self.fm, q = pstr(th, p + 2)
        self.thdr_rest = th[q:]

        def lab(x):
            if not x:
                return None
            a, p2 = pstr(x, 0)
            b2, _ = pstr(x, p2)
            return (a, b2)                   # (code segment, label)
        self.stnd = lab(d.get("stnd"))
        self.actv = lab(d.get("actv"))
        self.cs = [pstr(x, 0)[0] for c, x in sc if c == "cs  "]
        self.ds = [pstr(x, 0)[0] for c, x in sc if c == "ds  "]
        self.dds = [pstr(x, 0)[0] for c, x in sc if c == "dds "]
        self.hwid = [x for c, x in sc if c == "hwid"]

    def __repr__(self):
        return "<task %s type %d fm %r stnd %s actv %s cs %s dds %s ds %s>" % (
            self.name, self.type, self.fm, self.stnd, self.actv, self.cs, self.dds, self.ds)


class Module:
    def __init__(self, fn):
        d = open(fn, "rb").read()
        assert d[:4] == b"RIFF" and d[8:12] == b"MSP ", fn
        self.file = fn
        self.segs, self.tasks, self.top = [], [], subchunks(d[12:])
        self.mod = None
        self.os = None
        for cid, b in self.top:
            if cid in ("code", "data"):
                self.segs.append(Segment(cid.strip(), b))
            elif cid == "task":
                self.tasks.append(Task(b))
            elif cid == "mod ":
                self.mod = subchunks(b)
            elif cid == "os  ":
                self.os = subchunks(b)
        self.name = None
        if self.mod:
            for c, x in self.mod:
                if c == "mhdr":
                    self.name = pstr(x, 2)[0]

    def seg(self, name):
        for s in self.segs:
            if s.name == name:
                return s
        return None

    def publics(self):
        """name -> (segment, value, flags)"""
        out = {}
        for s in self.segs:
            for n, v, f in s.pubs:
                out[n] = (s, v, f)
        return out


def summary(m):
    print("== %s  module %s" % (m.file.split("/")[-1], m.name))
    if m.os:
        print("   os:", [(c, x.hex(" ")) for c, x in m.os])
    for c, x in (m.mod or []):
        if c != "mhdr":
            print("   mod %s %s" % (c, x.hex(" ")))
    for t in m.tasks:
        print("  ", t)
    for s in m.segs:
        print("   %r  image %d words, %d pubs, %d relocs" % (s, len(s.image), len(s.pubs), len(s.relocs)))


if __name__ == "__main__":
    for f in sys.argv[1:]:
        summary(Module(f))
