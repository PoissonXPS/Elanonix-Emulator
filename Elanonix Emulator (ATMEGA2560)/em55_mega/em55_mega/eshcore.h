// Elan eSH / eSHS CPU core - portable (AVR / PC).  4-bit CPU, 10-bit instruction words stored as two 5-bit ROM bytes (opcode byte, operand byte).
// Instruction set taken from the "eSH/eSHS Series IDE User's Guide" tables and checked by disassembling real eSH images
// (Clown Scary Skull, Grave Ravers, Kesha Shaking Reaper); behaviour marked "assumed" below is NOT verified on a real chip.
// The sketch (or the PC test) supplies the hal_* functions.
#pragma once
#include <stdint.h>
#include "eshaudio.h"

#ifndef ESH_DAOPT
#define ESH_DAOPT 0                 // TDAOPT: 0 = transistor-driven speaker (the next jmp executes), 1 = PWM speaker (the next jmp is skipped)
#endif
#ifndef ESH_JUMP_HI
#define ESH_JUMP_HI 15              // long jump: bits 3:0 of the operand word are address bits 13:10; operand bit 4 is NOT an address bit (verified: jumps with bit 4 set land on real code only when it is ignored)
#endif
#ifndef ESH_P3_INTERLOCK
#define ESH_P3_INTERLOCK 1          // 1 = P3.2 and P3.3 are never driven high together (a Peppermint-style H-bridge on those pins would be destroyed).  Some eSH images (e.g. Clown Scary Skull) DO set both bits: with 1 both stay low then.  0 = follow the ROM exactly
#endif
#ifndef ESH_WAKE_LATENCY_US
#define ESH_WAKE_LATENCY_US 1500UL
#endif

// ---------------- hardware abstraction (implemented by the sketch / PC test) ----------------
extern uint8_t  hal_rom_byte(uint32_t addr);
extern uint32_t hal_micros(void);
extern void     hal_delay_us(uint32_t us);
extern uint8_t  hal_p1_read(void);                            // 4 pins, 1 = high
extern uint8_t  hal_p2_read(void);
extern uint8_t  hal_p3_read(void);
extern void     hal_p2_update(uint8_t latch, uint8_t status); // status bit 1 = input (hi-Z), 0 = driven from latch
extern void     hal_p3_update(uint8_t latch, uint8_t status);
extern void     hal_p4_update(uint8_t latch, uint8_t status);
extern void     hal_fmode(uint8_t fmode);                     // bit3 = IRf (38.5 kHz on P3.2)
extern void     hal_esh_audio_start(uint32_t byte_addr, bool pcm);
extern void     hal_esh_audio_stop(void);
extern void     hal_esh_audio_pause_toggle(void);
extern void     hal_esh_audio_rate(uint8_t rate7);            // (RATEH & 7) << 4 | RATEL
extern void     hal_esh_audio_gain(uint8_t gain8);            // 1..8 (VOL register + 1), only called after the program wrote VOL
extern void     hal_esh_audio_mute(bool m);
extern uint8_t  hal_esh_audio_playing(void);
extern uint8_t  hal_esh_audio_take_mark(void);                // returns the waveform mark and clears it
extern uint8_t  hal_esh_audio_take_events(uint8_t *p3, uint8_t *p4);   // returns bit0 = P3 value valid, bit1 = P4 value valid, and clears them
extern bool     hal_esh_sleep_until_wake(uint8_t p2_in, uint8_t p3_in, bool setkey);   // END: sleep; P1 edges always wake, P2/P3 input pins only if setkey. false = stop (PC test only)

struct ESH {
  uint8_t  M[8][16];             // data RAM, 8 pages x 16 nibbles
  uint8_t  rpage, A, carry;
  uint16_t pc;                   // word address
  uint16_t stk[4]; uint8_t sp;   // four call levels
  uint8_t  P2, P3, P4, P5, P2S, P3S, P4S;
  uint8_t  timer; bool tf; uint32_t next_tick;
  uint8_t  rateh, ratel, cflag, fmode, tmode, amode, pvo, vol;
  uint32_t dp;                   // table-read pointer (byte address)
  bool     cmp_pend, cmp_ok, tda_pend, end_flag;
  uint32_t ninstr;
};

