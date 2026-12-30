// EM55000/SN67xxx/eSH Multi Eprom emulator for Arduino Mega 2560 
//VERSION 1.0.0 BUILD DATE 2026-12-26
#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/sleep.h>
#include <avr/wdt.h>
#include "em55core.h"
#include "sonixcore.h"     // SONiX SN67xxx mode (see README_SONIX.md)
#include "eprom_multi.h"    // 1 / 2 / 4 EPROMs (/CE1../CE4)
static inline void eprom_read4_chk(uint32_t a, uint8_t *b);   // fast 4-byte read for the eSH decoder (defined below)
static inline void eprom_read4_fast(uint32_t a, uint8_t *b);
#define ESHA_READ4(a, b, rd) eprom_read4_fast((a), (b))      // regular code groups: one extra sample of the first byte
#define ESHA_READ4V(a, b, rd) eprom_read4_chk((a), (b))      // block headers: the whole group is read twice
#include "eshcore.h"       // Elan eSH / eSHS mode (see README_ESH.md)
#define OUTPUTS_ENABLED 1       // test switch: 0 = never touch the P2/P3/P4 output pins (to see if the output changes disturb the audio)
#define END_BY_RUN 0            // 0 = a sound ends at its header-0x0B block (padding inside that block is dropped); a run of 0x1F samples elsewhere is real audio (Dancing Hamsters has runs of 63 in the middle of sounds).  1 = also stop on any run of 10 x 0x1F (only for ROMs without 0x0B markers)
#define HOLD_LEVEL 1            // 1 = between sounds the D/A keeps its last value (guide: STOP2 keeps the final value) instead of jumping to mid-level: avoids a click/stutter at every section boundary

//please like put pull down resistors everywhere that be cool :3
// EPROM data  D0..D7  -> PORTA  = Mega pins 22..29 (D0=22 ... D7=29)
// EPROM A0..A7        -> PORTC  = Mega pins 37..30 (A0=37 ... A7=30)
// EPROM A8..A15       -> PORTL  = Mega pins 49..42 (A8=49 ... A15=42)
// EPROM A16..A19      -> PORTK low nibble = Mega pins A8..A11 (62,63,64,65)
// EPROM /CE1 -> pin 38, /OE -> pin 39 (driven low).  With ONE EPROM you may also just wire both to GND.
// NUMBER OF EPROMs (read once at power-up; works in EM55, SONiX and eSH mode).  Active HIGH with 10k pull-downs (or MODE_ACTIVE_LOW):
//   none = 1 EPROM     pin 60 (A6) high = 2 EPROMs  (/CE1 = pin 38, /CE2 = pin 2)     pin 61 (A7) high = 4 EPROMs  (/CE3 = pin 3, /CE4 = pin 5)
//   Chip k holds bytes k*SIZE ... (k+1)*SIZE-1 (SIZE from the type pins: 64 K / 512 K / 1 MB) = what SONiX SPLIT writes (.BN1, .BN2, ...).
//   Address lines A0..A19, data and /OE are shared by all chips.  With 2 or 4 EPROMs do NOT tie any /CE to GND.
// P2.0..P2.3 inputs (active HIGH, add 10k pull-downs) -> pins 66,67,68,69 (= A12..A15, PORTK upper nibble; they can wake the Mega from sleep)
// P3.0..P3.3 outputs                                    -> pins 6,7,8,9
// EPROM type select (active HIGH, add 10k pull-downs): pin 40 = 27C512, pin 41 = 27C4001, pin 50 = 27C801.  None = 27C4001.
//   (define MODE_ACTIVE_LOW before this line to select by jumper to GND instead, using the internal pull-ups)
// Audio PWM out (needs RC filter + series cap)         -> pin 11 (OC1A)
// CPU MODE (read once at power-up).  Active HIGH with 10k pull-downs (or define MODE_ACTIVE_LOW):
//   pin 58 (A4) high = force SONiX mode      pin 59 (A5) high = force EM55 mode      BOTH high = force eSH/eSHS mode
//   both open = AUTO: an image that starts with the eSH signature (5-bit bytes 08 00 00 04) -> eSH, else any EPROM byte > 31 in the first 1 KB -> SONiX, else EM55
// eSH mode uses the same pins as EM55/SONiX: P1 = 53,52,51,10   P2 = 66..69   P3 = 6..9   P4 = 54..57   audio PWM = pin 11.
// SONiX mode uses the same pins: P1 = 53,52,51,10   P2 = 66..69 (I/O)   P3 = 6..9 (I/O).  A port bit written 1 drives the pin high, written 0 releases it (input, needs the 10k pull-down).
// Port 1 polarity.  The boot library expects P1 = 15 when idle (any other value can enter the factory self-test) and BootyShakers
// leaves its P2 scan lines LOW while asleep, so the original keys are almost certainly ACTIVE LOW: P1 pulled up, a key connects a row to a low P2 line.
#ifndef P1_PULLUP
#define P1_PULLUP 0   // 0 = external 10k pull-downs, button to 5V (idle P1 = 0).  1 = internal pull-ups (idle P1 = 15): in simulation BootyShakers then runs its sound loop with NO key pressed
#endif
const uint8_t P3_PINS[4] = {6, 7, 8, 9};
const uint8_t P4_PINS[4] = {54, 55, 56, 57};      // P4.0..P4.3 = Mega A0..A3 (BootyShakers drives Port 4)
const uint8_t P5_PINS[4] = {14, 15, 16, 17};      // P5.0..P5.3 (SONiX SN67090 class, output only here; no wake-up from P4/P5)

