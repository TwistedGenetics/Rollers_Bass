// Tests a built MPC Sample synth through its real VST2 entry point, the way
// SXL and the MPC call it (44.1 kHz).  ./synth_test <plugin .so> [outdir]
// Works for Rollers and Hoover: parameters are found by name.

#include <dlfcn.h>
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "mpc_vst2_abi.h"

static const float SR = 44100.f;
static int g_fail = 0, g_pass = 0;
#define CHECK(ok, ...) do { if (ok) ++g_pass; else { ++g_fail; if (g_fail < 40) { printf("FAIL  "); printf(__VA_ARGS__); printf("\n"); } } } while (0)
static VstTimeInfo g_time;
static bool g_play = false;   // the song is running
static double g_beat = 0;     // where it is
static double g_tick = 0;  // a host whose song position moves in steps
static VstIntPtr host(AEffect *, VstInt32 op, VstInt32, VstIntPtr, void *, float) {
  if (op == audioMasterVersion) return 2400;
  if (op == audioMasterGetTime) return (VstIntPtr)&g_time;
  return 0;
}
typedef AEffect *(*Entry)(audioMasterCallback);
static Entry g_entry;
typedef std::vector<float> Buf;  // interleaved stereo
struct Ev { double t; int a, b, c; };

struct Synth {
  AEffect *e;
  Synth() {
    e = g_entry(host);
    e->dispatcher(e, effOpen, 0, 0, nullptr, 0);
    e->dispatcher(e, effSetSampleRate, 0, 0, nullptr, SR);
    e->dispatcher(e, effSetBlockSize, 0, 512, nullptr, 0);
    e->dispatcher(e, effSetProgram, 0, 0, nullptr, 0);
    resume();
    run(.02);  // the MPC has audio running before anyone touches a knob
    preset0 = text(par("Preset"));
  }
  ~Synth() { e->dispatcher(e, effClose, 0, 0, nullptr, 0); }
  void resume() { e->dispatcher(e, effMainsChanged, 0, 1, nullptr, 0); }
  void suspend() { e->dispatcher(e, effMainsChanged, 0, 0, nullptr, 0); }
  std::string name(int p) { char b[64] = {}; e->dispatcher(e, effGetParamName, p, 0, b, 0); return b; }
  std::string shown(int p) { char b[64] = {}; e->dispatcher(e, effGetParamDisplay, p, 0, b, 0); return b; }
  // As the tests name things: in capitals, but for the presets.
  std::string text(int p) { std::string t = shown(p); const std::string n = name(p); if (n != "Preset" && n != "My Preset" && n != "Name" && t.find("Hz") == std::string::npos && t.find("ms") == std::string::npos && t.find(" st") == std::string::npos && t.find(" ct") == std::string::npos && t.find(" k") == std::string::npos && t.find(" s") == std::string::npos && t[0] != 'x') for (char &c : t) c = (char)toupper(c); return t; }
  int par(const char *n) { for (int i = 0; i < e->numParams; ++i) if (name(i) == n) return i; return -1; }
  bool has(const char *n) { return par(n) >= 0; }
  void set(const char *n, float v) { const int p = par(n); if (p >= 0) e->setParameter(e, p, v); }
  // Set a knob to the position whose text is t.
  void pick(const char *n, const char *t) {
    const int p = par(n);
    for (int i = 0; i <= 1200; ++i) { e->setParameter(e, p, i / 1200.f); if (text(p) == t) return; }
    CHECK(false, "%s has no '%s'", n, t);
  }
  // A button on a knob: rest on it, and go back to the middle.
  std::string press(const char *n, const char *t) { pick(n, t); run(.75); const std::string said = text(par(n)); pick(n, "-"); run(.02); return said; }
  void send(int a, int b, int c, int off = 0) {
    VstMidiEvent m = {}; m.type = kVstMidiType; m.byteSize = sizeof(m); m.deltaFrames = off;
    m.midiData[0] = (char)a; m.midiData[1] = (char)b; m.midiData[2] = (char)c;
    VstEvents ev = {}; ev.numEvents = 1; ev.events[0] = (VstEvent *)&m;
    e->dispatcher(e, effProcessEvents, 0, 0, &ev, 0);
  }
  // Runs for `secs`; ev in time order; knob called before every block.
  Buf run(double secs, std::vector<Ev> ev = {}, int block = 128, std::function<void(float)> knob = nullptr) {
    const int N = (int)(secs * SR);
    Buf o((size_t)N * 2);
    std::vector<float> l(block), r(block);
    size_t k = 0;
    for (int p = 0; p < N; p += block) {
      const int n = std::min(block, N - p);
      if (knob) knob(p / SR);
      g_time.flags = kVstTempoValid | (g_play ? kVstPpqPosValid | kVstTransportPlaying : 0);
      g_time.ppqPos = g_tick > 0 ? floor(g_beat / g_tick) * g_tick : g_beat;
      if (g_play) g_beat += n * g_time.tempo / 60.0 / SR;
      for (; k < ev.size() && ev[k].t * SR < p + n; ++k) send(ev[k].a, ev[k].b, ev[k].c, std::max(0, (int)(ev[k].t * SR) - p));
      std::fill(l.begin(), l.end(), 0.f); std::fill(r.begin(), r.end(), 0.f);
      float *b[2] = {l.data(), r.data()};
      e->processReplacing(e, b, b, n);
      for (int i = 0; i < n; ++i) { o[2 * (p + i)] = l[i]; o[2 * (p + i) + 1] = r[i]; }
    }
    return o;
  }
  // A plain steady tone for measuring: sub or a single-pitch saw pair, dark.
  void plain() {
    pick("Preset", preset0.c_str()); run(0.01);
    if (has("Blend")) { pick("Mode", "SUB"); set("Blend", 0); set("Drop", 0); set("Detune", 0); set("Drift", 0); set("Drive", 0); set("Crunch", 0); set("Squash", 0); set("Bite", 0); set("Growl", 0); set("Sub Dirt", 0); }
    else { pick("Character", "REESE"); set("Detune", 0); pick("Dive", "0 st"); set("Chorus", 0); set("Drift", 0); set("Sub", 0); set("Drive", 0); }
    set("Reso", 0); pick("Env Amt", "0%"); pick("Filter", "LP 24"); set("Sustain", 1); set("Velocity", 0); set("Glide", 0); pick("Play", "MONO");
    set("Attack", .15f); set("Release", .3f);
    run(0.1);
  }
  std::string preset0;
};

static uint32_t g_rng = 1;
static float rnd() { g_rng = g_rng * 1664525u + 1013904223u; return (int32_t)g_rng / 2147483648.f; }
static int ri(int n) { return std::min(n - 1, (int)((rnd() + 1.f) * .5f * n)); }
static bool finite(const Buf &b) {
  for (float x : b) { uint32_t u; memcpy(&u, &x, 4); if ((u & 0x7F800000u) == 0x7F800000u) return false; }
  return true;
}
static float peak(const Buf &b, float t0 = 0, float t1 = 1e9f) {
  float p = 0;
  for (size_t i = (size_t)(t0 * SR) * 2; i < b.size() && i < (double)t1 * SR * 2; ++i) p = std::max(p, fabsf(b[i]));
  return p;
}
static float rmsDb(const Buf &b, float t0, float t1) {
  double s = 0; size_t n = 0;
  for (size_t i = (size_t)(t0 * SR) * 2; i < b.size() && i < (size_t)(t1 * SR) * 2; ++i, ++n) s += (double)b[i] * b[i];
  return 10.f * log10f((float)(s / std::max<size_t>(n, 1)) + 1e-14f);
}
static float dcOf(const Buf &b, float t0, float t1) {
  double s = 0; size_t n = 0;
  for (size_t i = (size_t)(t0 * SR) * 2; i < b.size() && i < (size_t)(t1 * SR) * 2; i += 2, ++n) s += b[i];
  return fabsf((float)(s / std::max<size_t>(n, 1)));
}
// Click detector: the test chord has nothing above 250 Hz, so anything left
// after three 4 kHz high-passes is a click or zipper noise.
static float clickPeak(const Buf &b, float t0, float t1) {
  const float a = 1.f - expf(-6.2831853f * 4000.f / SR);
  float z[2][3] = {}, p = 0;
  for (size_t i = 0; i < b.size() / 2; ++i)
    for (int c = 0; c < 2; ++c) {
      float x = b[2 * i + c];
      for (int k = 0; k < 3; ++k) { z[c][k] += a * (x - z[c][k]); x -= z[c][k]; }
      if (i > t0 * SR && i < t1 * SR) p = std::max(p, fabsf(x));
    }
  return p;
}
static float db(float x) { return 20.f * log10f(x + 1e-9f); }

static void writeWav(const std::string &path, const Buf &b) {
  FILE *f = fopen(path.c_str(), "wb");
  if (!f) return;
  auto w32 = [&](uint32_t v) { fwrite(&v, 4, 1, f); };
  auto w16 = [&](uint16_t v) { fwrite(&v, 2, 1, f); };
  const uint32_t n = (uint32_t)b.size() * 2;
  fwrite("RIFF", 1, 4, f); w32(36 + n); fwrite("WAVEfmt ", 1, 8, f);
  w32(16); w16(1); w16(2); w32((uint32_t)SR); w32((uint32_t)SR * 4); w16(4); w16(16);
  fwrite("data", 1, 4, f); w32(n);
  for (float x : b) w16((uint16_t)(int16_t)lrintf(std::max(-1.f, std::min(1.f, x)) * 32767.f));
  fclose(f);
}

// Pitch by counting cycles (upward zero crossings of a low-passed signal).
static double pitchOf(const Buf &b, double t0, double t1, double guess) {
  const float a = 1.f - expf(-6.2831853f * (float)guess * 1.2f / SR);
  float z[4] = {}, last = 0;
  double first = -1, end = 0; int n = -1;
  for (size_t i = 0; i < b.size() / 2 && i < t1 * SR; ++i) {
    float x = b[2 * i];
    for (float &s : z) { s += a * (x - s); x = s; }
    if (i > t0 * SR && last <= 0 && x > 0) { const double at = i - x / (x - last); if (first < 0) first = at; end = at; ++n; }
    last = x;
  }
  return n > 0 ? n * SR / (end - first) : 0;
}
static double cents(double f, double want) { return f > 0 ? 1200 * log2(f / want) : 9999; }
static double hz(double note) { return 440 * pow(2, (note - 69) / 12); }

