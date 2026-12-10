/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 csulaguy */
/* Minimal 8086/186 real-mode emulator + DOS shim.
   Runs a DOS .EXE and captures INT 21h AX=440Dh write-track calls into a raw disk image.
   usage: x86dos prog.exe out.img [keys] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
static u8 *M;
static u16 R[8]; /* AX CX DX BX SP BP SI DI */
static u16 S[4]; /* ES CS SS DS */
static u16 IP;
static int CF,PF,AF,ZF,SF,TF,IF_,DF,OF;
enum{AX,CX,DX,BX,SP,BP,SI,DI}; enum{ES,CS,SS,DS};
static long long icount=0;
static int verbose=0;

#define LIN(s,o) ((((u32)(s)<<4)+(u16)(o))&0xFFFFF)
static inline u8 rb(u16 s,u16 o){return M[LIN(s,o)];}
static inline u16 rw(u16 s,u16 o){return rb(s,o)|(rb(s,(u16)(o+1))<<8);}
static inline void wb(u16 s,u16 o,u8 v){M[LIN(s,o)]=v;}
static inline void ww(u16 s,u16 o,u16 v){wb(s,o,v&255);wb(s,(u16)(o+1),v>>8);}
static inline u8 getr8(int r){return r<4?R[r]&255:R[r-4]>>8;}
static inline void setr8(int r,u8 v){if(r<4)R[r]=(R[r]&0xff00)|v;else R[r-4]=(R[r-4]&0xff)|(v<<8);}
static inline u8 fetchb(void){return rb(S[CS],IP++);}
static inline u16 fetchw(void){u16 v=rw(S[CS],IP);IP+=2;return v;}
static void push(u16 v){R[SP]-=2;ww(S[SS],R[SP],v);}
static u16 pop(void){u16 v=rw(S[SS],R[SP]);R[SP]+=2;return v;}
static u16 getflags(void){return 0xF002|CF|(PF<<2)|(AF<<4)|(ZF<<6)|(SF<<7)|(TF<<8)|(IF_<<9)|(DF<<10)|(OF<<11);}
static void setflags(u16 f){CF=f&1;PF=(f>>2)&1;AF=(f>>4)&1;ZF=(f>>6)&1;SF=(f>>7)&1;TF=(f>>8)&1;IF_=(f>>9)&1;DF=(f>>10)&1;OF=(f>>11)&1;}
static int parity(u8 v){v^=v>>4;v^=v>>2;v^=v>>1;return !(v&1);}
static void szp(u32 r,int w){if(w){r&=0xffff;ZF=r==0;SF=r>>15;}else{r&=0xff;ZF=r==0;SF=r>>7;}PF=parity(r&255);}

/* modrm */
static int seg_ovr=-1; static int mod_,reg_,rm_; static u16 ea_seg,ea_off;
static void decode_modrm(void){
  u8 m=fetchb(); mod_=m>>6; reg_=(m>>3)&7; rm_=m&7;
  if(mod_==3) return;
  u16 off=0; int defss=0;
  switch(rm_){case 0:off=R[BX]+R[SI];break;case 1:off=R[BX]+R[DI];break;case 2:off=R[BP]+R[SI];defss=1;break;case 3:off=R[BP]+R[DI];defss=1;break;
   case 4:off=R[SI];break;case 5:off=R[DI];break;case 6:if(mod_==0){off=fetchw();}else{off=R[BP];defss=1;}break;case 7:off=R[BX];break;}
  if(mod_==1) off+=(int8_t)fetchb(); else if(mod_==2) off+=fetchw();
  ea_off=off; ea_seg=seg_ovr>=0?S[seg_ovr]:(defss?S[SS]:S[DS]);
}
static u8 getrm8(void){return mod_==3?getr8(rm_):rb(ea_seg,ea_off);}
static u16 getrm16(void){return mod_==3?R[rm_]:rw(ea_seg,ea_off);}
static void setrm8(u8 v){if(mod_==3)setr8(rm_,v);else wb(ea_seg,ea_off,v);}
static void setrm16(u16 v){if(mod_==3)R[rm_]=v;else ww(ea_seg,ea_off,v);}

