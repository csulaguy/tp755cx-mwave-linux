# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
import numpy as np, struct, glob, re, sys
def load(f):
    d=open(f,'rb').read(); p=12; inst=None
    while p<len(d)-8:
        c=d[p:p+4]; n=struct.unpack_from('<I',d,p+4)[0]
        if c==b'inst': inst=list(d[p+8:p+15])
        if c==b'data': a=np.frombuffer(d[p+8:p+8+n],'<i2').astype(float)
        p+=8+n+(n&1)
    return inst,a
def f0(a):
    n=len(a); seg=a[n//4: n//4+min(4096,n//2)]
    seg=seg-seg.mean(); N=len(seg)
    r=np.fft.irfft(abs(np.fft.rfft(seg,2*N))**2)[:N]
    lo=int(22050/2000); hi=min(N//2,int(22050/40))
    k=lo+np.argmax(r[lo:hi])
    y0,y1,y2=r[k-1],r[k],r[k+1]; k=k+0.5*(y0-y2)/(y0-2*y1+y2)
    return 22050/k
for f in sorted(glob.glob(sys.argv[1]+'/*.WAV')):
    n=f.split('/')[-1]
    if not re.match(r'(VIOLIN|VIOLA|TRUMP|FLUTE|CLARIN|OBOE|ACCORD|TROMBN|FRHORN|ALSAX|TENSAX|HARMON|SOPRAN|BASSN|TUBA|ENGHRN|NYLON|CONTBS|SOLCL|PNO)',n): continue
    inst,a=load(f)
    if len(a)<1500: continue
    m=69+12*np.log2(f0(a)/440); fine=(inst[1]+128)%256-128
    while m-inst[0]>6: m-=12
    while m-inst[0]<-6: m+=12
    print('%-10s root %3d fine %4d  meas %6.2f  meas-root %+5.2f'%(n[:-4],inst[0],fine,m,m-inst[0]))