// ---- EPROM bus ---------------------------------------------------------------------------
static uint8_t k_mask = 0x07;                 // which of A16..A19 are driven (set from the type-select pins)
static uint8_t k_hi = 0;                      // PORTK bits held HIGH (27C2001: pin 31 is /PGM, it must be high, so PK2 = 1)
#define ROM_SETTLE_CYCLES 8                   // CPU cycles (62.5 ns each) between changing the address and reading the data: 8 = 500 ns.  Raise it (12, 16) for a slow EPROM / long wires.
static volatile uint16_t a_rderr = 0;         // eSH mode: ROM reads that did not agree with a second read of the same byte (bus noise / marginal timing)
static bool rom_verify = false;               // eSH mode: code fetches read each byte twice
// /CE1 = pin 38 = PD7, /CE2 = pin 2 = PE4, /CE3 = pin 3 = PE5, /CE4 = pin 5 = PE3
static uint8_t ce_cur = 0xFF;                 // chip whose /CE is low now (0xFF = none)
static inline void ce_select(uint8_t c) {
  if (c == ce_cur) return;
  ce_cur = c;
  PORTD |= 0x80; PORTE |= 0x38;                                    // release every /CE first ...
  if (c == 0) PORTD &= ~0x80; else if (c == 1) PORTE &= ~0x10; else if (c == 2) PORTE &= ~0x20; else PORTE &= ~0x08;   // ... then enable the new one
}
static void ce_standby(void) { PORTD |= 0x80; PORTE |= 0x38; ce_cur = 0xFF; digitalWrite(39, HIGH); }   // all EPROMs in standby, /OE high
static void ce_active(void) { digitalWrite(39, LOW); if (ce_n == 1) { PORTD &= ~0x80; ce_cur = 0; } }    // one EPROM: /CE1 low; several: the next read selects its chip
static inline uint8_t eprom_read_raw(uint32_t a) {
  if (ce_n > 1) ce_select(ce_chip(a));
  PORTC = (uint8_t)a; PORTL = (uint8_t)(a >> 8);
  PORTK = (PORTK & 0xF0) | (((a >> 16) & k_mask) | k_hi);
  __builtin_avr_delay_cycles(ROM_SETTLE_CYCLES);
  return PINA;
}
static inline uint8_t rom_read_atomic(uint32_t a) { uint8_t sreg = SREG; cli(); uint8_t v = eprom_read_raw(a); SREG = sreg; return v; }
uint8_t hal_rom_byte(uint32_t a) {          // called by the CPU core (main context)
  uint8_t v = rom_read_atomic(a);
  if (rom_verify) {                          // a wrong opcode makes the emulated program run away, so check every code byte: 2 reads must agree, else majority of 3
    uint8_t w = rom_read_atomic(a);          // (separate short interrupt-off sections: the sample interrupt is never held off for long)
    if (w != v) { a_rderr++; uint8_t x = rom_read_atomic(a); v = (x == w) ? w : x; }
  }
  return v;
}
#define DEBUG_TRACE 1                       // prints PLAY/STOP/END/P1 events with time; set to 0 once it works
#if DEBUG_TRACE
static uint8_t tr_last_play = 0, tr_last_p1 = 0xFF;
#define TR(...) do { Serial.print(millis()); Serial.print(' '); __VA_ARGS__; Serial.println(); } while (0)
#endif
#if DEBUG_TRACE
static void trace_poll(void);
#endif
uint32_t hal_micros(void) {
#if DEBUG_TRACE
  trace_poll();
#endif
  return micros();
}
void hal_delay_us(uint32_t us) { delayMicroseconds(us); }
uint8_t hal_p2_read(void) { return (PINK >> 4) & 15; }
uint8_t hal_p3_read(void) { return (PINH >> 3) & 15; }      // P3.0..P3.3 = pins 6,7,8,9 = PH3..PH6
// Port 1 inputs: P1.0..P1.3 = Mega pins 53,52,51,10 = PB0,PB1,PB2,PB4 (external 10k pull-downs; they wake the Mega from sleep)
uint8_t hal_p1_read(void) {
  uint8_t b = PINB, v = (b & 7) | ((b >> 1) & 8);
#if DEBUG_TRACE
  if (v != tr_last_p1) { tr_last_p1 = v; TR(Serial.print(F("P1 read = ")); Serial.print(v)); }
#endif
  return v;
}
#if DEBUG_TRACE
static uint8_t tr_last_p2 = 0xFF, tr_last_p3 = 0xFF;
#endif
void hal_p2_update(uint8_t latch, uint8_t status) {
#if DEBUG_TRACE
  { uint8_t v = (uint8_t)(latch & ~status & 15); if (v != tr_last_p2) { tr_last_p2 = v; TR(Serial.print(F("P2 out = ")); Serial.print(v, BIN)); } }
#endif
  if (!OUTPUTS_ENABLED) return;   // P2 = PK4..PK7, input (hi-Z) or driven output
  uint8_t dir = (uint8_t)(~status & 15) << 4, lat = (uint8_t)(latch & 15) << 4;
  uint8_t sr = SREG; cli();
  PORTK = (PORTK & ~dir & 0xF0) | (lat & dir) | (PORTK & 0x0F);   // set the level first ...
  DDRK = (DDRK & 0x0F) | dir;                                       // ... then the direction (no pull-up on inputs)
  SREG = sr;
}
static uint8_t p3_latch = 0, p3_status = 15;
static bool ir_req = false;
// FMODE.IRf: P3.2 (pin 8 = OC4C) outputs a 38 kHz square wave while P3.2 is an output (P3S bit2 = 0).
static void ir_apply(void) {
  if (ir_req && !(p3_status & 4)) { OCR4A = 209; OCR4C = 0; TCNT4 = 0; TCCR4A = _BV(COM4C0); TCCR4B = _BV(WGM42) | _BV(CS40); }
  else { TCCR4B = 0; TCCR4A = 0; }
}
void hal_fmode(uint8_t f) {
  ir_req = (f & 8) != 0; ir_apply();
  // FMODE.Voice2f (P3.3 LED "flash with volume") is NOT emulated on purpose: P3.3 is HAT DOWN in the Peppermint project.
}
void hal_p4_update(uint8_t latch, uint8_t status) {
  if (!OUTPUTS_ENABLED) return;
  for (uint8_t i = 0; i < 4; i++) {
    if ((status >> i) & 1) { digitalWrite(P4_PINS[i], LOW); pinMode(P4_PINS[i], INPUT); }
    else { digitalWrite(P4_PINS[i], (latch >> i) & 1); pinMode(P4_PINS[i], OUTPUT); }
  }
}
void hal_p5_update(uint8_t latch, uint8_t status) {
  if (!OUTPUTS_ENABLED) return;
  for (uint8_t i = 0; i < 4; i++) {
    if ((status >> i) & 1) { digitalWrite(P5_PINS[i], LOW); pinMode(P5_PINS[i], INPUT); }
    else { digitalWrite(P5_PINS[i], (latch >> i) & 1); pinMode(P5_PINS[i], OUTPUT); }
  }
}
void hal_p3_update(uint8_t latch, uint8_t status) {
#if DEBUG_TRACE
  { uint8_t v = (uint8_t)(latch & ~status & 15); if (v != tr_last_p3) { tr_last_p3 = v; TR(Serial.print(F("P3 out = ")); Serial.print(v, BIN)); } }
#endif
  if (!OUTPUTS_ENABLED) return;
  p3_latch = latch; p3_status = status;
  for (uint8_t i = 0; i < 4; i++) {
    if ((status >> i) & 1) { digitalWrite(P3_PINS[i], LOW); pinMode(P3_PINS[i], INPUT); }   // input / hi-Z, no pull-up
    else { digitalWrite(P3_PINS[i], (latch >> i) & 1); pinMode(P3_PINS[i], OUTPUT); }
  }
  ir_apply();
}