static u32 alu(int op,u32 a,u32 b,int w){
  u32 mask=w?0xffff:0xff, sign=w?0x8000:0x80, r=0; int c;
  switch(op){
  case 0: r=a+b; CF=r>mask; OF=((a^r)&(b^r)&sign)!=0; AF=((a^b^r)&16)!=0; break;
  case 2: c=CF; r=a+b+c; CF=r>mask; OF=((a^r)&(b^r)&sign)!=0; AF=((a^b^r)&16)!=0; break;
  case 5: case 7: r=a-b; CF=b>a; OF=((a^b)&(a^r)&sign)!=0; AF=((a^b^r)&16)!=0; break;
  case 3: c=CF; r=a-b-c; CF=(b+c)>a; OF=((a^b)&(a^r)&sign)!=0; AF=((a^b^r)&16)!=0; break;
  case 1: r=a|b; CF=OF=0; break; case 4: r=a&b; CF=OF=0; break; case 6: r=a^b; CF=OF=0; break;
  }
  r&=mask; szp(r,w); return r;
}
static u32 shiftop(int op,u32 v,int cnt,int w){
  u32 mask=w?0xffff:0xff; int bits=w?16:8; u32 sign=w?0x8000:0x80;
  cnt&=31; if(!cnt) return v;
  for(int i=0;i<cnt;i++){
    int c;
    switch(op){
    case 0: c=(v&sign)!=0; v=((v<<1)|c)&mask; CF=c; OF=CF^((v&sign)!=0); break;
    case 1: c=v&1; v=(v>>1)|(c?sign:0); CF=c; OF=((v^(v<<1))&sign)!=0; break;
    case 2: c=(v&sign)!=0; v=((v<<1)|CF)&mask; CF=c; OF=CF^((v&sign)!=0); break;
    case 3: c=v&1; v=(v>>1)|(CF?sign:0); CF=c; OF=((v^(v<<1))&sign)!=0; break;
    case 4: case 6: CF=(v&sign)!=0; v=(v<<1)&mask; OF=CF^((v&sign)!=0); szp(v,w); break;
    case 5: CF=v&1; OF=(v&sign)!=0; v>>=1; szp(v,w); break;
    case 7: CF=v&1; v=(v>>1)|(v&sign); OF=0; szp(v,w); break;
    }
  }
  (void)bits; return v;
}

/* ---------------- DOS layer ---------------- */
static u8 scr[25][80]; static int crow,ccol;
static void dumpscr(void){for(int y=0;y<25;y++){char ln[81];for(int x=0;x<80;x++){u8 c=scr[y][x];ln[x]=(c>=32&&c<127)?c:' ';}ln[80]=0;int e=79;while(e>=0&&ln[e]==' ')ln[e--]=0;if(ln[0])fprintf(stderr,"|%2d %s\n",y,ln);}fprintf(stderr,"|----\n");}

static FILE *progf; static const char *progpath;
static u8 *img; static int img_spt=18,img_heads=2,img_cyls=80; static int maxsec_written=-1;
static const char *keys=""; static int keypos=0;
static u16 heap_next, heap_top=0xA000;
static u16 psp_seg;
static FILE *handles[20];

static void str_from(u16 s,u16 o,char*buf,int n){int i;for(i=0;i<n-1;i++){buf[i]=rb(s,o+i);if(!buf[i])break;}buf[n-1]=0;}

