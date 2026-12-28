// The Switch's rule on the PC: a file open for writing cannot be opened or looked at again.
#include "wp/nand.h"
#include "wp/memory.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <cerrno>
static std::map<FILE*,ino_t> held; static int refused=0,opened=0; static bool rule=false;
extern "C" FILE* __real_fopen(const char*,const char*); extern "C" int __real_fclose(FILE*);
static bool locked(const char* p){ struct stat s; if(!rule||::lstat(p,&s)) return false; for(auto&[f,i]:held) if(i==s.st_ino) return true; return false; }
extern "C" FILE* __wrap_fopen(const char* p,const char* m){ if(locked(p)){refused++;errno=EBUSY;return nullptr;} FILE*f=__real_fopen(p,m); if(f&&rule){struct stat s; fstat(fileno(f),&s); held[f]=s.st_ino; opened++;} return f; }
extern "C" int __wrap_fclose(FILE* f){ held.erase(f); return __real_fclose(f); }
int main(int,char**v){ using namespace wp; g_memory=(uint8_t*)calloc(kMemorySize,1); std::memcpy(g_memory,"S2LP01",6); assert(nand::mount(v[1])); rule=true;
  std::string p="/tmp/Pokemon/Data.dan"; nand::create_directory("/tmp/Pokemon"); assert(nand::create_file(p)==0); std::mt19937 r(3); std::vector<uint8_t> model; std::map<int,long> at; uint32_t buf=0x80100000; int ops=0,most=0;
  for(int i=0;i<60000;i++){ int k=r()%10; if(at.empty()||(k==0&&at.size()<9)){int h=nand::open(p,3); assert(h>0); at[h]=0; most=std::max<int>(most,at.size()); assert(nand::exists(p)&&nand::create_file(p)==nand::kExists); continue;}
    auto it=std::next(at.begin(),r()%at.size()); int h=it->first; long&pos=it->second; uint32_t n=r()%3000;
    if(k==1){nand::close(h);at.erase(it);} else if(k<5){ for(uint32_t q=0;q<n;q++) g_memory[0x100000+q]=r(); if(pos+n>200000) continue; assert(nand::write(h,buf,n)==(int)n); if(model.size()<pos+n) model.resize(pos+n); std::memcpy(model.data()+pos,g_memory+0x100000,n); pos+=n; }
    else if(k<8){ int got=nand::read(h,buf,n); int want=pos>=(long)model.size()?0:std::min<long>(n,model.size()-pos); assert(got==want); assert(!want||!std::memcmp(g_memory+0x100000,model.data()+pos,want)); pos+=want; }
    else { long to=model.empty()?0:r()%model.size(); int w=r()%3; int off=w==0?to:w==1?to-pos:to-(long)model.size(); assert(nand::seek(h,off,w)==to); pos=to; } ops++; }
  for(auto&[h,x]:at) nand::close(h); assert(held.empty()); std::printf("%d operations, up to %d handles at once, %d host opens, %d refused\n",ops,most,opened,refused); }
