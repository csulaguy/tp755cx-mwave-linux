#!/usr/bin/env python3
"""mwlink.py - place and relocate Mwave .DSP modules, the way IBM's manager
does at dspInit, and write a memory image for mwload (on the 755).

  mwlink.py -o OUT.img [--map OUT.map] MODULE.DSP [MODULE.DSP ...]

The first module is the OS (MWOS2780.DSP). Segments go first-fit from address 0
(the manager starts with one free block per memory), code segments of a
module first, then its data segments, in file order, aligned to the segment's
alignment. Later modules resolve external symbols against the publics of the
modules before them.

Image file format (little endian), read by mwtools/mwload.c:
  "MWIM" u16 version=1 u16 nrec
  per record: u8 kind ('I' or 'D'), u8 0, u16 word address, u16 count,
              then count x u32 (I) or count x u16 (D)
"""
import argparse
import struct
import sys

from mwdsp import Module

# Code relocation class 1 = absolute, 2 = PC-relative (target - own address).
FIELD_MASK = {0: 0xFFFF, 1: 0xFFFE, 2: 0x1FFE, 3: 0x0FFF}
TCB_BYTES = 16                  # task control block, just below each task's DDS
RTN_LABEL = {0: "FMRTN", 1: "AFMRTN", 2: "NRTM1RTN", 3: "NRTM2RTN"}
LIST_HEAD = {2: "NRT1FTCB", 3: "NRT2FTCB"}
ABS = 0x40000


class Placed:
    def __init__(self, mod):
        self.mod = mod
        self.base = {}           # segment name -> word address (code) / byte address (data)