// ---- audio: Timer3 = sample clock, Timer1 = 8-bit PWM on pin 11 -----------------------------
static volatile bool     a_play = false, a_pause = false, a_mute = false;
static volatile uint32_t a_ptr;
static uint8_t  a_pos, a_exp, a_fill, a_run, a_ri, a_vol = 15, a_endblk;
static uint8_t  a_ring[10];
static volatile uint8_t a_rate_state = 0x0D;

static uint16_t rate_ocr(uint8_t st) {           // LFSR state -> Timer3 compare value
  uint8_t x = 32; uint8_t k = 0;
  while (x != (st & 0x7f) && k < 127) { x = (x >> 1) | (((x ^ (x >> 1)) & 1) << 6); k++; }
  float hz = (k < 127) ? 149138.0f / (127 - k) : 13560.0f;
  return (uint16_t)(F_CPU / hz - 1);
}
void hal_audio_rate(uint8_t st) { uint16_t o = rate_ocr(st); uint8_t sr = SREG; cli(); OCR3A = o; SREG = sr; }
void hal_audio_volume(uint8_t v) { a_vol = v & 15; }
void hal_audio_start(uint32_t off) {
#if DEBUG_TRACE
  TR(Serial.print(F("PLAY2 @0x")); Serial.print(off, HEX));
#endif
  uint8_t sr = SREG; cli();
  a_ptr = off; a_pos = 0; a_fill = 0; a_run = 0; a_ri = 0; a_endblk = 0; a_pause = false; a_play = true;
  SREG = sr;
}
void hal_audio_stop(void) {
#if DEBUG_TRACE
  if (a_play) TR(Serial.print(F("STOP (ROM)")));
#endif
  a_play = false; if (!HOLD_LEVEL) OCR1A = 128; }
