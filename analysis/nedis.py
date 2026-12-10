#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
"""nedis.py - disassemble 16-bit NE (Windows/OS2/DOS16M) modules with
export labels and resolved relocations.

  nedis.py FILE                 list segments, exports and imports
  nedis.py FILE SEG             disassemble segment SEG (1-based)
  nedis.py FILE SEG START END   only offsets START..END (hex ok)
  nedis.py FILE --find NAME     which segment:offset an export lives at

Uses objdump (binutils) for the 8086 decoding: no ndisasm needed. Every
instruction that a relocation patches gets a "; -> target" comment, and
far calls/jumps to exported entry points get the export name.
"""
import re, struct, subprocess, sys, tempfile


class NE:
    def __init__(self, fn):
        d = self.d = open(fn, "rb").read()
        ne = self.ne = struct.unpack_from("<I", d, 0x3C)[0]
        if d[ne:ne + 2] != b"NE":
            raise SystemExit("not an NE file")
        h = lambda o: struct.unpack_from("<H", d, ne + o)[0]
        self.nseg = h(0x1C)
        shift = h(0x32) or 9
        segt = ne + h(0x22)
        self.restab = ne + h(0x26)
        self.modref = ne + h(0x28)
        self.impnam = ne + h(0x2A)
        entt, entl = ne + h(0x04), h(0x06)
        self.nrestab = struct.unpack_from("<I", d, ne + 0x2C)[0]
        self.nmod = h(0x1E)
        self.segs = []
        for i in range(self.nseg):
            o, l, f, m = struct.unpack_from("<HHHH", d, segt + 8 * i)
            o <<= shift
            ln = l or (0x10000 if o else 0)
            self.segs.append(dict(n=i + 1, ofs=o, len=ln, flags=f,
                                  minalloc=m or 0x10000,
                                  data=bytearray(d[o:o + ln]) if o else bytearray()))
        # names
        res = self._names(self.restab)
        nonres = self._names(self.nrestab) if self.nrestab else []
        self.modname = res[0][1] if res else ""
        self.desc = nonres[0][1] if nonres else ""
        # entry table: ordinal -> (seg, off)
        self.ents = {}
        p, ordn = entt, 1
        while p < entt + entl:
            cnt, seg = d[p], d[p + 1]
            p += 2
            if cnt == 0:
                break
            for _ in range(cnt):
                if seg == 0:
                    pass
                elif seg == 0xFF:
                    self.ents[ordn] = (d[p + 3], struct.unpack_from("<H", d, p + 4)[0])
                    p += 6
                else:
                    self.ents[ordn] = (seg, struct.unpack_from("<H", d, p + 1)[0])
                    p += 3
                ordn += 1
        self.exports = {}      # (seg, off) -> [names]
        self.ordname = {}      # ordinal -> name
        for o, s in res[1:] + nonres[1:]:
            self.ordname[o] = s
            if o in self.ents:
                self.exports.setdefault(self.ents[o], []).append(s)
        self.mods = []
        for i in range(self.nmod):
            off = struct.unpack_from("<H", d, self.modref + 2 * i)[0]
            self.mods.append(self._pstr(self.impnam + off))

    def _pstr(self, p):
        n = self.d[p]
        return self.d[p + 1:p + 1 + n].decode("latin-1")

    def _names(self, p):
        out = []
        while self.d[p]:
            n = self.d[p]
            s = self.d[p + 1:p + 1 + n].decode("latin-1")
            out.append((struct.unpack_from("<H", self.d, p + 1 + n)[0], s))
            p += 3 + n
        return out

    def target_name(self, seg, off):
        n = self.exports.get((seg, off))
        return "%d:%04x%s" % (seg, off, " " + "/".join(n) if n else "")

    def relocs(self, segn):
        """offset in segment -> (kind, text). Follows non-additive chains."""
        s = self.segs[segn - 1]
        out = {}
        if not (s["flags"] & 0x100) or not s["ofs"]:
            return out
        p = s["ofs"] + s["len"]
        cnt = struct.unpack_from("<H", self.d, p)[0]
        p += 2
        kinds = {0: "lobyte", 2: "seg", 3: "far", 5: "off", 11: "far48", 13: "off32"}
        for i in range(cnt):
            src, flg, off, a, b = struct.unpack_from("<BBHHH", self.d, p + 8 * i)
            typ = flg & 3
            if typ == 0:     # internal
                if a == 0xFF:
                    t = "entry #%d %s" % (b, self.ordname.get(b, ""))
                    if b in self.ents:
                        t += " (%s)" % self.target_name(*self.ents[b])
                else:
                    t = self.target_name(a, b) if src in (3, 5) else "%d" % a
            elif typ == 1:   # import by ordinal
                t = "%s.#%d" % (self.mods[a - 1] if a <= len(self.mods) else "?%d" % a, b)
            elif typ == 2:   # import by name
                t = "%s.%s" % (self.mods[a - 1] if a <= len(self.mods) else "?%d" % a,
                               self._pstr(self.impnam + b))
            else:
                t = "osfixup %d" % b
            text = "%s %s" % (kinds.get(src, "src%d" % src), t)
            if flg & 4:      # additive: single location
                out[off] = text
            else:            # chain through the segment data
                seen = 0
                while off != 0xFFFF and off < len(s["data"]) and seen < 4096:
                    out[off] = text
                    off = struct.unpack_from("<H", s["data"], off)[0]
                    seen += 1
        return out


