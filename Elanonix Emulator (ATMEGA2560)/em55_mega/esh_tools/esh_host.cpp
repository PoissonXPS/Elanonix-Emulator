// PC test host for eshcore.h: virtual time, virtual pins, scripted key presses, audio capture (WAV).
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <string>
#include <algorithm>
#include "../em55_mega/eshcore.h"
using namespace std;
static vector<uint8_t> rom;
static uint64_t sim_us = 0;
static int INSTR_US = 8; static long TRACEN = 0, trace_from = 0;                         // virtual time per instruction (the real Mega is slower or faster, only the order matters)
uint8_t hal_rom_byte(uint32_t a) { return a < rom.size() ? rom[a] : 0x1f; }
uint32_t hal_micros(void) { return (uint32_t)sim_us; }
void hal_delay_us(uint32_t us) { sim_us += us; }
static FILE *flog;
static uint8_t ext1 = 0, ext2 = 0, ext3 = 0, lat2 = 0, st2 = 15, lat3 = 0, st3 = 15, lat4 = 0, st4 = 15;
uint8_t hal_p1_read(void) { return ext1 & 15; }
uint8_t hal_p2_read(void) { return ((lat2 & ~st2) | ext2) & 15; }
uint8_t hal_p3_read(void) { return ((lat3 & ~st3) | ext3) & 15; }
static void logp(const char *n, uint8_t v) { fprintf(flog, "%9.1f ms  %s = %X\n", sim_us / 1000.0, n, v); }
static bool bad_p3 = false;
void hal_p2_update(uint8_t l, uint8_t s) { if ((l & ~s & 15) != (lat2 & ~st2 & 15)) logp("P2", l & ~s & 15); lat2 = l; st2 = s; }
void hal_p3_update(uint8_t l, uint8_t s) { if ((l & ~s & 15) != (lat3 & ~st3 & 15)) logp("P3", l & ~s & 15); lat3 = l; st3 = s; if (((l & ~s) & 12) == 12) bad_p3 = true; }
void hal_p4_update(uint8_t l, uint8_t s) { if ((l & ~s & 15) != (lat4 & ~st4 & 15)) logp("P4", l & ~s & 15); lat4 = l; st4 = s; }
void hal_fmode(uint8_t) {}
// ---- audio
static ESHAudio au; static uint8_t gain = 8; static bool mute = false; static uint32_t div_ = 0; static uint64_t next_samp = 0;
static auto rd = [](uint32_t a) -> uint8_t { return hal_rom_byte(a); };
struct Play { uint64_t t0; uint32_t addr; bool pcm; uint32_t div; vector<uint8_t> pcm_out; double t1; };
static vector<Play> plays; static int cur = -1;
static uint32_t period_us() { return div_ ? (uint32_t)((uint64_t)div_ * 4000000ULL / ESH_FOSC_HZ) : 100; }
void hal_esh_audio_start(uint32_t a, bool pcm) {
  esha_start(&au, a, pcm); next_samp = sim_us + period_us();
  Play p; p.t0 = sim_us; p.addr = a; p.pcm = pcm; p.div = div_; p.t1 = -1; plays.push_back(p); cur = plays.size() - 1;
  fprintf(flog, "%9.1f ms  PLAY byte 0x%06X (%s)  div=%u (%.0f Hz)\n", sim_us / 1000.0, a, pcm ? "PCM" : "eDPCM", div_, 1e6 / period_us());
}
void hal_esh_audio_stop(void) { if (au.playing) { esha_stop(&au); if (cur >= 0) { plays[cur].t1 = sim_us / 1000.0; fprintf(flog, "%9.1f ms  STOP (%zu samples)\n", sim_us / 1000.0, plays[cur].pcm_out.size()); } } }
void hal_esh_audio_pause_toggle(void) { if (au.playing) au.paused = !au.paused; }
void hal_esh_audio_rate(uint8_t c) { uint8_t d = esha_rate_div(c); fprintf(flog, "%9.1f ms  RATE code 0x%02X -> div %u%s\n", sim_us / 1000.0, c, d, d ? "" : " (invalid, ignored)"); if (d) div_ = d; }
void hal_esh_audio_gain(uint8_t g) { gain = g; }
void hal_esh_audio_mute(bool m) { mute = m; }
uint8_t hal_esh_audio_playing(void) { return au.playing; }
uint8_t hal_esh_audio_take_mark(void) { uint8_t m = au.mark; au.mark = 0; return m; }
uint8_t hal_esh_audio_take_events(uint8_t *p3, uint8_t *p4) { uint8_t e = au.ev; au.ev = 0; *p3 = au.p3v; *p4 = au.p4v; return e; }
static void audio_run() {
  while (au.playing && sim_us >= next_samp) {
    uint8_t v = esha_next(&au, rd);
    if (!au.playing) { plays[cur].t1 = next_samp / 1000.0; fprintf(flog, "%9.1f ms  section ended (%zu samples, %.3f s)\n", next_samp / 1000.0, plays[cur].pcm_out.size(), plays[cur].pcm_out.size() * period_us() / 1e6); break; }
    plays[cur].pcm_out.push_back(mute ? 128 : (uint8_t)(128 + (((int)v - 128) * gain >> 3))); next_samp += period_us();
  }
}
// ---- scenario: key events (kind 0 = P1/P2/P3 bits set, 1 = cleared)
struct Ev { uint64_t t; int port; int val; };
static vector<Ev> evs; static size_t evi = 0;
static void apply(const Ev &e) { if (e.port == 1) ext1 = e.val; else if (e.port == 2) ext2 = e.val; else ext3 = e.val; fprintf(flog, "%9.1f ms  -- P%d pins = %X\n", sim_us / 1000.0, e.port, e.val); }
static uint64_t t_end_us = 20000000; static int sleeps = 0;
bool hal_esh_sleep_until_wake(uint8_t p2_in, uint8_t p3_in, bool setkey) {
  fprintf(flog, "%9.1f ms  END -> sleep (P2 inputs %X, P3 inputs %X, setkey %d)\n", sim_us / 1000.0, p2_in, p3_in, setkey); sleeps++;
  uint8_t b1 = ext1 & 15, b2 = ext2 & p2_in, b3 = ext3 & p3_in;
  while (evi < evs.size() && evs[evi].t < t_end_us) {
    sim_us = max<uint64_t>(sim_us, evs[evi].t); apply(evs[evi++]);
    bool w = (ext1 & 15) != b1 || (setkey && (((ext2 & p2_in) != b2) || ((ext3 & p3_in) != b3)));
    if (w) { fprintf(flog, "%9.1f ms  WAKE\n", sim_us / 1000.0); return true; }
    b1 = ext1 & 15; b2 = ext2 & p2_in; b3 = ext3 & p3_in;
  }
  fprintf(flog, "%9.1f ms  (no more events: stop)\n", sim_us / 1000.0); return false;
}
static void wavout(const char *fn, const vector<uint8_t> &d, int hz) {
  FILE *f = fopen(fn, "wb"); uint32_t n = d.size(), sr = hz, br = hz, x;
  fwrite("RIFF", 1, 4, f); x = 36 + n; fwrite(&x, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); x = 16; fwrite(&x, 4, 1, f);
  uint16_t y = 1; fwrite(&y, 2, 1, f); fwrite(&y, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f); y = 1; fwrite(&y, 2, 1, f); y = 8; fwrite(&y, 2, 1, f);
  fwrite("data", 1, 4, f); fwrite(&n, 4, 1, f); fwrite(d.data(), 1, n, f); fclose(f);
}
int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: esh_host image.bin [-t ms] [-pulse port mask t_on_ms t_off_ms] [-wav prefix] [-q] [-dump file.bin]\n"); return 1; }
  FILE *f = fopen(argv[1], "rb"); if (!f) { perror("rom"); return 1; }
  rom.resize(1 << 20, 0x1f); size_t got = fread(rom.data(), 1, rom.size(), f); fclose(f); rom.resize(got);
  string wavp; bool quiet = false; flog = stdout; const char *dump = nullptr;
  for (int i = 2; i < argc; i++) {
    string a = argv[i];
    if (a == "-t") t_end_us = (uint64_t)atof(argv[++i]) * 1000;
    else if (a == "-pulse") { int p = atoi(argv[++i]), m = atoi(argv[++i]); uint64_t on = (uint64_t)atof(argv[++i]) * 1000, off = (uint64_t)atof(argv[++i]) * 1000; evs.push_back({on, p, m}); evs.push_back({off, p, 0}); }
    else if (a == "-wav") wavp = argv[++i];
    else if (a == "-dump") dump = argv[++i];
    else if (a == "-q") quiet = true;
    else if (a == "-trace") { trace_from = atol(argv[++i]); TRACEN = atol(argv[++i]); }
  }
  sort(evs.begin(), evs.end(), [](const Ev &a, const Ev &b) { return a.t < b.t; });
  if (quiet) flog = fopen("/dev/null", "w");
  static ESH s; esh_reset(&s);
  uint64_t guard = 0;
  while (sim_us < t_end_us && guard < 400000000ULL) {
    while (evi < evs.size() && evs[evi].t <= sim_us) apply(evs[evi++]);
    if (TRACEN && (long)s.ninstr >= trace_from && (long)s.ninstr < trace_from + TRACEN) fprintf(flog, "   pc=w%04X A=%X pg=%d timer=%d tf=%d next=%u now=%u\n", s.pc, s.A, s.rpage, s.timer, s.tf, s.next_tick, (uint32_t)sim_us);
    esh_step(&s); sim_us += INSTR_US; guard++; audio_run();
    if (s.end_flag) {
      s.end_flag = false; s.sp = 0; hal_esh_audio_stop();
      if (!hal_esh_sleep_until_wake(s.P2S & 15, s.P3S & 15, (s.fmode & 4) != 0)) break;
      sim_us += ESH_WAKE_LATENCY_US; s.tf = false; s.timer = 0; s.cflag &= 8; s.pc = 2;
    }
  }
  size_t total = 0; for (auto &p : plays) total += p.pcm_out.size();
  printf("plays=%zu samples=%zu sleeps=%d instr=%u p3_both_high=%d\n", plays.size(), total, sleeps, s.ninstr, (int)bad_p3);
  for (size_t i = 0; i < plays.size(); i++) {
    if (dump) { char fn[256]; snprintf(fn, sizeof fn, "%s_%02zu_0x%06X.u8", dump, i, plays[i].addr); FILE *o = fopen(fn, "wb"); fwrite(plays[i].pcm_out.data(), 1, plays[i].pcm_out.size(), o); fclose(o); }
    if (!wavp.empty() && plays[i].pcm_out.size()) { char fn[256]; uint32_t d = plays[i].div ? plays[i].div : 1; int hz = (int)(ESH_FOSC_HZ / 4 / d); snprintf(fn, sizeof fn, "%s_%02zu_0x%06X.wav", wavp.c_str(), i, plays[i].addr); wavout(fn, plays[i].pcm_out, hz); }
  }
  return 0;
}