void hal_audio_mute(bool m) { a_mute = m; }
void hal_audio_pause_toggle(void) { a_pause = !a_pause; }
uint8_t hal_audio_playing(void) { return a_play ? 1 : 0; }
// ---- SONiX speech engine (same Timer3 sample clock / Timer1 PWM) ----------------------------
static bool sx_mode = false;
static SXAudio sxa;                              // touched only by the sample ISR (and by start/stop with interrupts off)
static volatile bool    sx_pf = false;           // play flag seen by the CPU core
static volatile uint8_t sx_level = 128;
void hal_sx_audio_rate(uint8_t r) {              // sample period = (56 - RATE) * 8 us = (56-RATE)*128 cycles
  if (r > 51) r = 51;                            // chip range is 2.5..20 kHz
  uint16_t o = (uint16_t)(56 - r) * 128U - 1; uint8_t sr = SREG; cli(); OCR3A = o; SREG = sr;
}
void hal_sx_audio_start(uint32_t a) {
#if DEBUG_TRACE
  TR(Serial.print(F("SONIX PLAY word 0x")); Serial.print(a, HEX));
#endif
  uint8_t sr = SREG; cli(); sxa_start(&sxa, a); sx_pf = true; SREG = sr;
}
void hal_sx_audio_stop(void) { uint8_t sr = SREG; cli(); sxa.playing = false; sx_pf = false; SREG = sr; }   // the D/A keeps its last value
uint8_t hal_sx_audio_playing(void) { return sx_pf; }
uint8_t hal_sx_audio_level(void) { return sx_level; }
static inline void sx_audio_tick(void) {
  if (!sxa.playing) return;
  uint8_t v = sxa_next(&sxa, eprom_read_raw);
  if (sxa.playing) { OCR1A = v; sx_level = v; } else sx_pf = false;     // section end (0xE00 padding): the last level stays
}

// ROM bus health check (eSH mode): the first byte of every 4-byte group is sampled twice; a difference means the data bus was not
// stable when read (noise, supply dip, slow EPROM or long wires).  Counted in a_rderr and printed by the trace.
// Four consecutive bytes: the upper address lines are set once and only the low byte is stepped (about 4x cheaper than 4 single reads).
static inline void eprom_read4_raw(uint32_t a, uint8_t *b) {
  uint8_t lo = (uint8_t)a, mid = (uint8_t)(a >> 8), hi = ((uint8_t)(a >> 16) & k_mask) | k_hi;
  if (ce_n > 1) ce_select(ce_chip(a));
  PORTK = (PORTK & 0xF0) | hi; PORTL = mid;
  for (uint8_t i = 0; i < 4; i++) {
    PORTC = lo;
    __builtin_avr_delay_cycles(ROM_SETTLE_CYCLES);
    b[i] = PINA;
    if (++lo == 0) { uint32_t n = (a | 0xFF) + 1; mid = (uint8_t)(n >> 8); PORTK = (PORTK & 0xF0) | (((uint8_t)(n >> 16) & k_mask) | k_hi); PORTL = mid; if (ce_n > 1) ce_select(ce_chip(n)); }
  }
}
// Read twice; if the two reads differ the bus was unstable (counted in a_rderr): read a third time and take it for the bytes that differ.
static inline void eprom_read4_chk(uint32_t a, uint8_t *b) {
  uint8_t c[4]; eprom_read4_raw(a, b); eprom_read4_raw(a, c);
  if (b[0] != c[0] || b[1] != c[1] || b[2] != c[2] || b[3] != c[3]) {
    a_rderr++; uint8_t d[4]; eprom_read4_raw(a, d);
    for (uint8_t i = 0; i < 4; i++) if (b[i] != c[i]) b[i] = d[i];
  }
}
static inline void eprom_read4_fast(uint32_t a, uint8_t *b) {
  eprom_read4_raw(a, b);
  uint8_t w = eprom_read_raw(a);                 // second sample of the first byte: a difference = unstable data bus
  if (w != b[0]) { a_rderr++; b[0] = eprom_read_raw(a); }
}
static inline uint8_t eprom_read_chk(uint32_t a) { return eprom_read_raw(a); }

// ---- Elan eSH / eSHS speech engine (same Timer3 sample clock / Timer1 PWM) -------------------
static uint8_t cpu_mode = 0;                     // 0 = EM55, 1 = SONiX, 2 = eSH
static ESHAudio ea;                              // touched only by the sample ISR (and by start/stop with interrupts off)
static volatile uint8_t ea_gain = 8;             // 1..8, only changed after the program writes VOL
static volatile bool    ea_mute = false;
void hal_esh_audio_start(uint32_t a, bool pcm) {
#if DEBUG_TRACE
  TR(Serial.print(F("ESH PLAY byte 0x")); Serial.print(a, HEX); Serial.print(pcm ? F(" PCM") : F(" eDPCM")));
#endif
  uint8_t sr = SREG; cli(); esha_start(&ea, a, pcm); SREG = sr;
}
void hal_esh_audio_stop(void) { uint8_t sr = SREG; cli(); esha_stop(&ea); SREG = sr; }       // the D/A keeps its last value
void hal_esh_audio_pause_toggle(void) { if (ea.playing) ea.paused = !ea.paused; }
void hal_esh_audio_rate(uint8_t code) {          // sample period = 4 * divider / Fosc  (see esha_rate_div)
  uint8_t d = esha_rate_div(code); if (!d) return;
  uint16_t o = (uint16_t)((F_CPU / ESH_FOSC_HZ) * 4UL * d - 1); uint8_t sr = SREG; cli(); OCR3A = o; SREG = sr;
}
void hal_esh_audio_gain(uint8_t g) { ea_gain = g; }
void hal_esh_audio_mute(bool m) { ea_mute = m; }
uint8_t hal_esh_audio_playing(void) { return ea.playing ? 1 : 0; }
uint8_t hal_esh_audio_take_mark(void) { uint8_t m = ea.mark; ea.mark = 0; return m; }
uint8_t hal_esh_audio_take_events(uint8_t *p3, uint8_t *p4) {
  if (!ea.ev) return 0;
  uint8_t sr = SREG; cli(); uint8_t e = ea.ev; ea.ev = 0; *p3 = ea.p3v; *p4 = ea.p4v; SREG = sr; return e;
}
// The PWM value is written FIRST, at a fixed instant after the timer event, and the NEXT sample is decoded afterwards.
// Decoding takes 14..61 us depending on the sample (a ROM group load costs 4 reads); writing the value at the end of the ISR
// made the output timing jitter by that much and added a rough, buzzing noise.  The cost is one sample (72 us) of delay.
static uint8_t ea_out = 128;                     // value written at the next tick
static inline void esh_audio_tick(void) {
  OCR1A = ea_out;
  if (!ea.playing) return;
  uint8_t v = esha_next(&ea, eprom_read_chk);
  if (ea.paused) return;
  int16_t o = 128 + ((((int16_t)v - 128) * (int16_t)ea_gain) >> 3);
  ea_out = ea_mute ? 128 : (uint8_t)o;
}

