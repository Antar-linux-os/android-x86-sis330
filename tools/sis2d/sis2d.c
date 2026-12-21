/* sis2d - SiS 330 "Xabre" 2D engine probe for Android-x86 8.1 (32-bit, no libc).
 * Register protocol from sisfb (drivers/video/fbdev/sis/sis_accel.h) and
 * xf86-video-sis (sis310_accel.h). Runs before the Android framework.
 */
#include "font8.h"
typedef unsigned int u32; typedef unsigned short u16; typedef unsigned char u8;
typedef long i32;

static inline long sys1(long n,long a){long r;__asm__ volatile("int $0x80":"=a"(r):"a"(n),"b"(a):"memory");return r;}
static inline long sys3(long n,long a,long b,long c){long r;__asm__ volatile("int $0x80":"=a"(r):"a"(n),"b"(a),"c"(b),"d"(c):"memory");return r;}
static inline long sys4(long n,long a,long b,long c,long d){long r;__asm__ volatile("int $0x80":"=a"(r):"a"(n),"b"(a),"c"(b),"d"(c),"S"(d):"memory");return r;}
static inline long sys6(long n,long a,long b,long c,long d,long e,long f){
  long r; __asm__ volatile("push %%ebp; movl %7,%%ebp; int $0x80; pop %%ebp"
    :"=a"(r):"a"(n),"b"(a),"c"(b),"d"(c),"S"(d),"D"(e),"m"(f):"memory"); return r; }

#define SYS_exit 1
#define SYS_read 3
#define SYS_write 4
#define SYS_open 5
#define SYS_close 6
#define SYS_ioctl 54
#define SYS_iopl 110
#define SYS_mmap2 192
#define SYS_getdents64 220
#define SYS_clock_gettime 265

#define O_RDONLY 0
#define O_RDWR 2
#define O_DIRECTORY 0x10000
#define O_CREAT 0x40
#define PROT_RW 3
#define MAP_SHARED 1

/* ---------- text helpers ---------- */
static int slen(const char*s){int n=0;while(s[n])n++;return n;}
static int scp(char*d,const char*s){int n=0;while(s[n]){d[n]=s[n];n++;}return n;}
static int sud(char*d,u32 v){char t[12];int n=0,k=0;if(!v){d[0]='0';return 1;}while(v){t[n++]='0'+(v%10);v/=10;}while(n)d[k++]=t[--n];return k;}
static int shx(char*d,u32 v,int md){char t[16];int n=0,k=0;while(v){int x=v&15;t[n++]=(x<10?'0'+x:'a'+x-10);v>>=4;}while(n<md)t[n++]='0';while(n)d[k++]=t[--n];return k;}
static u32 shex(const char*s,int n){u32 v=0;for(int i=0;i<n;i++){char c=s[i];if(c>='0'&&c<='9')v=(v<<4)|(c-'0');else if(c>='a'&&c<='f')v=(v<<4)|(c-'a'+10);else if(c>='A'&&c<='F')v=(v<<4)|(c-'A'+10);else break;}return v;}

static int readfile(const char*path,char*buf,int max){
  long fd=sys3(SYS_open,(long)path,O_RDONLY,0); if(fd<0)return -1;
  long n=sys3(SYS_read,fd,(long)buf,max-1); sys1(SYS_close,fd);
  if(n<=0)return -1; buf[n]=0; return (int)n;
}
static void writefile(const char*path,const char*data,int n){
  long fd=sys3(SYS_open,(long)path,O_RDWR|O_CREAT,0644); if(fd<0)return;
  sys3(SYS_write,fd,(long)data,n); sys1(SYS_close,fd);
}

/* ---------- report buffer ---------- */
static char out[4096]; static int on;
static void P(const char*s){on+=scp(out+on,s);}
static void PN(u32 v){on+=sud(out+on,v);}
static void PX(u32 v,int d){on+=shx(out+on,v,d);}
static void PN10(u32 v){ PN(v/10); P("."); PN(v%10); }
static void NL(void){ out[on++]='\n'; out[on]=0; }