static void dos_int21(void){
  u8 ah=R[AX]>>8, al=R[AX]&255; char name[128];
  if(verbose) fprintf(stderr,"[int21 ah=%02x al=%02x bx=%04x cx=%04x dx=%04x]\n",ah,al,R[BX],R[CX],R[DX]);
  CF=0;
  switch(ah){
  case 0x02: putchar(R[DX]&255); break;
  case 0x06: if((R[DX]&255)==0xff){ZF=1;setr8(0,0);} else putchar(R[DX]&255); break;
  case 0x07: case 0x08: case 0x01: { u8 c=keys[keypos]?keys[keypos++]:'\r'; dumpscr(); fprintf(stderr,"[key %c]\n",c=='\r'?'@':c); setr8(0,c);} break;
  case 0x09: { u16 o=R[DX]; u8 c; while((c=rb(S[DS],o++))!='$') putchar(c);} break;
  case 0x0b: setr8(0,0); break;
  case 0x0c: { R[AX]=(R[AX]&0x00ff)|(al<<8); dos_int21(); return; }
  case 0x0d: break;
  case 0x0e: setr8(0,26); break;
  case 0x19: setr8(0,2); break; /* C: current */
  case 0x1a: break;
  case 0x25: ww(0,al*4,R[DX]); ww(0,al*4+2,S[DS]); break;
  case 0x35: R[BX]=rw(0,al*4); S[ES]=rw(0,al*4+2); break;
  case 0x2a: R[CX]=1997; R[DX]=0x0601; setr8(0,0); break;
  case 0x2c: R[CX]=0x0c00; R[DX]=0; break;
  case 0x30: R[AX]=0x0005; R[BX]=0; R[CX]=0; break;
  case 0x33: setr8(2,0); break;
  case 0x36: R[AX]=1; R[BX]=1000; R[CX]=512; R[DX]=2847; break;
  case 0x3d: { str_from(S[DS],R[DX],name,128); fprintf(stderr,"[open %s]\n",name);
      FILE*f=NULL; size_t L=strlen(name);
      if(L>4 && !strcasecmp(name+L-4,".EXE")) f=fopen(progpath,"rb");
      if(!f){CF=1;R[AX]=2;break;}
      int h; for(h=5;h<20&&handles[h];h++); handles[h]=f; R[AX]=h; } break;
  case 0x3e: if(R[BX]<20&&handles[R[BX]]&&R[BX]>=5){fclose(handles[R[BX]]);handles[R[BX]]=0;} break;
  case 0x3f: { int h=R[BX]; if(h<5||!handles[h]){ if(h==0){R[AX]=0;break;} CF=1;R[AX]=6;break;}
      u32 n=R[CX]; u8 buf[65536]; size_t got=fread(buf,1,n,handles[h]);
      for(u32 i=0;i<got;i++) wb(S[DS],R[DX]+i,buf[i]); R[AX]=got; } break;
  case 0x40: { int h=R[BX]; if(h==1||h==2){ for(u32 i=0;i<R[CX];i++) putchar(rb(S[DS],R[DX]+i)); R[AX]=R[CX]; }
      else { fprintf(stderr,"[write to handle %d len %d]\n",h,R[CX]); R[AX]=R[CX]; } } break;
  case 0x42: { int h=R[BX]; if(h<5||!handles[h]){CF=1;R[AX]=6;break;}
      long off=(long)(((u32)R[CX]<<16)|R[DX]); if(al==1) off=(int32_t)off; fseek(handles[h],off,al);
      long p=ftell(handles[h]); R[AX]=p&0xffff; R[DX]=p>>16; } break;
  case 0x44:
    if(al==0x0d){ u8 cl=R[CX]&255; u16 s=S[DS],o=R[DX];
      if(verbose||cl!=0x41) fprintf(stderr,"[ioctl 440D drive=%d cl=%02x]\n",R[BX]&255,cl);
      if(cl==0x60){ /* get device params: report 1.44M */
        wb(s,o+1,7); ww(s,o+2,1); ww(s,o+4,80); wb(s,o+6,0);
        u8 bpb[]={0x00,0x02,1,1,0,2,0xe0,0,0x40,0x0b,0xf0,9,0,18,0,2,0};
        for(int i=0;i<(int)sizeof bpb;i++) wb(s,o+7+i,bpb[i]);
      } else if(cl==0x40){ u16 spt=rw(s,o+7+13), hd=rw(s,o+7+15), cyl=rw(s,o+4);
        if(spt&&spt<64) img_spt=spt; if(hd&&hd<3) img_heads=hd; if(cyl&&cyl<100) img_cyls=cyl;
        fprintf(stderr,"[set params spt=%d heads=%d cyls=%d type=%d]\n",img_spt,img_heads,img_cyls,rb(s,o+1));
      } else if(cl==0x41){ u16 head=rw(s,o+1),cyl=rw(s,o+3),fs=rw(s,o+5),n=rw(s,o+7),bo=rw(s,o+9),bs=rw(s,o+11);
        for(int i=0;i<n;i++){ int lba=(cyl*img_heads+head)*img_spt+fs+i; if(lba<0||lba>=6000) continue;
          for(int j=0;j<512;j++) img[lba*512+j]=rb(bs,bo+i*512+j); if(lba>maxsec_written) maxsec_written=lba; }
        if(verbose) fprintf(stderr,"[write c%d h%d s%d n%d]\n",cyl,head,fs,n);
      } else if(cl==0x61){ u16 head=rw(s,o+1),cyl=rw(s,o+3),fs=rw(s,o+5),n=rw(s,o+7),bo=rw(s,o+9),bs=rw(s,o+11);
        for(int i=0;i<n;i++){ int lba=(cyl*img_heads+head)*img_spt+fs+i; if(lba<0||lba>=6000) continue;
          for(int j=0;j<512;j++) wb(bs,bo+i*512+j,img[lba*512+j]); }
      }
      break; }
    if(al==0x08){R[AX]=0;break;} if(al==0x09){R[DX]=0;break;}
    if(al==0x00){R[DX]=0x80;break;}
    fprintf(stderr,"[ioctl 44%02x unhandled]\n",al); break;
  case 0x48: { u16 need=R[BX]; if(heap_next+need>heap_top){CF=1;R[AX]=8;R[BX]=heap_top-heap_next;break;} R[AX]=heap_next; heap_next+=need; } break;
  case 0x49: break;
  case 0x4a: break;
  case 0x4c: dumpscr(); fprintf(stderr,"[exit %d after %lld instr]\n",al,icount);
     { FILE*o=fopen(getenv("OUTIMG"),"wb"); int total=img_cyls*img_heads*img_spt; if(maxsec_written+1>total) total=maxsec_written+1;
       fwrite(img,512,total,o); fclose(o); fprintf(stderr,"[image %d sectors, %dx%dx%d, last written %d]\n",total,img_cyls,img_heads,img_spt,maxsec_written);} exit(0);
  case 0x51: case 0x62: R[BX]=psp_seg; break;
  case 0x29: setr8(0,0); break;
  default: fprintf(stderr,"[int21 ah=%02x unhandled]\n",ah); break;
  }
}

