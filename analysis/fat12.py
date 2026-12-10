# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
import struct,sys,os
def extract(img,out):
    d=open(img,'rb').read()
    bps,spc,res,nf,nroot,tot,md,spf=struct.unpack_from('<HBHBHHBH',d,11)
    label=d[0x2b:0x36]
    fat=d[res*bps:(res+spf)*bps]; rootofs=(res+nf*spf)*bps; dataofs=rootofs+nroot*32
    def nxt(c):
        o=c*3//2; v=fat[o]|fat[o+1]<<8; return v>>4 if c&1 else v&0xfff
    def chain(c):
        while 2<=c<0xff8: yield c; c=nxt(c)
    def readc(c,size=None):
        b=b''.join(d[dataofs+(x-2)*spc*bps:dataofs+(x-1)*spc*bps] for x in chain(c))
        return b if size is None else b[:size]
    files=[]
    def walk(raw,path):
        for i in range(0,len(raw),32):
            e=raw[i:i+32]
            if e[0]==0: break
            if e[0]==0xe5 or e[11]==0x0f: continue
            n=e[:8].decode('latin1').rstrip(); x=e[8:11].decode('latin1').rstrip(); attr=e[11]
            if attr&8: print('  label:',n+x); continue
            name=n+('.'+x if x else '')
            if name in('.','..'): continue
            cl=struct.unpack_from('<H',e,26)[0]; sz=struct.unpack_from('<I',e,28)[0]
            dt=struct.unpack_from('<H',e,24)[0]; date=f'{1980+(dt>>9)}-{(dt>>5)&15:02}-{dt&31:02}'
            p=os.path.join(path,name)
            if attr&0x10: os.makedirs(os.path.join(out,p),exist_ok=True); walk(readc(cl),p)
            else:
                os.makedirs(os.path.join(out,path),exist_ok=True)
                open(os.path.join(out,p),'wb').write(readc(cl,sz)); files.append((p,sz,date))
    walk(d[rootofs:dataofs],'')
    return files
if __name__=='__main__':
    for p,sz,dt in extract(sys.argv[1],sys.argv[2]): print(f'{sz:>9} {dt} {p}')