/* ---------- PCI ---------- */
struct pcidev { int found; u32 bar0,bar1,bar0size,bar1size; char slot[20]; };

static int find_sis(struct pcidev*p){
  static char buf[4096]; char p2[160];
  long fd=sys3(SYS_open,(long)"/sys/bus/pci/devices",O_RDONLY|O_DIRECTORY,0);
  if(fd<0) return -1;
  p->found=0; int n;
  while((n=(int)sys3(SYS_getdents64,fd,(long)buf,sizeof(buf)))>0){
    int off=0;
    while(off<n){
      u8*e=(u8*)buf+off; u16 rl=*(u16*)(e+16); char*nm=(char*)(e+19);
      off+=rl;
      if(nm[0]=='.') continue;
      int k=0; while(nm[k]&&k<40)k++;
      int j=0; for(int i=0;i<k;i++)p2[j++]=nm[i]; const char*t="/vendor"; for(int i=0;t[i];i++)p2[j++]=t[i]; p2[j]=0;
      char vb[32]; if(readfile(p2,vb,sizeof(vb))<=0) continue;
      j=0; for(int i=0;i<k;i++)p2[j++]=nm[i]; t="/device"; for(int i=0;t[i];i++)p2[j++]=t[i]; p2[j]=0;
      char db[32]; if(readfile(p2,db,sizeof(db))<=0) continue;
      if(shex(vb,6)!=0x1039 || shex(db,6)!=0x0330) continue;
      p->found=1;
      j=0; for(int i=0;i<k&&i<19;i++)p->slot[j++]=nm[i]; p->slot[j]=0;
      j=0; for(int i=0;i<k;i++)p2[j++]=nm[i]; t="/resource"; for(int i=0;t[i];i++)p2[j++]=t[i]; p2[j]=0;
      char rb[1024];
      if(readfile(p2,rb,sizeof(rb))>0){
        u32 s[8],en[8]; int ln=0,i=0;
        while(ln<8 && rb[i]){
          while(rb[i]==' '||rb[i]=='\t')i++;
          int st=i; while(rb[i]&&rb[i]!=' ')i++; s[ln]=shex(rb+st,16);
          while(rb[i]==' ')i++;
          st=i; while(rb[i]&&rb[i]!=' ')i++; en[ln]=shex(rb+st,16);
          while(rb[i]&&rb[i]!='\n')i++; if(rb[i])i++;
          ln++;
        }
        if(ln>0&&en[0]>=s[0]){p->bar0=s[0];p->bar0size=en[0]-s[0]+1;}
        if(ln>1&&en[1]>=s[1]){p->bar1=s[1];p->bar1size=en[1]-s[1]+1;}
      }
      sys1(SYS_close,fd); return 0;
    }
  }
  sys1(SYS_close,fd); return -1;
}

/* ---------- framebuffer ---------- */
struct fbinfo { int ok; u32 w,h,bpp,pitch,smem_start,smem_len; char name[20]; };
static int fb_setup(struct fbinfo*f){
  static u32 var[64], fix[32];
  f->ok=0;
  long fd=sys3(SYS_open,(long)"/dev/fb0",O_RDWR,0);
  if(fd<0) fd=sys3(SYS_open,(long)"/dev/graphics/fb0",O_RDWR,0);
  if(fd<0) return -1;
  if(sys3(SYS_ioctl,fd,0x4600,(long)var)<0){sys1(SYS_close,fd);return -1;}
  if(sys3(SYS_ioctl,fd,0x4602,(long)fix)<0){sys1(SYS_close,fd);return -1;}
  f->w=var[0]; f->h=var[1]; f->bpp=var[6];
  f->smem_start=fix[4]; f->smem_len=fix[5]; f->pitch=fix[11];
  char*id=(char*)fix; int i=0; while(i<19&&id[i]){f->name[i]=id[i];i++;} f->name[i]=0;
  f->ok=1; sys1(SYS_close,fd); return 0;
}