static inline uint8_t  esh_b(uint32_t a) { return hal_rom_byte(a) & 31; }
static inline uint16_t esh_w(uint32_t w) { return (uint16_t)(((uint16_t)esh_b(2UL * w) << 5) | esh_b(2UL * w + 1)); }
static inline uint32_t esh_tick_us(uint8_t t) {              // timer-flag period (Fosc = 2 MHz: 64 us, 1.024 ms, 4.096 ms, 8.192 ms)
  static const uint16_t base[4] = {64, 1024, 4096, 8192};
  return (uint32_t)base[t & 3] * (2000000UL / ESH_FOSC_HZ);
}
static inline uint8_t esh_p3_safe(uint8_t latch, uint8_t status) {          // optional hardware interlock on P3.2 / P3.3
#if ESH_P3_INTERLOCK
  if (((latch & ~status) & 12) == 12) latch &= (uint8_t)~12;
#else
  (void)status;
#endif
  return latch & 15;
}
static inline void esh_p3_out(ESH *s) { hal_p3_update(esh_p3_safe(s->P3, s->P3S), s->P3S & 15); }
static inline void esh_ports(ESH *s) { hal_p2_update(s->P2 & 15, s->P2S & 15); esh_p3_out(s); hal_p4_update(s->P4 & 15, s->P4S & 15); }
static inline void esh_rate_apply(ESH *s) { hal_esh_audio_rate((uint8_t)(((s->rateh & 7) << 4) | (s->ratel & 15))); }
static inline void esh_reset(ESH *s) {
  for (uint8_t p = 0; p < 8; p++) for (uint8_t i = 0; i < 16; i++) s->M[p][i] = 0;
  s->rpage = 0; s->A = 0; s->carry = 0; s->pc = 0; s->sp = 0;
  s->P2 = s->P3 = s->P4 = s->P5 = 0; s->P2S = s->P3S = s->P4S = 15;      // everything starts as input
  s->timer = 0; s->tf = false; s->next_tick = hal_micros() + esh_tick_us(0);
  s->rateh = 0; s->ratel = 0; s->cflag = 0; s->fmode = 7; s->tmode = 0; s->amode = 0; s->pvo = 12; s->vol = 0; s->dp = 0;
  s->cmp_pend = s->cmp_ok = s->tda_pend = s->end_flag = false; s->ninstr = 0;
  hal_esh_audio_mute(false); hal_fmode(0); esh_ports(s);
}
static inline void esh_timer_update(ESH *s) {
  uint32_t now = hal_micros(), per = esh_tick_us(s->timer);
  if ((int32_t)(now - s->next_tick) >= 0) { s->tf = true; s->next_tick += per * (((now - s->next_tick) / per) + 1); }
}
// length in words of the jump that follows (0 = the next instruction is not a jump)
static inline uint8_t esh_jump_len(uint16_t w) { uint8_t op = esh_b(2UL * w); return op <= 7 ? 1 : (op <= 10 ? 2 : 0); }

// decide whether the jump that is being executed is taken.  kind: 0 jmp, 1 cjc (timer flag), 2 cjp (playing)
static inline bool esh_gate(ESH *s, uint8_t kind) {
  if (s->tda_pend) { s->tda_pend = false; if (ESH_DAOPT) { s->cmp_pend = false; return false; } }
  if (s->cmp_pend) { s->cmp_pend = false; if (!s->cmp_ok) return false; }
  if (kind == 1) { esh_timer_update(s); return s->tf; }
  if (kind == 2) return hal_esh_audio_playing() != 0;
  return true;
}
static inline uint8_t esh_in(uint8_t latch, uint8_t status, uint8_t pins) { return (uint8_t)((latch & ~status) | (pins & status)) & 15; }

static inline void esh_events(ESH *s) {          // waveform control ports from the speech stream: output P3 / P4 (only pins configured as outputs are driven)
  uint8_t p3, p4, e = hal_esh_audio_take_events(&p3, &p4);
  if (e & 1) { s->P3 = p3 & 15; esh_p3_out(s); }
  if (e & 2) { s->P4 = p4 & 15; hal_p4_update(s->P4, s->P4S); }
}

