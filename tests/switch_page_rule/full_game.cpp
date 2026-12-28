// The whole game on the PC with a simulated controller and the Switch kernel's page rule: while a file is read into
// memory, the pages fully covered by the buffer are not mapped; while memory is written to a file, they are read-only.
#include <switch.h>
#include <sys/mman.h>
#include <signal.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <execinfo.h>
#include <thread>
#include <vector>
#include "wp/memory.h"
FakePad g_fake[4];
static double now(){ static auto o=std::chrono::steady_clock::now(); return std::chrono::duration<double>(std::chrono::steady_clock::now()-o).count(); }
static std::atomic<uintptr_t> g_lo{0}, g_hi{0}; static std::atomic<int> g_guest{0}, g_private{0}, g_guest_w{0};
extern "C" size_t __real_fread(void*,size_t,size_t,FILE*); extern "C" size_t __real_fwrite(const void*,size_t,size_t,FILE*);
static bool in_guest(const void* p){ return wp::g_memory && (const uint8_t*)p>=wp::g_memory && (const uint8_t*)p<wp::g_memory+wp::kMemorySize; }
static double per_mb(){ static double v=std::getenv("MS_PER_MB")?std::atof(std::getenv("MS_PER_MB")):40; return v; }
static void wait_like_sd(size_t n){ std::this_thread::sleep_for(std::chrono::duration<double,std::milli>(1.5+per_mb()*n/1048576.0)); }
static size_t hidden(void* out,size_t size,size_t n,FILE* f){
    size_t bytes=size*n; bool guest=in_guest(out);
    if(bytes<4096) return __real_fread(out,size,n,f);
    if(!guest){ g_private++; size_t r=__real_fread(out,size,n,f); if(wp::g_memory) wait_like_sd(bytes); return r; }
    g_guest++; std::vector<uint8_t> tmp(bytes); size_t r=__real_fread(tmp.data(),size,n,f);
    uintptr_t lo=((uintptr_t)out+4095)&~4095ul, hi=((uintptr_t)out+bytes)&~4095ul;
    if(lo<hi){ g_lo=lo; g_hi=hi; mprotect((void*)lo,hi-lo,PROT_NONE); wait_like_sd(bytes); mprotect((void*)lo,hi-lo,PROT_READ|PROT_WRITE); g_lo=g_hi=0; }
    std::memcpy(out,tmp.data(),r*size); return r;
}
extern "C" size_t __wrap_fread(void* o,size_t s,size_t n,FILE* f){ return hidden(o,s,n,f); }
extern "C" size_t __wrap___fread_chk(void* o,size_t,size_t s,size_t n,FILE* f){ return hidden(o,s,n,f); }
extern "C" size_t __wrap_fwrite(const void* p,size_t s,size_t n,FILE* f){ size_t b=s*n; if(b>=4096&&in_guest(p)){ g_guest_w++; uintptr_t lo=((uintptr_t)p+4095)&~4095ul, hi=((uintptr_t)p+b)&~4095ul; if(lo<hi){ mprotect((void*)lo,hi-lo,PROT_READ); wait_like_sd(b); size_t r=__real_fwrite(p,s,n,f); fflush(f); mprotect((void*)lo,hi-lo,PROT_READ|PROT_WRITE); return r; } } return __real_fwrite(p,s,n,f); }
static void crash(int,siginfo_t* i,void*){ uintptr_t a=(uintptr_t)i->si_addr; char b[256]; int n=std::snprintf(b,sizeof b,"\nE2E CRASH at %.1f s, guest address %08lx, hidden pages %08lx-%08lx\n",now(),(unsigned long)(a-(uintptr_t)wp::g_memory)|0x80000000ul,(unsigned long)(g_lo-(uintptr_t)wp::g_memory)|0x80000000ul,(unsigned long)(g_hi-(uintptr_t)wp::g_memory)|0x80000000ul); (void)!write(1,b,n); void* s[24]; backtrace_symbols_fd(s,backtrace(s,24),1); _exit(9); }
extern "C" void* __wrap__ZN2wp5video13window_handleEv(){ return g_fake; }
extern "C" void __real__ZN2wp4game14update_promptsEv();
extern "C" void __wrap__ZN2wp4game14update_promptsEv(){
    static bool once=[]{ struct sigaction s{}; s.sa_sigaction=crash; s.sa_flags=SA_SIGINFO; sigaction(SIGSEGV,&s,nullptr); sigaction(SIGBUS,&s,nullptr); return true; }(); (void)once;
    __real__ZN2wp4game14update_promptsEv();
    double t=now(); static double walk=std::getenv("WALK")?std::atof(std::getenv("WALK")):1e9; static double from=std::atof(std::getenv("PRESS_FROM")), every=std::getenv("EVERY")?std::atof(std::getenv("EVERY")):3;
    u64 b=0; if(t>from){ double q=t-from; if(q-(int)(q/every)*every<0.12) b=HidNpadButton_A; }
    g_fake[0]=FakePad{HidNpadStyleTag_NpadFullKey,b,{{0,(b||t<walk)?0:((int)t%6<3?32767:0)},{0,0}}};
    static double last=0; if(t-last>10){ last=t; std::printf("E2E %.0f s: large reads into game memory %d, into private memory %d; writes from game memory %d\n",t,g_guest.load(),g_private.load(),g_guest_w.load()); std::fflush(stdout); }
}
