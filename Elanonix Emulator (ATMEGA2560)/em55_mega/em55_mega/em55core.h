// EM55000 CPU core - portable (AVR / PC).  Reverse engineered from Elan IDE output.
// The sketch (or the PC test) supplies the hal_* functions below.
#pragma once
#include <stdint.h>

#ifndef TICK_US_T3
#define TICK_US_T3 7000UL          // length of one timer tick for TIMER=#3 in microseconds (chip nominal 6800, measured ~7000)
#endif

#ifndef EM55_DAOPT
#define EM55_DAOPT 0               // TDAOPT s0 flag: 0 = transistor driven (jmp after TDAOPT executes), 1 = direct drive (jmp skipped)
#endif
#ifndef EM55_KEYB_DISABLES_WAKE
#define EM55_KEYB_DISABLES_WAKE 1  // guide A.2.1: after KEYB, P2 edges no longer wake (only P1, which is not wired here)
#endif
#ifndef EM55_WAKE_LATENCY_US
#define EM55_WAKE_LATENCY_US 1500UL // guide A.2: wake-up takes about 1-2 ms
#endif

// ---------------- hardware abstraction (implemented by the sketch) ----------------
extern uint8_t  hal_rom_byte(uint32_t addr);          // read one EPROM byte
extern uint32_t hal_micros(void);
extern uint8_t  hal_p2_read(void);                    // 4 bits, 1 = pin high (actual pin level, also when P2 is an output)
extern uint8_t  hal_p1_read(void);                    // Port 1, 4 bits, 1 = pin high
extern void     hal_p2_update(uint8_t latch, uint8_t status); // status bit=1 -> input (hi-Z), 0 -> driven by latch.  The core already passes status=15 until KEYB ran:
                                                      // before KEYB the real P2 is only a weak pull-down input (guide A.2.4), never a hard driver
extern void     hal_p3_update(uint8_t latch, uint8_t status); // status bit=1 -> pin is input (hi-Z)
extern void     hal_p4_update(uint8_t latch, uint8_t status); // Port 4 (EM55450..700): same convention as P3
extern void     hal_audio_start(uint32_t byte_offset);
extern void     hal_audio_stop(void);
extern void     hal_audio_pause_toggle(void);
extern void     hal_audio_volume(uint8_t v);          // 0..15
extern void     hal_audio_rate(uint8_t lfsr_state);   // 7-bit RATE2 value
extern uint8_t  hal_audio_playing(void);
extern void     hal_audio_mute(bool m);               // CFLAG.Ch2mute
extern void     hal_fmode(uint8_t fmode);             // FMODE: bit3 = IRf (38 kHz on P3.2), bit1 = Voice2f (LED flash on P3.3)
extern void     hal_delay_us(uint32_t us);
extern bool     hal_sleep_until_wake(uint8_t p2_mask);// block until wake: any P1 edge, or a P2 pin in p2_mask going high; false = stop (PC test only)

struct EM55 {
  uint8_t  M[8][16];      // data RAM: 8 pages of 16 nibbles, PAGE0..PAGE7 (opcodes 0x1E0..0x1E7) select the page that M0..M15 refer to
  uint8_t  rpage;
  uint8_t  A, C;
  uint16_t pc;
  int8_t   pend;           // page prefix, -1 = none
  bool     callf;
  uint16_t stack[2]; uint8_t sp;
  uint8_t  P2, P3, P3S, P2S, P4, P4S;
  bool     booted;         // user program (poweron: word 0x16D) reached - before that P1 reads 15 so the boot library never enters its factory test
  uint8_t  timer; bool timer_on; bool tf; uint32_t next_tick, period;
  uint8_t  rate;
  bool     keyb;           // KEYB executed: P2 wake disabled (cleared only by reset)
  uint8_t  fmode, tmode;   // FMODE / TMODE (2 bit) registers
  uint32_t dp2;            // table-read data pointer (in 10-bit words)
  bool     end_flag;
  uint32_t ninstr;
};

