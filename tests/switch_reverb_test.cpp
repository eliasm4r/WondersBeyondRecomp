// The native reverb (game/reverb.cpp) must leave guest memory exactly as the translated function does. reverb_translated.inc
// is f_802b95d0 taken from the localized code.
#include <cstdio>
#include <random>
#include <vector>
#include "wp/cpu.h"
#include "wp/threads.h"
#include "../game/reverb.h"
#define WP_ENTER(...)
namespace wp { uint8_t* g_memory; bool g_hardware_fma=true; double hardware_fma(double a,double b,double c){return __builtin_fma(a,b,c);} uint32_t g_resume_address=0; uint32_t g_taken_resume_address=0;
namespace mmio { uint16_t read16(uint32_t){return 0;} uint32_t read32(uint32_t){return 0;} void write8(uint32_t,uint8_t){} void write16(uint32_t,uint16_t){} void write32(uint32_t,uint32_t){} void write64(uint32_t,uint64_t){} } }
#include "reverb_translated.inc"
using namespace wp;
int main(){ std::vector<uint8_t> a(0x01800000), b; std::mt19937 r(99); std::uniform_real_distribution<float> u(-1.f,1.f); long done=0, refused=0;
 for(int round=0;round<3000;round++){ g_memory=a.data(); uint32_t st=0x80400000, next=0x80500000; auto alloc=[&](uint32_t n){ uint32_t x=next; next+=4*n; return x; };
  float loud = round%3==0?3e9f: round%3==1?20000.f:1e-30f; const uint32_t sda=0x80600000;
  wrf32(sda+0xffffadcc,0.f); wrf32(sda+0xffffadd0,1.f); wrf32(sda+0xffffadd4,0.6f); wrf32(sda+0xffffadd8,0.5f); wr32(sda+0xffffade0,0x43300000); wr32(sda+0xffffade4,0x80000000);
  auto line=[&](uint32_t n){ uint32_t x=alloc(n); for(uint32_t i=0;i<n;i++) wrf32(x+4*i,u(r)*loud); return x; };
  auto size=[&]{ return 1+r()%400; };
  uint32_t es=size(); wr32(st+0x18,es); for(int i=0;i<3;i++){ wr32(st+0xc+4*i,r()%es); wrf32(st+0x20+4*i,u(r)); wr32(st+4*i,line(es)); }
  uint32_t ds=round%2?size():0; wr32(st+0x3c,ds); wr32(st+0x38,ds?r()%ds:0); for(int i=0;i<3;i++) wr32(st+0x2c+4*i,ds?line(ds):0);
  for(int i=0;i<3;i++){ uint32_t s=size(); wr32(st+0x74+4*i,s); wr32(st+0x68+4*i,r()%s); wrf32(st+0x8c+4*i,u(r)); for(int n=0;n<3;n++) wr32(st+0x44+12*n+4*i,line(s)); }
  for(int i=0;i<2;i++){ uint32_t s=size(); wr32(st+0xb8+4*i,s); wr32(st+0xb0+4*i,r()%s); for(int n=0;n<3;n++) wr32(st+0x98+8*n+4*i,line(s)); }
  for(int n=0;n<3;n++){ uint32_t s=size(); wr32(st+0xe0+4*n,s); wr32(st+0xd4+4*n,r()%s); wr32(st+0xc8+4*n,line(s)); wrf32(st+0xfc+4*n,u(r)*loud); }
  wrf32(st+0xf8,u(r)); wrf32(st+0x108,u(r)); wr32(st+0x10c,round%97==0?1:0); wrf32(st+0x12c,u(r)); wrf32(st+0x134,u(r)); wrf32(st+0x140,u(r)*2); wrf32(st+0x144,u(r));
  auto samples=[&]{ uint32_t x=alloc(96); for(int i=0;i<96;i++) wr32(x+4*i, round%5==0? r() : (r()%65536)-32768); return x; };
  uint32_t main_p=alloc(3); for(int i=0;i<3;i++) wr32(main_p+4*i,samples());
  uint32_t in=0,out=0; if(round%4>1){ in=alloc(3); for(int i=0;i<3;i++) wr32(in+4*i,samples()); } if(round%8>3){ out=alloc(3); for(int i=0;i<3;i++) wr32(out+4*i,round%16>7&&in?rd32(in+4*i):samples()); }
  wr32(st+0x138,in); wr32(st+0x13c,out);
  b=a; Cpu c{}; c.r[1]=0x80300000; c.r[2]=sda; c.r[3]=main_p; c.r[4]=st; c.lr=0x80001234; for(int i=14;i<32;i++) c.r[i]=r(); Cpu d=c;
  f_802b95d0(c); std::memset(a.data()+0x2fff00,0,0x200);
  g_memory=b.data(); if(!wp::game::reverb_block(d)){ refused++; continue; } std::memset(b.data()+0x2fff00,0,0x200);
  for(int i=1;i<32;i++) if((i==1||i==2||i>=13)&&c.r[i]!=d.r[i]){ std::printf("r%d differs\n",i); return 1; } if(c.lr!=d.lr) return 1;
  if(a!=b){ size_t i=0; while(a[i]==b[i]) i++; std::printf("round %d: memory differs at %zx\n",round,i); return 1; } done++; }
 std::printf("%ld blocks identical, %ld left to the translated function\n",done,refused); }