int main(int argc, char **argv) {
  if (argc < 2) return 2;
  void *lib = dlopen(argv[1], RTLD_NOW);
  if (!lib) { printf("%s\n", dlerror()); return 2; }
  g_entry = (Entry)dlsym(lib, "VSTPluginMain");
  const std::string outDir = argc > 2 ? argv[2] : "";
  g_time.tempo = 174.0; g_time.flags = kVstTempoValid;

  // 1) Tuning, octave, fine, bend, glide.
  double worst = 0;
  for (int note = 24; note <= 96; note += 6) {
    Synth s; s.plain(); s.set("Cutoff", note > 72 ? 1.f : .7f);
    const double c = cents(pitchOf(s.run(3, {{0, 0x90, note, 100}}), 1, 3, hz(note)), hz(note));
    worst = std::max(worst, fabs(c));
    CHECK(fabs(c) < 2, "note %d is %.1f cents out", note, c);
  }
  printf("\n1) Tuning C1 to C7: within %.2f cents\n", worst);
  auto tone = [](std::function<void(Synth &)> f, std::vector<Ev> ev, double want, const char *what) {
    Synth s; s.plain(); s.set("Cutoff", .7f); f(s);
    const double c = cents(pitchOf(s.run(4, ev), 2, 4, hz(want)), hz(want));
    CHECK(fabs(c) < 3, "%s: %.1f cents out", what, c);
  };
  tone([](Synth &s) { s.pick("Octave", "+1"); }, {{0, 0x90, 48, 100}}, 60, "Octave +1");
  tone([](Synth &s) { s.pick("Fine", "+50 ct"); }, {{0, 0x90, 48, 100}}, 48.5, "Fine +50");
  tone([](Synth &) {}, {{0, 0x90, 48, 100}, {.5, 0xE0, 127, 127}}, 50, "bend up 2");
  tone([](Synth &s) { s.pick("Bend", "12 st"); }, {{0, 0x90, 48, 100}, {.5, 0xE0, 0, 0}}, 36, "bend down 12");
  tone([](Synth &s) { s.set("Glide", 1); }, {{0, 0x90, 36, 100}, {.5, 0x90, 55, 100}}, 55, "glide lands");
  tone([](Synth &s) { s.pick("Play", "LEGATO"); }, {{0, 0x90, 36, 100}, {.3, 0x90, 48, 100}, {.6, 0x80, 48, 0}}, 36, "back to the held note");
  { Synth s; s.plain(); s.set("Cutoff", .7f); s.set("Glide", 1);
    const Buf o = s.run(2.5, {{0, 0x90, 36, 100}, {.5, 0x90, 60, 100}});
    const double mid = pitchOf(o, .9, 1.1, 200); CHECK(mid > hz(37) && mid < hz(59), "no glide: %.0f Hz halfway", mid); }

  // 1b) The sub and the saws tuned apart (Rollers).
  { Synth has; if (has.par("Sub Pitch") >= 0) {
    auto part = [](const char *mode, float blend, std::function<void(Synth &)> f) { Synth s; s.plain(); s.pick("Mode", mode); s.set("Blend", blend); s.set("Detune", 0); s.set("Drift", 0); s.set("Drive", 0); s.set("Cutoff", 1); f(s); return s.run(3, {{0, 0x90, 48, 100}}); };
    auto at = [](const Buf &o, double want, const char *n) { const double c = cents(pitchOf(o, 1, 3, hz(want)), hz(want)); CHECK(fabs(c) < 3, "%s: %.1f cents out", n, c); };
    auto apart = [](const Buf &x, const Buf &y) { double d = 0, r = 0; for (size_t i = 0; i < x.size(); ++i) { d += pow(x[i] - y[i], 2); r += pow(x[i], 2); } return 10 * log10(d / r + 1e-20); };
    auto none = [](Synth &) {};
    for (const char *m : {"SUB+RS", "HOOVER"}) {
      at(part(m, 0, [](Synth &s) { s.pick("Sub Pitch", "-12 st"); }), 36, "sub down 12"); at(part(m, 0, [](Synth &s) { s.pick("Sub Pitch", "+7 st"); }), 55, "sub up 7");
      CHECK(apart(part(m, 0, none), part(m, 0, [](Synth &s) { s.pick("Top Pitch", "+12 st"); s.set("Top Fine", .9f); })) < -180, "%s: the top moves the sub", m);
      CHECK(apart(part(m, 1, none), part(m, 1, [](Synth &s) { s.pick("Top Pitch", "+12 st"); })) > -6 && apart(part(m, .5f, none), part(m, .5f, [](Synth &s) { s.pick("Sub Pitch", "-12 st"); })) > -6, "%s: does nothing", m);
      at(part(m, 0, [](Synth &s) { s.pick("Source 1", "LFO 1"); s.pick("Dest 1", "TOP PIT"); s.set("Amount 1", 1); }), 48, "an LFO on the top leaves the sub"); }
    at(part("REESE", 1, [](Synth &s) { s.pick("Top Pitch", "+12 st"); }), 60, "top up 12"); at(part("REESE", 1, [](Synth &s) { s.pick("Top Pitch", "-5 st"); }), 43, "top down 5"); at(part("REESE", 1, [](Synth &s) { s.pick("Top Fine", "+50 ct"); }), 48.5, "top fine");
    at(part("SUB", 0, [](Synth &s) { s.pick("Sub Pitch", "-5 st"); }), 43, "SUB mode"); at(part("SUB+RS", 0, [](Synth &s) { s.pick("Sub Pitch", "-12 st"); s.pick("Octave", "+1"); }), 48, "with Octave");
    { Synth s; s.pick("Sub Pitch", "-12 st"); s.pick("Top Pitch", "+7 st"); s.run(.1); s.set("Preset", .1f); s.run(.1); CHECK(s.text(s.par("Sub Pitch")) == "0 st" && s.text(s.par("Top Pitch")) == "0 st", "a preset leaves the tuning: %s", s.text(s.par("Sub Pitch")).c_str()); }
    printf("1b) Sub and top tuned apart\n"); } }

  // 1c) The warp and the width, on the top only (Rollers).
  { Synth has; if (has.par("Warp") >= 0) {
    auto play = [](const char *mode, float blend, std::function<void(Synth &)> f) { Synth s; s.plain(); s.pick("Mode", mode); s.set("Blend", blend); s.set("Detune", .3f); s.set("Cutoff", .8f); s.set("Volume", .35f); f(s); return s.run(2.5, {{0, 0x90, 36, 100}, {2, 0x80, 36, 0}}); };
    auto apart = [](const Buf &x, const Buf &y) { double d = 0, r = 0; for (size_t i = 0; i < x.size(); ++i) { d += pow(x[i] - y[i], 2); r += pow(x[i], 2); } return 10 * log10(d / r + 1e-20); };
    auto mix = [](const Buf &o, float right) { Buf m(o.size()); for (size_t i = 0; i < o.size(); i += 2) m[i] = m[i + 1] = .5f * (o[i] + right * o[i + 1]); return m; };
    auto lows = [](const Buf &o) { Buf q = o; float z[4] = {}; for (size_t i = 0; i < q.size(); i += 2) { float x = q[i]; for (float &a : z) { a += .0114f * (x - a); x = a; } q[i] = q[i + 1] = x; } return rmsDb(q, .5f, 1.9f); };
    auto none = [](Synth &) {};
    const Buf plain = play("SUB+RS", .6f, none);
    CHECK(apart(plain, play("SUB+RS", .6f, [](Synth &s) { s.pick("Shape", "RIP"); s.set("Morph", .9f); s.set("W Freq", .8f); s.set("W Drive", 1); })) < -180, "Warp at 0 is not off");
    for (const char *m : {"SUB+RS", "HOOVER", "SUB"}) for (const char *k : {"Warp", "Width"})
      CHECK(apart(play(m, 0, none), play(m, 0, [&](Synth &s) { s.set(k, 1); s.set("Morph", .7f); })) < -100, "%s: %s reaches the sub", m, k);
    printf("1c) Warp: change and level against the plain sound (dB)\n");
    for (const char *sh : {"TALK", "ACID", "RIP", "COMB", "PHASE", "METAL", "MELT", "TWIST"}) for (float mo : {0.f, .5f, 1.f}) {
      const Buf o = play("SUB+RS", 1, [&](Synth &s) { s.set("Warp", .75f); s.pick("Shape", sh); s.set("Morph", mo); }), ref = play("SUB+RS", 1, none);
      const float lv = rmsDb(o, .5f, 1.9f) - rmsDb(ref, .5f, 1.9f); if (mo == .5f) printf("   %-6s %6.1f %6.1f\n", sh, apart(ref, o), lv);
      CHECK(apart(ref, o) > -12 && fabsf(lv) < 5 && finite(o) && peak(o) <= .971f, "%s at %.1f: change %.1f, level %.1f", sh, mo, apart(ref, o), lv); }
    for (const char *m : {"SUB+RS", "HOOVER", "REESE"}) for (float w : {0.f, .75f}) {
      auto f = [&](float wide) { return play(m, .7f, [&](Synth &s) { s.set("Warp", w); s.set("Width", wide); }); };
      const Buf a = f(0), b = f(1), mid = mix(b, 1), side = mix(b, -1);
      const float sd = rmsDb(side, .5f, 1.9f) - rmsDb(mid, .5f, 1.9f), lo = lows(side) - lows(mid);
      printf("   %-6s warp %2.0f: side %5.1f dB, side below 80 Hz %5.1f dB, mono sum off by %.0f dB\n", m, w * 100, sd, lo, apart(a, mid));
      CHECK(sd > -14 && sd < 0, "%s: width %.1f dB", m, sd); CHECK(lo < -20, "%s: the lows are spread: %.1f dB", m, lo); CHECK(apart(a, mid) < -90, "%s: mono sum changes: %.0f dB", m, apart(a, mid)); CHECK(peak(b, 2.45f) == 0.f || peak(b, 2.45f) < .001f, "%s: the width rings on", m); }
    { // loud and squashed: still inside the limiter, and still mono-safe
      auto f = [&](float wide) { Synth s; s.run(.02); s.set("Squash", 1); s.set("Width", wide); s.set("Volume", 1); return s.run(2, {{0, 0x90, 33, 127}}); };
      const Buf a = f(0), b = f(1); printf("   loud, squashed: peak %.2f, side %.1f dB, mono sum off by %.0f dB\n", peak(b), rmsDb(mix(b, -1), .5f, 1.9f) - rmsDb(a, .5f, 1.9f), apart(a, mix(b, 1))); CHECK(peak(b) <= .971f && apart(a, mix(b, 1)) < -60, "loud: peak %.2f, mono sum %.0f dB", peak(b), apart(a, mix(b, 1))); }
    { Synth s; s.set("Warp", 1); s.set("Width", 1); s.set("Morph", 1); s.run(.1); s.set("Preset", .1f); s.run(.1); CHECK(s.text(s.par("Warp")) == "0%" && s.text(s.par("Width")) == "0%" && s.text(s.par("Morph")) == "30%", "a preset leaves the warp"); }
  } }

  // 2) Stuck notes: a storm of notes, then everything let go.
  std::vector<std::string> plays = {"MONO", "LEGATO"};
  { Synth s; s.e->setParameter(s.e, s.par("Play"), 1.f); if (s.text(s.par("Play")) == "POLY") plays.push_back("POLY"); }
  for (auto &pl : plays) for (int seed = 1; seed <= 6; ++seed) {
    g_rng = seed * 104729;
    Synth s; s.plain(); s.pick("Play", pl.c_str());
    std::vector<Ev> ev; std::vector<int> held; bool pedal = false;
    for (double t = 0; t < 6; t += .004 + .02 * (rnd() + 1)) {
      const int what = ri(20);
      if (what < 10) { const int n = 30 + ri(40); ev.push_back({t, 0x90, n, 1 + ri(127)}); held.push_back(n); }
      else if (what < 18 && !held.empty()) { const int i = ri((int)held.size()); ev.push_back({t, ri(2) ? 0x80 : 0x90, held[i], 0}); held.erase(held.begin() + i); }
      else if (what == 18) { pedal = !pedal; ev.push_back({t, 0xB0, 64, pedal ? 127 : 0}); }
      else if (what == 19) ev.push_back({t, 0xE0, ri(128), ri(128)});
    }
    double t = 6.1;
    if (seed % 3 == 0) ev.push_back({t, 0xB0, seed % 2 ? 123 : 120, 0});
    else for (int n : held) ev.push_back({t += .001, 0x80, n, 0});
    ev.push_back({t + .001, 0xB0, 64, 0});
    const Buf o = s.run(9, ev, seed % 2 ? 128 : 37);
    CHECK(peak(o, 1, 6) > .01f, "%s: silent", pl.c_str());
    CHECK(peak(o, 8.5, 9) == 0.f, "%s seed %d: a note is stuck (%.4f)", pl.c_str(), seed, peak(o, 8.5, 9));
  }
  { Synth s; s.plain(); const Buf o = s.run(3, {{0, 0x90, 40, 100}, {1, 0x80, 40, 0}, {1.0001, 0x90, 40, 100}, {1.5, 0x80, 40, 0}});
    CHECK(peak(o, 1.1, 1.4) > .01f && peak(o, 2.8, 3) == 0.f, "repeated note"); }

  // 3) Clicks: dark low tone, energy above 4 kHz.
  printf("\n3) Energy above 4 kHz on a dark low tone (dB peak)\n");
  auto click = [](std::function<void(Synth &)> f, std::vector<Ev> ev, std::function<void(Synth &, float)> mv = nullptr) {
    float w = 0;
    for (int block : {64, 512}) {
      Synth s; s.plain(); s.set("Cutoff", .25f); f(s); s.run(.3);
      const Buf o = s.run(5, ev, block, [&](float t) { if (mv && t > 1.f) mv(s, t); });
      w = std::max(w, clickPeak(o, .3f, 5.f) / std::max(.05f, peak(o)));
    }
    return db(w);
  };
  auto none = [](Synth &) {};
  std::vector<Ev> hold = {{0, 0x90, 36, 100}}, line, over;
  for (int i = 0; i < 24; ++i) { const int n = 33 + (i * 5) % 14; line.push_back({i * .2, 0x90, n, 60 + (i * 37) % 60}); line.push_back({i * .2 + .1, 0x80, n, 0}); }
  for (int i = 0; i < 24; ++i) { const int n = 33 + (i * 5) % 14; over.push_back({i * .2, 0x90, n, 100}); if (i) over.push_back({i * .2 + .05, 0x80, 33 + ((i - 1) * 5) % 14, 0}); }
  auto tri = [](float t) { const float p = fmodf(t, 2.f); return p < 1.f ? p : 2.f - p; };
  struct { std::string n; float v; } rows[] = {
      {"held note", click(none, hold)},
      {"short notes", click(none, line)},
      {"overlapping notes, mono", click(none, over)},
      {"overlapping notes, legato", click([](Synth &s) { s.pick("Play", "LEGATO"); }, over)},
      {"Cutoff swept", click(none, hold, [&](Synth &s, float t) { s.set("Cutoff", .4f * tri(t)); })},
      {"Volume swept", click(none, hold, [&](Synth &s, float t) { s.set("Volume", tri(t)); })},
      {"Reso swept", click(none, hold, [&](Synth &s, float t) { s.set("Reso", tri(t)); })},
      {"Bend moved", click(none, hold, [&](Synth &s, float t) { if (fmodf(t, .2f) < .003f) s.send(0xE0, 0, ri(128)); })},
      {"Drive swept", click(none, hold, [&](Synth &s, float t) { s.set("Drive", tri(t)); })},
      {plays.size() > 2 ? "poly, stealing voices" : "legato, fast", click([&](Synth &s) { s.pick("Play", plays.back().c_str()); }, over)},
  };
  for (auto &r : rows) { printf("   %-28s %6.1f\n", r.n.c_str(), r.v); CHECK(r.v < -44.f, "%s clicks: %.1f dB", r.n.c_str(), r.v); }

  // 3b) Hoover: Character changes, and the Reese's sub keeps its level
  // whatever Drive and Cutoff do.
  if (outDir != "-" && Synth().has("Character")) {
    const float c = click(none, hold, [&](Synth &s, float t) { if (fmodf(t, .25f) < .012f) s.set("Character", (int)(t * 4) % 4 / 3.f); });
    printf("   %-28s %6.1f\n", "Character changed", c); CHECK(c < -44.f, "Character clicks: %.1f dB", c);
    auto subLevel = [](float drive, float cut) {
      Synth s; s.plain(); s.set("Sub", .6f); s.set("Drive", drive); s.set("Cutoff", cut); s.set("Volume", .5f);
      const Buf o = s.run(3, {{0, 0x90, 48, 100}});  // sub at C2, 65.4 Hz
      double re = 0, im = 0; const double w = 2 * M_PI * hz(36) / SR; int n = 0;
      for (size_t i = (size_t)SR; i < o.size() / 2; ++i, ++n) { re += o[2 * i] * cos(w * i); im += o[2 * i] * sin(w * i); }
      return db((float)(2 * sqrt(re * re + im * im) / n));
    };
    const float a = subLevel(0, .3f), b = subLevel(1, .3f), d = subLevel(1, 1), e = subLevel(0, 0);
    printf("   Reese sub level: %.1f dB clean, %.1f full Drive, %.1f Drive and filter open, %.1f filter shut\n", a, b, d, e);
    CHECK(fabsf(a - b) < .5f && fabsf(a - d) < .5f && fabsf(a - e) < .5f, "the Reese sub changes level");
  }

  // 4) Presets.
  std::vector<std::string> names; std::vector<float> lev;
  { Synth s; for (int i = 0; i < s.e->numPrograms; ++i) { char b[64] = {}; s.e->dispatcher(s.e, effGetProgramNameIndexed, i, -1, b, 0); names.push_back(b); } }
  CHECK(names.size() == (Synth().has("Blend") ? 32u : 24u), "%d presets", (int)names.size());
  std::vector<Ev> riff;
  { const int n[] = {33, 33, 36, 33, 40, 38, 33, 31}; const float len[] = {.3f, .12f, .25f, .3f, .15f, .3f, .3f, .5f};
    double t = 0; for (int r = 0; r < 2; ++r) for (int i = 0; i < 8; ++i) { riff.push_back({t, 0x90, n[i], 80 + (i % 3) * 20}); riff.push_back({t + len[i] * .9, 0x80, n[i], 0}); t += .345; } }
  printf("\n4) Presets, a 174 BPM bassline (dB)\n   %-12s %7s %7s\n", "", "loud", "peak");
  for (size_t p = 0; p < names.size(); ++p) {
    Synth s; const int kp = s.par("Preset");
    s.e->setParameter(s.e, kp, (float)p / (names.size() + 15)); s.run(.05);
    CHECK(s.text(kp) == names[p], "Preset knob shows %s, program is %s", s.text(kp).c_str(), names[p].c_str());
    Synth q; q.e->dispatcher(q.e, effSetProgram, 0, (VstIntPtr)p, nullptr, 0); q.run(.05);
    for (int i = 0; i < s.e->numParams; ++i) CHECK(s.text(i) == q.text(i), "%s: %s differs between the knob and the preset menu", names[p].c_str(), s.name(i).c_str());
    g_play = true; g_beat = 0;
    const Buf o = s.run(7, riff);
    g_play = false;
    float l = -99;  // the loudest 100 ms: fair to plucks and long notes alike
    for (float t = 0; t < 5.4f; t += .05f) l = std::max(l, rmsDb(o, t, t + .1f));
    lev.push_back(l);
    printf("   %-12s %7.1f %7.1f\n", names[p].c_str(), l, db(peak(o)));
    CHECK(finite(o) && peak(o) <= .971f, "%s peak %.3f", names[p].c_str(), peak(o));
    bool mono = true; if (s.text(s.par("Width")) == "0%" || s.par("Width") < 0) for (size_t i = 0; i < o.size(); i += 2) mono = mono && o[i] == o[i + 1];
    CHECK(mono, "%s: left and right differ", names[p].c_str());
    CHECK(fabsf(dcOf(o, 0, 5.5f)) < .01f, "%s DC %.4f", names[p].c_str(), dcOf(o, 0, 5.5f));
    if (!outDir.empty()) { char b[8]; snprintf(b, 8, "%02d ", (int)p + 1); writeWav(outDir + "/" + b + names[p] + ".wav", o); }
  }
  const float spread = *std::max_element(lev.begin(), lev.end()) - *std::min_element(lev.begin(), lev.end());
  printf("   spread %.1f dB\n", spread);
  CHECK(spread < 3.f, "preset levels spread %.1f dB", spread);

  // 5) A project keeps an edited preset (loading it must not reset the edits).
  {
    Synth s; s.e->setParameter(s.e, s.par("Preset"), 5.f / (names.size() + 15)); s.run(.05);
    s.set("Cutoff", .37f); s.set("Attack", .5f); s.run(.05);
    void *c = nullptr; const VstIntPtr n = s.e->dispatcher(s.e, effGetChunk, 0, 0, &c, 0);
    std::vector<char> keep((char *)c, (char *)c + n);
    Synth q; q.run(.05); q.e->dispatcher(q.e, effSetChunk, 0, n, keep.data(), 0); q.run(.2); q.suspend(); q.resume(); q.run(.2);
    for (int i = 0; i < s.e->numParams; ++i) CHECK(s.text(i) == q.text(i), "project reload: %s is %s, was %s", s.name(i).c_str(), q.text(i).c_str(), s.text(i).c_str());
    // the host's nudge of parameter 0 on every load changes nothing
    const float v = q.e->getParameter(q.e, 0); q.e->setParameter(q.e, 0, 1.f); q.e->setParameter(q.e, 0, v); q.run(.05);
    CHECK(q.text(0) == s.text(0) && q.text(2) == s.text(2), "the parameter 0 nudge changed the sound");
  }

  // 6) Anything goes: random knobs and notes stay bounded.
  for (int seed = 1; seed <= 10; ++seed) {
    g_rng = seed * 7919; Synth s; int n = 0; std::vector<Ev> ev;
    for (double t = 0; t < 20; t += .05) ev.push_back({t, 0x90, ri(128), ri(128)});
    const Buf o = s.run(20, ev, seed % 2 ? 33 : 256, [&](float) { if (++n % 5 == 0) s.e->setParameter(s.e, ri(s.e->numParams), (rnd() + 1) * .5f); });
    CHECK(finite(o) && peak(o) <= .971f, "random: peak %.2f", peak(o));
  }

  // 7) The screen: names and values short enough for big text.
  { Synth s; for (int p = 0; p < s.e->numParams; ++p) { CHECK(s.name(p).size() <= 9, "name %s", s.name(p).c_str());
      for (int i = 0; i <= 200; ++i) { s.e->setParameter(s.e, p, i / 200.f); const std::string t = s.text(p); CHECK(!t.empty() && t.size() <= (s.name(p) == "Preset" || s.name(p) == "My Preset" ? 11u : 8u), "%s: %s", s.name(p).c_str(), t.c_str()); } } }

  // 8) CPU, worst preset with the most voices it can have.
  { double w = 0; std::string who;
    for (size_t p = 0; p < names.size(); ++p) { Synth s; s.e->setParameter(s.e, s.par("Preset"), (float)p / (names.size() + 15)); s.run(.05); if (plays.size() > 2) s.pick("Play", "POLY"); s.set("Drive", 1); s.set("Crunch", 1); s.set("Warp", 1); s.set("Width", 1);
      const auto a = std::chrono::steady_clock::now(); s.run(6, {{0, 0x90, 36, 100}, {0, 0x90, 43, 100}, {0, 0x90, 48, 100}, {0, 0x90, 55, 100}});
      const double pc = std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count() / 6 * 100; if (pc > w) { w = pc; who = names[p]; } }
    printf("\n8) CPU: worst %.2f %% of real time on this machine (%s)\n", w, who.c_str()); }

  // 9) LFOs: speed, what restarts them, where they go, and drawing. A square
  // on VOLUME at 100 % turns the note on and off, so its edges can be timed.
  {
    auto gate = [](Synth &s, const char *run, const char *rate) {
      s.plain(); s.set("Cutoff", 1); s.set("Attack", 0);
      s.pick("L1 Shape", "SQUARE"); s.pick("L1 Run", run); s.run(.05); s.pick("L1 Rate", rate);
      s.pick("Source 1", "LFO 1"); s.pick("Dest 1", "VOLUME"); s.set("Amount 1", 1); s.run(.05);
    };
    auto edges = [](const Buf &o, double t0) {  // times it goes quiet (-) or loud (+)
      std::vector<double> e; const int w = 44; bool on = false, first = true;
      const float top = peak(o) * .4f;
      for (size_t i = (size_t)(t0 * SR); (i + w) * 2 < o.size(); i += w) {
        float p = 0; for (int k = 0; k < w; ++k) p = std::max(p, fabsf(o[2 * (i + k)]));
        const bool now = p > top;
        if (!first && now != on) e.push_back((now ? 1 : -1) * (i / (double)SR));
        on = now; first = false;
      }
      return e;
    };
    const double beat = 60 / g_time.tempo;
    // every edge must be a whole number of `half` after t0
    auto grid = [&](const std::vector<double> &e, double t0, double half, int want, const char *what) {
      double w = 0;
      for (double t : e) { const double x = (fabs(t) - t0) / half; w = std::max(w, fabs(x - round(x)) * half); 
        CHECK((((long)round(x)) % 2 == 0) == (t > 0), "%s: upside down at %.3f", what, fabs(t)); }
      CHECK(abs((int)e.size() - want) <= 1, "%s: %d edges, not %d", what, (int)e.size(), want);
      CHECK(w < .005, "%s: an edge is %.1f ms out", what, w * 1000);
      printf("   %-34s %3d edges, within %.1f ms\n", what, (int)e.size(), w * 1000);
    };
    printf("\n9) LFOs\n");
    for (int block : {64, 512}) {
      { Synth s; gate(s, "SYNC", "1/8"); g_play = true; g_beat = 3.3;  // the note is late and off the grid
        grid(edges(s.run(4, {{.137, 0x90, 84, 100}, {1.21, 0x90, 84, 100}}, block), .2), -3.3 * beat, beat / 4, 44, "SYNC 1/8, song from beat 3.3"); g_play = false; }
      { Synth s; gate(s, "SYNC TRG", "1/4 T"); g_play = true; g_beat = 1.7;
        grid(edges(s.run(4, {{.337, 0x90, 84, 100}}, block), .36), .337, beat / 3, 31, "SYNC TRG 1/4 T from the note"); g_play = false; }
      { Synth s; gate(s, "SYNC", "1/4");
        CHECK(edges(s.run(4, {{0, 0x90, 84, 100}}, block), .1).size() >= 21, "SYNC stands still when the song is stopped"); }
      { Synth s; gate(s, "TRIG", "5.0 Hz"); const float r = s.e->getParameter(s.e, s.par("L1 Rate"));
        const double hzv = .02 * pow(2000., r);
        grid(edges(s.run(3, {{.337, 0x90, 84, 100}}, block), .36), .337, .5 / hzv, (int)(2.66 * hzv * 2), "TRIG 5 Hz from the note"); }
      { Synth s; gate(s, "FREE", "5.0 Hz"); const double half = .5 / (.02 * pow(2000., s.e->getParameter(s.e, s.par("L1 Rate"))));
        auto e = edges(s.run(4, {{0, 0x90, 84, 100}, {1.111, 0x90, 84, 100}, {2.345, 0x90, 84, 100}}, block), .05);
        for (size_t i = 0; i + 1 < e.size();)  // a new note's own attack isn't the LFO
          if (e[i] < 0 && fabs(e[i + 1]) - fabs(e[i]) < .012) e.erase(e.begin() + i, e.begin() + i + 2); else ++i;
        CHECK(e.size() > 30, "FREE: %d edges", (int)e.size());
        if (e.size() > 1) { const double t0 = fabs(e[0]) + (e[0] > 0 ? 0 : half); grid(e, t0, half, (int)e.size(), "FREE 5 Hz, notes don't restart it"); } }
      for (const char *run : {"ONE SHOT", "SYNC ONE"}) {
        Synth s; gate(s, run, run[0] == 'O' ? "2.0 Hz" : "1/2");
        const auto e = edges(s.run(4, {{.2, 0x90, 84, 100}, {2, 0x90, 84, 100}}, block), .21);
        CHECK(e.size() == 3 && e[0] < 0 && e[1] > 0 && e[2] < 0 && fabs(e[1] - 2) < .01 && fabs((fabs(e[2]) - 2) - (fabs(e[0]) - .2)) < .003,
              "%s: %d edges", run, (int)e.size());
      }
    }
    // Drawing: Step picks, Level sets, Pen DRAW paints every step it passes.
    { Synth s; s.pick("Template", "FLAT"); s.pick("Steps", "8"); s.run(.05);
      s.pick("Step", "3"); s.run(.02); s.pick("Level", "+60%"); s.run(.02);
      CHECK(s.text(s.par("S3")) == "+60%" && s.text(s.par("S2")) == "0%" && s.text(s.par("Template")) == "CUSTOM", "Level sets the step: %s", s.text(s.par("S3")).c_str());
      s.pick("Step", "5"); s.run(.02); CHECK(s.text(s.par("Level")) == "0%", "Level shows the step"); CHECK(s.text(s.par("S5")) == "0%", "moving Step drew with the pen up");
      s.pick("Level", "-80%"); s.pick("Pen", "DRAW"); s.run(.02); s.e->setParameter(s.e, s.par("Step"), 7 / 31.f); s.run(.02);
      CHECK(s.text(s.par("Step")) == "8" && s.text(s.par("S6")) == "-80%" && s.text(s.par("S7")) == "-80%" && s.text(s.par("S8")) == "-80%", "the pen skipped a step");
      CHECK(s.text(s.par("S3")) == "+60%" && s.text(s.par("S9")) == "0%", "the pen went too far");
      // the drawing survives a project, and a reload doesn't redraw it
      void *c = nullptr; const VstIntPtr n = s.e->dispatcher(s.e, effGetChunk, 0, 0, &c, 0);
      std::vector<char> keep((char *)c, (char *)c + n);
      Synth q; q.pick("Template", "GROWL"); q.run(.05); q.e->dispatcher(q.e, effSetChunk, 0, n, keep.data(), 0); q.run(.1);
      for (int i = 0; i < s.e->numParams; ++i) CHECK(s.text(i) == q.text(i), "drawing reload: %s is %s, was %s", s.name(i).c_str(), q.text(i).c_str(), s.text(i).c_str());
      // and it plays what was drawn: eight steps over a bar, read back as level
      Synth p; p.plain(); p.set("Cutoff", 1); p.set("Attack", 0);
      p.pick("Steps", "8"); p.pick("D Run", "SYNC TRG"); p.run(.05); p.pick("D Rate", "1 BAR"); p.pick("Source 1", "DRAWN"); p.pick("Dest 1", "VOLUME"); p.set("Amount 1", 1);
      const int lv[8] = {100, -100, 0, 50, -50, 100, -100, 60}; p.run(.02);
      for (int i = 0; i < 8; ++i) p.set(("S" + std::to_string(i + 1)).c_str(), (lv[i] + 100) / 200.f);
      p.run(.05); const Buf o = p.run(beat * 8, {{0, 0x90, 84, 100}});
      const float ref = rmsDb(o, beat * .1f, beat * .4f); double w = 0;
      for (int i = 0; i < 16; ++i) { const double t = i * beat / 2; const float want = (lv[i % 8] + 100) / 200.f;
        const double got = pow(10, (rmsDb(o, t + beat * .15, t + beat * .45) - ref) / 20); w = std::max(w, fabs(got - want)); }
      printf("   drawn steps play back within %.1f %%\n", w * 100); CHECK(w < .03, "drawn steps off by %.2f", w);
    }
    // Templates redraw at the new length, and none is out of range.
    { Synth s; const int t = s.par("Template"); for (int k = 1; k < 12; ++k) { s.e->setParameter(s.e, t, k / 19.f); s.pick("Steps", k % 2 ? "8" : "32"); s.run(.03);
        float a = 1, b = 0; for (int i = 1; i <= (k % 2 ? 8 : 32); ++i) { const float v = s.e->getParameter(s.e, s.par(("S" + std::to_string(i)).c_str())); a = std::min(a, v); b = std::max(b, v); }
        CHECK(k == 1 ? a == b : b - a > .5f, "template %s is flat", s.text(t).c_str()); } }
    // Every source reaches the sound, and every destination.
    auto diff = [&](const char *src, const char *dst, float amt) {
      Buf o[2];
      for (int k = 0; k < 2; ++k) { Synth s; s.pick("Preset", s.has("Blend") ? "Classic Rs" : "Rolling Rs"); s.run(.02); s.pick("Env Amt", "0%"); s.set("Velocity", 0); s.set("Cutoff", .5f); s.set("Reso", .3f); s.pick("Template", "GROWL"); s.pick("L1 Run", "TRIG"); s.pick("L2 Run", "TRIG"); s.set("L1 Rate", .6f); s.set("L2 Rate", .7f); s.set("Warp", dst[0] == 'M' || dst[0] == 'W' ? .7f : 0);
        if (std::string(dst).find("RATE") != std::string::npos) { s.pick("Source 2", dst[0] == 'D' ? "DRAWN" : (dst[1] == '1' ? "LFO 1" : "LFO 2")); s.pick("Dest 2", "CUTOFF"); s.set("Amount 2", .8f); s.pick("D Run", "TRIG"); }
        s.pick("Source 1", src); s.pick("Dest 1", dst); s.set("Amount 1", k ? amt : .5f); s.run(.05);
        o[k] = s.run(1.2, {{0, 0xB0, 1, 90}, {0, 0xD0, 90, 0}, {.05, 0x90, 43, 60}}); }
      CHECK(finite(o[1]) && peak(o[1]) <= .971f, "%s to %s", src, dst);
      double d = 0, r = 0; for (size_t i = 0; i < o[0].size(); ++i) { d += pow(o[0][i] - o[1][i], 2); r += pow(o[0][i], 2); }
      return 10 * log10(d / r + 1e-12); };
    std::vector<std::string> srcs, dsts;
    { Synth s; for (int w = 0; w < 2; ++w) { const int p = s.par(w ? "Dest 1" : "Source 1"); auto &v = w ? dsts : srcs;
        for (int i = 0; i <= 400; ++i) { s.e->setParameter(s.e, p, i / 400.f); if (v.empty() || v.back() != s.text(p)) v.push_back(s.text(p)); } } }
    CHECK(srcs.size() == 11 && dsts.size() >= 12, "%d sources, %d destinations", (int)srcs.size(), (int)dsts.size());
    for (size_t i = 1; i < srcs.size(); ++i) { const double d = diff(srcs[i].c_str(), "CUTOFF", .9f); CHECK(d > -30, "%s does nothing (%.0f dB)", srcs[i].c_str(), d); }
    for (size_t i = 1; i < dsts.size(); ++i) { const double d = diff("LFO 2", dsts[i].c_str(), .95f); 
      const bool idle = dsts[i] == "PWM" || dsts[i] == "DIVE";  // PWM has no part in REESE; Dive only moves a note's start
      CHECK(d > -35 || idle, "%s does nothing (%.0f dB)", dsts[i].c_str(), d); }
    // Clicks, on the dark low tone.
    auto lc = [&](const char *shape, const char *dst, float amt, const char *what, float lim) {
      const float c = click([&](Synth &s) { s.pick("L1 Shape", shape); s.pick("L1 Run", "FREE"); s.pick("L1 Rate", "2.0 Hz"); s.pick("Source 1", "LFO 1"); s.pick("Dest 1", dst); s.set("Amount 1", .5f + amt / 2); }, line);
      printf("   %-34s %6.1f dB above 4 kHz\n", what, c); CHECK(c < lim, "%s clicks: %.1f", what, c); };
    lc("SINE", "CUTOFF", .3f, "sine on Cutoff", -44); lc("SQUARE", "CUTOFF", .3f, "square on Cutoff", -40);
    lc("SINE", "VOLUME", 1, "sine on Volume", -44); lc("SQUARE", "VOLUME", 1, "square on Volume (gate)", -40);
    lc("SAW UP", "PITCH", .4f, "saw on Pitch", -40); lc("S+H", "RESO", .5f, "random on Reso", -40);
    lc("SQUARE", "DRIVE", .5f, "square on Drive", -40);
    { Synth has; if (has.par("Sub Pitch") >= 0) { lc("SQUARE", "SUB PIT", .5f, "square on Sub Pitch", -40); lc("SQUARE", "TOP PIT", .5f, "square on Top Pitch", -40); } }
    { Synth has; if (has.par("Warp") >= 0) {
      auto wc = [&](const char *what, std::function<void(Synth &)> f, std::function<void(Synth &, float)> mv) { const float c = click([&](Synth &s) { s.pick("Mode", "REESE"); s.set("W Drive", 0); s.set("Warp", .75f); f(s); }, line, mv); printf("   %-34s %6.1f dB above 4 kHz\n", what, c); CHECK(c < -40, "%s clicks: %.1f", what, c); };
      auto on = [](const char *d) { return [d](Synth &s) { s.pick("L1 Shape", "SQUARE"); s.pick("L1 Run", "FREE"); s.pick("L1 Rate", "2.0 Hz"); s.pick("Source 1", "LFO 1"); s.pick("Dest 1", d); s.set("Amount 1", .9f); }; };
      auto nf = [](Synth &) {}; auto nm = [](Synth &, float) {};
      wc("Warp, held", nf, nm); wc("square on Morph", on("MORPH"), nm); wc("square on Warp Freq", on("W FREQ"), nm); wc("square on Width", on("WIDTH"), nm);
      wc("Warp on and off", nf, [](Synth &s, float t) { s.set("Warp", fmodf(t, .4f) < .2f ? .75f : 0); });
      wc("changing Shape", nf, [](Synth &s, float t) { s.set("Shape", floorf(fmodf(t * 5, 8)) / 7); });
      wc("turning Morph", nf, [](Synth &s, float t) { s.set("Morph", fabsf(fmodf(t, 2) - 1)); }); } }
    // Harder: full depth, resonance, a stepping song position, notes that restart the LFO over a sounding one.
    struct Hard { const char *n, *shape, *run, *rate, *dst; float amt, reso; bool notes; };
    const Hard h[] = {{"no LFO", "SINE", "SYNC", "1/8", "CUTOFF", 0, 0, false}, {"no LFO, notes", "SINE", "SYNC", "1/8", "CUTOFF", 0, 0, true},
      {"sine, full", "SINE", "SYNC", "1/8", "CUTOFF", .6f, 0, false}, {"held open", "SQUARE", "SYNC TRG", "8 BARS", "CUTOFF", .6f, 0, false}, {"held open, Reso 70", "SQUARE", "SYNC TRG", "8 BARS", "CUTOFF", .6f, .7f, false}, {"square, full", "SQUARE", "SYNC", "1/8", "CUTOFF", .6f, 0, false}, {"square, Reso 70", "SQUARE", "SYNC", "1/8", "CUTOFF", .6f, .7f, false},
      {"saw, Reso 50", "SAW DOWN", "SYNC", "1/8", "CUTOFF", .6f, .5f, false}, {"saw restarted by notes", "SAW DOWN", "SYNC TRG", "1/4", "CUTOFF", .6f, 0, true}, {"gate restarted by notes", "SAW DOWN", "SYNC TRG", "1/4", "VOLUME", 1, 0, true},
      {"square on Pitch", "SQUARE", "SYNC", "1/8", "PITCH", .5f, 0, false}, {"square on Volume", "SQUARE", "SYNC", "1/8", "VOLUME", 1, 0, false}};
    for (auto &x : h) { std::vector<Ev> ev; for (int i = 0; i < (x.notes ? 30 : 1); ++i) { if (x.notes) ev.push_back({i * .15 + .1, 0x90, 30 + i % 3, 100}); else ev.push_back({0, 0x90, 30, 100}); if (x.notes) ev.push_back({i * .15 + .17, 0x80, 30 + i % 3, 0}); }
      std::stable_sort(ev.begin(), ev.end(), [](const Ev &a, const Ev &b) { return a.t < b.t; });
      g_play = true; g_beat = 0; g_tick = 1 / 96.;
      const float c = click([&](Synth &s) { s.pick("L1 Shape", x.shape); s.pick("L1 Run", x.run); s.pick("L1 Rate", x.rate); s.pick("Source 1", "LFO 1"); s.pick("Dest 1", x.dst); s.set("Amount 1", .5f + x.amt / 2); s.set("Reso", x.reso); }, ev);
      g_play = false; g_tick = 0; printf("   %-34s %6.1f dB above 4 kHz\n", x.n, c); if (x.n[0] != 'h') CHECK(c < -48, "%s clicks: %.1f", x.n, c); }  // held open: how bright the tone is without any edge
  }

  // 10) Recording knob moves. The level of a held tone shows what Volume does.
  {
    printf("\n10) Recorded moves\n");
    const double beat = 60 / g_time.tempo, bar = beat * 4;
    auto ready = [](Synth &s, const char *play) {
      s.plain(); s.set("Cutoff", 1); s.set("Attack", 0); s.set("Volume", .5f); s.pick("Length", "1 BAR"); s.pick("Playback", play); s.run(.1); s.pick("Rec", "ARM"); s.run(.05);
      CHECK(s.text(s.par("Rec")) == "ARM", "Rec should wait"); };
    auto wave = [&](double t) { return (float)(.5 + .3 * sin(2 * M_PI * t / bar) + .1 * sin(6 * M_PI * t / bar)); };
    auto shape = [](const Buf &o, double t0, double len) { std::vector<float> v; for (int i = 0; i < 40; ++i) v.push_back(rmsDb(o, t0 + len * i / 40, t0 + len * (i + 1) / 40)); return v; };
    auto off = [](const std::vector<float> &a, const std::vector<float> &b) { float w = 0; for (size_t i = 0; i < a.size(); ++i) w = std::max(w, fabsf(a[i] - b[i])); return w; };
    std::vector<Ev> on = {{0, 0x90, 84, 100}};
    for (int block : {64, 512}) {
      // LOOP with the song: the move starts late, off the beat
      Synth s; ready(s, "LOOP"); g_play = true; g_beat = 5.3;
      const double t0 = .5, song0 = 5.3 * beat;
      const Buf o = s.run(t0 + bar * 3.2, on, block, [&](float t) { if (t >= t0 && t < t0 + bar) s.set("Volume", wave(t - t0)); });
      const float w = off(shape(o, t0 + bar * .1, bar * .85), shape(o, t0 + bar * 1.1, bar * .85));
      printf("   LOOP: the next bar is within %.2f dB of what was played (block %d)\n", w, block);
      CHECK(w < (block == 64 ? .5f : 1.f), "LOOP: %.2f dB from what was played", w);
      CHECK(off(shape(o, t0 + bar * 1.1, bar), shape(o, t0 + bar * 2.1, bar)) < .2f, "LOOP: bars differ");
      CHECK(s.text(s.par("Rec")) == "1 KNOB", "Rec shows %s", s.text(s.par("Rec")).c_str());
      // stop, start the song elsewhere: the move is where it was in the bar
      g_beat = 0; const Buf o2 = s.run(bar * 4, on, block);
      const double at = fmod(song0 + t0, bar);  // the bar position it began at
      CHECK(off(shape(o2, at + bar * 1.1, bar * .85), shape(o, t0 + bar * 1.1, bar * .85)) < .3f, "LOOP: lost its place in the bar");
      // in the project
      void *c = nullptr; const VstIntPtr n = s.e->dispatcher(s.e, effGetChunk, 0, 0, &c, 0); std::vector<char> keep((char *)c, (char *)c + n);
      { Synth q; q.run(.05); q.e->dispatcher(q.e, effSetChunk, 0, n, keep.data(), 0); g_beat = 0; q.run(.0); const Buf o3 = q.run(bar * 4, on, block);
        CHECK(off(shape(o2, bar, bar * 2), shape(o3, bar, bar * 2)) < .1f, "the project lost the move");
        CHECK(q.text(q.par("Rec")) == "1 KNOB", "project: %s", q.text(q.par("Rec")).c_str());
        q.suspend(); q.resume(); CHECK(q.text(q.par("Rec")) == "1 KNOB", "stopping the audio lost it"); }
      // turning the knob afterwards shifts it, Depth 0 stills it, Clear removes it
      s.set("Volume", wave(0) + .15f); g_beat = 0; const Buf up = s.run(bar * 2, on, block);
      { const auto a = shape(o2, bar, bar * .9), b = shape(up, bar, bar * .9); float lo = 99; for (size_t i = 0; i < a.size(); ++i) lo = std::min(lo, b[i] - a[i]); CHECK(lo > .8f, "the knob should lift the whole move (%.1f)", lo); }
      s.pick("Depth", "0%"); g_beat = 0; { const auto a = shape(s.run(bar * 2, on, block), bar, bar * .9); CHECK(off(a, std::vector<float>(40, a[0])) < .3f, "Depth 0 still moves"); }
      s.pick("Depth", "100%");
      s.pick("Rec", "ARM"); s.run(.05); s.run(bar * 1.2, {}, block, [&](float t) { s.set("Cutoff", .5f + .4f * sinf(t * 3)); });
      CHECK(s.text(s.par("Rec")) == "2 KNOBS", "a second knob: %s", s.text(s.par("Rec")).c_str());
      s.press("Clear", "LAST"); CHECK(s.text(s.par("Rec")) == "1 KNOB" && s.text(s.par("Clear")) == "-", "Clear LAST: %s", s.text(s.par("Rec")).c_str());
      s.press("Clear", "ALL"); CHECK(s.text(s.par("Rec")) == "OFF", "Clear ALL");
      g_beat = 0; { const auto a = shape(s.run(bar * 2, on, block), bar, bar * .9); CHECK(off(a, std::vector<float>(40, a[0])) < .3f, "still moves after Clear"); }
      g_play = false;
    }
    // NOTE: the note starts the pass, and every note plays it from the top. ONCE holds the end.
    for (const char *pl : {"NOTE", "ONCE"}) {
      Synth s; ready(s, pl); s.set("Volume", .7f); s.run(.3); CHECK(s.text(s.par("Rec")) == "ARM", "%s: started before the note", pl);
      const double t0 = .3; const Buf o = s.run(t0 + bar * 1.1, {{t0, 0x90, 84, 100}, {t0 + bar * .5, 0x90, 84, 100}}, 64, [&](float t) { if (t > t0) s.set("Volume", wave(t - t0)); });
      CHECK(s.text(s.par("Rec")) == "1 KNOB", "%s: %s", pl, s.text(s.par("Rec")).c_str());
      s.set("Volume", wave(bar)); 
      const Buf p = s.run(bar * 3.2, {{.111, 0x90, 84, 100}, {.111 + bar * 1.37, 0x90, 84, 100}}, 64);
      const float a = off(shape(o, t0 + .05, bar * .4), shape(p, .161, bar * .4)), b = off(shape(o, t0 + .05, bar * .4), shape(p, .161 + bar * 1.37, bar * .4));
      printf("   %s: replays within %.2f dB from each note\n", pl, std::max(a, b)); CHECK(a < .8f && b < .8f, "%s: %.2f, %.2f dB", pl, a, b);
      if (pl[0] == 'O') { const auto e = shape(p, .111 + bar * 2.45, bar * .6); CHECK(off(e, std::vector<float>(40, e[0])) < .3f, "ONCE should hold its end"); }
    }
    { Synth s; ready(s, "LOOP"); g_play = true; g_beat = 0; s.pick("Preset", s.has("Blend") ? "Classic Rs" : "Rolling Rs"); s.run(.3); CHECK(s.text(s.par("Rec")) == "ARM", "a preset change started the recording");
      s.pick("Step", "3"); s.run(.05); CHECK(s.text(s.par("Rec")) == "ARM", "drawing started the recording"); g_play = false; }
    // a recorded filter sweep doesn't click
    { const float c = click([&](Synth &s) { s.pick("Length", "1 BAR"); s.pick("Rec", "ARM"); s.run(.02); s.run(bar * 1.1, {}, 128, [&](float t) { if (t < bar) s.set("Cutoff", .25f + .12f * sinf(t * (float)(2 * M_PI / bar) * 3)); }); CHECK(s.text(s.par("Rec")) == "1 KNOB", "sweep not recorded"); }, hold);
      printf("   recorded Cutoff sweep              %6.1f dB above 4 kHz\n", c); CHECK(c < -44.f, "a recorded sweep clicks: %.1f", c); }
    { Synth s; s.pick("Rec", "ARM"); s.run(.02); const char *ks[] = {"Cutoff", "Reso", "Detune", "Drive", "Volume", "Env Amt"}; s.run(3, {}, 128, [&](float t) { for (int i = 0; i < 6; ++i) s.set(ks[i], .5f + .4f * sinf(t * (i + 2))); });
      CHECK(s.text(s.par("Rec")) == "6 KNOBS", "six knobs: %s", s.text(s.par("Rec")).c_str());
      const auto a = std::chrono::steady_clock::now(); const Buf o = s.run(6, hold); const double pc = std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count() / 6 * 100;
      CHECK(finite(o) && peak(o) <= .971f, "six knobs: peak %.2f", peak(o)); printf("   CPU with six moves playing: %.2f %%\n", pc); }
  }

  // 10b) LISTEN, undo and the saved shapes.
  {
    const double beat = 60 / g_time.tempo, bar = beat * 4;
    auto shape = [](const Buf &o, double t0, double len) { std::vector<float> v; for (int i = 0; i < 40; ++i) v.push_back(rmsDb(o, t0 + len * i / 40, t0 + len * (i + 1) / 40)); return v; };
    auto off = [](const std::vector<float> &a, const std::vector<float> &b) { float w = 0; for (size_t i = 0; i < a.size(); ++i) w = std::max(w, fabsf(a[i] - b[i])); return w; };
    std::vector<Ev> on = {{0, 0x90, 84, 100}};
    auto A = [&](double t) { return (float)(.5 + .3 * sin(2 * M_PI * t / bar)); };
    auto B = [&](double t) { return (float)(.5 + .3 * sin(4 * M_PI * t / bar)); };
    auto dry = [](Synth &s) { s.plain(); s.set("Cutoff", 1); s.set("Attack", 0); s.set("Volume", .5f); s.pick("Length", "1 BAR"); s.run(.1); };
    auto loop = [&](Synth &s) { g_beat = 0; return shape(s.run(bar * 2, on, 64), bar, bar * .95); };
    auto rec = [](Synth &s) { return s.text(s.par("Rec")); };
    std::vector<float> a, b;
    g_play = true;
    { Synth s; dry(s); s.pick("Rec", "LISTEN"); g_beat = 0;
      // take one starts on the bar, and the hand runs on past the end of it
      const Buf o = s.run(bar * 1.3, on, 64, [&](float t) { s.set("Volume", A(t + 128 / SR)); }); a = shape(o, bar * .02, bar * .9);
      s.run(.5); CHECK(rec(s) == "LISTEN", "it should go on listening: %s", rec(s).c_str());
      { g_beat = 0; const auto x = shape(s.run(bar * 2, on, 64), bar * 1.02, bar * .9); printf("\n10b) LISTEN: take one plays back within %.2f dB, though the hand ran on\n", off(a, x)); CHECK(off(a, x) < 1.f, "take one: %.2f dB", off(a, x)); }
      a = loop(s);
      // take two replaces it
      g_beat = 0; const Buf q = s.run(bar, on, 64, [&](float t) { s.set("Volume", B(t + 128 / SR)); }); b = shape(q, bar * .02, bar * .9); s.run(.5);
      { g_beat = 0; const auto x = shape(s.run(bar * 2, on, 64), bar * 1.02, bar * .9); printf("   take two replaces it, within %.2f dB\n", off(b, x)); CHECK(off(b, x) < 1.f, "take two: %.2f dB", off(b, x)); }
      b = loop(s); CHECK(off(a, b) > 3, "the takes should differ");
      s.press("Undo", "UNDO"); CHECK(off(loop(s), a) < .3f, "Undo should bring take one back (%.2f)", off(loop(s), a));
      s.press("Undo", "UNDO"); CHECK(off(loop(s), b) < .3f, "and again, take two (%.2f)", off(loop(s), b));
      // happy: save it, clear, load it
      s.pick("Rec", "1 KNOB"); s.e->setParameter(s.e, s.par("Slot"), 1 / 7.f); s.press("Store", "SAVE"); CHECK(s.text(s.par("Slot")) == "2 VOLUME", "Slot shows %s", s.text(s.par("Slot")).c_str());
      s.press("Clear", "ALL"); s.set("Volume", .5f); { const auto x = loop(s); CHECK(off(x, std::vector<float>(40, x[0])) < .3f, "still moving"); }
      s.press("Store", "LOAD"); CHECK(off(loop(s), b) < .3f, "LOAD: %.2f dB out", off(loop(s), b));
      usleep(200000); }
    { // on the card: a fresh copy of the plugin, as after a restart
      const std::string from = argv[1], dir = from.substr(0, from.rfind('/') + 1), to = "/tmp/sxl_restart"; 
      CHECK(system(("rm -rf " + to + " && mkdir " + to + " && cp '" + from + "' " + to + "/p.so && cp -r '" + dir + "data' " + to + "/data").c_str()) == 0, "copy");
      void *l2 = dlopen((to + "/p.so").c_str(), RTLD_NOW | RTLD_LOCAL); Entry was = g_entry; if (l2) g_entry = (Entry)dlsym(l2, "VSTPluginMain"); CHECK(l2, "%s", dlerror());
      { Synth s; dry(s); s.e->setParameter(s.e, s.par("Slot"), 1 / 7.f); CHECK(s.text(s.par("Slot")) == "2 VOLUME", "after a restart: %s", s.text(s.par("Slot")).c_str()); s.press("Store", "LOAD"); CHECK(off(loop(s), b) < .3f, "after a restart: %.2f dB out", off(loop(s), b)); }
      g_entry = was; }
    { // as a shape for the drawn LFO, sent anywhere; and a project keeps it when the slot changes
      Synth s; dry(s); s.pick("Source 1", "DRAWN"); s.pick("Dest 1", "VOLUME"); s.set("Amount 1", .8f); s.pick("D Rate", "1/4"); s.pick("Template", "USER 2"); s.run(.1);
      CHECK(s.text(s.par("D Rate")) == "1 BAR", "the length it was recorded: %s", s.text(s.par("D Rate")).c_str());
      const auto x = loop(s); double sx = 0, sb = 0, xx = 0, bb = 0, xb = 0; for (int i = 0; i < 40; ++i) { sx += x[i] / 40; sb += b[i] / 40; } for (int i = 0; i < 40; ++i) { xx += pow(x[i] - sx, 2); bb += pow(b[i] - sb, 2); xb += (x[i] - sx) * (b[i] - sb); }
      printf("   as USER 2 in DRAW SHAPE it follows the recording: %.3f\n", xb / sqrt(xx * bb)); CHECK(xb / sqrt(xx * bb) > .95, "USER 2 doesn't follow it");
      void *c = nullptr; const VstIntPtr n = s.e->dispatcher(s.e, effGetChunk, 0, 0, &c, 0); std::vector<char> keep((char *)c, (char *)c + n);
      { Synth q; dry(q); q.pick("Rec", "ARM"); q.run(.02); q.run(bar * 1.2, {}, 64, [&](float t) { q.set("Cutoff", A(t)); }); q.e->setParameter(q.e, q.par("Slot"), 1 / 7.f); q.press("Store", "SAVE"); CHECK(q.text(q.par("Slot")) == "2 CUTOFF", "overwrite: %s", q.text(q.par("Slot")).c_str()); }
      Synth q; q.e->dispatcher(q.e, effSetChunk, 0, n, keep.data(), 0); q.run(.1); CHECK(off(loop(q), x) < .2f, "the project should keep its own copy");
      s.pick("Step", "3"); s.run(.02); s.pick("Level", "+60%"); s.run(.02); CHECK(s.text(s.par("Template")) == "CUSTOM", "a drawn change makes it CUSTOM"); }
    { // turned by hand. The knobs have end stops and are shared by all pages, so
      // the first touch jumps to wherever the knob happens to be (0..1).
      auto sweep = [](Synth &s, const char *n, float from, float to, double secs) { const int p = s.par(n); s.run(secs, {}, 128, [&](float t) { s.e->setParameter(s.e, p, from + (to - from) * std::min(1.f, t / (float)secs)); }); s.e->setParameter(s.e, p, to); };
      Synth s; dry(s); s.e->setParameter(s.e, s.par("Slot"), 2 / 7.f); sweep(s, "Rec", 0, 1, .4); CHECK(rec(s) == "LISTEN", "Rec turned to %s", rec(s).c_str());
      s.run(.7); g_beat = 1.3; s.run(bar * 1.3, on, 64, [&](float t) { if (t > .1 && t < .1 + bar) s.set("Volume", A(t)); }); s.run(.5); const auto x = loop(s);
      CHECK(off(x, std::vector<float>(40, x[0])) > 3, "nothing recorded");
      sweep(s, "Rec", 1, 0, .4); CHECK(rec(s) == "1 KNOB", "Rec off: %s", rec(s).c_str());
      const int st = s.par("Store"), cl = s.par("Clear");
      const std::string slot3 = s.text(s.par("Slot")); sweep(s, "Store", 0, 1, .4); CHECK(s.text(s.par("Slot")) == slot3, "saved on the way"); s.run(.7); CHECK(s.text(st) == "SAVED" && s.text(s.par("Slot")) == "3 VOLUME", "rested on SAVE: %s, %s", s.text(st).c_str(), s.text(s.par("Slot")).c_str());
      sweep(s, "Clear", 0, 1, .4); s.run(.7); CHECK(rec(s) == "OFF" && s.text(cl) == "DONE", "Clear ALL: %s", rec(s).c_str());
      // record something else, then LOAD with the knob still at the SAVE end: slot 3 must not be saved over
      s.pick("Rec", "ARM"); s.run(.05); s.run(bar * 1.2, {}, 64, [&](float t) { s.set("Cutoff", B(t)); }); s.set("Cutoff", 1);
      s.e->setParameter(s.e, st, .97f); s.run(.03); sweep(s, "Store", .97f, 0, .9); CHECK(s.text(s.par("Slot")) == "3 VOLUME", "turning towards LOAD saved again: %s", s.text(s.par("Slot")).c_str());
      s.run(.7); CHECK(s.text(st) == "LOADED" && rec(s) == "1 KNOB", "rested on LOAD: %s, %s", s.text(st).c_str(), rec(s).c_str()); CHECK(off(loop(s), x) < .3f, "LOAD by hand: %.2f dB", off(loop(s), x));
      s.run(3); s.e->setParameter(s.e, cl, .5f); s.run(.1); CHECK(rec(s) == "1 KNOB", "passing the middle did something");
      s.e->setParameter(s.e, s.par("Slot"), 4 / 7.f); s.run(.05); CHECK(s.text(st) == "LOAD", "a new slot: %s", s.text(st).c_str()); s.e->setParameter(s.e, st, .5f); s.run(.05); s.e->setParameter(s.e, st, 0); s.run(.7); CHECK(s.text(st) == "EMPTY" || s.text(s.par("Slot")) != "5 EMPTY", "loading an empty slot says %s", s.text(st).c_str()); }
    { // NOTE: passes start with notes, and notes without a move leave the shape alone
      Synth s; dry(s); s.pick("Playback", "NOTE"); s.pick("Rec", "LISTEN"); s.run(.1);
      s.run(bar * 1.5, {{.2, 0x90, 84, 100}}, 64, [&](float t) { if (t > .2 && t < .2 + bar) s.set("Volume", A(t - .2)); });
      const auto x = shape(s.run(bar * 1.2, on, 64), .03, bar * .9), y = shape(s.run(bar * 1.2, {{0, 0x90, 84, 100}}, 64), .03, bar * .9);
      CHECK(off(x, y) < .3f, "NOTE: a note without a move changed it"); CHECK(off(x, std::vector<float>(40, x[0])) > 3, "NOTE: nothing recorded"); CHECK(rec(s) == "LISTEN", "NOTE: %s", rec(s).c_str()); }
    g_play = false;
  }

  // 10c) The user's own presets.
  {
    printf("\n10c) Own presets\n");
    std::vector<Ev> riff2 = {{0, 0x90, 36, 100}, {.6, 0x80, 36, 0}, {.7, 0x90, 43, 90}, {1.2, 0x80, 43, 0}, {1.3, 0x90, 36, 120}, {1.9, 0x80, 36, 0}};
    auto play = [&](Synth &s) { s.suspend(); s.resume(); g_play = true; g_beat = 0; const Buf o = s.run(2.8, riff2); g_play = false; return o; };
    auto far = [](const Buf &a, const Buf &b) { float w = 0; for (size_t i = 0; i < a.size(); ++i) w = std::max(w, fabsf(a[i] - b[i])); return db(w); };
    auto sound = [](Synth &s) { std::vector<std::string> t; for (int i = 0; i < s.e->numParams; ++i) { const std::string n = s.name(i); if (n != "Rec" && n != "Clear" && n != "Slot" && n != "Store" && n != "Undo" && n != "My Preset" && n != "Load/Save" && n != "Name" && n != "Preset") t.push_back(n + "=" + s.text(i)); } return t; };
    auto slot = [](Synth &s, int k) { s.e->setParameter(s.e, s.par("My Preset"), (k - 1) / 15.f); };
    Buf was; std::vector<std::string> set1; std::string shown;
    { Synth s; s.pick("Preset", s.has("Blend") ? "Dark Reese" : "Neuro Rs"); s.run(.05);
      // everything changed: knobs, an LFO, a drawing, a recorded move
      s.set("Cutoff", .42f); s.set("Drive", .8f); s.set("F Attack", .2f); s.pick("L1 Run", "SYNC"); s.run(.02); s.pick("L1 Rate", "1/8"); s.pick("Source 1", "LFO 1"); s.pick("Dest 1", "CUTOFF"); s.set("Amount 1", .7f);
      s.pick("Source 2", "DRAWN"); s.pick("Dest 2", "RESO"); s.set("Amount 2", .8f); s.run(.02); s.pick("Step", "4"); s.run(.02); s.pick("Level", "+80%"); s.run(.02);
      s.pick("Length", "1 BAR"); s.pick("Rec", "ARM"); s.run(.02); s.run(1.6, {}, 64, [&](float t) { if (t < 1.3f) s.set("Detune", .5f + .3f * sinf(t * 5)); });
      CHECK(s.text(s.par("Rec")) == "1 KNOB", "move: %s", s.text(s.par("Rec")).c_str());
      slot(s, 3); s.pick("Name", "Growl"); s.press("Load/Save", "SAVE");
      shown = s.text(s.par("Preset")); CHECK(shown == "U3 Growl" && s.text(s.par("My Preset")) == "U3 Growl", "shown as %s", shown.c_str());
      was = play(s); set1 = sound(s);
      // a factory preset doesn't keep its moves; back on the Preset knob it is all there again
      s.pick("Preset", s.has("Blend") ? "Rolling Sub" : "Sub Weight"); s.run(.05); CHECK(s.text(s.par("Rec")) == "OFF", "its moves leaked into a factory preset");
      { Synth q; q.pick("Preset", q.has("Blend") ? "Rolling Sub" : "Sub Weight"); q.run(.05); CHECK(far(play(s), play(q)) < -120, "a factory preset sounds different after it"); }
      s.pick("Preset", "U3 Growl"); s.run(.05); CHECK(sound(s) == set1, "settings differ after a reload"); const float d = far(play(s), was); printf("   saved, left, loaded: difference %.0f dB\n", d); CHECK(d < -120, "sounds different: %.1f dB", d);
      // changed and loaded again; by hand, a click at a time
      s.set("Cutoff", .9f); { const int p = s.par("Load/Save"); s.e->setParameter(s.e, p, .98f); s.run(.03); s.run(.8, {}, 128, [&](float t) { s.e->setParameter(s.e, p, std::max(0.f, .98f - t * 1.3f)); }); s.run(.7); CHECK(s.text(p) == "LOADED", "LOAD says %s", s.text(p).c_str()); s.e->setParameter(s.e, p, .5f); s.run(.02); } CHECK(sound(s) == set1, "LOAD by hand");
      s.pick("Preset", s.has("Blend") ? "Speaker Rip" : "Screamer"); s.run(.05); slot(s, 16); s.pick("Name", "AUTO"); s.press("Load/Save", "SAVE"); CHECK(s.text(s.par("Preset")) == (s.has("Blend") ? "U16 Speaker" : "U16 Screame"), "AUTO name: %s", s.text(s.par("Preset")).c_str());
      if (s.has("Blend")) { s.pick("Sub Pitch", "-12 st"); s.pick("Top Fine", "+20 ct"); slot(s, 15); s.press("Load/Save", "SAVE"); s.pick("Preset", "Speaker Rip"); s.run(.05); CHECK(s.text(s.par("Sub Pitch")) == "0 st", "a preset clears the tuning"); slot(s, 15); s.press("Load/Save", "LOAD"); CHECK(s.text(s.par("Sub Pitch")) == "-12 st" && s.text(s.par("Top Fine")) == "+20 ct", "my preset lost the tuning: %s", s.text(s.par("Sub Pitch")).c_str()); slot(s, 16); s.press("Load/Save", "LOAD"); }
      usleep(250000); }
    { // after a restart, from the card; and a damaged file is just an empty slot
      const std::string from = argv[1], dir = from.substr(0, from.rfind('/') + 1), to = "/tmp/sxl_restart2";
      CHECK(system(("rm -rf " + to + " && mkdir " + to + " && cp '" + from + "' " + to + "/p.so && cp -r '" + dir + "data' " + to + "/data && rm -f " + to + "/data/'Preset 9.preset' && head -c 700 " + to + "/data/'Preset 16.preset' > " + to + "/data/'Preset 5.preset' && head -c 3000 /dev/urandom > " + to + "/data/'Preset 6.preset'").c_str()) == 0, "copy");
      void *l2 = dlopen((to + "/p.so").c_str(), RTLD_NOW | RTLD_LOCAL); Entry e0 = g_entry; if (l2) g_entry = (Entry)dlsym(l2, "VSTPluginMain"); CHECK(l2, "%s", dlerror());
      { Synth s; s.pick("Preset", "U3 Growl"); s.run(.05); CHECK(sound(s) == set1, "settings differ after a restart"); { const float d = far(play(s), was); printf("   after a restart, from the card: %.0f dB\n", d); CHECK(d < -45, "after a restart: %.1f dB", d); } s.pick("Preset", "U9 Empty"); s.run(.05); CHECK(sound(s) == set1, "an empty slot should change nothing"); slot(s, 5); CHECK(s.text(s.par("My Preset")) == "U5 Empty", "damaged: %s", s.text(s.par("My Preset")).c_str()); slot(s, 6); CHECK(s.text(s.par("My Preset")) == "U6 Empty", "damaged: %s", s.text(s.par("My Preset")).c_str()); }
      g_entry = e0; }
  }

  // 11) The filter envelope, read through the matrix: FILT ENV on VOLUME is its shape.
  {
    auto env = [&](std::function<void(Synth &)> f, std::vector<Ev> ev) {
      Synth s; s.plain(); s.set("Cutoff", 1); s.set("Attack", 0); s.pick("Release", "8.0 s"); s.pick("Source 1", "FILT ENV"); s.pick("Dest 1", "VOLUME"); s.set("Amount 1", 1); f(s); s.run(.05);
      return s.run(4, ev); };
    auto at = [](const Buf &o, float t) { return powf(10, rmsDb(o, t - .02f, t + .02f) / 20); };
    float atk = 0;
    auto sus = [&](Synth &s) { s.set("F Attack", .61f); atk = (float)atof(s.text(s.par("F Attack")).c_str()) * .001f; s.set("F Decay", .4f); s.set("F Sustain", .5f); s.pick("F Release", "50 ms"); };
    { const Buf o = env(sus, {{0, 0x90, 84, 100}, {2.5, 0x80, 84, 0}}); const float top = at(o, atk) / .98f;
      printf("\n11) Filter envelope: %.2f halfway up its attack, %.2f held at 50 %%, %.4f after a 50 ms release\n", at(o, atk / 2) / top, at(o, 2.3f) / top, at(o, 3.f) / top);
      CHECK(fabsf(at(o, atk / 2) / top - .5f) < .04f, "F Attack"); CHECK(fabsf(at(o, 2.3f) / top - .5f) < .04f, "F Sustain"); CHECK(at(o, 3.f) / top < .01f, "F Release"); }
    for (int every = 0; every < 2; ++every) {
      const Buf o = env([&](Synth &s) { s.pick("Play", "LEGATO"); s.set("F Attack", 0); s.set("F Decay", .5f); s.set("F Sustain", 0); s.pick("F Trig", every ? "EVERY" : "AS PLAY"); }, {{0, 0x90, 84, 100}, {1.5, 0x90, 86, 100}});
      CHECK((at(o, 1.53f) > 3 * at(o, 1.45f)) == (every == 1), "F Trig %d: %.3f then %.3f", every, at(o, 1.45f), at(o, 1.53f)); }
    { float v[2]; for (int k = 0; k < 2; ++k) { Synth s; s.plain(); s.set("Cutoff", .3f); s.set("Key Track", (float)k); s.run(.3); if (s.has("Blend")) { s.pick("Mode", "REESE"); s.set("Blend", 1); s.run(.05); } v[k] = rmsDb(s.run(1, {{0, 0x90, 72, 100}}), .5, 1); }
      CHECK(v[1] > v[0] + 3, "Key Track: %.1f and %.1f dB", v[0], v[1]); }
    const float c = click([](Synth &s) { s.set("F Attack", .27f); s.set("F Sustain", .4f); s.pick("Env Amt", "+30%"); s.pick("F Trig", "EVERY"); }, line);
    printf("   short notes through it %.1f dB above 4 kHz\n", c); CHECK(c < -44, "the filter envelope clicks: %.1f", c);
  }

  // 12) Rollers: every stretch of a knob does something, and the sub holds still.
  if (Synth().has("Growl")) {
    printf("\n12) Rollers' knobs: change in the sound per step (dB), sub level\n");
    auto tone1 = [](const Buf &o, double f) { double re = 0, im = 0; int n = 0; for (size_t i = (size_t)SR; i < o.size() / 2; ++i, ++n) { const double w = 2 * M_PI * f / SR; re += o[2 * i] * cos(w * i); im += o[2 * i] * sin(w * i); } return db((float)(2 * sqrt(re * re + im * im) / n)); };
    for (const char *mode : {"SUB+RS", "SUB"}) for (const char *k : {"Blend", "Drive", "Crunch", "Bite", "Growl", "Squash", "Sub Dirt"}) {
      const bool sub = std::string(mode) == "SUB"; Buf was; printf("   %-7s%-9s", mode, k); float lo = 99, hi = -99;
      for (int i = 0; i <= 5; ++i) {
        Synth s; s.plain(); s.pick("Mode", mode); s.set("Cutoff", 1); s.set("Volume", .4f); s.set("Detune", .3f); s.set("Blend", sub ? 0 : .4f); s.pick("Sub Level", "50%"); s.set(k, i / 5.f); s.run(.1);
        const Buf o = s.run(3, {{0, 0x90, 45, 100}});
        if (i) { Buf d = o; for (size_t j = 0; j < d.size(); ++j) d[j] -= was[j]; const float ch = rmsDb(d, 1, 3) - rmsDb(o, 1, 3); printf(" %6.1f", ch);
          CHECK(ch > -36, "%s %s does nothing from %d to %d %% (%.1f dB)", mode, k, i * 20 - 20, i * 20, ch); }
        const float t = tone1(o, hz(45)); lo = std::min(lo, t); hi = std::max(hi, t); was = o;
      }
      printf("   sub %.1f to %.1f\n", lo, hi);
      if (std::string(k) != "Blend") CHECK(hi - lo < 3.5f, "%s %s moves the sub by %.1f dB", mode, k, hi - lo);
    }
    for (const char *k : {"Blend", "Bite", "Growl", "Squash", "Sub Dirt", "Sub Level"}) {
      const float c = click(none, hold, [&](Synth &s, float t) { s.set(k, tri(t)); }); printf("   %-9s swept %6.1f dB above 4 kHz\n", k, c); CHECK(c < -44 || !strcmp(k, "Bite") || !strcmp(k, "Growl"), "%s clicks: %.1f", k, c); }
    // three notes at very different velocities come out alike when squashed
    float sp[2]; for (int q = 0; q < 2; ++q) { Synth s; s.plain(); s.set("Velocity", 1); s.set("Squash", (float)q); s.set("Volume", .4f); s.run(.1); const Buf o = s.run(3, {{0, 0x90, 45, 50}, {.9, 0x80, 45, 0}, {1.5, 0x90, 45, 127}}); sp[q] = rmsDb(o, 2, 2.8f) - rmsDb(o, .3f, .8f); }
    printf("   soft to hard note: %.1f dB, squashed %.1f dB\n", sp[0], sp[1]); CHECK(sp[1] < .5f * sp[0], "Squash doesn't level the notes");
  }

  printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
