// SONiX SN67xxx (SN67006 / SN67040 class instruction set) CPU core + speech decoder - portable (AVR / PC).
// Instruction encodings: read from the Sonix02 .LST listings (see sonix_tools/SONIX_NOTES.txt).
// Speech decoder: verified against a 35.7 s test file (mean error 1.4 / 255).
// Image format: 6 bits per EPROM byte, ROM word = (b0<<6)|b1 (12 bits), word index = byte offset / 2.
// SN67090 / 120 / 168 class (P2..P5, no P1): different opcodes, taken from a real SN67168 compile (see sx90_step).  SN67268 / 340 (3-word PLAY) not covered.
// NOT covered: melody (RCODE), envelope registers, reading P4 / P5 (opcode unknown).
#pragma once
#include <stdint.h>

// ---------------- hardware abstraction (implemented by the sketch / PC test) ----------------
extern uint8_t  hal_rom_byte(uint32_t addr);               // one EPROM byte (main context)
extern uint32_t hal_micros(void);
extern uint8_t  hal_p1_read(void);                         // 4 pins, 1 = high
extern uint8_t  hal_p2_read(void);                         // actual pin level (also while driven)
extern uint8_t  hal_p3_read(void);
extern void     hal_p2_update(uint8_t latch, uint8_t status);   // status bit 1 = input (hi-Z)
extern void     hal_p3_update(uint8_t latch, uint8_t status);
extern void     hal_p4_update(uint8_t latch, uint8_t status);   // SN67090+ class only
extern void     hal_p5_update(uint8_t latch, uint8_t status);
extern void     hal_sx_audio_start(uint32_t word_addr);    // start speech at ROM word address
extern void     hal_sx_audio_stop(void);
extern void     hal_sx_audio_rate(uint8_t rate6);          // 6-bit RATE register: sample period = (56-RATE)*8 us
extern uint8_t  hal_sx_audio_playing(void);
extern uint8_t  hal_sx_audio_level(void);                  // last D/A value 0..255
extern bool     hal_sx_sleep_until_wake(void);             // END: sleep until an I/O pin changes; false = stop (PC test only)

#ifndef SX_FRA_THRESHOLD
#define SX_FRA_THRESHOLD 12      // |level-128| below this counts as "quiet" for MOV A,FRA1 bit2 (approximation, see README)
#endif
#define SX_TIMER_US 4096UL       // 9-bit timer, 8 us per count -> CF every 512 counts

struct SX {
  uint8_t  M[16][16];            // RAM pages 0..15, 16 nibbles each (a 67006 only has 4 pages)
  uint8_t  rpage;
  uint8_t  A;
  uint16_t pc;
  uint16_t stk[3];               // STK1..STK3: one return address each
  uint8_t  P2, P3, P2S, P3S;     // output latches / pull-down option registers
  bool     c90;                  // SN67090+ class image (END = 0x1F7 in the start-up code)
  uint8_t  P4, P5, P4S, P5S, mode, mode1;
  uint8_t  RH, RL;
  bool     cf; uint32_t next_cf; // timer flag
  bool     end_flag;
  uint8_t  env1, env2;
  uint32_t ninstr;
};