static void do_int(u8 n){
  /* if program hooked the vector, use it (except DOS/BIOS ones we emulate) */
  if(n==0x21){dos_int21();return;}
  if(n==0x10){ u8 ah=R[AX]>>8;
    if(ah==0x02){crow=R[DX]>>8;ccol=R[DX]&255;return;}
    if(ah==0x03){R[DX]=(crow<<8)|ccol;R[CX]=0x0607;return;}
    if(ah==0x09||ah==0x0a){for(int i=0;i<R[CX]&&ccol+i<80;i++) if(crow<25) scr[crow][ccol+i]=R[AX]&255;return;}
    if(ah==0x06||ah==0x07){ if((R[AX]&255)==0){int r0=R[CX]>>8,c0=R[CX]&255,r1=R[DX]>>8,c1=R[DX]&255; for(int r=r0;r<=r1&&r<25;r++)for(int c=c0;c<=c1&&c<80;c++)scr[r][c]=' ';} return;}
    if(ah==0x0e){u8 c=R[AX]&255; if(c=='\r')ccol=0; else if(c=='\n')crow++; else if(crow<25&&ccol<80) scr[crow][ccol++]=c; return;}
 if(verbose) fprintf(stderr,"[int10 ax=%04x bx=%04x cx=%04x dx=%04x]\n",R[AX],R[BX],R[CX],R[DX]); if((R[AX]>>8)==0x0e) putchar(R[AX]&255); if((R[AX]>>8)==0x0f){R[AX]=0x5003;R[BX]=0;} if((R[AX]>>8)==0x03){R[DX]=0;R[CX]=0x0607;} return;}
  if(n==0x16){ u8 c=keys[keypos]?keys[keypos++]:'\r'; R[AX]=c; ZF=0; return;}
  if(n==0x11){R[AX]=0x4061;return;} if(n==0x12){R[AX]=640;return;}
  if(n==0x1a){R[CX]=0;R[DX]=(u16)(icount>>16);return;}
  if(n==0x13){ fprintf(stderr,"[int13 ah=%02x]\n",R[AX]>>8); CF=0; R[AX]&=0xff; return;}
  u16 off=rw(0,n*4),seg=rw(0,n*4+2);
  if(seg==0&&off==0){ fprintf(stderr,"[int %02x ignored ax=%04x]\n",n,R[AX]); return;}
  push(getflags()); push(S[CS]); push(IP); IF_=0; TF=0; S[CS]=seg; IP=off;
}

