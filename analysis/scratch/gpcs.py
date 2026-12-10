# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
import struct, sys, glob
sys.path.insert(0,'/root/mwave/loader')
from mwdsp import Module, subchunks
for f in sys.argv[1:]:
    try: m=Module(f)
    except Exception as e: print(f,'ERR',e); continue
    print('==',f.split('/')[-1], [(t.name,t.fm) for t in m.tasks])
    for c,x in m.top:
        if c!='data': continue
        sc=subchunks(x); d=dict(sc); ns=d.get('nstr',b'')
        nm=d['shdr']; seg=nm[1:1+nm[0]].decode()
        im=[s for s in m.segs if s.name==seg][0].image
        for cc,y in sc:
            if cc=='gpc ':
                f_=struct.unpack_from('<HHIIHHIHHHHIH',y,0)
                i=f_[0]; off=f_[3]
                nme=ns[i+1:i+1+ns[i]].decode()
                print('  %-22s %s.%#x dir%d size%#x 18=%d 1a=%d 14=%d 1c=%#x 1e=%#x 20=%d 22=%d 24=%d proto=%d init=%s'%(nme,seg,off,f_[1],f_[2],f_[4],f_[5],f_[6],f_[7],f_[8],f_[9],f_[10],f_[11],f_[12],[hex(im.get(off//2+k,0)) for k in range(4)]))
