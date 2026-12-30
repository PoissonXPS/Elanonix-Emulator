// eSH / eSHS speech decoder (eDPCM and PCM sections) - portable (AVR / PC).
// Written from the documented section format, checked on PC against Elan eSH images
// (Clown Scary Skull, Club Cant Handle Me, Kesha Shaking Reaper: every eDPCM block decodes to exactly 256 samples).
//
// ROM bytes carry 5 data bits.  A ROM word is 10 bits = (byte0 << 5) | byte1, sections start at a multiple of 64 bytes.
// eDPCM section:  a block = 2 words (absolute start sample + header: mark nibble and step-index cap), then 4-bit codes.
//                 5 codes sit in 2 words: c0 = w0[3:0], c1 = w0[7:4], c2 = w1[3:0], c3 = w1[7:4], c4 = w0[9:8] | w1[9:8] << 2.
//                 code = sign(bit3) + 3-bit magnitude, magnitude 7 is extended by the next code, code 8 ("-0") is an escape followed by a command code.
//                 sample = clamp(sample +/- magnitude * (index + 1), 0, 1023); the index then follows the step law in esha_next_index().
// PCM section:    first word = absolute sample, second word = header, then one 10-bit sample per word, word 0 introduces a control word.
#pragma once
#include <stdint.h>

#ifndef ESH_FOSC_HZ
#define ESH_FOSC_HZ 2000000UL      // oscillator the sample-rate codes refer to (eSH IDE options 1.5 / 2 / 4 MHz)
#endif

struct ESHAudio {
  uint32_t pos;                    // byte address of the next code group (eDPCM) / next word (PCM)
  uint16_t g0, g1;                 // the two words of the current 5-code group
  uint8_t  cnt;                    // next code in the group, 0..4
  bool     gv;                     // group words loaded
  bool     pcm;                    // section type
  bool     nb;                      // a block start (absolute sample + header) is due
  int16_t  cur;                    // current 10-bit sample
  uint8_t  idx, cap;               // step index and its cap (from the block header)
  uint16_t sil;                    // silent samples still to emit
  uint8_t  level;                  // last D/A value, 0..255
  volatile bool    playing, paused;
  volatile uint8_t mark;           // waveform mark seen in the stream (cleared by the CPU when read)
  volatile uint8_t p3v, p4v, ev;   // waveform control ports; ev bit0 = P3 changed, bit1 = P4 changed
};

static inline uint16_t esha_unscramble(uint16_t d) {      // 10-bit stored sample -> sample value: bits 3:0 | bit8 -> bit4 | bits 7:4 -> 8:5 | bit9
  return (uint16_t)((d & 0x00F) | ((d & 0x100) >> 4) | ((d & 0x0F0) << 1) | (d & 0x200));
}
// Step law: next index after a code of magnitude m (0..7) from index r.  Closed forms fitted exactly to the 32 x 8 table of the chip.
static inline uint8_t esha_next_index(uint8_t r, uint8_t m) {
  static const uint8_t P[8] = {7, 7, 15, 15, 5, 15, 19, 3};
  static const uint8_t Q[8] = {0, 0, 2, 2, 1, 10, 14, 2};
  static const uint8_t S[8] = {3, 3, 4, 4, 2, 3, 3, 0};   // divisor = 1 << S
  uint16_t v = (uint16_t)((uint16_t)P[m] * (uint16_t)r) + Q[m];   // 8 x 8 -> 16 bit: one MUL on AVR
  v >>= S[m];
  return v > 31 ? 31 : (uint8_t)v;
}

// Four consecutive ROM bytes -> two 10-bit words.  A hardware port may define ESHA_READ4(a, buf, rd) to read them faster than 4 single reads.
#ifndef ESHA_READ4
#define ESHA_READ4(a, b, rd) do { (b)[0] = rd(a); (b)[1] = rd((a) + 1); (b)[2] = rd((a) + 2); (b)[3] = rd((a) + 3); } while (0)
#endif
#ifndef ESHA_READ4V                       // same, for block headers (absolute sample + mark nibble): a hardware port may verify these more strictly
#define ESHA_READ4V ESHA_READ4
#endif
template <class RD> static inline void esha_load4(uint32_t a, uint16_t &w0, uint16_t &w1, RD rd, bool verified = false) {
  uint8_t b[4]; if (verified) ESHA_READ4V(a, b, rd); else ESHA_READ4(a, b, rd);
  w0 = (uint16_t)(((uint16_t)(b[0] & 31) << 5) | (b[1] & 31)); w1 = (uint16_t)(((uint16_t)(b[2] & 31) << 5) | (b[3] & 31));
}
template <class RD> static inline uint16_t esha_word(uint32_t a, RD rd) { return (uint16_t)(((uint16_t)(rd(a) & 31) << 5) | (rd(a + 1) & 31)); }

static inline void esha_start(ESHAudio *a, uint32_t addr, bool pcm) {   // call with interrupts off on AVR
  a->pos = addr; a->cnt = 0; a->gv = false; a->pcm = pcm; a->nb = true; a->sil = 0; a->idx = 0; a->cap = 0;
  a->paused = false; a->playing = true;
}
static inline void esha_stop(ESHAudio *a) { a->playing = false; a->paused = false; }