static void step(void){
  seg_ovr=-1; int rep=0; u8 op;
  u16 start_ip=IP;
  for(;;){ op=fetchb();
    if(op==0x26){seg_ovr=ES;continue;} if(op==0x2e){seg_ovr=CS;continue;} if(op==0x36){seg_ovr=SS;continue;} if(op==0x3e){seg_ovr=DS;continue;}
    if(op==0xf2){rep=2;continue;} if(op==0xf3){rep=3;continue;} if(op==0xf0){continue;}
    break; }
  icount++;
  if(op<0x40 && (op&7)<6){ int a=op>>3, w=op&1, d=(op>>1)&1;
    if((op&7)<4){ decode_modrm();
      if(w){ u16 x=getrm16(), y=R[reg_]; if(d){u16 t=x;x=y;y=t;} u16 r=alu(a,x,y,1); if(a!=7){ if(d) R[reg_]=r; else setrm16(r);} }
      else { u8 x=getrm8(), y=getr8(reg_); if(d){u8 t=x;x=y;y=t;} u8 r=alu(a,x,y,0); if(a!=7){ if(d) setr8(reg_,r); else setrm8(r);} }
    } else { if(w){u16 r=alu(a,R[AX],fetchw(),1); if(a!=7)R[AX]=r;} else {u8 r=alu(a,R[AX]&255,fetchb(),0); if(a!=7) setr8(0,r);} }
    return; }
  switch(op){
  case 0x06: push(S[ES]);break; case 0x07: S[ES]=pop();break; case 0x0e: push(S[CS]);break;
  case 0x16: push(S[SS]);break; case 0x17: S[SS]=pop();break; case 0x1e: push(S[DS]);break; case 0x1f: S[DS]=pop();break;
  case 0x27: case 0x2f: case 0x37: case 0x3f: { /* daa das aaa aas - approximate */
      u8 al=R[AX]&255;
      if(op==0x27){ if((al&15)>9||AF){al+=6;AF=1;} if(al>0x9f||CF){al+=0x60;CF=1;} setr8(0,al); szp(al,0);}
      else if(op==0x2f){ if((al&15)>9||AF){al-=6;AF=1;} if(al>0x9f||CF){al-=0x60;CF=1;} setr8(0,al); szp(al,0);}
      else if(op==0x37){ if((al&15)>9||AF){R[AX]+=0x106;AF=CF=1;}else AF=CF=0; setr8(0,R[AX]&15);}
      else { if((al&15)>9||AF){R[AX]-=6; setr8(4,(R[AX]>>8)-1);AF=CF=1;}else AF=CF=0; setr8(0,R[AX]&15);}
    } break;
  case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47: { int c=CF; R[op&7]=alu(0,R[op&7],1,1); CF=c; } break;
  case 0x48: case 0x49: case 0x4a: case 0x4b: case 0x4c: case 0x4d: case 0x4e: case 0x4f: { int c=CF; R[op&7]=alu(5,R[op&7],1,1); CF=c; } break;
  case 0x50: case 0x51: case 0x52: case 0x53: case 0x55: case 0x56: case 0x57: push(R[op&7]); break;
  case 0x54: { u16 v=R[SP]; push(v);} break;
  case 0x58: case 0x59: case 0x5a: case 0x5b: case 0x5c: case 0x5d: case 0x5e: case 0x5f: R[op&7]=pop(); break;
  case 0x60: { u16 sp=R[SP]; push(R[AX]);push(R[CX]);push(R[DX]);push(R[BX]);push(sp);push(R[BP]);push(R[SI]);push(R[DI]);} break;
  case 0x61: R[DI]=pop();R[SI]=pop();R[BP]=pop();pop();R[BX]=pop();R[DX]=pop();R[CX]=pop();R[AX]=pop(); break;
  case 0x68: push(fetchw()); break;
  case 0x6a: push((u16)(int8_t)fetchb()); break;
  case 0x69: case 0x6b: { decode_modrm(); int32_t a=(int16_t)getrm16(); int32_t b= op==0x69?(int16_t)fetchw():(int8_t)fetchb(); int32_t r=a*b; R[reg_]=r; CF=OF=(r!=(int16_t)r);} break;
  case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
  case 0x78: case 0x79: case 0x7a: case 0x7b: case 0x7c: case 0x7d: case 0x7e: case 0x7f: {
      int8_t d=fetchb(); int c;
      switch(op&0xe){case 0:c=OF;break;case 2:c=CF;break;case 4:c=ZF;break;case 6:c=CF||ZF;break;case 8:c=SF;break;case 10:c=PF;break;case 12:c=SF!=OF;break;default:c=ZF||(SF!=OF);}
      if(op&1) c=!c; if(c) IP+=d; } break;
  case 0x80: case 0x81: case 0x82: case 0x83: { decode_modrm(); int w=op&1;
      if(w){ u16 x=getrm16(); u16 y= op==0x83?(u16)(int8_t)fetchb():fetchw(); u16 r=alu(reg_,x,y,1); if(reg_!=7) setrm16(r);}
      else { u8 x=getrm8(); u8 y=fetchb(); u8 r=alu(reg_,x,y,0); if(reg_!=7) setrm8(r);} } break;
  case 0x84: decode_modrm(); alu(4,getrm8(),getr8(reg_),0); break;
  case 0x85: decode_modrm(); alu(4,getrm16(),R[reg_],1); break;
  case 0x86: { decode_modrm(); u8 t=getrm8(); setrm8(getr8(reg_)); setr8(reg_,t);} break;
  case 0x87: { decode_modrm(); u16 t=getrm16(); setrm16(R[reg_]); R[reg_]=t;} break;
  case 0x88: decode_modrm(); setrm8(getr8(reg_)); break;
  case 0x89: decode_modrm(); setrm16(R[reg_]); break;
  case 0x8a: decode_modrm(); setr8(reg_,getrm8()); break;
  case 0x8b: decode_modrm(); R[reg_]=getrm16(); break;
  case 0x8c: decode_modrm(); setrm16(S[reg_&3]); break;
  case 0x8d: decode_modrm(); R[reg_]=ea_off; break;
  case 0x8e: decode_modrm(); S[reg_&3]=getrm16(); break;
  case 0x8f: decode_modrm(); setrm16(pop()); break;
  case 0x90: break;
  case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: { u16 t=R[AX]; R[AX]=R[op&7]; R[op&7]=t;} break;
  case 0x98: R[AX]=(u16)(int8_t)(R[AX]&255); break;
  case 0x99: R[DX]=(R[AX]&0x8000)?0xffff:0; break;
  case 0x9a: { u16 o=fetchw(), s=fetchw(); push(S[CS]); push(IP); S[CS]=s; IP=o;} break;
  case 0x9b: break;
  case 0x9c: push(getflags()); break; case 0x9d: setflags(pop()); break;
  case 0x9e: { u8 f=R[AX]>>8; CF=f&1;PF=(f>>2)&1;AF=(f>>4)&1;ZF=(f>>6)&1;SF=(f>>7)&1;} break;
  case 0x9f: setr8(4,getflags()&255); break;
  case 0xa0: { u16 o=fetchw(); setr8(0,rb(seg_ovr>=0?S[seg_ovr]:S[DS],o)); } break;
  case 0xa1: { u16 o=fetchw(); R[AX]=rw(seg_ovr>=0?S[seg_ovr]:S[DS],o); } break;
  case 0xa2: { u16 o=fetchw(); wb(seg_ovr>=0?S[seg_ovr]:S[DS],o,R[AX]&255); } break;
  case 0xa3: { u16 o=fetchw(); ww(seg_ovr>=0?S[seg_ovr]:S[DS],o,R[AX]); } break;
  case 0xa4: case 0xa5: case 0xa6: case 0xa7: case 0xaa: case 0xab: case 0xac: case 0xad: case 0xae: case 0xaf: {
      int w=op&1, sz=w?2:1, dd=DF?-sz:sz; u16 ss=seg_ovr>=0?S[seg_ovr]:S[DS];
      int cmp=(op&0xf6)==0xa6 || (op&0xfe)==0xae;
      if(rep && R[CX]==0) break;
      for(;;){
        switch(op){
        case 0xa4: wb(S[ES],R[DI],rb(ss,R[SI])); R[SI]+=dd; R[DI]+=dd; break;
        case 0xa5: ww(S[ES],R[DI],rw(ss,R[SI])); R[SI]+=dd; R[DI]+=dd; break;
        case 0xa6: alu(7,rb(ss,R[SI]),rb(S[ES],R[DI]),0); R[SI]+=dd; R[DI]+=dd; break;
        case 0xa7: alu(7,rw(ss,R[SI]),rw(S[ES],R[DI]),1); R[SI]+=dd; R[DI]+=dd; break;
        case 0xaa: wb(S[ES],R[DI],R[AX]&255); R[DI]+=dd; break;
        case 0xab: ww(S[ES],R[DI],R[AX]); R[DI]+=dd; break;
        case 0xac: setr8(0,rb(ss,R[SI])); R[SI]+=dd; break;
        case 0xad: R[AX]=rw(ss,R[SI]); R[SI]+=dd; break;
        case 0xae: alu(7,R[AX]&255,rb(S[ES],R[DI]),0); R[DI]+=dd; break;
        case 0xaf: alu(7,R[AX],rw(S[ES],R[DI]),1); R[DI]+=dd; break;
        }
        if(!rep) break;
        R[CX]--; if(R[CX]==0) break;
        if(cmp){ if(rep==3 && !ZF) break; if(rep==2 && ZF) break; }
      } } break;
  case 0xa8: alu(4,R[AX]&255,fetchb(),0); break;
  case 0xa9: alu(4,R[AX],fetchw(),1); break;
  case 0xb0: case 0xb1: case 0xb2: case 0xb3: case 0xb4: case 0xb5: case 0xb6: case 0xb7: setr8(op&7,fetchb()); break;
  case 0xb8: case 0xb9: case 0xba: case 0xbb: case 0xbc: case 0xbd: case 0xbe: case 0xbf: R[op&7]=fetchw(); break;
  case 0xc0: case 0xc1: case 0xd0: case 0xd1: case 0xd2: case 0xd3: { decode_modrm(); int w=op&1; int cnt= (op<=0xc1)?fetchb(): (op<=0xd1?1:(R[CX]&255));
      if(w) setrm16(shiftop(reg_,getrm16(),cnt,1)); else setrm8(shiftop(reg_,getrm8(),cnt,0)); } break;
  case 0xc2: { u16 n=fetchw(); IP=pop(); R[SP]+=n;} break;
  case 0xc3: IP=pop(); break;
  case 0xc4: decode_modrm(); R[reg_]=rw(ea_seg,ea_off); S[ES]=rw(ea_seg,ea_off+2); break;
  case 0xc5: decode_modrm(); R[reg_]=rw(ea_seg,ea_off); S[DS]=rw(ea_seg,ea_off+2); break;
  case 0xc6: decode_modrm(); setrm8(fetchb()); break;
  case 0xc7: decode_modrm(); setrm16(fetchw()); break;
  case 0xc8: { u16 sz=fetchw(); u8 lvl=fetchb(); push(R[BP]); u16 fp=R[SP];
      for(int i=1;i<lvl;i++){R[BP]-=2; push(rw(S[SS],R[BP]));} if(lvl) push(fp); R[BP]=fp; R[SP]-=sz; } break;
  case 0xc9: R[SP]=R[BP]; R[BP]=pop(); break;
  case 0xca: { u16 n=fetchw(); IP=pop(); S[CS]=pop(); R[SP]+=n;} break;
  case 0xcb: IP=pop(); S[CS]=pop(); break;
  case 0xcc: do_int(3); break;
  case 0xcd: do_int(fetchb()); break;
  case 0xce: if(OF) do_int(4); break;
  case 0xcf: IP=pop(); S[CS]=pop(); setflags(pop()); break;
  case 0xd4: { u8 b=fetchb(); u8 al=R[AX]&255; setr8(4,al/b); setr8(0,al%b); szp(R[AX]&255,0);} break;
  case 0xd5: { u8 b=fetchb(); u8 al=(R[AX]&255)+(R[AX]>>8)*b; R[AX]=al; szp(al,0);} break;
  case 0xd7: setr8(0,rb(seg_ovr>=0?S[seg_ovr]:S[DS],R[BX]+(R[AX]&255))); break;
  case 0xd8: case 0xd9: case 0xda: case 0xdb: case 0xdc: case 0xdd: case 0xde: case 0xdf: decode_modrm(); break;
  case 0xe0: case 0xe1: case 0xe2: { int8_t d=fetchb(); R[CX]--; int c=R[CX]!=0; if(op==0xe0) c=c&&!ZF; if(op==0xe1) c=c&&ZF; if(c) IP+=d;} break;
  case 0xe3: { int8_t d=fetchb(); if(R[CX]==0) IP+=d;} break;
  case 0xe4: fetchb(); setr8(0,0xff); break; case 0xe5: fetchb(); R[AX]=0xffff; break;
  case 0xe6: case 0xe7: fetchb(); break;
  case 0xec: setr8(0,0xff); break; case 0xed: R[AX]=0xffff; break; case 0xee: case 0xef: break;
  case 0xe8: { u16 d=fetchw(); push(IP); IP+=d;} break;
  case 0xe9: { u16 d=fetchw(); IP+=d;} break;
  case 0xea: { u16 o=fetchw(), s=fetchw(); S[CS]=s; IP=o;} break;
  case 0xeb: { int8_t d=fetchb(); IP+=d;} break;
  case 0xf4: fprintf(stderr,"[hlt]\n"); exit(2);
  case 0xf5: CF=!CF; break;
  case 0xf6: case 0xf7: { decode_modrm(); int w=op&1;
      switch(reg_){
      case 0: case 1: if(w) alu(4,getrm16(),fetchw(),1); else alu(4,getrm8(),fetchb(),0); break;
      case 2: if(w) setrm16(~getrm16()); else setrm8(~getrm8()); break;
      case 3: if(w){ u16 v=getrm16(); setrm16(alu(5,0,v,1)); CF=v!=0;} else { u8 v=getrm8(); setrm8(alu(5,0,v,0)); CF=v!=0;} break;
      case 4: if(w){ u32 r=(u32)R[AX]*getrm16(); R[AX]=r; R[DX]=r>>16; CF=OF=R[DX]!=0;} else { u16 r=(R[AX]&255)*getrm8(); R[AX]=r; CF=OF=(r>>8)!=0;} break;
      case 5: if(w){ int32_t r=(int32_t)(int16_t)R[AX]*(int16_t)getrm16(); R[AX]=r; R[DX]=(u32)r>>16; CF=OF=(r!=(int16_t)r);} else { int16_t r=(int8_t)(R[AX]&255)*(int8_t)getrm8(); R[AX]=r; CF=OF=(r!=(int8_t)r);} break;
      case 6: if(w){ u16 v=getrm16(); u32 n=((u32)R[DX]<<16)|R[AX]; if(!v||n/v>0xffff){fprintf(stderr,"[div0 at %04x:%04x]\n",S[CS],start_ip);do_int(0);break;} R[AX]=n/v; R[DX]=n%v;}
              else { u8 v=getrm8(); u16 n=R[AX]; if(!v||n/v>0xff){fprintf(stderr,"[div0]\n");do_int(0);break;} R[AX]=((n%v)<<8)|(n/v);} break;
      case 7: if(w){ int16_t v=getrm16(); int32_t n=(int32_t)(((u32)R[DX]<<16)|R[AX]); if(!v){do_int(0);break;} int32_t q=n/v; R[AX]=q; R[DX]=n%v;}
              else { int8_t v=getrm8(); int16_t n=R[AX]; if(!v){do_int(0);break;} int16_t q=n/v; R[AX]=((u8)(n%v)<<8)|(u8)q;} break;
      } } break;
  case 0xf8: CF=0; break; case 0xf9: CF=1; break; case 0xfa: IF_=0; break; case 0xfb: IF_=1; break; case 0xfc: DF=0; break; case 0xfd: DF=1; break;
  case 0xfe: { decode_modrm(); int c=CF; if(reg_==0) setrm8(alu(0,getrm8(),1,0)); else if(reg_==1) setrm8(alu(5,getrm8(),1,0)); else goto bad; CF=c; } break;
  case 0xff: { decode_modrm(); int c;
      switch(reg_){
      case 0: c=CF; setrm16(alu(0,getrm16(),1,1)); CF=c; break;
      case 1: c=CF; setrm16(alu(5,getrm16(),1,1)); CF=c; break;
      case 2: { u16 t=getrm16(); push(IP); IP=t; } break;
      case 3: { u16 o=rw(ea_seg,ea_off), s=rw(ea_seg,ea_off+2); push(S[CS]); push(IP); S[CS]=s; IP=o; } break;
      case 4: IP=getrm16(); break;
      case 5: { u16 o=rw(ea_seg,ea_off), s=rw(ea_seg,ea_off+2); S[CS]=s; IP=o; } break;
      case 6: push(getrm16()); break;
      default: goto bad;
      } } break;
  default: bad:
    fprintf(stderr,"[bad opcode %02x at %04x:%04x]\n",op,S[CS],start_ip); exit(3);
  }
}

