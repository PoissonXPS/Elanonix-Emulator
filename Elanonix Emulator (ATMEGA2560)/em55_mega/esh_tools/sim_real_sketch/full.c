#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "sim_avr.h"
#include "sim_elf.h"
#include "avr_ioport.h"
#include "avr_uart.h"
#include "sim_io.h"
static avr_t *avr; static uint8_t *rom; static long romlen;
static double noise=0; static long nflips;
static uint8_t pina(avr_t*a, avr_io_addr_t ad, void*p){ uint32_t addr=a->data[0x28]|(a->data[0x10B]<<8)|((a->data[0x108]&7)<<16); uint8_t v=addr<romlen?rom[addr]:0xFF; if(noise>0 && (rand()/(double)RAND_MAX)<noise){ v^=1<<(rand()%5); nflips++; } return v; }
static char line[256]; static int ll;
static void uart_out(avr_irq_t*i,uint32_t v,void*p){ char c=v&0xff; if(c=='\r')return; if(c=='\n'){line[ll]=0; printf("[%8.3fs] %s\n",avr->cycle/16e6,line); ll=0;} else if(ll<255) line[ll++]=c; }
static long nocr; static FILE*ocrf;
static void ocr_w(avr_t*a, avr_io_addr_t ad, uint8_t v, void*p){ a->data[ad]=v; if(ocrf&&nocr<3000000){ uint32_t t=(uint32_t)a->cycle; fwrite(&t,4,1,ocrf); fwrite(&v,1,1,ocrf); nocr++; } }
int main(int argc,char**argv){
  if(getenv("NOISE")) noise=atof(getenv("NOISE")); srand(7);
  FILE*f=fopen(argv[1],"rb"); fseek(f,0,SEEK_END); romlen=ftell(f); rewind(f); rom=malloc(romlen); if(fread(rom,1,romlen,f)!=romlen) return 1; fclose(f);
  double press=atof(argv[2]), release=atof(argv[3]), end=atof(argv[4]); if(argc>5) ocrf=fopen(argv[5],"wb");
  elf_firmware_t fw; elf_read_firmware("real.elf",&fw);
  avr=avr_make_mcu_by_name("atmega2560"); avr_init(avr); avr_load_firmware(avr,&fw); avr->frequency=16000000;
  avr->io[0x00].r.c=(void*)pina; avr->io[0x00].r.param=NULL;
  avr->io[0x68].w.c=(void*)ocr_w; avr->io[0x68].w.param=NULL;
  avr_irq_register_notify(avr_io_getirq(avr,AVR_IOCTL_UART_GETIRQ('0'),UART_IRQ_OUTPUT),uart_out,NULL);
  uint32_t flags=0; avr_ioctl(avr,AVR_IOCTL_UART_GET_FLAGS('0'),&flags); flags&=~AVR_UART_FLAG_STDIO; flags|=AVR_UART_FLAG_POLL_SLEEP; avr_ioctl(avr,AVR_IOCTL_UART_SET_FLAGS('0'),&flags);
  avr_irq_t*p10=avr_io_getirq(avr,AVR_IOCTL_IOPORT_GETIRQ('B'),0);
  int pressed=0,released=0; uint8_t lh=0xff,lf=0xff,lk=0xff,ldh=0xff,ldf=0xff,ldk=0xff; uint16_t lastpc=0; long resets=0;
  while(avr->cycle < (uint64_t)(end*16e6)){
    double t=avr->cycle/16e6;
    if(!pressed && t>=press){ avr_raise_irq(p10,1); pressed=1; printf("[%8.3fs] ---- P1.0 pressed\n",t);} 
    if(!released && t>=release){ avr_raise_irq(p10,0); released=1; printf("[%8.3fs] ---- P1.0 released\n",t);} 
    int s=avr_run(avr); if(s==cpu_Done||s==cpu_Crashed){ printf("[%8.3fs] ---- simulator state %d pc=%x\n",t,s,avr->pc); break; }
    if(avr->pc==0 && lastpc!=0 && t>0.001){ resets++; printf("[%8.3fs] ---- !!! PC=0 (RESET)\n",t); }
    lastpc=avr->pc;
    { uint8_t h=avr->data[0x102],f=avr->data[0x31],k=avr->data[0x108]&0xF0,dh=avr->data[0x101],df=avr->data[0x30],dk=avr->data[0x107]&0xF0;
      if(h!=lh||f!=lf||k!=lk||dh!=ldh||df!=ldf||dk!=ldk){ lh=h;lf=f;lk=k;ldh=dh;ldf=df;ldk=dk;
        printf("[%8.3fs] PORT P3(PORTH)=%02x DDRH=%02x | P4(PORTF)=%02x DDRF=%02x | P2(PORTK hi)=%02x DDRK hi=%02x\n",t,h,dh,f,df,k,dk);} }
  }
  printf("bus bit flips injected: %ld\n",nflips);
  printf("done at %.3fs, resets=%ld\n",avr->cycle/16e6,resets);
}
