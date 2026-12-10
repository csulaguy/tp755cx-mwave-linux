# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
import struct,sys
def entries(fn):
    d=open(fn,'rb').read()
    nfiles=struct.unpack_from('<H',d,0x0c)[0]
    dirofs=struct.unpack_from('<I',d,0x29)[0]; ndirs=struct.unpack_from('<H',d,0x2d)[0] if False else None
    fo=struct.unpack_from('<I',d,0x33)[0]
    out=[]; p=fo
    while p<len(d) and len(out)<nfiles:
        vol,idx,osz,csz,ofs,dt,x,elen=struct.unpack_from('<BHIIIIIH',d,p)
        attr=d[p+25:p+29]; nl=d[p+29]; name=d[p+30:p+30+nl].decode('latin1')
        out.append((vol,idx,osz,csz,ofs,name,attr.hex()))
        if elen==0: break
        p+=elen
    return d,out
if __name__=='__main__':
    d,es=entries(sys.argv[1])
    print(len(d),'entries',len(es), 'hdr', d[:0x40].hex(' '))
    for e in es: print(*e)
