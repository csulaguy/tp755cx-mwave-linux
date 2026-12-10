#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
"""dsplist.py - list a .DSP module's code as raw 24-bit words, with
relocations shown symbolically and publics as labels. A first step towards a
Mwave disassembler: the opcode byte is bits 16-23.

  dsplist.py FILE.DSP [SEGMENT]
"""
import sys
sys.path.insert(0, __file__.rsplit("/", 2)[0] + "/loader")
from mwdsp import Module


def main():
    m = Module(sys.argv[1])
    want = sys.argv[2] if len(sys.argv) > 2 else None
    dpub = {}
    for s in m.segs:
        if s.kind == "data":
            for n, v, f in s.pubs:
                dpub.setdefault((s.name, v), n)
    for s in m.segs:
        if s.kind != "code" or (want and s.name != want):
            continue
        labs = {}
        for n, v, f in s.pubs:
            labs.setdefault(v, []).append(n)
        rel = {r.loc: r for r in s.relocs}
        print("== %s (%d words)" % (s.name, s.size))
        for a in range(s.size):
            w = s.image.get(a)
            if a in labs:
                print("%s:" % ",".join(labs[a]))
            if w is None:
                continue
            note = ""
            r = rel.get(a)
            if r:
                tgt = r.symname or r.segname
                if not r.symname:
                    nm = dpub.get((r.segname, r.addend))
                    tgt = "%s+%d" % (r.segname, r.addend) + (" <%s>" % nm if nm else "")
                    if r.segname == s.name:
                        tgt += " [%s]" % ",".join(labs.get(r.addend, ["L%04x" % r.addend]))
                elif r.addend:
                    tgt += "+%d" % r.addend
                note = "  ; f%d %s" % (r.field, tgt)
            print("  %04x  %02x %04x%s" % (a, w >> 16, w & 0xFFFF, note))


if __name__ == "__main__":
    main()
