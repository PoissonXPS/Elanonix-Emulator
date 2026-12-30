// PC test: runs the same em55core.h on a ROM file with virtual time and a scripted P2 button.
#include <stdio.h>
#include <stdlib.h>
#include <vector>
#include "em55_mega/em55core.h"
static std::vector<uint8_t> rom; static uint32_t T = 0;   // virtual microseconds
static uint32_t INSTR_US = 20; static double t0 = -1;
struct Press { uint32_t a, b; uint8_t m; }; static std::vector<Press> presses;
static uint8_t press_at(uint32_t t) { uint8_t v = 0; for (auto &p : presses) if (t >= p.a && t < p.b) v |= p.m; return v; }   // mask bits 0-3 = P2, bits 4-7 = P1
static uint8_t p2_at(uint32_t t) { return press_at(t) & 15; }
uint8_t hal_rom_byte(uint32_t a) { return a < rom.size() ? rom[a] : 0xff; }
uint32_t hal_micros(void) { return T; }
uint8_t hal_p2_read(void) { return p2_at(T); }
uint8_t hal_p1_read(void) { return press_at(T) >> 4; }
void hal_p2_update(uint8_t latch, uint8_t st) { static uint8_t l = 255; uint8_t o = latch & ~st & 15; if (o != l) { l = o; if (t0 >= 0) printf("%9.1f ms  P2 out=%X (P2S=%X)\n", (T - t0) / 1000.0, o, st & 15); } }
static uint8_t last = 255;
void hal_p4_update(uint8_t,uint8_t){}
void hal_p3_update(uint8_t latch, uint8_t st) {
  uint8_t o = latch & ~st & 15; if (o != last) { last = o; if (t0 >= 0) printf("%9.1f ms  P3=%d%d%d%d\n", (T - t0) / 1000.0, (o >> 3) & 1, (o >> 2) & 1, (o >> 1) & 1, o & 1); }
}
static uint32_t aend = 0; static bool playing = false;
void hal_audio_start(uint32_t off) { printf("[play2 at ROM 0x%x, t=%.1f ms]\n", off, (T - t0) / 1000.0); playing = true; }
void hal_audio_stop(void) { playing = false; }
void hal_audio_pause_toggle(void) {} void hal_audio_volume(uint8_t) {} void hal_audio_rate(uint8_t) {}
static bool muted = false; void hal_audio_mute(bool m) { muted = m; }
void hal_fmode(uint8_t) {} void hal_delay_us(uint32_t us) { T += us; }
uint8_t hal_audio_playing(void) { return playing; }
bool hal_sleep_until_wake(uint8_t p2mask) {
  if (p2mask == 0) printf("[asleep, P2 wake disabled (KEYB): only P1 wakes]\n");
  uint32_t best = 0xffffffff;
  for (auto &p : presses) if (p.a > T && p.a < best && ((p.m & 0xf0) || (p.m & p2mask))) best = p.a;
  if (best == 0xffffffff) return false; T = best; if (t0 < 0) t0 = T; return true;
}
int main(int argc, char **argv) {
  FILE *f = fopen(argv[1], "rb"); int c; while ((c = fgetc(f)) != EOF) rom.push_back(c); fclose(f);
  uint32_t until = 40000000;
  for (int i = 2; i < argc; i++) { unsigned a, l, m = 1; if (sscanf(argv[i], "%u:%u:%u", &a, &l, &m) >= 2) presses.push_back({a * 1000, (a + l) * 1000, (uint8_t)m}); }
  EM55 s; em55_reset(&s);
  while (true) {
    em55_step(&s); T += INSTR_US;
    if (s.end_flag) { s.end_flag = false; s.timer_on = false; s.tf = false; hal_audio_stop(); if (!hal_sleep_until_wake(s.keyb ? 0 : 15)) break; s.timer_on = true; s.tf = false; s.next_tick = T + s.period; s.pc = 3; s.pend = -1; s.callf = false; s.sp = 0; }
    if (T > until + 5000000) break;
  }
  return 0;
}