/* ---------- engine ---------- */
#define R_SRC_ADDR 0x8200
#define R_SRC_PITCH 0x8204
#define R_AGP_BASE 0x8206
#define R_SRC_Y 0x8208
#define R_DST_Y 0x820C
#define R_DST_ADDR 0x8210
#define R_DST_PITCH 0x8214
#define R_RECT 0x8218
#define R_PAT_FG 0x821C
#define R_CMD 0x823C
#define R_FIRE 0x8240
#define R_Q_STATUS 0x85CC

#ifdef FAKE
static u8 fake_mmio[0x10000] __attribute__((aligned(4096)));
static u8 fake_vram[8*1024*1024] __attribute__((aligned(4096)));
#endif
static volatile u8* mmio;
static void w32(u32 o,u32 v){*(volatile u32*)(mmio+o)=v;}
static void w16(u32 o,u16 v){*(volatile u16*)(mmio+o)=v;}
static u16 r16(u32 o){return *(volatile u16*)(mmio+o);}
static u32 r32(u32 o){return *(volatile u32*)(mmio+o);}

static i32 now_us(void){long ts[2]={0,0};sys3(SYS_clock_gettime,1,(long)ts,0);return ts[0]*1000000L+ts[1]/1000;}
static int eng_idle(int ms){
#ifdef FAKE
  (void)ms; return 0;
#endif
  i32 t0=now_us();for(;;){if((r16(R_Q_STATUS+2)&0x8000)==0x8000)return 0;if(now_us()-t0>(i32)ms*1000)return -1;}}

static u32 dbits(u32 bpp){return bpp==32?0x00020000u:(bpp==16?0x00010000u:0);}
static u16 dcol(u32 bpp){return bpp==32?0xC000:(bpp==16?0x8000:0x0000);}

static int eng_fill(u32 base,u32 pitch,u32 bpp,u32 x,u32 y,u32 w,u32 h,u32 color){
#ifdef FAKE
  { u32 bppb=bpp/8; for(u32 r=0;r<h;r++){ u8*row=fake_vram+(u32)(base+(y+r)*pitch+x*bppb);
      for(u32 c=0;c<w;c++){ if(bpp==16) *(u16*)(row+c*2)=(u16)color; else *(u32*)(row+c*4)=color; } } }
  return 0;
#endif
  w32(R_PAT_FG,color);
  w32(R_DST_PITCH,(0x0fffu<<16)|(pitch&0xffff));
  w16(R_AGP_BASE,dcol(bpp));
  w32(R_DST_ADDR,base);
  w32(R_DST_Y,((x&0xffff)<<16)|(y&0xffff));
  w32(R_RECT,((h&0xffff)<<16)|(w&0xffff));
  w32(R_CMD,dbits(bpp)|(0xF0u<<8));
  w32(R_FIRE,0);
  return eng_idle(300);
}
static int eng_copy(u32 sbase,u32 dbase,u32 pitch,u32 bpp,u32 sx,u32 sy,u32 dx,u32 dy,u32 w,u32 h){
#ifdef FAKE
  { u32 bppb=bpp/8; for(u32 r=0;r<h;r++){ u8*a=fake_vram+(u32)(sbase+(sy+r)*pitch+sx*bppb); u8*b=fake_vram+(u32)(dbase+(dy+r)*pitch+dx*bppb);
      for(u32 c=0;c<w*bppb;c++) b[c]=a[c]; } }
  return 0;
#endif
  w16(R_AGP_BASE,dcol(bpp));
  w16(R_SRC_PITCH,pitch&0xffff);
  w32(R_DST_PITCH,(0x0fffu<<16)|(pitch&0xffff));
  w32(R_SRC_ADDR,sbase);
  w32(R_DST_ADDR,dbase);
  w32(R_RECT,((h&0xffff)<<16)|(w&0xffff));
  w32(R_SRC_Y,((sx&0xffff)<<16)|(sy&0xffff));
  w32(R_DST_Y,((dx&0xffff)<<16)|(dy&0xffff));
  w32(R_CMD,dbits(bpp)|(0xCCu<<8));
  w32(R_FIRE,0);
  return eng_idle(300);
}
static void isort(u32*a,int n){for(int i=1;i<n;i++){u32 k=a[i];int j=i-1;while(j>=0&&a[j]>k){a[j+1]=a[j];j--;}a[j+1]=k;}}


