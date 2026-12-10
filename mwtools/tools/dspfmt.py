# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
import struct,sys,glob,collections
def subchunks(b):
    p=0; out=[]
    while p+8<=len(b):
        cid=b[p:p+4].decode('latin1'); l=struct.unpack_from('<I',b,p+4)[0]
        out.append((cid,b[p+8:p+8+l])); p+=8+l+(l&1)
    return out
def top(fn):
    d=open(fn,'rb').read(); assert d[:4]==b'RIFF' and d[8:12]==b'MSP ', fn
    return subchunks(d[12:])
if __name__=='__main__':
    files=sorted(glob.glob('/home/claude/mw/files/**/*.DSP',recursive=True))
    voc=collections.Counter(); ex={}
    for f in files:
        for cid,b in top(f):
            if cid in('isp ',): continue
            for s,sb in subchunks(b):
                voc[(cid,s)]+=1; ex.setdefault((cid,s),(f.split('/')[-1],sb[:40].hex(' ')))
    print(len(files),'modules')
    for k,v in sorted(voc.items()): print(k,v,ex[k][0],ex[k][1])