static inline uint16_t sx_word(uint16_t n) {
  return (uint16_t)(((uint16_t)(hal_rom_byte(2UL * n) & 63) << 6) | (hal_rom_byte(2UL * n + 1) & 63));
}
// P2/P3 pins: a latch bit of 1 drives the pin high, a latch bit of 0 releases it (pull-down resistor, readable as input)
static inline void sx_ports(SX *s) {
  hal_p2_update(s->P2 & 15, (uint8_t)(~s->P2) & 15);
  hal_p3_update(s->P3 & 15, (uint8_t)(~s->P3) & 15);
}
static inline uint8_t sx_rate(const SX *s) { return (uint8_t)(((s->RH & 3) << 4) | (s->RL & 15)); }
static inline void sx_reset(SX *s) {
  for (uint8_t p = 0; p < 16; p++) for (uint8_t i = 0; i < 16; i++) s->M[p][i] = 0;
  s->rpage = 0; s->A = 0; s->pc = 0; s->stk[0] = s->stk[1] = s->stk[2] = 0;
  s->P2 = s->P3 = 0; s->P2S = s->P3S = 0;
  s->c90 = false; s->P4 = s->P5 = s->P4S = s->P5S = s->mode = s->mode1 = 0;
  for (uint8_t i = 4; i < 16; i++) { uint16_t w = sx_word(i); if (w == 0x1F7) { s->c90 = true; break; } if (w == 0x0C0) break; }   // the start-up code ends its first stub with END: 0x0C0 (SN67006..060 class) or 0x1F7 (SN67090 class)
  s->RH = 2; s->RL = 3;                                  // the chip's start-up code sets RH=2, RL=3 (5952 Hz) before 'start'; same default here
  s->cf = false; s->next_cf = hal_micros() + SX_TIMER_US;
  s->end_flag = false; s->env1 = s->env2 = 0; s->ninstr = 0;
  hal_sx_audio_rate(sx_rate(s));
  sx_ports(s);
}
static inline void sx_timer_update(SX *s) {
  uint32_t now = hal_micros();
  if ((int32_t)(now - s->next_cf) >= 0) {
    s->cf = true;
    uint32_t n = (now - s->next_cf) / SX_TIMER_US + 1;
    s->next_cf += n * SX_TIMER_US;
  }
}
static inline uint16_t sx_addr(uint16_t w, uint16_t w2) { return (uint16_t)(((uint16_t)(w & 15) << 10) | (w2 & 0x3FF)); }
// PLAY address (ROM word address, sections are 32-word aligned): opcode bits 3:0 = A[13:10], word2 bits 9:5 = A[9:5], word2 bits 4:0 = A[18:14]
// (verified with a 9-section test on SN67090; the old 14-bit form is the special case A[18:14] = 0).  Without the top bits every sound beyond word 16383 played from the wrong place.
static inline uint32_t sx_play_addr(uint16_t w, uint16_t w2) {
  return ((uint32_t)(w & 15) << 10) | (w2 & 0x3E0) | ((uint32_t)(w2 & 0x1F) << 14);
}

// SN67090 / 120 / 168 class: opcodes that differ from the SN67006..060 class (all read from a real SN67168 listing, see README_SONIX.md).
// Returns true when it handled the instruction.  The rest (JMP/CALL/RET/PAGE/PLAY/CJP/CAJE/MOV m,#n/MOV a,m/XOR/OR/AND/MOV P2,A/MOV P3,A/MOV P2S,A/MOV RH,A/MOV A,P2/P3) is shared.
//   0x0F7 + 0x0FD = RSTC   0x0F7 + 0x0FB = RSTCF   0x0F7 + 0x10x + addr = CJC (3 words)   0x0FE STOP   0x1F7 END   0x1FF NOP   0x3CF INCA
//   0x17E P3S  0x17D P4S  0x17B P5S   0x1CE RL  0x1CD P4  0x1CB P5   0x1EE ENV1  0x1FE ENV2  0x1ED MODE1  0x1FD MODE  0x1EB SET4M
static inline bool sx90_step(SX *s, uint16_t w) {
  switch (w) {
    case 0x0F7: {
      uint16_t w2 = sx_word(s->pc + 1);
      if (w2 == 0x0FD)       { s->cf = false; s->next_cf = hal_micros() + SX_TIMER_US; s->pc += 2; return true; }   // RSTC
      if (w2 == 0x0FB)       { sx_timer_update(s); s->cf = false; s->pc += 2; return true; }                       // RSTCF
      if ((w2 & 0xFF0) == 0x100) { sx_timer_update(s); if (s->cf) s->pc = sx_addr(w2, sx_word(s->pc + 2)); else s->pc += 3; return true; }   // CJC
      s->pc++; return true; }
    case 0x0FE: hal_sx_audio_stop(); s->pc++; return true;                                   // STOP
    case 0x1F7: s->end_flag = true; s->pc++; return true;                                    // END
    case 0x1FF: s->pc++; return true;                                                        // NOP
    case 0x3CF: s->A = (s->A + 1) & 15; s->pc++; return true;                                // INCA
    case 0x17E: s->P3S = s->A & 15; s->pc++; return true;
    case 0x17D: s->P4S = s->A & 15; s->pc++; return true;
    case 0x17B: s->P5S = s->A & 15; s->pc++; return true;
    case 0x1CE: s->RL = s->A & 15; hal_sx_audio_rate(sx_rate(s)); s->pc++; return true;
    case 0x1CD: s->P4 = s->A & 15; hal_p4_update(s->P4 & 15, (uint8_t)(~s->P4) & 15); s->pc++; return true;
    case 0x1CB: s->P5 = s->A & 15; hal_p5_update(s->P5 & 15, (uint8_t)(~s->P5) & 15); s->pc++; return true;
    case 0x1EE: s->env1 = s->A; s->pc++; return true;
    case 0x1FE: s->env2 = s->A; s->pc++; return true;
    case 0x1ED: s->mode1 = s->A & 15; s->pc++; return true;                                  // clock / mode registers: stored only
    case 0x1FD: s->mode = s->A & 15; s->pc++; return true;
    case 0x1EB: s->pc++; return true;                                                        // SET4M
  }
  return false;
}