static inline uint16_t em55_word(uint16_t n) {
  return ((uint16_t)hal_rom_byte(2UL*n) << 5) | hal_rom_byte(2UL*n + 1);
}
static inline void em55_reset(EM55 *s) {
  for (uint8_t p = 0; p < 8; p++) for (uint8_t i = 0; i < 16; i++) s->M[p][i] = 0;
  s->rpage = 0;
  s->A = s->C = 0; s->pc = 0; s->pend = -1; s->callf = false; s->sp = 0;
  s->P2 = 0; s->booted = false; s->P3 = 0; s->P3S = 15; s->P2S = 15; s->P4 = 0; s->P4S = 15;
  s->timer = 3; s->timer_on = false; s->tf = false; s->next_tick = 0; s->period = TICK_US_T3;
  s->rate = 0; s->keyb = false; s->fmode = 0; s->tmode = 0; s->dp2 = 0; s->end_flag = false; s->ninstr = 0;
  hal_audio_mute(false); hal_fmode(0);
  hal_p2_update(s->P2, s->keyb ? s->P2S : 15);
  hal_p3_update(s->P3, s->P3S);
  hal_p4_update(s->P4, s->P4S);
}
static inline uint32_t em55_tick_period(uint8_t t) { return TICK_US_T3 >> (3 - (t & 3)); }
static inline void em55_update_timer(EM55 *s) {
  if (!s->timer_on) return;
  uint32_t now = hal_micros();
  while ((int32_t)(now - s->next_tick) >= 0) { s->tf = true; s->next_tick += s->period; }
}
static inline void em55_skip_next(EM55 *s) {
  for (;;) { uint16_t w = em55_word(s->pc++); if ((w >= 0x100 && w < 0x110) || w == 0x304) continue; return; }
}
// execute one instruction
static inline void em55_step(EM55 *s) {
  uint16_t at = s->pc, w = em55_word(s->pc++);
  s->ninstr++;
  if (at == 0x16d) s->booted = true;
  uint8_t *M = s->M[s->rpage]; int16_t r;
  if (w < 0x100) {
    uint8_t pg = (s->pend >= 0) ? (uint8_t)s->pend : (uint8_t)(at >> 8);
    s->pend = -1;
    if (s->callf) { s->callf = false; s->stack[s->sp & 1] = s->pc; s->sp ^= 1; /* 2-level circular stack: a 3rd nested call overwrites the oldest entry (assumed chip behaviour; BootyShakers overflows it) */ }
    s->pc = ((uint16_t)pg << 8) | w; return;
  }
  if (w < 0x110) { s->pend = (int8_t)(w - 0x100); return; }   // page prefix for the next jump/call: pages 0..15 (bigger programs, e.g. Frogz, use pages above 7)
  if (w >= 0x1e0 && w < 0x1e8) { s->rpage = w & 7; return; }   // PAGEn: select RAM page (guide: "Select Nth page memory"); EASY-compiled programs use pages 0..7
  if (w == 0x1f2) { uint8_t n = (s->A >> 3) & 1; s->A = ((s->A << 1) | s->C) & 15; s->C = n; return; }
  if (w == 0x1f3) { uint8_t n = s->A & 1;        s->A = (s->A >> 1) | (s->C << 3); s->C = n; return; }
  if (w == 0x1f4) { s->dp2++; return; }                    // INCDP2
  if (w >= 0x1f5 && w <= 0x1f7) {                          // MOV A,DATAL/M/H : 10-bit table word at DP2
    uint16_t d = em55_word((uint16_t)s->dp2);              // (word packing assumed same as code words - see README)
    s->A = (w == 0x1f5) ? (d & 15) : (w == 0x1f6) ? ((d >> 4) & 15) : ((d >> 8) & 3); return;
  }
  if (w == 0x1f8) { if (EM55_DAOPT) em55_skip_next(s); return; }   // TDAOPT: s0=1 skips the next jmp
  if (w == 0x1fa || w == 0x1fb) return;                    // NOINTER / INTER
  if (w >= 0x1a0 && w < 0x1c0) {                           // PLAY2
    uint16_t w2 = em55_word(s->pc++);
    uint32_t u = (w & 0x1f) | ((uint32_t)w2 << 5);
    if ((s->tmode & 3) == 3) { s->dp2 = u * 32UL; return; }   // table-read mode: PLAY2 only loads DP2 (byte offset/2)
    s->dp2 = u * 32UL;                                       // PLAY2 also loads DP2 (guide 5.x note)
    hal_audio_start(u * 64UL); return;
  }
  if (w >= 0x200 && w < 0x300) { M[w & 15] = (w >> 4) & 15; return; }
  switch (w) {
    case 0x300: return;
    case 0x302: s->sp ^= 1; s->pc = s->stack[s->sp & 1]; return;
    case 0x303: hal_audio_pause_toggle(); return;
    case 0x304: s->callf = true; return;
    case 0x305: hal_audio_stop(); return;                  // STOPDA (stop ch2 + D/A off)
    case 0x306: s->keyb = true; hal_p2_update(s->P2, s->P2S); return;                    // KEYB
    case 0x30d: return;                                    // RSTM2 (Mark2 not modelled)
    case 0x307: s->end_flag = true; return;                // END
    case 0x309: hal_audio_stop(); return;                  // STOP2
    case 0x30a: s->tf = false; return;                     // RSTTF
    case 0x30b: s->C = 0; return;                          // RSTCF
  }
  if (w >= 0x310 && w < 0x320) { if (s->A != (w & 15)) em55_skip_next(s); return; }
  if (w >= 0x320 && w < 0x330) {
    switch (w & 15) {
      case 0:  s->fmode = s->A; hal_fmode(s->A); return;    // FMODE
      case 3:  hal_audio_mute((s->A & 2) != 0); return;     // CFLAG: bit1 = Ch2mute
      case 11: s->tmode = s->A & 3; return;                 // TMODE
      case 2:  s->P2 = s->A; hal_p2_update(s->P2, s->keyb ? s->P2S : 15); return;
      case 4:  s->P3 = s->A; hal_p3_update(s->P3, s->P3S); return;
      case 8:  s->P4 = s->A; hal_p4_update(s->P4, s->P4S); return;
      case 9:  s->timer = s->A & 3; s->period = em55_tick_period(s->timer);
               s->timer_on = true; s->next_tick = hal_micros() + s->period; return;
      case 10: s->P2S = s->A; hal_p2_update(s->P2, s->keyb ? s->P2S : 15); return;
      case 12: s->P3S = s->A; hal_p3_update(s->P3, s->P3S); return;
      case 13: s->rate = (s->rate & 0x0f) | (s->A << 4); hal_audio_rate(s->rate); return;
      case 14: s->rate = (s->rate & 0xf0) | s->A;        hal_audio_rate(s->rate); return;
    }
    return;                                                 // FMODE / CFLAG / TMODE ignored
  }
  if (w >= 0x330 && w < 0x340) { M[w & 15] = s->A; return; }
  if (w >= 0x340 && w < 0x350) { if (s->A != M[w & 15]) em55_skip_next(s); return; }
  if (w >= 0x350 && w < 0x360) { r = (int16_t)s->A - M[w & 15]; s->C = r >= 0; s->A = r & 15; return; }
  if (w >= 0x360 && w < 0x370) { r = (int16_t)s->A + M[w & 15]; s->C = r > 15; s->A = r & 15; return; }
  if (w >= 0x370 && w < 0x380) { r = (int16_t)s->A - (w & 15);  s->C = r >= 0; s->A = r & 15; return; }
  if (w >= 0x380 && w < 0x390) { r = (int16_t)s->A + (w & 15);  s->C = r > 15; s->A = r & 15; return; }
  if (w == 0x391) { s->P4S = s->A; hal_p4_update(s->P4, s->P4S); return; }
  if (w == 0x397) { hal_audio_volume(s->A); return; }
  if (w == 0x3a0) { em55_update_timer(s); s->A = (s->tf << 2) | (hal_audio_playing() << 1) | (s->C << 3); return; }
  if (w == 0x3a1) { s->A = s->booted ? (hal_p1_read() & 15) : 15; return; }   // P1
  if (w == 0x3a2) { s->A = hal_p2_read() & 15; return; }
  if (w == 0x3a3) { s->A = 0; return; }                     // DFLAG
  if (w == 0x3a4) { s->A = s->P3 & 15; return; }
  if (w == 0x3a5) { s->A = s->P4 & 15; return; }
  if (w >= 0x3b0 && w < 0x3c0) { s->A = w & 15; return; }
  if (w >= 0x3c0 && w < 0x3d0) { s->A = M[w & 15]; return; }
  if (w >= 0x3d0 && w < 0x3e0) { s->A &= M[w & 15]; return; }
  if (w >= 0x3e0 && w < 0x3f0) { s->A |= M[w & 15]; return; }
  if (w >= 0x3f0 && w < 0x400) { s->A ^= M[w & 15]; return; }
  // unknown opcode: ignore (acts like NOP)
}
// run forever (Arduino) : handles END / wake-up
static inline void em55_run(EM55 *s) {
  for (;;) {
    em55_step(s);
    if (s->end_flag) {
      s->end_flag = false; s->timer_on = false; s->tf = false;
      hal_audio_stop(); hal_fmode(0);                         // guide A.2.7: flash/IR must be off before power-down
      if (!hal_sleep_until_wake((EM55_KEYB_DISABLES_WAKE && s->keyb) ? 0 : 15)) return;
      hal_delay_us(EM55_WAKE_LATENCY_US); hal_fmode(s->fmode);
      s->timer_on = true; s->tf = false; s->next_tick = hal_micros() + s->period;   // TIMER register is unchanged by wake-up, the timer keeps running (BootyShakers init: relies on it)
      s->pc = 3; s->pend = -1; s->callf = false; s->sp = 0;     // wake-up vector
    }
  }
}
