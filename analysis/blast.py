# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# PKWARE DCL implode decompressor (port of zlib contrib/blast.c by Mark Adler)
MAXBITS=13
class _H:
    def __init__(s,rep):
        length=[]
        for b in rep:
            n=(b>>4)+1; l=b&15; length+= [l]*n
        s.count=[0]*(MAXBITS+1)
        for l in length: s.count[l]+=1
        offs=[0]*(MAXBITS+1)
        for i in range(1,MAXBITS): offs[i+1]=offs[i]+s.count[i]
        s.symbol=[0]*len(length)
        for sym,l in enumerate(length):
            if l: s.symbol[offs[l]]=sym; offs[l]+=1
LITLEN=[11,124,8,7,28,7,188,13,76,4,10,8,12,10,12,10,8,23,8,9,7,6,7,8,7,6,55,8,23,24,12,11,7,9,11,12,6,7,22,5,7,24,6,11,9,6,7,22,7,11,38,7,9,8,25,11,8,11,9,12,8,12,5,38,5,38,5,11,7,5,6,21,6,10,53,8,7,24,10,27,44,253,253,253,252,252,252,13,12,45,12,45,12,61,12,45,44,173]
LENLEN=[2,35,36,53,38,23]
DISTLEN=[2,20,53,230,247,151,248]
BASE=[3,2,4,5,6,7,8,9,10,12,16,24,40,72,136,264]
EXTRA=[0,0,0,0,0,0,0,0,1,2,3,4,5,6,7,8]
_lit=_len=_dist=None
def blast(data):
    global _lit,_len,_dist
    if _lit is None: _lit,_len,_dist=_H(LITLEN),_H(LENLEN),_H(DISTLEN)
    pos=0; bitbuf=0; bitcnt=0; out=bytearray()
    def bits(need):
        nonlocal pos,bitbuf,bitcnt
        while bitcnt<need:
            bitbuf|=data[pos]<<bitcnt; pos+=1; bitcnt+=8
        v=bitbuf&((1<<need)-1); bitbuf>>=need; bitcnt-=need; return v
    def decode(h):
        code=first=index=0
        for l in range(1,MAXBITS+1):
            code|=bits(1)^1  # bits are inverted
            c=h.count[l]
            if code<first+c: return h.symbol[index+(code-first)]
            index+=c; first+=c; first<<=1; code<<=1
        raise ValueError('bad code')
    lit=bits(8); dictb=bits(8)
    if lit>1 or not 4<=dictb<=6: raise ValueError('bad header')
    while True:
        if bits(1):
            sym=decode(_len); ln=BASE[sym]+bits(EXTRA[sym])
            if ln==519: break
            sym=2 if ln==2 else dictb
            dist=(decode(_dist)<<sym)+bits(sym)+1
            if dist>len(out): raise ValueError('dist too far')
            for _ in range(ln): out.append(out[-dist])
        else:
            out.append(decode(_lit) if lit else bits(8))
    return bytes(out)