// execute one instruction
static inline void sx_step(SX *s) {
  uint16_t w = sx_word(s->pc);
  uint8_t *M = s->M[s->rpage];
  s->ninstr++;
  if (s->c90 && sx90_step(s, w)) return;
  switch (w & 0xFF0) {
    case 0x000: s->pc = sx_addr(w, sx_word(s->pc + 1)); return;                          // JMP
    case 0x010: s->stk[0] = s->pc + 2; s->pc = sx_addr(w, sx_word(s->pc + 1)); return;   // CALL1
    case 0x020: s->stk[1] = s->pc + 2; s->pc = sx_addr(w, sx_word(s->pc + 1)); return;   // CALL2
    case 0x030: s->stk[2] = s->pc + 2; s->pc = sx_addr(w, sx_word(s->pc + 1)); return;   // CALL3
    case 0x080: if (hal_sx_audio_playing()) s->pc = sx_addr(w, sx_word(s->pc + 1)); else s->pc += 2; return;   // CJP: branch while the play flag is set
    case 0x100: sx_timer_update(s); if (s->cf) s->pc = sx_addr(w, sx_word(s->pc + 1)); else s->pc += 2; return; // CJC: branch if the timer flag is set
    case 0x180: { uint32_t a = sx_play_addr(w, sx_word(s->pc + 1)); s->pc += 2; hal_sx_audio_start(a); return; }     // PLAY
    case 0x040: s->rpage = w & 15; s->pc++; return;                                      // PAGEn
    case 0x310: if (s->A == (w & 15))   s->pc = sx_addr(sx_word(s->pc + 1), sx_word(s->pc + 2)); else s->pc += 3; return;   // CAJE #n,label
    case 0x320: if (s->A == M[w & 15])  s->pc = sx_addr(sx_word(s->pc + 1), sx_word(s->pc + 2)); else s->pc += 3; return;   // CAJE m,label
    case 0x340: M[w & 15] = s->A; s->pc++; return;                                       // MOV m,a
    case 0x390: s->A = w & 15; s->pc++; return;                                          // MOV a,#n
    case 0x3A0: s->A = M[w & 15]; s->pc++; return;                                       // MOV a,m
    case 0x3D0: s->A ^= M[w & 15]; s->pc++; return;                                      // XOR a,m
    case 0x3E0: s->A |= M[w & 15]; s->pc++; return;                                      // OR a,m
    case 0x3F0: s->A &= M[w & 15]; s->pc++; return;                                      // AND a,m
  }
  if (w >= 0x200 && w < 0x300) { M[w & 15] = (w >> 4) & 15; s->pc++; return; }          // MOV m,#n  (0x200 | n<<4 | m)
  s->pc++;
  switch (w) {
    case 0x050: s->pc = s->stk[0]; return;                                               // RET1
    case 0x060: s->pc = s->stk[1]; return;                                               // RET2
    case 0x070: s->pc = s->stk[2]; return;                                               // RET3
    case 0x0C0: s->end_flag = true; return;                                              // END
    case 0x0C8: return;                                                                  // NOP
    case 0x0D0: case 0x0D8: s->A = 0; return;                                            // RCODE1/2 (melody table read: not modelled)
    case 0x0E0: hal_sx_audio_stop(); return;                                             // STOP
    case 0x0F0: sx_timer_update(s); s->cf = false; return;                               // RSTCF
    case 0x0F8: s->cf = false; s->next_cf = hal_micros() + SX_TIMER_US; return;          // RSTC: also clears the 9-bit counter
    case 0x140: s->P2 = s->A & 15; sx_ports(s); return;                                  // MOV P2,A
    case 0x150: s->P3 = s->A & 15; sx_ports(s); return;                                  // MOV P3,A
    case 0x160: s->P2S = s->A & 15; return;                                              // MOV P2S,A (pull-down strength only)
    case 0x170: s->P3S = s->A & 15; return;                                              // MOV P3S,A
    case 0x1C0: s->RL = s->A & 15; hal_sx_audio_rate(sx_rate(s)); return;                // MOV RL,A
    case 0x1D0: s->RH = s->A & 3;  hal_sx_audio_rate(sx_rate(s)); return;                // MOV RH,A
    case 0x1E0: s->env1 = s->A; return;                                                  // MOV ENV1,A (envelope: not modelled)
    case 0x1F0: s->env2 = s->A; return;                                                  // MOV ENV2,A
    case 0x38B: s->A = hal_p3_read() & 15; return;                                       // MOV A,P3
    case 0x38D: s->A = hal_p2_read() & 15; return;                                       // MOV A,P2
    case 0x38E: s->A = hal_p1_read() & 15; return;                                       // MOV A,P1
    case 0x3BE: {                                                                         // MOV A,FRA1: bit2 = voice level low (approximation used by the Easy 'flash with volume')
      int16_t d = (int16_t)hal_sx_audio_level() - 128; if (d < 0) d = -d;
      s->A = (hal_sx_audio_playing() && d >= SX_FRA_THRESHOLD) ? 0 : 4; return; }
    case 0x3BD: s->A = 0; return;                                                        // MOV A,FRA2
    case 0x3C0: s->A = (s->A + 1) & 15; return;                                          // INCA
  }
  // unknown opcode: acts as NOP
}