class Linker:
    def __init__(self, isize=32768, dsize_words=32768):
        self.inext = 0
        self.dnext = 0           # bytes
        self.isize, self.dbytes = isize, dsize_words * 2
        self.modules = []
        self.globals = {}        # name -> (kind, address) for later modules
        self.istore = {}         # word -> u32
        self.dstore = {}         # word -> u16
        self.log = []

    def alloc(self, seg, extra=0):
        """extra = bytes reserved just below the (aligned) data segment."""
        al = max(seg.align, 1)
        if seg.kind == "code":
            a = (self.inext + al - 1) // al * al
            self.inext = a + seg.size
            if self.inext > self.isize:
                raise SystemExit("out of I-store placing %s" % seg.name)
            return a
        al *= 2
        a = (self.dnext + extra + al - 1) // al * al
        self.dnext = a + seg.size * 2
        if self.dnext > self.dbytes:
            raise SystemExit("out of D-store placing %s" % seg.name)
        return a

    def add(self, fn):
        m = Module(fn)
        p = Placed(m)
        segs = [s for s in m.segs if s.kind == "code"] + [s for s in m.segs if s.kind == "data"]
        ddsnames = set(d for t in m.tasks for d in t.dds[:1])
        for s in segs:
            if s.is_equ or s.size == 0:
                continue
            p.base[s.name] = self.alloc(s, TCB_BYTES if s.name in ddsnames else 0)
        # local symbol table
        local = {}
        for s in m.segs:
            for n, v, f in s.pubs:
                if f & ABS or s.is_equ:
                    local[n] = ("abs", v)
                elif s.kind == "code":
                    local[n] = ("code", p.base[s.name] + v)
                else:
                    local[n] = ("data", p.base[s.name] + v)
        p.local = local

        def resolve(r, segkinds):
            if r.symname:
                if r.symname in local:
                    return local[r.symname][1]
                if r.symname in self.globals:
                    return self.globals[r.symname][1]
                raise SystemExit("%s: unresolved %s" % (m.file, r.symname))
            if r.segname in p.base:
                return p.base[r.segname] + r.addend
            raise SystemExit("%s: unknown segment %s" % (m.file, r.segname))

        for s in segs:
            if s.is_equ or s.size == 0:
                continue
            img = dict(s.image)
            for r in s.relocs:
                val = resolve(r, None)
                if s.kind == "code":
                    if r.cls == 2:                # PC-relative (jumps 64/66/67, 05-07, 14-17)
                        val -= p.base[s.name] + r.loc
                    w = img.get(r.loc)
                    if w is None:
                        raise SystemExit("%s %s: reloc outside image @%x" % (m.file, s.name, r.loc))
                    mask = FIELD_MASK[r.field]
                    op = w & 0xFFFF
                    if op & mask & ~(0 if r.field else 0):
                        pass
                    new = (op & mask) + val
                    if r.cls == 2:
                        new &= mask
                    elif new & ~mask & 0xFFFF or new > 0xFFFF:
                        self.log.append("WARN %s %s @%04x: value %x overflows field %d" %
                                        (m.name, s.name, r.loc, new, r.field))
                    op = (op & ~mask & 0xFFFF) | (new & mask)
                    img[r.loc] = (w & 0xFF0000) | op
                else:
                    wi = r.loc // 2
                    w = img.get(wi, 0)
                    img[wi] = (w + val) & 0xFFFF
            b = p.base[s.name]
            if s.kind == "code":
                for k, v in img.items():
                    self.istore[b + k] = v
            else:
                for k, v in img.items():
                    self.dstore[b // 2 + k] = v
        for n, kv in local.items():
            self.globals.setdefault(n, kv)
        p.tasks = [self.build_tcb(p, t) for t in m.tasks]
        self.modules.append(p)
        return p

    def label(self, p, seglab):
        """(segment, label) -> I address, label looked up in the module."""
        if not seglab:
            return 0
        seg, lab = seglab
        if lab and lab in p.local:
            return p.local[lab][1]
        return p.base[seg]

    def sym(self, name, cur=None):
        for p in self.modules + [cur]:
            if name in p.local:
                return p.local[name][1]
        raise SystemExit("OS symbol %s not found" % name)

    def build_tcb(self, p, t):
        """Write the 8-word TCB the manager builds in 26:0000:
        +0/+2 cycles+2 (u32), +4 alt entry, +6 standby entry, +8 active entry,
        +A OS return (FMRTN..NRTM2RTN by type), +C list link, +E current entry."""
        rest = t.thdr_rest
        ttype = rest[0]
        cycles = struct.unpack_from("<I", rest, 4)[0] + 2
        dds = p.base[t.dds[0]]
        stnd, actv = self.label(p, t.stnd), self.label(p, t.actv)
        rtn = self.sym(RTN_LABEL[ttype], p)
        words = [cycles & 0xFFFF, cycles >> 16, 0, stnd, actv, rtn, 0, stnd]
        tw = (dds - TCB_BYTES) // 2
        for i, w in enumerate(words):
            self.dstore[tw + i] = w
        head = self.sym(LIST_HEAD[ttype], p) if ttype in LIST_HEAD else None
        return dict(name=t.name, type=ttype, fm=t.fm, dds=dds, tcb=dds - TCB_BYTES,
                    stnd=stnd, actv=actv, head=head, cycles=cycles)

    def write(self, out):
        recs = []
        for kind, store in (("I", self.istore), ("D", self.dstore)):
            addrs = sorted(store)
            i = 0
            while i < len(addrs):
                j = i
                while j + 1 < len(addrs) and addrs[j + 1] == addrs[j] + 1 and j - i < 4095:
                    j += 1
                recs.append((kind, addrs[i], [store[a] for a in addrs[i:j + 1]]))
                i = j + 1
        with open(out, "wb") as f:
            f.write(b"MWIM" + struct.pack("<HH", 1, len(recs)))
            for kind, a, vals in recs:
                f.write(struct.pack("<BBHH", ord(kind), 0, a, len(vals)))
                f.write(struct.pack("<%d%s" % (len(vals), "I" if kind == "I" else "H"), *vals))
        return recs

    def write_map(self, out):
        with open(out, "w") as f:
            for p in self.modules:
                f.write("module %s (%s)\n" % (p.mod.name, p.mod.file.split("/")[-1]))
                for s in p.mod.segs:
                    if s.name in p.base:
                        b = p.base[s.name]
                        if s.kind == "code":
                            f.write("  I %04x-%04x  %s\n" % (b, b + s.size - 1, s.name))
                        else:
                            f.write("  D %04x-%04x  %s  (bytes %04x)\n" % (b // 2, b // 2 + s.size - 1, s.name, b))
                for t in p.tasks:
                    f.write("  task %-9s type %d fm %-6s TCB byte %04x DDS byte %04x stnd I %04x actv I %04x%s\n"
                            % (t["name"], t["type"], t["fm"] or "-", t["tcb"], t["dds"], t["stnd"], t["actv"],
                               "  list head byte %04x" % t["head"] if t["head"] is not None else ""))
                for n, (k, v) in sorted(p.local.items(), key=lambda x: (x[1][0], x[1][1])):
                    if k == "data":
                        f.write("    %-10s D %04x (byte %04x)\n" % (n, v // 2, v))
                    elif k == "code":
                        f.write("    %-10s I %04x\n" % (n, v))
                    else:
                        f.write("    %-10s = %04x\n" % (n, v))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-o", required=True)
    ap.add_argument("--map")
    ap.add_argument("modules", nargs="+")
    a = ap.parse_args()
    L = Linker()
    for fn in a.modules:
        L.add(fn)
    recs = L.write(a.o)
    if a.map:
        L.write_map(a.map)
    for x in L.log:
        print(x)
    print("I-store used 0..%04x, D-store used 0..%04x (words); %d records, %d I words, %d D words"
          % (L.inext, L.dnext // 2, len(recs), len(L.istore), len(L.dstore)))


if __name__ == "__main__":
    main()