/* ---------- big-text renderer (for the photograph) ---------- */
static volatile u8* g_vram; static u32 g_off,g_pitch,g_bpp,g_w,g_h;
static void setpx(u32 x,u32 y,u32 on){
  if(x>=g_w||y>=g_h) return;
  volatile u8*p=g_vram+(u32)g_off+y*g_pitch;
  if(g_bpp==32){ *(volatile u32*)(p+x*4)= on?0x00ffffffu:0u; }
  else if(g_bpp==16){ *(volatile u16*)(p+x*2)= on?0xffffu:0u; }
  else { p[x]= on?0xff:0; }
}
static void clear_all(void){
  for(u32 y=0;y<g_h;y++){ volatile u8*p=g_vram+(u32)g_off+y*g_pitch;
    if(g_bpp==32){ volatile u32*q=(volatile u32*)p; for(u32 x=0;x<g_w;x++)q[x]=0; }
    else if(g_bpp==16){ volatile u16*q=(volatile u16*)p; for(u32 x=0;x<g_w;x++)q[x]=0; }
    else { for(u32 x=0;x<g_w;x++)p[x]=0; } }
}
static void draw_screen(const char*text,int n){
  int nl=0, start=0, maxlen=0;
  int lineStart[32];
  for(int i=0;i<=n;i++){
    if(i==n||text[i]=='\n'){
      if(nl<32){ lineStart[nl]=start; }
      int len=i-start; if(len>maxlen)maxlen=len;
      nl++; start=i+1;
    }
  }
  if(nl>32)nl=32;
  if(nl>0 && lineStart[nl-1]>=n) nl--;
  if(maxlen<1||nl<1) return;
  u32 sc=(g_w-32)/(u32)(maxlen*8);
  u32 sy=(g_h-32)/(u32)(nl*10);
  if(sy<sc)sc=sy;
  if(sc<1)sc=1; if(sc>6)sc=6;
  u32 lh=10*sc;
  u32 blockh=lh*(u32)nl;
  u32 y0=(g_h-blockh)/2;
  clear_all();
  for(int li=0;li<nl;li++){
    int st=lineStart[li]; int len=0; while(st+len<n && text[st+len]!='\n')len++;
    u32 tw=(u32)len*8*sc;
    u32 x0=(g_w-tw)/2;
    u32 yy=y0+(u32)li*lh;
    for(int c=0;c<len;c++){
      unsigned char ch=(unsigned char)text[st+c];
      if(ch<32||ch>126) continue;
      const unsigned char*g=font8x8+ch*8;
      for(int r=0;r<8;r++){
        unsigned char bits=g[r];
        for(int b=0;b<8;b++){
          if(!(bits&(0x80>>b))) continue;
          for(u32 dy=0;dy<sc;dy++) for(u32 dx=0;dx<sc;dx++)
            setpx(x0+(u32)c*8*sc+(u32)b*sc+dx, yy+(u32)r*sc+dy, 1);
        }
      }
    }
  }
}