static volatile uint16_t a_lat = 0;     // worst sample-interrupt start delay since the last check, in 16 MHz cycles
#if DEBUG_TRACE
static void trace_poll(void) {
  { uint8_t sr = SREG; cli(); uint16_t l = a_lat; a_lat = 0; SREG = sr;
    if (l > 480) TR(Serial.print(F("ISR LATE ")); Serial.print(l / 16); Serial.print(F(" us"))); }
  { static uint16_t last_err = 0; static uint32_t last_ms = 0; uint16_t e = a_rderr;
    if (e != last_err && millis() - last_ms > 500) { last_err = e; last_ms = millis(); TR(Serial.print(F("ROM READ MISMATCH, total ")); Serial.print(e)); } }
  if ((uint8_t)a_play != tr_last_play) { tr_last_play = a_play; TR(Serial.print(a_play ? F("audio running") : F("audio ended (decoder)"))); }
}
#endif

static volatile uint16_t a_overruns = 0;           // sample interrupts that arrived before the previous one finished
static inline void audio_tick() {
  if (cpu_mode == 2) { esh_audio_tick(); return; }
  if (sx_mode) { sx_audio_tick(); return; }
  if (!a_play) return;
  if (a_pause) { OCR1A = 128; return; }
  uint32_t p = a_ptr;
  if (a_pos == 0) { uint8_t h = eprom_read_raw(p++); a_exp = h & 7; a_endblk = ((h & 0x0F) == 0x0B); a_pos = 1; }   // header 0x0B = last block of the sound
  uint8_t s = eprom_read_raw(p++) & 0x1f;
  a_ptr = p;
  if (++a_pos >= 64) {
    a_pos = 0;
    if (a_endblk) { a_play = false; if (!HOLD_LEVEL) OCR1A = 128; return; }   // end marker block: stop here even when no 0x1F padding follows (BootyShakers: the data after it is the NEXT sound)
  }
  a_run = (s == 0x1f) ? a_run + 1 : 0;
  if (a_run >= 10 && (a_endblk || END_BY_RUN)) { a_play = false; if (!HOLD_LEVEL) OCR1A = 128; return; }   // end-of-section padding (HOLD_LEVEL: keep the last D/A value, like the chip's STOP2)
  int16_t v = 128 + (((int16_t)(s - 16) * 8) >> a_exp);           // 5-bit block-gain PCM -> 8-bit
  if (v < 0) v = 0; if (v > 255) v = 255;
  uint8_t out = a_ring[a_ri]; a_ring[a_ri] = (uint8_t)v;           // 10-sample delay so padding never plays
  if (++a_ri >= 10) a_ri = 0;
  if (a_fill < 10) { a_fill++; if (!HOLD_LEVEL) OCR1A = 128; return; }
  OCR1A = a_mute ? 128 : (uint8_t)(128 + ((((int16_t)out - 128) * a_vol * 17) >> 8));   // x vol/15 without a division
}
ISR(TIMER3_COMPA_vect) {
  { uint16_t l = TCNT3; if (l > a_lat) a_lat = l; }
  audio_tick();
  if (TIFR3 & _BV(OCF3A)) a_overruns++;            // next sample was already due -> CPU too slow for this rate
}

static volatile bool p1_woke = false;
ISR(PCINT2_vect) { }                               // wake-up from power-down (P2 pin change)
ISR(PCINT0_vect) { p1_woke = true; }               // wake-up from power-down (P1 pin change, either edge)

