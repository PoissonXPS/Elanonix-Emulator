#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "sim_avr.h"
#include "sim_elf.h"
#include "avr_ioport.h"
#include "sim_irq.h"
static avr_t *avr; static uint8_t *rom; static long romlen;
static uint8_t pc_, pl_, pk_; static avr_irq_t *pinA[8];
static long reads_in_call, nread_total;
static uint64_t t0; static long hist[2048]; static long ncalls, maxc, sumc; static long rdhist[16];
static int inisr; static long pch[1<<17]; static uint16_t *cyc; 
static void upd(void){ uint32_t a=pc_|(pl_<<8)|((pk_&7)<<16); uint8_t v=(a<romlen)?rom[a]:0x1f; for(int i=0;i<8;i++) avr_raise_irq(pinA[i],(v>>i)&1); reads_in_call++; }
static void cb_c(avr_irq_t*i,uint32_t v,void*p){ pc_=v; if(inisr) upd(); }
static void cb_l(avr_irq_t*i,uint32_t v,void*p){ pl_=v; }
static void cb_k(avr_irq_t*i,uint32_t v,void*p){ pk_=v; }
static void cb_e(avr_irq_t*i,uint32_t v,void*p){
  if(v&1){ t0=avr->cycle; inisr=1; reads_in_call=0; upd(); reads_in_call=0; }
  else if(inisr){ inisr=0; long c=avr->cycle-t0; if(cyc&&ncalls<400000)cyc[ncalls]=c; ncalls++; sumc+=c; if(c>maxc)maxc=c; hist[c<2047?c:2047]++; long r=reads_in_call; rdhist[r<15?r:15]++; }
}
int main(int argc,char**argv){
  FILE*f=fopen(argv[1],"rb"); fseek(f,0,SEEK_END); romlen=ftell(f); rewind(f); rom=malloc(romlen); fread(rom,1,romlen,f); fclose(f);
  for(long i=0;i<romlen;i++) rom[i]&=0x1f;
  elf_firmware_t fw; elf_read_firmware("fw.elf",&fw);
  avr=avr_make_mcu_by_name("atmega2560"); avr_init(avr); avr_load_firmware(avr,&fw); avr->frequency=16000000;
  for(int i=0;i<8;i++) pinA[i]=avr_io_getirq(avr,AVR_IOCTL_IOPORT_GETIRQ('A'),i);
  avr_irq_register_notify(avr_io_getirq(avr,AVR_IOCTL_IOPORT_GETIRQ('C'),IOPORT_IRQ_REG_PORT),cb_c,0);
  avr_irq_register_notify(avr_io_getirq(avr,AVR_IOCTL_IOPORT_GETIRQ('L'),IOPORT_IRQ_REG_PORT),cb_l,0);
  avr_irq_register_notify(avr_io_getirq(avr,AVR_IOCTL_IOPORT_GETIRQ('K'),IOPORT_IRQ_REG_PORT),cb_k,0);
  avr_irq_register_notify(avr_io_getirq(avr,AVR_IOCTL_IOPORT_GETIRQ('E'),IOPORT_IRQ_REG_PORT),cb_e,0);
  long want=atol(argv[2]); cyc=calloc(400000,2);
  while(ncalls<want){ if(inisr) pch[(avr->pc>>1)&0x1ffff]++; int s=avr_run(avr); if(s==cpu_Done||s==cpu_Crashed) break; }
  printf("calls %ld  mean %.0f cyc  max %ld cyc  (period at 13889 Hz = 1152 cyc)\n",ncalls,(double)sumc/ncalls,maxc);
  long acc=0; int p50=0,p99=0,p999=0; for(int i=0;i<2048;i++){acc+=hist[i]; if(!p50&&acc>=ncalls*0.5)p50=i; if(!p99&&acc>=ncalls*0.99)p99=i; if(!p999&&acc>=ncalls*0.999)p999=i;}
  printf("p50 %d p99 %d p99.9 %d ; calls above 1000 cyc: ",p50,p99,p999); long ab=0; for(int i=1000;i<2048;i++)ab+=hist[i]; printf("%ld\n",ab);
  { FILE*o=fopen("pc.txt","w"); for(int i=0;i<(1<<17);i++) if(pch[i]) fprintf(o,"%x %ld\n",i*2,pch[i]); fclose(o);}
  if(argc>3){FILE*o=fopen(argv[3],"wb"); fwrite(cyc,2,want<400000?want:400000,o); fclose(o);}
  printf("reads/call hist:"); for(int i=0;i<16;i++) printf(" %d:%ld",i,rdhist[i]); printf("\n");
}