static inline void esh_step(ESH *s) {
  esh_events(s);
  uint16_t at = s->pc; uint8_t op = esh_b(2UL * at), x = esh_b(2UL * at + 1);
  s->pc++; s->ninstr++;
  uint8_t n = x & 15, hi = (x >> 4) & 1, *M = s->M[s->rpage]; int16_t r;
  if (op <= 7) {                                                   // short jump inside the current 256-word page
    if (esh_gate(s, 0)) s->pc = (uint16_t)((at & 0xFF00) | (((uint16_t)(op & 7) << 5) | x));
    return;
  }
  if (op <= 10) {                                                  // long jumps: jmp / cjc / cjp, second word completes the 15-bit word address
    uint16_t w2 = esh_w(s->pc); s->pc++;
    if (esh_gate(s, op - 8)) s->pc = (uint16_t)(((uint16_t)(x & ESH_JUMP_HI) << 10) | w2);
    return;
  }
  if (op == 0x0D) {                                                // PLAY / DP section: 19-bit block number, 64 bytes per block
    uint32_t blk = ((uint32_t)esh_w(s->pc) << 5) | x; s->pc++;
    if ((s->tmode & 3) == 3) { s->dp = blk * 64UL; return; }       // table-read mode: only loads the data pointer
    uint32_t a = blk * 64UL; hal_esh_audio_start(a, (esh_b(a + 2) & 8) != 0); return;
  }
  if (op >= 0x10 && op <= 0x17) { M[n] = (uint8_t)(((op & 7) << 1) | hi); return; }    // MOV Mn,#d
  switch (op) {
    case 0x18:
      if (hi) { s->A &= M[n]; return; }                           // AND A,Mn
      switch (x) {
        case 2: if (s->sp) s->pc = s->stk[--s->sp]; return;      // RET
        case 3: hal_esh_audio_pause_toggle(); return;             // PAUSE
        case 4: {                                                  // CALL: the return address is the instruction after the jump that follows
          uint8_t l = esh_jump_len(s->pc);
          if (l) { if (s->sp == 4) { s->stk[0] = s->stk[1]; s->stk[1] = s->stk[2]; s->stk[2] = s->stk[3]; s->sp = 3; } s->stk[s->sp++] = (uint16_t)(s->pc + l); }
          return; }
        case 7: s->end_flag = true; return;                       // END
        case 9: hal_esh_audio_stop(); return;                     // STOP
        case 10: esh_timer_update(s); s->tf = false; return;      // RSTTF
        case 11: s->carry = 0; return;                            // RSTCF
      }
      return;                                                      // NOP / unused
    case 0x19: s->A = hi ? (s->A ^ M[n]) : (s->A | M[n]); return;
    case 0x1A:
      if (hi) { if (x <= 0x17) s->rpage = x & 7; return; }         // PAGEn
      switch (x) {
        case 0: esh_timer_update(s); s->A = (uint8_t)((s->carry << 3) | (s->tf << 2) | (hal_esh_audio_playing() << 1)); return;   // MOV A,STATUS
        case 1: s->A = hal_p1_read() & 15; return;
        case 2: s->A = esh_in(s->P2, s->P2S, hal_p2_read()); return;
        case 3: s->A = esh_in(s->P3, s->P3S, hal_p3_read()); return;
        case 4: s->A = s->P4 & 15; return;
        case 5: s->A = s->vol; return;
        case 7: s->A = hal_esh_audio_take_mark() & 15; return;    // MOV A,MARK (clears the mark)
        case 8: s->tda_pend = true; return;                       // TDAOPT
        case 10: { uint8_t c = (s->A >> 3) & 1; s->A = (uint8_t)(((s->A << 1) | s->carry) & 15); s->carry = c; return; }   // RLCA
        case 11: { uint8_t c = s->A & 1;        s->A = (uint8_t)((s->A >> 1) | (s->carry << 3)); s->carry = c; return; }    // RRCA
        case 12: s->dp += (uint32_t)(s->amode + 1) * 2; return;   // INCDP
        case 13: case 14: case 15: {                              // MOV A,DATAL / DATAM / DATAH
          uint16_t d = (uint16_t)(((uint16_t)esh_b(s->dp) << 5) | esh_b(s->dp + 1));
          s->A = (x == 13) ? (d & 15) : (x == 14) ? ((d >> 4) & 15) : ((d >> 8) & 3); return; }
      }
      return;
    case 0x1B:
      if (hi) { M[n] = s->A; return; }                            // MOV Mn,A
      switch (x) {
        case 0: s->timer = s->A & 3; s->tf = false; s->next_tick = hal_micros() + esh_tick_us(s->timer); return;   // MOV TIMER,A restarts the count
        case 1: s->cflag = s->A & 15; hal_esh_audio_mute((s->A & 2) != 0); return;   // bit1 = mute.  bit3 (voice flash on P3.3) is NOT emulated: P3.3 may drive a motor
        case 2: s->P2 = s->A; hal_p2_update(s->P2 & 15, s->P2S & 15); return;
        case 3: s->P3 = s->A; esh_p3_out(s); return;
        case 4: s->P4 = s->A; hal_p4_update(s->P4 & 15, s->P4S & 15); return;
        case 5: s->P5 = s->A; return;                             // port 5: no pins on this board
        case 6: s->pvo = s->A; return;
        case 7: s->tmode = s->A & 3; return;
        case 8: s->fmode = s->A; hal_fmode(s->A & 8); return;
        case 9: s->amode = s->A; return;
        case 10: s->P2S = s->A; hal_p2_update(s->P2 & 15, s->P2S & 15); return;
        case 11: s->P3S = s->A; esh_p3_out(s); return;
        case 12: s->P4S = s->A; hal_p4_update(s->P4 & 15, s->P4S & 15); return;
        case 13: s->rateh = s->A; esh_rate_apply(s); return;
        case 14: s->ratel = s->A; esh_rate_apply(s); return;
        case 15: s->vol = s->A & 7; hal_esh_audio_gain((uint8_t)(s->vol + 1)); return;
      }
      return;
    case 0x1C: if (hi) { s->A = n; return; } s->cmp_pend = true; s->cmp_ok = (s->A == n); return;                 // MOV A,#d | CAJE-compare A,#d
    case 0x1D: r = (int16_t)s->A + (hi ? -(int16_t)n : (int16_t)n);                                              // SUB A,#d | ADD A,#d
               if (hi) { if (r < 0) s->carry = 0; } else if (r > 15) s->carry = 1;
               s->A = (uint8_t)(r & 15); return;
    case 0x1E: if (hi) { s->A = M[n]; return; } s->cmp_pend = true; s->cmp_ok = (s->A == M[n]); return;             // MOV A,Mn | CAJE-compare A,Mn
    case 0x1F: r = (int16_t)s->A + (hi ? -(int16_t)M[n] : (int16_t)M[n]);                                        // SUB A,Mn | ADD A,Mn
               if (hi) { if (r < 0) s->carry = 0; } else if (r > 15) s->carry = 1;
               s->A = (uint8_t)(r & 15); return;
  }
  // unknown opcode: acts as NOP
}

// run forever (Arduino): handles END and the wake-up (wake vector = word 2, status/mark/timer reset, everything else kept)
static inline void esh_run(ESH *s) {
  for (;;) {
    esh_step(s);
    if (s->end_flag) {
      s->end_flag = false; s->sp = 0; hal_esh_audio_stop(); hal_fmode(0);        // END also clears the call stack
      if (!hal_esh_sleep_until_wake((uint8_t)s->P2S & 15, (uint8_t)s->P3S & 15, (s->fmode & 4) != 0)) return;
      hal_delay_us(ESH_WAKE_LATENCY_US); hal_fmode(s->fmode & 8);
      s->tf = false; s->timer = 0; s->next_tick = hal_micros() + esh_tick_us(0);        // wake-up: timer flag, TIMER and MARK reset, carry flag / RAM / port latches / FMODE are kept
      s->cflag &= 8; hal_esh_audio_mute(false); s->cmp_pend = s->tda_pend = false;
      (void)hal_esh_audio_take_mark();
      s->pc = 2;
    }
  }
}