def disasm(ne, segn, start=0, end=None):
    s = ne.segs[segn - 1]
    if s["flags"] & 1:
        print("; segment %d is DATA" % segn)
    rel = ne.relocs(segn)
    data = bytes(s["data"])
    end = len(data) if end is None else min(end, len(data))
    with tempfile.NamedTemporaryFile(suffix=".bin") as f:
        f.write(data)
        f.flush()
        txt = subprocess.run(
            ["objdump", "-D", "-b", "binary", "-m", "i8086", "-M", "intel",
             "--start-address=%d" % start, "--stop-address=%d" % end, f.name],
            capture_output=True, text=True, check=True).stdout
    labels = {o: n for (sg, o), n in ne.exports.items() if sg == segn}
    for line in txt.splitlines():
        m = re.match(r"\s*([0-9a-f]+):\t((?:[0-9a-f]{2} )+)\s*\t?(.*)", line)
        if not m:
            continue
        a = int(m.group(1), 16)
        nb = len(m.group(2).split())
        if a in labels:
            print("\n%s:" % "/".join(labels[a]))
        notes = [rel[o] for o in range(a, a + nb) if o in rel]
        ins = re.sub(r"\s+", " ", m.group(3)).strip()
        print("%04x  %-18s %-36s%s" % (a, m.group(2).strip()[:18], ins,
                                       ("; -> " + "; ".join(notes)) if notes else ""))


def main():
    a = sys.argv[1:]
    if not a:
        sys.exit(__doc__)
    ne = NE(a[0])
    if len(a) == 1:
        print("%s | %s" % (ne.modname, ne.desc))
        print("imports:", ", ".join(ne.mods))
        for s in ne.segs:
            ex = sorted((o, "/".join(n)) for (sg, o), n in ne.exports.items() if sg == s["n"])
            print("seg%-2d %s len=%05x alloc=%05x flags=%04x exports=%d" % (
                s["n"], "DATA" if s["flags"] & 1 else "CODE", s["len"], s["minalloc"],
                s["flags"], len(ex)))
            for o, n in ex:
                print("    %04x %s" % (o, n))
        return
    if a[1] == "--find":
        for (sg, o), n in ne.exports.items():
            if any(a[2].lower() == x.lower() for x in n):
                print("%d:%04x %s" % (sg, o, "/".join(n)))
        return
    seg = int(a[1])
    st = int(a[2], 0) if len(a) > 2 else 0
    en = int(a[3], 0) if len(a) > 3 else None
    disasm(ne, seg, st, en)


if __name__ == "__main__":
    main()