int main(int argc,char**argv){
  if(argc<3){fprintf(stderr,"usage\n");return 1;}
  progpath=argv[1]; setenv("OUTIMG",argv[2],1); if(argc>3) keys=argv[3]; if(getenv("V")) verbose=1;
  M=calloc(0x110000,1); img=calloc(6000,512);
  FILE*f=fopen(progpath,"rb"); fseek(f,0,2); long L=ftell(f); fseek(f,0,0); u8*d=malloc(L); fread(d,1,L,f); fclose(f);
  u16 cblp=d[2]|d[3]<<8, cp=d[4]|d[5]<<8, nrel=d[6]|d[7]<<8, hdrp=d[8]|d[9]<<8, relo=d[0x18]|d[0x19]<<8;
  u32 isz=(cp-1)*512+(cblp?cblp:512)-hdrp*16;
  psp_seg=0x0800; u16 env=0x0700; u16 load=psp_seg+0x10;
  /* env block */
  const char*envs="PATH=C:\\\0\0\1\0C:\\SETUP.EXE\0"; memcpy(M+env*16,envs,30);
  const char*pn="C:\\SETUP.EXE"; (void)pn;
  /* PSP */
  M[psp_seg*16]=0xcd; M[psp_seg*16+1]=0x20; ww(psp_seg,2,0xA000); ww(psp_seg,0x2c,env); M[psp_seg*16+0x80]=0; M[psp_seg*16+0x81]=0x0d;
  memcpy(M+load*16,d+hdrp*16,isz);
  for(int i=0;i<nrel;i++){ u16 o=d[relo+4*i]|d[relo+4*i+1]<<8, s=d[relo+4*i+2]|d[relo+4*i+3]<<8; u32 a=(load+s)*16+o; u16 v=M[a]|M[a+1]<<8; v+=load; M[a]=v; M[a+1]=v>>8; }
  S[SS]=load+(d[0xe]|d[0xf]<<8); R[SP]=d[0x10]|d[0x11]<<8; S[CS]=load+(d[0x16]|d[0x17]<<8); IP=d[0x14]|d[0x15]<<8;
  S[DS]=S[ES]=psp_seg; IF_=1;
  heap_next=load+(isz+15)/16+0x1000+ (d[0xa]|d[0xb]<<8);
  fprintf(stderr,"[load %04x cs:ip %04x:%04x ss:sp %04x:%04x heap %04x]\n",load,S[CS],IP,S[SS],R[SP],heap_next);
  for(;;){ step(); if(icount>4000000000LL){fprintf(stderr,"[instr limit]\n");return 4;} }
}