#define DEBUG_STATS            // uncomment: prints the audio overrun count on the USB serial port (115200) before each sleep
bool hal_sleep_until_wake(uint8_t p2_mask) {                  // the EM55 executed END: put the whole Mega to sleep
#ifdef DEBUG_STATS
  Serial.print(F("audio overruns: ")); Serial.print(a_overruns); Serial.print(F("  rom read mismatches: ")); Serial.println(a_rderr); Serial.flush();
#endif
  while (hal_p2_read() & p2_mask) {}               // wait until the P2 wake button is released
  hal_audio_stop();
  TIMSK3 = 0;
  for (int16_t v = OCR1A; v > 0; v -= 2) { OCR1A = v; delayMicroseconds(150); }   // soft ramp to 0 (~10 ms): no click through the output capacitor
  TCCR1A = 0; digitalWrite(11, LOW);               // audio off
  ce_standby();                                    // EPROM(s) into standby (/CE and /OE high)
  // After KEYB the real chip ignores P2 (p2_mask = 0): only a Port 1 edge wakes it.  P2 pins that are outputs are never wake sources.
  p1_woke = false;
  PCMSK2 = (uint8_t)(p2_mask << 4); PCMSK0 = 0x17;        // P2.x = PK4..PK7 ; P1.0..P1.3 = PB0,PB1,PB2,PB4
  PCIFR |= _BV(PCIF2) | _BV(PCIF0); PCICR |= _BV(PCIE2) | _BV(PCIE0);
  do {
    set_sleep_mode(SLEEP_MODE_PWR_DOWN);
    cli(); sleep_enable(); sei(); sleep_cpu(); sleep_disable();
  } while (!p1_woke && !(hal_p2_read() & p2_mask));   // wake: any P1 edge, or a P2 input pin high
  PCICR &= ~(_BV(PCIE2) | _BV(PCIE0));
#ifdef DEBUG_STATS
  Serial.print(F("WAKE  P1=")); Serial.print(hal_p1_read()); Serial.print(F(" P2=")); Serial.println(hal_p2_read());
#endif
  ce_active();                                    // EPROM(s) active again
  OCR1A = 0; TCCR1A = _BV(COM1A1) | _BV(WGM10);
  for (int16_t v = 0; v < 128; v += 2) { OCR1A = v; delayMicroseconds(150); }      // soft ramp up: no click on wake
  OCR1A = 128; TIMSK3 = _BV(OCIE3A);
  return true;                                     // the core now jumps to the wake vector (init:)
}

// SONiX power-down (END): any change on a P1/P2/P3 pin wakes the chip, then it runs from 'Trigger' (word 2).
// P1/P2 changes wake the Mega through pin-change interrupts; P3 pins have no pin-change interrupt, so the watchdog (16 ms) polls them.
ISR(WDT_vect) { }
static uint16_t sx_pins(void) { return (uint16_t)hal_p1_read() | ((uint16_t)hal_p2_read() << 4) | ((uint16_t)hal_p3_read() << 8); }
bool hal_sx_sleep_until_wake(void) {
#ifdef DEBUG_STATS
  Serial.println(F("SONIX END -> sleep")); Serial.flush();
#endif
  hal_sx_audio_stop();
  TIMSK3 = 0;
  for (int16_t v = OCR1A; v > 0; v -= 2) { OCR1A = v; delayMicroseconds(150); }   // soft ramp to 0: no click through the output capacitor
  TCCR1A = 0; digitalWrite(11, LOW);
  ce_standby();                                                                     // EPROM(s) standby
  uint16_t base = sx_pins();                                                         // wake on ANY change from the pin state at END
  p1_woke = false;
  PCMSK2 = 0xF0; PCMSK0 = 0x17;                                                      // P2 = PK4..PK7 ; P1 = PB0,PB1,PB2,PB4
  PCIFR |= _BV(PCIF2) | _BV(PCIF0); PCICR |= _BV(PCIE2) | _BV(PCIE0);
  uint8_t sr = SREG; cli(); wdt_reset(); WDTCSR |= _BV(WDCE) | _BV(WDE); WDTCSR = _BV(WDIE) | _BV(WDP0); SREG = sr;   // watchdog interrupt every 16 ms (no reset)
  do {
    set_sleep_mode(SLEEP_MODE_PWR_DOWN);
    cli(); sleep_enable(); sei(); sleep_cpu(); sleep_disable();
  } while (sx_pins() == base && !p1_woke);
  sr = SREG; cli(); wdt_reset(); MCUSR = 0; WDTCSR |= _BV(WDCE) | _BV(WDE); WDTCSR = 0; SREG = sr;                  // watchdog off
  PCICR &= ~(_BV(PCIE2) | _BV(PCIE0));
#ifdef DEBUG_STATS
  Serial.print(F("SONIX WAKE P1=")); Serial.print(hal_p1_read()); Serial.print(F(" P2=")); Serial.print(hal_p2_read()); Serial.print(F(" P3=")); Serial.println(hal_p3_read());
#endif
  ce_active();
  OCR1A = 0; TCCR1A = _BV(COM1A1) | _BV(WGM10);
  for (int16_t v = 0; v < 128; v += 2) { OCR1A = v; delayMicroseconds(150); }
  OCR1A = 128; sx_level = 128; TIMSK3 = _BV(OCIE3A);
  delayMicroseconds(1500);                                                           // wake-up time
  return true;
}
// eSH power-down (END): a P1 edge always wakes; P2 / P3 input pins wake only while FMODE.Setkey = 1.  Same wake method as SONiX (P3 has no pin-change interrupt: 16 ms watchdog poll).
bool hal_esh_sleep_until_wake(uint8_t p2_in, uint8_t p3_in, bool setkey) {
#ifdef DEBUG_STATS
  Serial.println(F("ESH END -> sleep")); Serial.flush();
#endif
  hal_esh_audio_stop();
  TIMSK3 = 0;
  for (int16_t v = OCR1A; v > 0; v -= 2) { OCR1A = v; delayMicroseconds(150); }   // soft ramp to 0: no click through the output capacitor
  TCCR1A = 0; digitalWrite(11, LOW);
  ce_standby();                                                                     // EPROM(s) standby
  uint16_t mask = 0x000F | (setkey ? (((uint16_t)(p2_in & 15) << 4) | ((uint16_t)(p3_in & 15) << 8)) : 0);
  uint16_t base = sx_pins() & mask;
  p1_woke = false;
  PCMSK2 = setkey ? (uint8_t)((p2_in & 15) << 4) : 0; PCMSK0 = 0x17;
  PCIFR |= _BV(PCIF2) | _BV(PCIF0); PCICR |= _BV(PCIE2) | _BV(PCIE0);
  uint8_t sr = SREG; cli(); wdt_reset(); WDTCSR |= _BV(WDCE) | _BV(WDE); WDTCSR = _BV(WDIE) | _BV(WDP0); SREG = sr;
  do {
    set_sleep_mode(SLEEP_MODE_PWR_DOWN);
    cli(); sleep_enable(); sei(); sleep_cpu(); sleep_disable();
  } while ((sx_pins() & mask) == base && !p1_woke);
  sr = SREG; cli(); wdt_reset(); MCUSR = 0; WDTCSR |= _BV(WDCE) | _BV(WDE); WDTCSR = 0; SREG = sr;
  PCICR &= ~(_BV(PCIE2) | _BV(PCIE0));
#ifdef DEBUG_STATS
  Serial.print(F("ESH WAKE P1=")); Serial.print(hal_p1_read()); Serial.print(F(" P2=")); Serial.print(hal_p2_read()); Serial.print(F(" P3=")); Serial.println(hal_p3_read());
#endif
  ce_active();
  OCR1A = 0; TCCR1A = _BV(COM1A1) | _BV(WGM10);
  for (int16_t v = 0; v < 128; v += 2) { OCR1A = v; delayMicroseconds(150); }
  OCR1A = 128; ea_out = 128; TIMSK3 = _BV(OCIE3A);
  return true;
}
// CPU mode: pins 58 / 59 (58 = SONiX, 59 = EM55, both = eSH), none = auto-detect from the EPROM contents.  Returns 0 = EM55, 1 = SONiX, 2 = eSH.
static uint8_t detect_mode(void) {
#ifdef MODE_ACTIVE_LOW
  pinMode(58, INPUT_PULLUP); pinMode(59, INPUT_PULLUP);
  bool force_sx = !digitalRead(58), force_em = !digitalRead(59);
#else
  pinMode(58, INPUT); pinMode(59, INPUT);
  bool force_sx = digitalRead(58), force_em = digitalRead(59);
#endif
  if (force_sx && force_em) return 2;
  if (force_sx) return 1;
  if (force_em) return 0;
  if ((hal_rom_byte(0) & 31) == 8 && (hal_rom_byte(1) & 31) == 0 && (hal_rom_byte(2) & 31) == 0 && (hal_rom_byte(3) & 31) == 4) return 2;   // eSH start-up: long jmp to word 4 (EM55 images have 7 here)
  for (uint16_t i = 0; i < 1024; i++) if (hal_rom_byte(i) > 31) return 1;             // SONiX images use 6 bits per byte, EM55 images only 5
  return 0;
}

