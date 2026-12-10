# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
import struct,sys,subprocess,re
def ne_info(fn):
    d=open(fn,'rb').read(); ne=struct.unpack_from('<I',d,0x3c)[0]
    if d[ne:ne+2]!=b'NE': return None
    h=lambda o,f='<H':struct.unpack_from(f,d,ne+o)[0]
    nseg=h(0x1c); segt=ne+h(0x22); shift=h(0x32); rest=ne+h(0x26); restab=ne+h(0x28); modref=ne+h(0x2a); impn=ne+h(0x2c); nrest=h(0x2c,'<I') if False else struct.unpack_from('<I',d,ne+0x2c)[0]
    entt=ne+h(0x04); entl=h(0x06); nrestab=struct.unpack_from('<I',d,ne+0x2c)[0]; nrlen=h(0x20)
    segs=[]
    for i in range(nseg):
        o,l,f,m=struct.unpack_from('<HHHH',d,segt+8*i); o<<=shift
        segs.append(dict(n=i+1,ofs=o,len=l or (0x10000 if o else 0),flags=f,data=d[o:o+(l or 0x10000)] if o else b''))
    names={}
    def rdnames(p,end=None):
        out=[]
        while True:
            n=d[p]; 
            if n==0: break
            s=d[p+1:p+1+n].decode('latin1'); o=struct.unpack_from('<H',d,p+1+n)[0]; out.append((o,s)); p+=3+n
        return out
    resn=rdnames(restab); nonres=rdnames(nrestab) if nrestab else []
    # entry table
    ents={}; p=entt; ordn=1
    while p<entt+entl:
        cnt=d[p]; seg=d[p+1]; p+=2
        if cnt==0: break
        for i in range(cnt):
            if seg==0: pass
            elif seg==0xff: f=d[p]; s=d[p+3]; o=struct.unpack_from('<H',d,p+4)[0]; ents[ordn]=(s,o); p+=6; ordn+=1; continue
            else: f=d[p]; o=struct.unpack_from('<H',d,p+1)[0]; ents[ordn]=(seg,o); p+=3; ordn+=1; continue
            ordn+=1
    exports={}
    for o,s in resn[1:]+nonres[1:]:
        if o in ents: exports.setdefault(ents[o],[]).append(s)
    return dict(segs=segs,exports=exports,modname=resn[0][1] if resn else '',desc=nonres[0][1] if nonres else '')
if __name__=='__main__':
    fn=sys.argv[1]; info=ne_info(fn)
    print(info['modname'],'|',info['desc'])
    for s in info['segs']:
        code=not(s['flags']&1)
        txt=''
        if code and s['data']:
            open('/tmp/seg.bin','wb').write(s['data'])
            txt=subprocess.run(['ndisasm','-b16','/tmp/seg.bin'],capture_output=True,text=True).stdout
        io=len(re.findall(r'\b(in|out) +(al|ax|dx),',txt)) if txt else 0
        ex=[(o,n) for (sg,o),ns in info['exports'].items() if sg==s['n'] for n in ns]
        print(f" seg{s['n']} {'CODE' if code else 'DATA'} len={s['len']} io_instr={io} exports={len(ex)}")