// run forever (Arduino): handles END / wake-up.  The wake vector is word 2 ("jmp trigger") as laid down by the Sonix start-up code.
static inline void sx_run(SX *s) {
  for (;;) {
    sx_step(s);
    if (s->end_flag) {
      s->end_flag = false;
      hal_sx_audio_stop();
      if (!hal_sx_sleep_until_wake()) return;
      s->pc = 2;
    }
  }
}

// ---------------- speech decoder (shared by the Mega ISR and the PC test) ----------------
// Word classes (bits 11:10): 00 pair 8*a,8*b | 01 pair 64+4a,64+4b | 10 pair 96+2a,96+2b | 11 single 2*(w&0x7F);  w >= 0xE00 = padding = end of section.
struct SXAudio { uint32_t ptr; uint8_t s2; bool have2; bool playing; uint8_t level; };
static inline void sxa_start(SXAudio *a, uint32_t word_addr) { a->ptr = word_addr; a->have2 = false; a->playing = true; }
// returns the next sample value; sets a->playing = false when the section ended (then returns the held level)
template <typename ROMRD>
static inline uint8_t sxa_next(SXAudio *a, ROMRD rd) {
  if (!a->playing) return a->level;
  if (a->have2) { a->have2 = false; a->level = a->s2; return a->level; }
  uint16_t w = (uint16_t)(((uint16_t)(rd(2UL * a->ptr) & 63) << 6) | (rd(2UL * a->ptr + 1) & 63));
  a->ptr++;
  uint8_t c = w >> 10;
  if (c == 3) {
    if (w >= 0xE00) { a->playing = false; return a->level; }
    a->level = (uint8_t)((w & 0x7F) << 1);
    return a->level;
  }
  uint8_t x = (w >> 5) & 31, y = w & 31;
  uint8_t base = (c == 0) ? 0 : (c == 1) ? 64 : 96, step = (c == 0) ? 8 : (c == 1) ? 4 : 2;
  a->level = (uint8_t)(base + step * x); a->s2 = (uint8_t)(base + step * y); a->have2 = true;
  return a->level;
}
