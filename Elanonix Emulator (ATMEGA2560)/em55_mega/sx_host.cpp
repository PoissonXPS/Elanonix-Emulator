// PC test host for sonixcore.h : virtual time, virtual pins, scripted key presses, audio capture.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <string>
#include <algorithm>
#include "sonixcore.h"
using namespace std;
static vector<uint8_t> rom;
static uint64_t sim_us = 0;
static int INSTR_US = 8;
uint8_t hal_rom_byte(uint32_t a) { return a < rom.size() ? rom[a] : 0x3f; }
uint32_t hal_micros(void) { return (uint32_t)sim_us; }
// ---- pins
static uint8_t lat2 = 0, st2 = 15, lat3 = 0, st3 = 15, ext1 = 0, ext2 = 0, ext3 = 0;
static bool keys[4][4];                 // [row=P2 bit][col=P3 bit]: key connects drive line P3.col to sense line P2.row
static bool selftest = false; static int st_reads = 0;
static uint8_t p2level() {
  uint8_t v = (uint8_t)(lat2 & ~st2) | ext2;
  for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) if (keys[r][c] && (lat3 & ~st3 & (1 << c))) v |= 1 << r;
  return v & 15;
}
uint8_t hal_p1_read(void) { return ext1 & 15; }
uint8_t hal_p2_read(void) {
  if (selftest && st_reads < 3) { static const uint8_t seq[3] = {5, 10, 3}; return seq[st_reads++]; }
  return p2level();
}
uint8_t hal_p3_read(void) { return ((lat3 & ~st3) | ext3) & 15; }
static FILE *flog;
static void logp(const char *n, uint8_t v) { fprintf(flog, "%9.1f ms  %s = %X\n", sim_us / 1000.0, n, v); }
void hal_p2_update(uint8_t l, uint8_t s) { if (l != lat2 || s != st2) { if ((l & ~s) != (lat2 & ~st2)) logp("P2", l & ~s & 15); } lat2 = l; st2 = s; }
void hal_p3_update(uint8_t l, uint8_t s) { if (l != lat3 || s != st3) { if ((l & ~s) != (lat3 & ~st3)) logp("P3", l & ~s & 15); } lat3 = l; st3 = s; }
void hal_p4_update(uint8_t l, uint8_t s) { static uint8_t last = 0xFF; uint8_t v = l & ~s & 15; if (v != last) { last = v; logp("P4", v); } }
void hal_p5_update(uint8_t l, uint8_t s) { static uint8_t last = 0xFF; uint8_t v = l & ~s & 15; if (v != last) { last = v; logp("P5", v); } }
// ---- audio
static SXAudio au; static uint8_t rate6 = 35; static uint64_t next_samp = 0;
struct Play { uint64_t t0; uint32_t addr; uint8_t rate; vector<uint8_t> pcm; double t1; };
static vector<Play> plays; static int cur = -1;
static auto rd = [](uint32_t a) -> uint8_t { return hal_rom_byte(a); };
static uint32_t period_us() { return (uint32_t)(56 - (rate6 > 55 ? 55 : rate6)) * 8; }
void hal_sx_audio_start(uint32_t a) {
  sxa_start(&au, a); next_samp = sim_us + period_us();
  Play p; p.t0 = sim_us; p.addr = a; p.rate = rate6; p.t1 = -1; plays.push_back(p); cur = plays.size() - 1;
  fprintf(flog, "%9.1f ms  PLAY word 0x%05X  rate=%u (%.0f Hz)\n", sim_us / 1000.0, a, rate6, 1e6 / period_us());
}
void hal_sx_audio_stop(void) { if (au.playing) { au.playing = false; if (cur >= 0) { plays[cur].t1 = sim_us / 1000.0; fprintf(flog, "%9.1f ms  STOP (after %zu samples)\n", sim_us / 1000.0, plays[cur].pcm.size()); } } }
void hal_sx_audio_rate(uint8_t r) { rate6 = r; }
uint8_t hal_sx_audio_playing(void) { return au.playing; }
uint8_t hal_sx_audio_level(void) { return au.level; }
static void audio_run() {
  while (au.playing && sim_us >= next_samp) {
    uint8_t v = sxa_next(&au, rd);
    if (!au.playing) { plays[cur].t1 = next_samp / 1000.0; fprintf(flog, "%9.1f ms  section ended (%zu samples, %.3f s)\n", next_samp / 1000.0, plays[cur].pcm.size(), plays[cur].pcm.size() * period_us() / 1e6); break; }
    plays[cur].pcm.push_back(v); next_samp += period_us();
  }
}
// ---- scenario events
struct Ev { uint64_t t; int kind; int a, b; };   // kind 0 key(a=row,b=col) down, 1 key up, 2 ext1/2/3 set (a=port,b=value)
static vector<Ev> evs; static size_t evi = 0;
static void apply(const Ev &e) {
  if (e.kind == 0) keys[e.a][e.b] = true; else if (e.kind == 1) keys[e.a][e.b] = false;
  else if (e.a == 1) ext1 = e.b; else if (e.a == 2) ext2 = e.b; else ext3 = e.b;
  fprintf(flog, "%9.1f ms  -- %s\n", sim_us / 1000.0, e.kind == 0 ? "key down" : e.kind == 1 ? "key up" : "pin change");
}
static void ev_run() { while (evi < evs.size() && evs[evi].t <= sim_us) apply(evs[evi++]); }
static uint64_t t_end_us = 20000000; static int sleeps = 0;
static uint8_t snapshot() { return (uint8_t)(ext1 ^ p2level() ^ (hal_p3_read() << 4)); }
bool hal_sx_sleep_until_wake(void) {
  fprintf(flog, "%9.1f ms  END -> sleep\n", sim_us / 1000.0); sleeps++;
  uint16_t s0 = (uint16_t)ext1 | ((uint16_t)p2level() << 4) | ((uint16_t)hal_p3_read() << 8);
  while (evi < evs.size() && evs[evi].t < t_end_us) {
    sim_us = max<uint64_t>(sim_us, evs[evi].t); apply(evs[evi++]);
    uint16_t s1 = (uint16_t)ext1 | ((uint16_t)p2level() << 4) | ((uint16_t)hal_p3_read() << 8);
    if (s1 != s0) { fprintf(flog, "%9.1f ms  WAKE (P1=%X P2=%X P3=%X)\n", sim_us / 1000.0, ext1, p2level(), hal_p3_read()); sim_us += 1500; return true; }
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
  if (argc < 2) { fprintf(stderr, "usage: sx_host IMAGE.BIN [-t ms] [-key row col at_ms len_ms] [-pin port val at_ms] [-selftest] [-wav prefix] [-q]\n"); return 1; }
  int first_opt = 2;
  rom.resize(1 << 20, 0x3f);
  if (string(argv[1]) == "-chips") {            // -chips SIZE_KB f1 f2 [f3 f4] : file k sits at k*SIZE (2 or 4 EPROMs, /CE1../CE4 selected by the upper address bits)
    size_t sz = (size_t)atoi(argv[2]) * 1024; int k = 0; int i = 3;
    rom.assign(sz * 4, 0x3f);
    for (; i < argc && argv[i][0] != '-'; i++, k++) { FILE *g = fopen(argv[i], "rb"); if (!g) { perror(argv[i]); return 1; } size_t m = fread(rom.data() + sz * k, 1, sz, g); fclose(g); fprintf(stderr, "chip %d: %s (%zu bytes) at 0x%zX\n", k + 1, argv[i], m, sz * k); }
    first_opt = i;
  } else {
    FILE *f = fopen(argv[1], "rb"); if (!f) { perror("rom"); return 1; }
    size_t n = fread(rom.data(), 1, rom.size(), f); fclose(f); (void)n;
  }
  flog = stdout; const char *wavp = 0; bool quiet = false;
  for (int i = first_opt; i < argc; i++) {
    string a = argv[i];
    if (a == "-t") t_end_us = (uint64_t)(atof(argv[++i]) * 1000);
    else if (a == "-key") { int r = atoi(argv[i + 1]), c = atoi(argv[i + 2]); double at = atof(argv[i + 3]), len = atof(argv[i + 4]); i += 4; evs.push_back({(uint64_t)(at * 1000), 0, r, c}); evs.push_back({(uint64_t)((at + len) * 1000), 1, r, c}); }
    else if (a == "-pin") { int p = atoi(argv[i + 1]), v = atoi(argv[i + 2]); double at = atof(argv[i + 3]); i += 3; evs.push_back({(uint64_t)(at * 1000), 2, p, v}); }
    else if (a == "-pulse") { int p = atoi(argv[i + 1]), v = atoi(argv[i + 2]); double at = atof(argv[i + 3]), len = atof(argv[i + 4]); i += 4; evs.push_back({(uint64_t)(at * 1000), 2, p, v}); evs.push_back({(uint64_t)((at + len) * 1000), 2, p, 0}); }
    else if (a == "-selftest") selftest = true;
    else if (a == "-wav") wavp = argv[++i];
    else if (a == "-q") quiet = true;
    else if (a == "-ius") INSTR_US = atoi(argv[++i]);
  }
  sort(evs.begin(), evs.end(), [](const Ev &x, const Ev &y) { return x.t < y.t; });
  if (quiet) flog = fopen("/dev/null", "w");
  static SX cpu; sx_reset(&cpu);
  while (sim_us < t_end_us) {
    ev_run(); audio_run();
    sx_step(&cpu); sim_us += INSTR_US;
    if (cpu.end_flag) {
      cpu.end_flag = false; hal_sx_audio_stop();
      if (!hal_sx_sleep_until_wake()) break;
      cpu.pc = 2;
    }
  }
  fprintf(flog, "done: %.1f ms virtual, %u instructions, %zu plays, %d sleeps, final P2=%X P3=%X\n", sim_us / 1000.0, cpu.ninstr, plays.size(), sleeps, lat2 & ~st2 & 15, lat3 & ~st3 & 15);
  if (wavp) for (size_t i = 0; i < plays.size(); i++) { char fn[256]; snprintf(fn, sizeof fn, "%s_%02zu_%04X.wav", wavp, i, plays[i].addr); wavout(fn, plays[i].pcm, (int)(1e6 / ((56 - plays[i].rate) * 8))); }
  if (quiet) { printf("plays=%zu sleeps=%d P2=%X P3=%X\n", plays.size(), sleeps, lat2 & ~st2 & 15, lat3 & ~st3 & 15); }
  return 0;
}
