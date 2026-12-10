#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
"""dspdump.py - decode IBM Mwave .DSP modules (RIFF 'MSP ' object files)."""
import struct,sys,glob,os
from dspfmt import top,subchunks
def pstr(b,p):
    n=b[p]; return b[p+1:p+1+n].decode('latin1'), p+1+n
def names(nb):
    out={}; p=0
    while p<len(nb):
        if nb[p]==0: p+=1; continue
        s,q=pstr(nb,p); out[p]=s; p=q
    return out
def seg(kind,b):
    sc=dict((c,x) for c,x in subchunks(b))
    h=sc['shdr']; name,p=pstr(h,0)
    a,y,z,w,size=struct.unpack_from('<IHHHI',h,p)
    width=4 if kind=='code' else 2
    width=4 if kind=='code' else 2
    imgs=[]
    for c,x in subchunks(b):
        if c=='imag' and len(x)>=8:
            o,n=struct.unpack_from('<II',x,0)
            if kind=='data': o//=2          # data offsets are byte addresses
            imgs.append((o,n,x[8:]))
    ioff,icnt=(imgs[0][0],imgs[0][1]) if imgs else (0,0)
    im=b'\0'*8+b''.join(x for _,_,x in imgs)
    nm=names(sc.get('nstr',b''))
    pubs=[]; pb=sc.get('pubs',b'')
    for i in range(0,len(pb)-7,8):
        no,val,ex=struct.unpack_from('<HHI',pb,i); pubs.append((nm.get(no,f'?{no:x}'),val,ex))
    return dict(kind=kind,name=name,hdr=(a,y,z,w),size=size,width=width,imag_off=ioff,imag_cnt=icnt,
                imag_len=len(im)-8,images=imgs,pubs=pubs,xtrn=len(sc.get('xtrn',b'')),names=nm,sub=list(sc))
def dump(fn,verbose=True):
    mod={'file':fn,'segs':[],'tasks':[],'problems':[]}
    for cid,b in top(fn):
        if cid in('code','data'):
            s=seg(cid,b); mod['segs'].append(s)
            if s['name'].startswith('***EQU'): continue
            if s['size']==0: continue                     # equates-only segment
            for o,n,x in s['images']:
                if o+n>s['size']: mod['problems'].append(f"{s['name']}: image {o}+{n} > size {s['size']}")
                if n*s['width']!=len(x): mod['problems'].append(f"{s['name']}: image bytes {len(x)} != {n}*{s['width']}")
            lim=s['size']*(2 if cid=='data' else 1)
            for n,v,ex in s['pubs']:
                if v>lim: mod['problems'].append(f"{s['name']}: pub {n}={v} outside {lim}")
        elif cid=='task':
            sc=dict(subchunks(b)); th=sc['thdr']; tn,p=pstr(th,0); typ=struct.unpack_from('<H',th,p)[0]; fm,q=pstr(th,p+2)
            vals=struct.unpack_from('<HHIHH',th,q) if len(th)>=q+12 else ()
            act=sc.get('actv',b''); st=sc.get('stnd',b'')
            mod['tasks'].append(dict(name=tn,type=typ,frame=fm,vals=vals,actv=act,stnd=st))
    if verbose:
        print(f"== {fn.split('/')[-1]}")
        for t in mod['tasks']:
            print(f"  task {t['name']:10} type {t['type']} frame-mgr {t['frame']:8} {t['vals']}")
        for s in mod['segs']:
            print(f"  {s['kind']} {s['name']:12} {s['size']:5} words  hdr{s['hdr']}  pubs {len(s['pubs'])} xtrn-bytes {s['xtrn']}")
            for n,v,ex in s['pubs'][:12]: print(f"      {n:20} = {v:04x}  ({ex:x})")
        for p in mod['problems']: print('  PROBLEM',p)
    return mod
if __name__=='__main__':
    files=sys.argv[1:] or sorted(glob.glob(os.environ.get('MWFILES','.')+'/**/*.DSP',recursive=True))
    if len(sys.argv)>1:
        for f in files: dump(f)
    else:
        nprob=0; nseg=0; npub=0
        for f in files:
            m=dump(f,False); nseg+=len(m['segs']); npub+=sum(len(s['pubs']) for s in m['segs'])
            for p in m['problems']: print(f.split('/')[-1],p); nprob+=1
        print(f'{len(files)} modules, {nseg} segments, {npub} public symbols, {nprob} problems')
