#include <cstdio>
#include <vector>
#include <cstdlib>
#include "../em55_mega/eshaudio.h"
static std::vector<uint8_t> rom; static int reads=0;
int main(int argc,char**argv){ FILE*f=fopen(argv[1],"rb"); rom.resize(1<<20,0x1f); size_t n=fread(rom.data(),1,rom.size(),f); rom.resize(n); fclose(f);
  uint32_t a=strtoul(argv[2],0,0); ESHAudio au{}; auto rd=[](uint32_t x)->uint8_t{reads++; return x<rom.size()?rom[x]:0x1f;};
  esha_start(&au,a,false); long cnt=0,tot=0; int mx=0; while(au.playing && cnt<2000000){ reads=0; esha_next(&au,rd); tot+=reads; if(reads>mx)mx=reads; cnt++; }
  printf("samples=%ld mean reads=%.2f max reads=%d\n",cnt,(double)tot/cnt,mx); }
