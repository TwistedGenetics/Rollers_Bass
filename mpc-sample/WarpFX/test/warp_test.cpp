// Tests a built Warp through its real VST2 entry point.
//   ./warp_test <plugin .so> [bass.wav out.wav]   the second form renders a demo
#include <dlfcn.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#include "mpc_vst2_abi.h"

static const double SR = 44100, PI = 3.141592653589793;
static int g_fail = 0, g_pass = 0;
#define CHECK(ok, ...) do { if (ok) ++g_pass; else { ++g_fail; printf("FAIL  "); printf(__VA_ARGS__); printf("\n"); } } while (0)
static VstTimeInfo g_time;
static VstIntPtr host(AEffect *, VstInt32 op, VstInt32, VstIntPtr, void *, float) { return op == audioMasterVersion ? 2400 : (op == audioMasterGetTime ? (VstIntPtr)&g_time : 0); }
typedef AEffect *(*Entry)(audioMasterCallback);
static Entry g_entry;
typedef std::vector<float> Buf;  // stereo, interleaved

struct Fx {
  AEffect *e;
  Fx() { e = g_entry(host); e->dispatcher(e, effOpen, 0, 0, nullptr, 0); e->dispatcher(e, effSetSampleRate, 0, 0, nullptr, (float)SR); e->dispatcher(e, effSetBlockSize, 0, 512, nullptr, 0); e->dispatcher(e, effMainsChanged, 0, 1, nullptr, 0); }
  ~Fx() { e->dispatcher(e, effClose, 0, 0, nullptr, 0); }
  std::string text(int p) { char b[64] = {}; e->dispatcher(e, effGetParamDisplay, p, 0, b, 0); return b; }
  void set(int p, float v) { e->setParameter(e, p, v); }
  void pick(int p, const char *t) { for (int i = 0; i <= 400; ++i) { set(p, i / 400.f); if (text(p) == t) return; } CHECK(false, "no %s", t); }
  double beat = 0;
  Buf run(const Buf &in, int block = 128, std::function<void(double)> knob = nullptr) {
    Buf o(in.size()); std::vector<float> l(block), r(block);
    for (size_t p = 0; p < in.size() / 2; p += block) {
      const int n = (int)std::min<size_t>(block, in.size() / 2 - p);
      if (knob) knob(p / SR);
      for (int i = 0; i < n; ++i) { l[i] = in[2 * (p + i)]; r[i] = in[2 * (p + i) + 1]; }
      g_time.ppqPos = beat; g_time.flags = kVstTempoValid | kVstPpqPosValid | kVstTransportPlaying; beat += n * g_time.tempo / 60 / SR;
      float *b[2] = {l.data(), r.data()}; e->processReplacing(e, b, b, n);
      for (int i = 0; i < n; ++i) { o[2 * (p + i)] = l[i]; o[2 * (p + i) + 1] = r[i]; }
    }
    return o;
  }
};
static Buf tone(double secs, std::function<double(double)> f) { Buf b((size_t)(secs * SR) * 2); for (size_t i = 0; i < b.size() / 2; ++i) b[2 * i] = b[2 * i + 1] = (float)f(i / SR); return b; }
static double saw(double t, double hz) { double y = 0; for (int k = 1; k * hz < 15000; ++k) y += sin(2 * PI * k * hz * t) / k; return .18 * y; }
static double rms(const Buf &b, double t0, double t1) { double s = 0; size_t n = 0; for (size_t i = (size_t)(t0 * SR) * 2; i < b.size() && i < (size_t)(t1 * SR) * 2; ++i, ++n) s += (double)b[i] * b[i]; return 10 * log10(s / n + 1e-16); }
static float peak(const Buf &b, double t0 = 0) { float p = 0; for (size_t i = (size_t)(t0 * SR) * 2; i < b.size(); ++i) { if (!(std::fabs(b[i]) < 100)) return 1e9f; p = std::max(p, std::fabs(b[i])); } return p; }
static double at(const Buf &o, double f, double t0, double t1) { double re = 0, im = 0; int n = 0; for (size_t i = (size_t)(t0 * SR); i < (size_t)(t1 * SR); ++i, ++n) { re += o[2 * i] * cos(2 * PI * f * i / SR); im += o[2 * i] * sin(2 * PI * f * i / SR); } return 20 * log10(2 * sqrt(re * re + im * im) / n + 1e-9); }
static uint32_t g_r = 1; static float rnd() { g_r = g_r * 1664525u + 1013904223u; return (g_r >> 8) / 16777216.f; }