template <class RD> static inline uint8_t esha_code(ESHAudio *a, RD rd) {
  if (!a->gv) { esha_load4(a->pos, a->g0, a->g1, rd); a->gv = true; }
  uint8_t c;
  switch (a->cnt) {
    case 0:  c = a->g0 & 15; break;
    case 1:  c = (a->g0 >> 4) & 15; break;
    case 2:  c = a->g1 & 15; break;
    case 3:  c = (a->g1 >> 4) & 15; break;
    default: c = (uint8_t)(((a->g0 >> 8) & 3) | (((a->g1 >> 8) & 3) << 2)); break;
  }
  if (++a->cnt == 5) { a->cnt = 0; a->pos += 4; a->gv = false; }
  return c;
}
static inline void esha_event(ESHAudio *a, uint8_t cmd, uint8_t arg) {   // mark / port events shared by both section types
  switch (cmd) {
    case 5: case 9:             a->mark = arg; break;
    case 6: case 0xA: case 0xE: a->p3v = arg; a->ev |= 1; break;
    case 7: case 0xB: case 0xF: a->p4v = arg; a->ev |= 2; break;
  }
}

// next D/A value (0..255).  When the section ends, playing becomes false and the last value is held.
template <class RD> static inline uint8_t esha_next(ESHAudio *a, RD rd) {
  if (!a->playing || a->paused) return a->level;
  if (a->sil) { a->sil--; a->level = 128; return 128; }
  for (uint8_t guard = 0; guard < 48; guard++) {
    if (a->pcm) {
      if (a->nb) {                                              // start sample + header word
        uint16_t w0, w1; esha_load4(a->pos, w0, w1, rd, true); a->cur = (int16_t)esha_unscramble(w0); a->mark = w1 & 15;
        a->pos += 4; a->nb = false; a->level = (uint8_t)(a->cur >> 2); return a->level;
      }
      uint16_t w = esha_word(a->pos, rd);
      if (w) { a->pos += 2; a->cur = (int16_t)esha_unscramble(w); a->level = (uint8_t)(a->cur >> 2); return a->level; }
      uint16_t c = esha_word(a->pos + 2, rd); uint8_t cmd = c & 15, arg = (c >> 4) & 15; a->pos += 4;
      if (cmd == 0) { a->playing = false; return a->level; }
      esha_event(a, cmd, arg);
      if (cmd >= 4 && cmd <= 7) { a->sil = 255; a->cur = 512; a->level = 128; return 128; }
      continue;
    }
    if (a->nb) {                                                // eDPCM block start
      uint16_t w, h; esha_load4(a->pos, w, h, rd, true);
      a->cur = (int16_t)esha_unscramble(w); a->cap = (uint8_t)(((h >> 4) & 15) | ((h >> 5) & 16)); a->mark = h & 15;
      a->pos += 4; a->cnt = 0; a->gv = false; a->nb = false;           // the step index is NOT reset here: it carries over from the previous block (only a section start or a silence escape resets it)
      a->level = (uint8_t)(a->cur >> 2); return a->level;
    }
    uint8_t c = esha_code(a, rd);
    if (c == 8) {                                               // escape + command
      uint8_t cmd = esha_code(a, rd);
      if (cmd == 0) { a->playing = false; return a->level; }
      if (cmd == 8) {                                           // next block starts on the next word boundary
        if (a->cnt >= 3) a->pos += 4; else if (a->cnt >= 1) a->pos += 2;
        a->cnt = 0; a->gv = false; a->nb = true; continue;
      }
      if (cmd >= 4 && cmd <= 7) {
        uint8_t arg = (cmd == 4) ? 0 : esha_code(a, rd);
        esha_event(a, cmd, arg); a->cur = 512; a->idx = 0; a->sil = 255; a->level = 128; return 128;
      }
      if (cmd == 0xE || cmd == 0xF) { esha_event(a, cmd, esha_code(a, rd)); continue; }
      return a->level;                                          // unknown command: hold
    }
    uint8_t m = c & 7;
    if (m == 7) m = (uint8_t)(7 + esha_code(a, rd));
    uint8_t i1 = (uint8_t)(a->idx + 1);                          // step = magnitude * (index + 1), at most 22 * 32: an 8 x 8 -> 16 bit MUL, no library call
    uint16_t dl = (uint16_t)((uint16_t)m * (uint16_t)i1);
    int16_t v = (c & 8) ? (int16_t)(a->cur - (int16_t)dl) : (int16_t)(a->cur + (int16_t)dl);
    a->cur = v < 0 ? 0 : v > 1023 ? 1023 : v;
    uint8_t ni = esha_next_index(a->idx, m > 7 ? 7 : m);
    a->idx = ni > a->cap ? a->cap : ni;
    a->level = (uint8_t)(a->cur >> 2); return a->level;
  }
  a->playing = false; return a->level;                          // runaway guard
}

// RATE register -> sample period.  The 7-bit RATE code ((RATEH & 7) << 4 | RATEL) is a state of the same 7-bit LFSR the EM55 uses
// (start 0x20, next = (x >> 1) | ((x ^ (x >> 1)) & 1) << 6); position p in that sequence gives f = Fosc / 4 / (127 - p), valid for p <= 111.
// returns 127 - p (a divider 16..127), or 0 for an unusable code.
static inline uint8_t esha_rate_div(uint8_t code) {
  uint8_t x = 0x20; code &= 0x7F;
  for (uint8_t p = 0; p <= 111; p++) { if (x == code) return (uint8_t)(127 - p); x = (uint8_t)((x >> 1) | (((x ^ (x >> 1)) & 1) << 6)); }
  return 0;
}