// ---- setup / loop -------------------------------------------------------------------------
static EM55 cpu;
static SX   scpu;
static ESH  ecpu;
void setup() {
  DDRA = 0x00; PORTA = 0x00;                     // data bus in
  DDRC = 0xFF; DDRL = 0xFF; DDRK &= 0xF0;        // address bus out; PK4..7 = P2 inputs
#if P1_PULLUP
  DDRB &= ~0x17; PORTB |= 0x17;                  // P1 inputs (pins 53,52,51,10) with INTERNAL pull-ups: idle = 15, a key pulls a row LOW
#else
  DDRB &= ~0x17; PORTB &= ~0x17;                 // P1 inputs, no pull-ups (use external 10k pull-downs: idle = 0)
#endif
#ifdef MODE_ACTIVE_LOW
  pinMode(40, INPUT_PULLUP); pinMode(41, INPUT_PULLUP); pinMode(50, INPUT_PULLUP);
  bool m512 = !digitalRead(40), m4001 = !digitalRead(41), m801 = !digitalRead(50);
#else
  pinMode(40, INPUT); pinMode(41, INPUT); pinMode(50, INPUT);
  bool m512 = digitalRead(40), m4001 = digitalRead(41), m801 = digitalRead(50);
#endif
  uint8_t csh;                                   // size of one chip = 2^csh bytes
  if (m801)                { k_mask = 0x0F; csh = 20; }              // 27C801: A0..A19
  else if (m4001 && m512)  { k_mask = 0x03; csh = 18; k_hi = 0x04; } // pins 40 AND 41 = 27C2001: A0..A17, pin 31 (/PGM) held high through PK2
  else if (m4001)          { k_mask = 0x07; csh = 19; }              // 27C4001: A0..A18
  else if (m512)           { k_mask = 0x00; csh = 16; }              // 27C512: A0..A15
  else                     { k_mask = 0x07; csh = 19; }              // nothing selected -> 27C4001
  uint8_t typewarn = (m801 && (m4001 || m512)) ? 1 : 0;             // several type pins high: the 27C801 setting wins
  DDRK |= k_mask | k_hi; PORTK = (PORTK & 0xF0) | k_hi;               // only drive the address lines this chip really has
#ifdef MODE_ACTIVE_LOW
  pinMode(60, INPUT_PULLUP); pinMode(61, INPUT_PULLUP);
  bool n2 = !digitalRead(60), n4 = !digitalRead(61);
#else
  pinMode(60, INPUT); pinMode(61, INPUT);
  bool n2 = digitalRead(60), n4 = digitalRead(61);
#endif
  ce_setup(n4 ? 4 : n2 ? 2 : 1, csh);            // number of EPROMs
  pinMode(38, OUTPUT); pinMode(2, OUTPUT); pinMode(3, OUTPUT); pinMode(5, OUTPUT); pinMode(39, OUTPUT);
  ce_standby(); ce_active();                     // /OE low; /CE1 low with one EPROM, otherwise the first read selects the chip
  pinMode(11, OUTPUT);
  TCCR1A = _BV(COM1A1) | _BV(WGM10); TCCR1B = _BV(WGM12) | _BV(CS10);   // Timer1: fast PWM 8-bit, 62.5 kHz
  OCR1A = 128;
  TCCR3A = 0; TCCR3B = _BV(WGM32) | _BV(CS30); OCR3A = rate_ocr(0x0D); TIMSK3 = _BV(OCIE3A);   // Timer3 CTC, no prescaler
#ifdef DEBUG_STATS
  Serial.begin(115200);
#endif
#ifdef DEBUG_STATS
  Serial.print(F("EPROMs: ")); Serial.print(ce_n); Serial.print(F("  EPROM type k_mask=")); Serial.print(k_mask); Serial.print(F("  first bytes: "));
  for (uint8_t i = 0; i < 16; i++) { Serial.print(hal_rom_byte(i), HEX); Serial.print(' '); }
  Serial.println();
  for (uint8_t c = 0; c < ce_n; c++) {             // check the first 12 bytes and the last byte of every chip, plus how many of 256 bytes are 0x00 / 0xFF and whatever floatin dude
    uint32_t base = (uint32_t)c << csh; uint16_t z = 0, f = 0;
    Serial.print(F("chip ")); Serial.print(c + 1); Serial.print(F(" @0x")); Serial.print(base, HEX); Serial.print(F(": "));
    for (uint8_t i = 0; i < 12; i++) { Serial.print(hal_rom_byte(base + i), HEX); Serial.print(' '); }
    for (uint16_t i = 0; i < 256; i++) { uint8_t v = hal_rom_byte(base + i); if (v == 0) z++; if (v == 0xFF) f++; }
    Serial.print(F(" zeros/256=")); Serial.print(z); Serial.print(F(" ff/256=")); Serial.println(f);
    bool same = (c > 0);                           // chip k > 1 that reads exactly like chip 1 is probably not selected?? (or /CE1 is shared)
    for (uint8_t i = 0; same && i < 12; i++) if (hal_rom_byte(base + i) != hal_rom_byte(i)) same = false;
    if (z == 256 || f == 256 || same) { Serial.print(F("  *** CHIP ")); Serial.print(c + 1); Serial.println(F(" looks empty / not selected: check /CE, /OE, power and the type pins")); }
  }
  Serial.print(F("chip size 2^")); Serial.print(csh); Serial.print(F(" bytes x ")); Serial.print(ce_n); Serial.print(F(" = 0x")); Serial.print((uint32_t)ce_n << csh, HEX); Serial.println(F(" bytes"));
  if (typewarn) Serial.println(F("  *** WARNING: pin 50 (27C801) is high together with pin 40 / 41: the 27C801 setting wins (1 MB per chip)"));
#endif
  delay(64);                                     // guide A.2: power-on initialisation takes 64 ms, inputs ignored
  cpu_mode = detect_mode(); sx_mode = (cpu_mode == 1);
#ifdef DEBUG_STATS
  Serial.print(F("CPU mode: ")); Serial.println(cpu_mode == 2 ? F("Elan eSH/eSHS") : sx_mode ? F("SONIX SN67xxx") : F("EM55000"));
#endif
  rom_verify = (cpu_mode == 2);
  if (cpu_mode == 2) esh_reset(&ecpu); else if (sx_mode) sx_reset(&scpu); else em55_reset(&cpu);
}
void loop() { if (cpu_mode == 2) esh_run(&ecpu); else if (sx_mode) sx_run(&scpu); else em55_run(&cpu); }
//gotta admit something, i cleaned all of that code using claude.ai and used it to help me because ain't no way i was going to reverse engineer all that by myself and make something functional under 3 weeks so sorry for all the ai haters here but u gotta see that im all alone in this project
//special Thanks to Paper Shredder for providing the necessary materials to test the emulator, without him, this project wouldn't have been done this fast. Thanks alot dude <3
//Claude.ai for Doing final Clean up and optimisation of the code and Helping in reverse engineering the MCUs
//PLEASE IF YOU FIND ANY BUGS PLEASE LORD REPORT THEM TO poissonxp_30771 on discord, reporting them contributes to making this project grow, also the whole code is free, do whathever you want with it
