# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
import numpy as np, sys
def ana(fn, rate, label):
    a=np.fromfile(fn,dtype='<i2').astype(float)
    L=a[0::2]; R=a[1::2]
    print(label, 'samples',len(R),'peakL',np.abs(L).max(),'peakR',np.abs(R).max())
    for ch,x in (('R',R),('L',L)):
        if np.abs(x).max()==0: continue
        n=int(rate*0.1); out=[]
        for i in range(0,len(x)-n,int(rate*0.2)):
            seg=x[i:i+n]*np.hanning(n)
            sp=np.abs(np.fft.rfft(seg,16384)); f=np.argmax(sp[5:])+5
            out.append('%.0f'%(f*rate/16384) if seg.std()>50 else '-')
        print(' ',ch,'Hz/0.2s:',' '.join(out))
        d=np.abs(np.diff(x)); print('   max step',d.max(),'95% step',np.percentile(d,95),'mean|x|',np.abs(x).mean())
for fn,rate,l in [(a.split(':')[0],int(a.split(':')[1]),a) for a in sys.argv[1:]]: ana(fn,rate,l)
