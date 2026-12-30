#include <cstdio>
#include <cstdlib>
#include "eprom_multi.h"
int main(){ int bad=0; uint8_t ns[3]={1,2,4}; uint8_t sh[3]={16,19,20};
 for(int ni=0;ni<3;ni++)for(int si=0;si<3;si++){ ce_setup(ns[ni],sh[si]); uint32_t size=1u<<sh[si], total=size*ns[ni];
  for(uint32_t a=0;a<(1u<<22);a+=997){ uint32_t m=a%total; unsigned want=m/size; if(ce_chip(a)!=want){bad++; if(bad<5)printf("bad n=%d sh=%d a=%X got %d want %u\n",ns[ni],sh[si],a,ce_chip(a),want);} }
  // edge: last byte of every chip and first of next
  for(unsigned c=0;c<ns[ni];c++){ if(ce_chip(c*size)!=c||ce_chip(c*size+size-1)!=c) bad++; } }
 printf("bad=%d\n",bad); return bad!=0; }