static Buf readWav(const char *p) { FILE *f = fopen(p, "rb"); Buf b; if (!f) return b; fseek(f, 44, SEEK_SET); int16_t s; while (fread(&s, 2, 1, f) == 1) b.push_back(s / 32768.f); fclose(f); return b; }
static void writeWav(const char *p, const Buf &b) { FILE *f = fopen(p, "wb"); auto w4 = [&](uint32_t v) { fwrite(&v, 4, 1, f); }; auto w2 = [&](uint16_t v) { fwrite(&v, 2, 1, f); }; fwrite("RIFF", 1, 4, f); w4(36 + b.size() * 2); fwrite("WAVEfmt ", 1, 8, f); w4(16); w2(1); w2(2); w4(44100); w4(176400); w2(4); w2(16); fwrite("data", 1, 4, f); w4(b.size() * 2); for (float x : b) w2((uint16_t)(int16_t)lrintf(std::max(-1.f, std::min(1.f, x)) * 32767)); fclose(f); }

enum { MORPH, FREQ, WARP, SHAPE, MOTION, DRIVE };
int main(int argc, char **argv) {
  void *l = argc > 1 ? dlopen(argv[1], RTLD_NOW) : nullptr; if (!l) { puts(dlerror()); return 2; }
  g_entry = (Entry)dlsym(l, "VSTPluginMain"); g_time.tempo = 174;
  std::vector<std::string> shapes; { Fx f; for (int i = 0; i <= 100; ++i) { f.set(SHAPE, i / 100.f); if (shapes.empty() || shapes.back() != f.text(SHAPE)) shapes.push_back(f.text(SHAPE)); } }
  if (argc > 3) {  // demo: two bars dry, then each shape
    const Buf in = readWav(argv[2]); Buf out; const size_t two = (size_t)(8 * 60 / 174. * SR) * 2; if (in.size() < two) return 2;
    Buf bar(in.begin(), in.begin() + two); out = bar;
    const char *mo[] = {"1/4", "ENV", "1/2", "1 BAR", "2 BARS", "STEPS", "1 BAR", "1/8"};
    for (size_t s = 0; s < shapes.size(); ++s) { Fx f; f.set(SHAPE, s / (shapes.size() - 1.f)); f.pick(MOTION, mo[s % 8]); f.set(MORPH, 0); f.set(WARP, .85f); f.set(DRIVE, .45f); f.run(bar); f.beat = 0; const Buf o = f.run(bar); out.insert(out.end(), o.begin(), o.end()); printf("%d s: %s, Motion %s\n", (int)((s + 1) * two / 2 / SR), shapes[s].c_str(), mo[s % 8]); }
    writeWav(argv[3], out); return 0;
  }
  CHECK(shapes.size() == 8, "%d shapes", (int)shapes.size());
  const Buf bass = tone(4, [](double t) { return saw(t, 110) * .7 + .25 * sin(2 * PI * 55 * t); });
  { Fx f; f.set(WARP, 0); f.set(DRIVE, 0); const Buf o = f.run(bass); double w = 0; for (int k = 1; k <= 60; ++k) { const double hz = 110. * k; w = std::max(w, fabs(at(o, hz, 2, 4) - at(bass, hz, 2, 4))); } printf("Warp 0, Drive 0: every harmonic to 6.6 kHz within %.2f dB of the input\n", w); CHECK(w < 1.5, "not clean at 0: %.2f dB", w); }
  printf("\n%-7s sub moves  level moves  tone moves over Morph (dB)\n", "");
  for (size_t s = 0; s < shapes.size(); ++s) {
    double slo = 99, shi = -99, llo = 99, lhi = -99, tone = 0; std::vector<double> was;
    for (int m = 0; m <= 4; ++m) { Fx f; f.set(SHAPE, s / 7.f); f.set(MORPH, m / 4.f); f.set(WARP, 1); f.set(DRIVE, .3f); const Buf o = f.run(bass);
      const double sub = at(o, 55, 2, 4), lv = rms(o, 2, 4) - rms(bass, 2, 4); slo = std::min(slo, sub); shi = std::max(shi, sub); llo = std::min(llo, lv); lhi = std::max(lhi, lv);
      std::vector<double> sp; for (int k = 1; k <= 40; ++k) sp.push_back(std::max(-70., at(o, 110. * k, 2, 4)));
      if (m) { double d = 0; for (int k = 0; k < 40; ++k) d += fabs(sp[k] - was[k]) / 40; tone += d / 4; } was = sp; CHECK(peak(o) <= 1.f, "%s peak %.2f", shapes[s].c_str(), peak(o)); }
    printf("%-7s %6.1f %12.1f to %.1f %8.1f\n", shapes[s].c_str(), shi - slo, llo, lhi, tone);
    CHECK(shi - slo < 2.5, "%s moves the sub %.1f dB", shapes[s].c_str(), shi - slo); CHECK(llo > -5 && lhi < 4, "%s level %.1f to %.1f", shapes[s].c_str(), llo, lhi); CHECK(tone > 4, "%s barely morphs", shapes[s].c_str());
  }
  // clicks: a dark tone, everything moving
  const Buf dark = tone(6, [](double t) { return .3 * sin(2 * PI * 130 * t) * std::min(1., t * 20); });
  auto click = [](const Buf &b) { float z[3] = {}, p = 0; const float a = 1 - exp(-2 * PI * 5000 / SR); for (size_t i = 0; i < b.size() / 2; ++i) { float x = b[2 * i]; for (float &s : z) { s += a * (x - s); x -= s; } if (i > SR * .5) p = std::max(p, std::fabs(x)); } return 20 * log10(p / .3 + 1e-9); };
  for (int k = 0; k < 6; ++k) for (int bl : {64, 512}) { Fx f; f.set(DRIVE, 0); const double c = click(f.run(dark, bl, [&](double t) { if (t < 1) return; const double x = fmod(t, 1.); f.set(k, k == SHAPE || k == MOTION ? (int)(t * 4) % 8 / 8.f : (float)(x < .5 ? 2 * x : 2 - 2 * x)); })); printf("%s swept, blocks of %d: %.1f dB above 5 kHz\n", k == 0 ? "Morph" : k == 1 ? "Freq" : k == 2 ? "Warp" : k == 3 ? "Shape" : k == 4 ? "Motion" : "Drive", bl, c); CHECK(c < -38, "knob %d clicks %.1f", k, c); }
  // Motion is locked to the song: the same place in the bar sounds the same
  { Fx f; f.pick(MOTION, "1 BAR"); f.beat = 0; const double bar = 240 / 174.; const Buf o = f.run(tone(bar * 4, [](double t) { return saw(t, 110); })); double w = 0; for (int i = 0; i < 16; ++i) w = std::max(w, fabs(rms(o, bar * (2 + i / 16.), bar * (2 + (i + 1) / 16.)) - rms(o, bar * (3 + i / 16.), bar * (3 + (i + 1) / 16.)))); CHECK(w < 1, "Motion drifts: %.1f dB", w); }
  // silence in, silence out; and nothing silly from random knobs or broken input
  { Fx f; Buf in = bass; in.resize(in.size() * 3); const Buf o = f.run(in); CHECK(peak(o, 10) == 0.f, "never goes quiet"); }
  for (int s = 1; s <= 8; ++s) { g_r = s * 7919; Fx f; int n = 0; Buf in = tone(15, [&](double t) { return saw(t, 40 + 20 * floor(t)) * (rnd() < .0005 ? 40 : 1); }); if (s == 3) in[90000] = NAN; const Buf o = f.run(in, s % 2 ? 37 : 256, [&](double) { if (++n % 4 == 0) f.set((int)(rnd() * 5.99f), rnd()); }); CHECK(peak(o) <= 1.f, "random %d: %.2f", s, peak(o)); }
  { Fx f; f.set(WARP, 1); f.set(DRIVE, 1); f.pick(MOTION, "1/8"); const auto a = std::chrono::steady_clock::now(); f.run(bass); printf("CPU %.2f %% of real time here\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count() / 4 * 100); }
  printf("%d passed, %d failed\n", g_pass, g_fail); return g_fail != 0;
}