/* ---------- draw mode: render a text file onto the framebuffer ---------- */
static void sleep_ms(int ms){
  long ts[2]; ts[0]=ms/1000; ts[1]=(long)(ms%1000)*1000000L;
  sys3(162 /*nanosleep*/,(long)ts,0,0);
}
static void draw_mode(const char*path,int secs){
  struct fbinfo fb; static char buf[3000]; int n=0;
  long f=sys3(SYS_open,(long)path,O_RDONLY,0);
  if(f>=0){ long r=sys3(SYS_read,f,(long)buf,sizeof(buf)-1); sys1(SYS_close,f); if(r>0){ n=(int)r; } }
  if(n<=0){ n=scp(buf,"NO LOG FILE: "); n+=scp(buf+n,path); buf[n++]='\n'; }
  else buf[n]=0;

  if(fb_setup(&fb)!=0 || !fb.ok){
#ifdef FAKE
    fb.ok=1; fb.w=1024; fb.h=768; fb.bpp=16; fb.pitch=2048; fb.smem_len=2048*768;
    g_vram=fake_vram; g_off=0;
#else
    sys3(SYS_write,1,(long)"sis2d: no framebuffer\n",22);
    sys1(SYS_exit,1);
#endif
  }
  long fd=sys3(SYS_open,(long)"/dev/fb0",O_RDWR,0);
  if(fd<0) fd=sys3(SYS_open,(long)"/dev/graphics/fb0",O_RDWR,0);
  if(fd>=0){
    u32 len=fb.pitch*fb.h; if(!len) len=fb.smem_len;
    long m=sys6(SYS_mmap2,0,(long)len,PROT_RW,MAP_SHARED,fd,0);
    if(m>=0){ g_vram=(volatile u8*)m; g_off=0; }
  }
  if(!g_vram){ sys3(SYS_write,1,(long)"sis2d: no framebuffer\n",22); sys1(SYS_exit,1); }
  g_pitch=fb.pitch; g_bpp=fb.bpp; g_w=fb.w; g_h=fb.h;
  if(secs<0) secs=0;
  for(int i=0;i<=secs;i++){
    draw_screen(buf,n);
#ifdef FAKE
    { static char hdr[64]; int hn=0; hdr[hn++]='P';hdr[hn++]='6';hdr[hn++]='\n';
      hn+=sud(hdr+hn,g_w); hdr[hn++]=' '; hn+=sud(hdr+hn,g_h); hdr[hn++]='\n';
      hdr[hn++]='2';hdr[hn++]='5';hdr[hn++]='5';hdr[hn++]='\n';
      long pf=sys3(SYS_open,(long)"/tmp/draw.ppm",O_RDWR|O_CREAT,0644);
      if(pf>=0){ sys3(SYS_write,pf,(long)hdr,hn);
        static unsigned char row[1280*3];
        for(u32 y=0;y<g_h;y++){ volatile u8*pp=g_vram+(u32)g_off+y*g_pitch;
          for(u32 x=0;x<g_w;x++){ u32 v=0;
            if(g_bpp==32)v=*(volatile u32*)(pp+x*4);
            else if(g_bpp==16){ u16 c=*(volatile u16*)(pp+x*2); v=((c>>11)<<19)|(((c>>5)&0x3f)<<10)|((c&0x1f)<<3); }
            else v=pp[x]?0xffffffu:0u;
            row[x*3]=(v>>16)&0xff; row[x*3+1]=(v>>8)&0xff; row[x*3+2]=v&0xff; }
          sys3(SYS_write,pf,(long)row,g_w*3); }
        sys1(SYS_close,pf); } }
#endif
    if(i<secs) sleep_ms(1000);
  }
  sys1(SYS_exit,0);
}

static void run_probe(void){
  struct pcidev pci; struct fbinfo fb; int have;
  u32 vram_size=0, vram_off=0;
  volatile u8* vram=0; long memfd=-1; int mmio_on=0;

#ifdef FAKE
  have=1; pci.bar0=0xE0000000u; pci.bar0size=8u*1024*1024; pci.bar1=0xE8000000u; pci.bar1size=0x10000;
  { const char*fs="0000:01:00.0"; int i=0; while(fs[i]){pci.slot[i]=fs[i];i++;} pci.slot[i]=0; }
  fb.ok=1; fb.w=1024; fb.h=768; fb.bpp=16; fb.pitch=2048; fb.smem_start=0xE0000000u;
  { const char*fs="sisfb"; int i=0; while(fs[i]){fb.name[i]=fs[i];i++;} fb.name[i]=0; }
  mmio=fake_mmio; vram=fake_vram; vram_size=8u*1024*1024; vram_off=0; mmio_on=1;
#endif
#ifndef FAKE
  have = (find_sis(&pci)==0 && pci.found);
#else
  have = 1;
#endif
  P("==== SIS 330 2D PROBE ===="); NL();
  if(!have){ P("no SiS 330 (1039:0330)"); NL(); goto done; }
  P("pci   "); P(pci.slot); NL();
#ifndef FAKE
  if(fb_setup(&fb)!=0 || !fb.ok){ P("SiS found, no /dev/fb0"); NL(); goto done; }
#endif

#ifndef FAKE
  memfd=sys3(SYS_open,(long)"/dev/mem",O_RDWR|0x1000,0);
  if(memfd>=0){
    long m=sys6(SYS_mmap2,0,(long)(pci.bar1size?pci.bar1size:0x10000),PROT_RW,MAP_SHARED,memfd,0);
    if(m>=0){ mmio=(volatile u8*)m;
      u32 sz=pci.bar0size?pci.bar0size:0; if(sz>64u*1024*1024)sz=64u*1024*1024;
      long m2=sys6(SYS_mmap2,0,(long)sz,PROT_RW,MAP_SHARED,memfd,(long)(pci.bar0>>12));
      if(m2>=0){ vram=(volatile u8*)m2; vram_size=sz; }
    }
  }
  if(!mmio || !vram){
    /* fallback: the sis330mm module exposes BAR1 at offset 0 and VRAM at 0x10000000 */
    long fd=sys3(SYS_open,(long)"/dev/sis330",O_RDWR,0);
    if(fd<0){ P("no /dev/mem, no /dev/sis330"); NL(); goto done; }
    { char rb[128]; long n=sys3(SYS_read,fd,(long)rb,127); if(n>0){ rb[n]=0;
        int i=0; u32 mp=shex(rb+i,16); while(rb[i]&&rb[i]!=' ')i++; while(rb[i]==' ')i++;
        u32 vp=shex(rb+i,16); while(rb[i]&&rb[i]!=' ')i++; while(rb[i]==' ')i++;
        u32 vl=0; while(rb[i]>='0'&&rb[i]<='9'){ vl=vl*10+(rb[i]-'0'); i++; }
        if(vl>64u*1024*1024) vl=64u*1024*1024;
        long m=sys6(SYS_mmap2,0,0x10000,PROT_RW,MAP_SHARED,fd,0);
        long m2=(vl?sys6(SYS_mmap2,0,(long)vl,PROT_RW,MAP_SHARED,fd,(long)(0x10000000u>>12)):0);
        if(m>=0 && m2>=0){ mmio=(volatile u8*)m; vram=(volatile u8*)m2; vram_size=vl; pci.bar0=vp; }
      } }
    if(!mmio || !vram){ P("sis330 mmap FAILED"); NL(); goto done; }
  }
  if(fb.smem_start>=pci.bar0) vram_off=fb.smem_start-pci.bar0;

  { u32 st=r32(R_Q_STATUS); mmio_on=(st!=0u&&st!=0xffffffffu); }
  if(!mmio_on){
    sys1(SYS_iopl,3);
    __asm__ volatile("movw $0x3c4,%%dx; movb $0x0b,%%al; outb %%al,%%dx; incw %%dx; inb %%dx,%%al; orb $0x60,%%al; outb %%al,%%dx":::"%eax","%edx");
    { u32 st=r32(R_Q_STATUS); mmio_on=(st!=0u&&st!=0xffffffffu); }
  }

#endif
  P("vram  "); PN(vram_size/1024); P(" KB  fb "); PN(fb.w); P("x"); PN(fb.h); P("x"); PN(fb.bpp); NL();
  P("name  "); P(fb.name); P("  pitch "); PN(fb.pitch); NL();
  P("mmio  "); P(mmio_on?"on":"OFF"); NL();

  {
    u32 W=fb.w,H=fb.h,bpp=fb.bpp,pitch=fb.pitch;
    u32 tw=W>640?640:W, th=H>480?480:H;
    u32 x0=(W-tw)/2, y0=(H-th)/2, bpp_b=bpp/8;
    u32 color=(bpp==8)?0xE3u:((bpp==16)?0xF81Fu:0x00FF00FFu);
    u32 fill_us=0,copy_us=0,cpu_us=0; int fill_ok=0,copy_ok=0;
    int idle0=eng_idle(300), idle1=-2;
    u32 t[15];
    if(idle0!=0){ P("ENGINE NOT IDLE - stop"); NL(); goto report; }

    for(int i=0;i<5;i++) eng_fill(vram_off,pitch,bpp,x0,y0,tw,th,color);
    for(int i=0;i<15;i++){i32 a=now_us();eng_fill(vram_off,pitch,bpp,x0,y0,tw,th,color);t[i]=(u32)(now_us()-a);}
    isort(t,15); fill_us=t[7];
    for(int att=0;att<3 && !fill_ok;att++){
      if(att) eng_fill(vram_off,pitch,bpp,x0,y0,tw,th,color);
      int ok=1;
      for(u32 r=0;r<th&&ok;r+=7){ volatile u8*row=vram+(u32)(y0+r)*pitch+x0*bpp_b;
        for(u32 c=0;c<tw;c+=11){
          u32 px = (bpp==8)?(u32)(*(volatile u8*)(row+c)) : (bpp==16)?(u32)(*(volatile u16*)(row+c*bpp_b)) : (*(volatile u32*)(row+c*bpp_b));
          u32 want = (bpp==8)?(color&0xffu) : (bpp==16)?(color&0xffffu) : color;
          if(px!=want){ok=0;break;} } }
      fill_ok=ok; }

    { u32 nb=tw*bpp_b, w32ok=((nb&3)==0)&&((((u32)(vram+(u32)y0*pitch+x0*bpp_b))&3)==0);
      u32 word=(bpp==8)?((color&0xffu)|((color&0xffu)<<8)|((color&0xffu)<<16)|((color&0xffu)<<24)):((bpp==16)?((color&0xffffu)|((color&0xffffu)<<16)):color);
      i32 a=now_us();
      for(int i=0;i<15;i++){ for(u32 r=0;r<th;r++){ volatile u8*p=vram+(u32)(y0+r)*pitch;
          if(w32ok){ volatile u32*q=(volatile u32*)p; for(u32 k=0;k<nb/4;k++)q[k]=word; }
          else { for(u32 k=0;k<nb;k++)p[k]=(u8)(color&0xff); } } }
      cpu_us=(u32)((now_us()-a)/15); }

    { u32 sy=y0, dy=(y0+th+8+th/2<H)?(y0+th+8):(y0>th/2+8?(y0-th/2-8):0);
      eng_fill(vram_off,pitch,bpp,x0,sy,tw,th/2,color);
      for(int i=0;i<15;i++){i32 a=now_us();eng_copy(vram_off,vram_off,pitch,bpp,x0,sy,x0,dy,tw,th/2);t[i]=(u32)(now_us()-a);}
      isort(t,15); copy_us=t[7];
      for(int att=0;att<3 && !copy_ok;att++){
        if(att){ eng_fill(vram_off,pitch,bpp,x0,sy,tw,th/2,color); eng_copy(vram_off,vram_off,pitch,bpp,x0,sy,x0,dy,tw,th/2); }
        int ok=1;
        for(u32 r=0;r<th/2&&ok;r+=9){ volatile u8*a1=vram+(u32)(sy+r)*pitch+x0*bpp_b,*b1=vram+(u32)(dy+r)*pitch+x0*bpp_b;
          for(u32 c=0;c<tw*bpp_b;c+=13){ if(a1[c]!=b1[c]){ok=0;break;} } }
        copy_ok=ok; } }
    idle1=eng_idle(300);

report:
    NL();
    P("FILL "); PN(tw); P("x"); PN(th); P("  engine "); PN(fill_us); P("us "); P(fill_ok?"ok":"WRONG"); NL();
    P("     cpu copy  "); PN(cpu_us); P("us"); NL();
    P("COPY "); PN(tw); P("x"); PN(th/2); P("  engine "); PN(copy_us); P("us "); P(copy_ok?"ok":"WRONG"); NL();
    if(fill_us && cpu_us){
      if(cpu_us>fill_us){ P("RATIO "); PN10(cpu_us*10/fill_us); P("x faster"); NL(); }
      else { P("RATIO engine slower"); NL(); } }
    P("idle  "); P(idle1==0?"ok":"STUCK"); NL();
    NL();
    P("photo this screen"); NL();
    (void)idle0;
  }
done:
  {
    if(vram && fb.ok && fb.w>0){
      g_vram=vram; g_off=vram_off; g_pitch=fb.pitch; g_bpp=fb.bpp; g_w=fb.w; g_h=fb.h;
      draw_screen(out,on);
    }
#ifdef FAKE
    { /* dump what a camera would see */
      static char hdr[64]; int hn=0;
      hdr[hn++]='P';hdr[hn++]='6';hdr[hn++]='\n';
      hn+=sud(hdr+hn,g_w); hdr[hn++]=' '; hn+=sud(hdr+hn,g_h); hdr[hn++]='\n';
      hdr[hn++]='2';hdr[hn++]='5';hdr[hn++]='5';hdr[hn++]='\n';
      long pf=sys3(SYS_open,(long)"/tmp/probe.ppm",O_RDWR|O_CREAT,0644);
      if(pf>=0){ sys3(SYS_write,pf,(long)hdr,hn);
        static unsigned char row[1280*3];
        for(u32 y=0;y<g_h;y++){ volatile u8*p=g_vram+(u32)g_off+y*g_pitch;
          for(u32 x=0;x<g_w;x++){ u32 v=0; if(g_bpp==32)v=*(volatile u32*)(p+x*4); else if(g_bpp==16){u16 c=*(volatile u16*)(p+x*2); v=((c>>11)<<19)|(((c>>5)&0x3f)<<10)|((c&0x1f)<<3);} else v=p[x]?0xffffffu:0u;
            row[x*3]=(v>>16)&0xff; row[x*3+1]=(v>>8)&0xff; row[x*3+2]=v&0xff; }
          sys3(SYS_write,pf,(long)row,g_w*3); }
        sys1(SYS_close,pf); } }
#endif
    long fd=sys3(SYS_open,(long)"/dev/tty2",O_RDWR,0);
    if(fd>=0){ sys3(SYS_write,fd,(long)"\033[2J\033[?25l\033[H",14); sys3(SYS_write,fd,(long)out,on); sys1(SYS_close,fd); }
    sys3(SYS_write,1,(long)out,on);
    writefile("/data/local/tmp/sis330-probe.log",out,on);
  }
  sys1(SYS_exit,0);
}

void start_c(long *sp);
void start_c(long *sp)
{
  int argc=(int)sp[0];
  char **argv=(char**)(sp+1);
  if(argc>=3 && argv[1][0]=='-' && argv[1][1]=='-' && argv[1][2]=='d'){
    int secs=0;
    if(argc>=5 && argv[3][0]=='-' && argv[3][1]=='-' && argv[3][2]=='s'){ secs=0; for(int i=0;argv[4][i];i++){ if(argv[4][i]>='0'&&argv[4][i]<='9') secs=secs*10+(argv[4][i]-'0'); } }
    draw_mode(argv[2],secs);
    sys1(SYS_exit,0);
  }
  run_probe();
}

__asm__(".text\n.globl _start\n_start:\n\tmovl %esp,%eax\n\tpushl %eax\n\tcall start_c\n\tmovl $1,%eax\n\txorl %ebx,%ebx\n\tint $0x80\n");
