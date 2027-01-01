// Warp for the Akai MPC Sample (Knob FX): a morphing filter for basslines.
//
//   in -> split at 100 Hz -> low ---------------------------------------> +  -> out
//                         -> drive -> 3 bells -> clip -> 3 bells -> low-pass
//                            -> level match ----------------------------> +
//
// Six bells (peaks or notches) and a low-pass, all moving at once. Each Shape
// is three snapshots of the whole filter; Morph slides through them, with
// frequencies moving in octaves, so peaks travel and turn into notches on the
// way. The idea is the old E-mu samplers' morphing filters; the shapes and the
// code are our own.
//
// Copyright (c) 2026 TwistedGenetics. BSD-3-Clause, see LICENSE.
//
// Parameter ids, order and the uid are permanent once projects use them.

#include "mpc_plugin.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

using namespace mpc;

namespace {
constexpr float kRate = 44100.f, kPi = 3.14159265f;
constexpr int kChunk = 16, kBells = 6;

enum Params { kMorph, kFreq, kWarp, kShape, kMotion, kDrive, kNumParams };

struct Frame { float f[kBells], g[kBells], q[kBells], lp, lq; };  // Hz, dB, Q
struct Shape { const char *name; Frame at[3]; };

const Shape kShapes[] = {
    // vowels: oo, ah, ee
    {"TALK", {{{300, 870, 2240, 3300, 550, 1500}, {22, 18, 8, 4, -14, -20}, {7, 8, 8, 6, 3, 3}, 3200, .8f},
              {{730, 1090, 2440, 3500, 380, 1750}, {22, 20, 12, 6, -14, -18}, {7, 8, 8, 6, 3, 3}, 5500, .8f},
              {{270, 2290, 3010, 3900, 700, 1300}, {20, 22, 18, 10, -22, -26}, {7, 9, 9, 6, 2, 2}, 9000, .8f}}},
    // a resonant low-pass opening, with a peak that breaks away from it
    {"ACID", {{{190, 380, 900, 1800, 3000, 5000}, {16, 0, 0, -10, -10, -10}, {5, 3, 3, 2, 2, 2}, 210, 4},
              {{850, 420, 1700, 2600, 4000, 6000}, {20, -12, 8, 0, -8, -10}, {6, 3, 4, 2, 2, 2}, 1000, 4.5f},
              {{2600, 700, 5200, 1300, 6500, 9000}, {22, -16, 14, -10, 6, 0}, {6, 2, 5, 2, 3, 2}, 5200, 3}}},
    // peaks and notches that cross over each other
    {"RIP", {{{180, 340, 650, 1250, 2400, 4600}, {20, -30, 20, -30, 18, -24}, {6, 4, 6, 4, 6, 4}, 7000, .8f},
             {{1500, 1100, 260, 3400, 480, 2200}, {20, -30, 22, -30, 20, 16}, {7, 4, 7, 4, 7, 6}, 9000, .8f},
             {{4200, 260, 2100, 520, 1050, 1500}, {18, -24, 22, -30, 22, -34}, {7, 3, 7, 4, 7, 4}, 12000, .8f}}},
    // a comb that stretches open
    {"COMB", {{{220, 330, 440, 550, 660, 770}, {18, -24, 18, -24, 18, -24}, {12, 9, 12, 9, 12, 9}, 5000, .8f},
              {{300, 600, 900, 1200, 1500, 1800}, {20, -28, 20, -28, 20, -28}, {10, 8, 12, 9, 14, 10}, 8000, .8f},
              {{350, 900, 1700, 2900, 4600, 7000}, {18, -30, 20, -30, 20, -30}, {7, 5, 8, 6, 9, 6}, 14000, .8f}}},
    // six notches sweeping up: a phaser with teeth
    {"PHASE", {{{150, 230, 350, 540, 830, 1270}, {-36, 9, -36, 9, -36, 9}, {2, 4, 2, 4, 2, 4}, 9000, .8f},
               {{420, 640, 980, 1500, 2300, 3500}, {-38, 12, -38, 12, -38, 12}, {2, 5, 2, 5, 2, 5}, 12000, .8f},
               {{1100, 1700, 2600, 4000, 6000, 9000}, {-38, 14, -38, 14, -36, 10}, {2, 5, 2, 5, 2, 4}, 16000, .8f}}},
    // ringing, out of tune
    {"METAL", {{{313, 517, 911, 1433, 2239, 3527}, {20, 18, 18, 16, 16, 14}, {22, 24, 26, 26, 28, 28}, 9000, .8f},
               {{437, 739, 1213, 2081, 2903, 5309}, {22, 20, 20, 20, 18, 16}, {24, 26, 28, 28, 30, 30}, 12000, .8f},
               {{269, 1123, 1871, 2411, 4327, 6101}, {20, 22, 22, 20, 20, 18}, {22, 28, 30, 30, 32, 32}, 15000, .8f}}},
    // everything slides down into mud
    {"MELT", {{{500, 1000, 2000, 3500, 5500, 8000}, {16, -18, 18, -20, 14, 6}, {4, 3, 5, 3, 4, 2}, 14000, .8f},
              {{240, 900, 520, 2600, 1300, 3000}, {20, -26, 20, -26, 18, -20}, {6, 2, 6, 2, 6, 2}, 2200, 2.5f},
              {{130, 210, 160, 600, 330, 900}, {16, 20, -14, -26, 12, -30}, {4, 7, 4, 1.5f, 6, 1.5f}, 380, 3.5f}}},
    // jumps about: no two halves of the sweep alike
    {"TWIST", {{{2800, 200, 1400, 420, 700, 5000}, {22, -24, -30, 22, 16, -20}, {9, 3, 3, 9, 6, 3}, 6000, 1.5f},
               {{210, 3200, 380, 1900, 5200, 800}, {20, 22, 20, -34, -20, -30}, {7, 10, 9, 2, 3, 3}, 3500, 3},
               {{1150, 480, 3600, 250, 1700, 2400}, {24, -34, 20, 20, -34, 22}, {12, 3, 10, 7, 3, 11}, 11000, 1}}},
};
constexpr int kNumShapes = (int)(sizeof(kShapes) / sizeof(kShapes[0]));

const char *kMotions[] = {"OFF", "ENV", "2 BARS", "1 BAR", "1/2", "1/4", "1/8", "1/8 T", "1/16", "RANDOM", "STEPS"};
constexpr double kBeats[] = {0, 0, 8, 4, 2, 1, .5, 1. / 3, .25, 1, .5};
enum { kOff = 0, kEnv = 1, kRandom = 9, kSteps = 10 };

float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
float tame(float x) { return x > -8.f && x < 8.f ? x : 0.f; }  // (and NaN) from upstream
float limit(float x) {
  const float a = std::fabs(x);
  if (a <= 0.9f) return x;
  const float s = 0.9f + 0.1f * std::tanh((a - 0.9f) * 10.f);
  return x < 0.f ? -s : s;
}
float noise(int64_t n) {  // 0..1, the same every time the song plays
  uint32_t x = (uint32_t)n * 0x9E3779B1u + 0x7F4A7C15u;
  x ^= x >> 15; x *= 0x2C1B3C6Du; x ^= x >> 12; x *= 0x297A2D39u; x ^= x >> 15;
  return (float)(x >> 8) * (1.f / 16777216.f);
}

// Trapezoidal state-variable filter (after Andrew Simper): stays stable however
// fast its settings move.
struct Svf { float a = 0.f, b = 0.f; };
struct Coef {
  float a1 = 1.f, a2 = 0.f, a3 = 0.f, m0 = 1.f, m1 = 0.f, m2 = 0.f;
  static float tanOf(float hz) { return std::tan(kPi * clampf(hz, 20.f, 19000.f) / kRate); }
  void solve(float g, float k) { a1 = 1.f / (1.f + g * (g + k)); a2 = g * a1; a3 = g * a2; }
  void bell(float hz, float q, float db) {
    const float A = std::exp2(db * (1.f / 12.0412f)), k = 1.f / (q * A);
    solve(tanOf(hz), k);
    m0 = 1.f; m1 = k * (A * A - 1.f); m2 = 0.f;
  }
  void low(float hz, float q) { solve(tanOf(hz), 1.f / q); m0 = 0.f; m1 = 0.f; m2 = 1.f; }
  void high(float hz, float q) { const float k = 1.f / q; solve(tanOf(hz), k); m0 = 1.f; m1 = -k; m2 = -1.f; }
  float run(Svf &s, float x) const {
    const float v3 = x - s.b, v1 = a1 * s.a + a2 * v3, v2 = s.b + a2 * s.a + a3 * v3;
    s.a = 2.f * v1 - s.a;
    s.b = 2.f * v2 - s.b;
    return m0 * x + m1 * v1 + m2 * v2;
  }
};
void flush(Svf &s) { if (std::fabs(s.a) < 1e-15f) s.a = 0.f; if (std::fabs(s.b) < 1e-15f) s.b = 0.f; }
}  // namespace

class WarpFX : public Plugin {
 public:
  static PluginInfo makeInfo() {
    PluginInfo i;
    i.name = "Warp";
    i.vendor = "Twisted Genetics";
    i.uniqueId = MPC_FOURCC('T', 'G', 'w', 'p');
    i.version = 10;
    i.isInstrument = false;
    i.numInputs = 2;
    i.numOutputs = 2;
    return i;
  }

  WarpFX() : Plugin(makeInfo()) {
    std::vector<std::string> shapes, motions;
    for (const Shape &s : kShapes) shapes.push_back(s.name);
    for (const char *m : kMotions) motions.push_back(m);
    addParam(floatParam("morph", "Morph", 0, 100, 30, "", 0));
    addParam(floatParam("freq", "Freq", -24, 24, 0, "", 0));
    addParam(floatParam("warp", "Warp", 0, 100, 75, "", 0));
    addParam(choiceParam("shape", "Shape", shapes, 0));
    addParam(choiceParam("motion", "Motion", motions, 0));
    addParam(floatParam("drive", "Drive", 0, 100, 25, "", 0));
    lp1_.low(100.f, 0.70711f);
    hp1_.high(100.f, 0.70711f);
  }

  bool formatValue(int i, float v, std::string &out) override {
    const int n = (int)std::lround(v);
    if (i == kMorph || i == kWarp || i == kDrive) { out = std::to_string(n) + "%"; return true; }
    if (i == kFreq) { out = (n > 0 ? "+" : "") + std::to_string(n) + " st"; return true; }
    return false;
  }

  void reset() override {
    for (Channel &c : ch_) c = Channel();
    env_ = peak_ = inLevel_ = outLevel_ = 0.f;
    match_ = 1.f;
    beat_ = 0.0;
    snap_ = true;
  }

  void process(ProcessContext &ctx) override {
    const Transport &t = ctx.transport;
    if (t.valid && t.tempoValid && t.bpm > 10.0 && t.bpm < 1000.0) bpm_ = t.bpm;
    const bool song = t.valid && t.playing && t.ppqValid;
    if (song) beat_ = std::max(0.0, t.ppqPos);
    for (int pos = 0; pos < ctx.numFrames; pos += kChunk) {
      const int n = std::min(kChunk, ctx.numFrames - pos);
      move(n);
      for (int i = pos; i < pos + n; ++i) sample(ctx.inputs[0][i], ctx.inputs[1][i], ctx.outputs[0][i], ctx.outputs[1][i]);
      beat_ += n * bpm_ / 60.0 / kRate;
    }
    for (Channel &c : ch_) { for (Svf &s : c.bell) flush(s); flush(c.lp); for (Svf &s : c.split) flush(s); }
  }

 private:
  struct Channel { Svf bell[kBells], lp, split[4]; };

  // Where the filter is now: every setting glides, then the six bells follow.
  void move(int n) {
    const float want = get(kMorph) * 0.01f;
    float m = want;
    const float far = want < 0.5f ? 1.f : 0.f;  // motion swings from the knob to the far end and back
    const int mo = getInt(kMotion);
    if (mo == kEnv) {
      m += (far - want) * clampf(env_ / std::max(peak_, 0.02f) * 1.15f, 0.f, 1.f);
    } else if (mo != kOff) {
      const double p = beat_ / kBeats[mo], c = std::floor(p);
      const float x = (float)(p - c);
      if (mo == kSteps) m = noise((int64_t)c);
      else if (mo == kRandom) m = noise((int64_t)c) + (noise((int64_t)c + 1) - noise((int64_t)c)) * x * x * (3.f - 2.f * x);
      else m += (far - want) * (0.5f - 0.5f * std::cos(2.f * kPi * x));
    }
    const float k = snap_ ? 1.f : 1.f - std::exp(-(float)n / (0.004f * kRate));
    snap_ = false;
    morph_ += (m - morph_) * k;
    shift_ += (get(kFreq) * (1.f / 12.f) - shift_) * k;
    warp_ += (get(kWarp) * 0.01f - warp_) * k;
    drive_ += (get(kDrive) * 0.01f - drive_) * k;

    // a new Shape melts in over 50 ms
    const int shape = clampi(getInt(kShape), 0, kNumShapes - 1);
    if (k == 1.f) { shape_ = old_ = shape; melt_ = 0.f; }
    if (melt_ > 0.f) melt_ = std::max(0.f, melt_ - (float)n / (0.05f * kRate));
    else if (shape != shape_) { old_ = shape_; shape_ = shape; melt_ = 1.f; }
    const float mix = melt_ * melt_ * (3.f - 2.f * melt_);
    const float x = clampf(morph_, 0.f, 1.f) * 2.f;
    const int a = x < 1.f ? 0 : 1;
    const float y = x - (float)a;
    auto blend = [&](auto of) {  // one setting, across the snapshots and the melting shapes
      const Frame *N = kShapes[shape_].at, *O = kShapes[old_].at;
      const float now = of(N[a]) + (of(N[a + 1]) - of(N[a])) * y;
      return mix > 0.f ? now + (of(O[a]) + (of(O[a + 1]) - of(O[a])) * y - now) * mix : now;
    };
    for (int i = 0; i < kBells; ++i) {
      const float f = blend([i](const Frame &q) { return std::log2(q.f[i]); });
      const float g = blend([i](const Frame &q) { return q.g[i]; });
      const float q = blend([i](const Frame &q) { return q.q[i]; });
      bell_[i].bell(std::exp2(f + shift_), std::max(0.5f, q * (0.4f + 0.6f * warp_)), g * warp_);
    }
    const float lp = blend([](const Frame &q) { return std::log2(q.lp); });
    const float lq = blend([](const Frame &q) { return q.lq; });
    const float open = std::log2(18000.f);
    low_.low(std::exp2(open + (std::min(open, lp + shift_) - open) * std::min(1.f, warp_ * 1.5f)), 0.7071f + (lq - 0.7071f) * warp_);
    gain_ = std::exp2(drive_ * 5.f);
    even_ = 1.f / std::max(0.25f, std::tanh(0.35f * gain_) * (1.f / 0.35f));  // a -9 dB bassline keeps its level

    // the peaks can add 40 dB: follow the level going in and coming out, and match them
    const float r = inLevel_ > 1e-4f ? clampf(std::sqrt(inLevel_ / std::max(outLevel_, 1e-9f)), 0.03f, 4.f) : match_;
    match_ += (r - match_) * (1.f - std::exp(-(float)n / (0.010f * kRate)));
  }
  static int clampi(int x, int lo, int hi) { return x < lo ? lo : (x > hi ? hi : x); }

  void sample(float inL, float inR, float &outL, float &outR) {
    const float in[2] = {tame(inL), tame(inR)};
    float low[2], wet[2], ie = 0.f, oe = 0.f;
    const float wetDrive = clampf(drive_ * 10.f, 0.f, 1.f);
    for (int c = 0; c < 2; ++c) {
      Channel &s = ch_[c];
      // fourth-order split: the two halves add back up to the input's level
      low[c] = lp1_.run(s.split[1], lp1_.run(s.split[0], in[c]));
      const float high = hp1_.run(s.split[3], hp1_.run(s.split[2], in[c]));
      ie += high * high;
      float x = high + wetDrive * (std::tanh(high * gain_) * even_ - high);
      for (int i = 0; i < 3; ++i) x = bell_[i].run(s.bell[i], x);
      x += warp_ * wetDrive * (std::tanh(x * 1.2f) * (1.f / 1.2f) - x);  // the first peaks growl into the next
      for (int i = 3; i < kBells; ++i) x = bell_[i].run(s.bell[i], x);
      x = low_.run(s.lp, x);
      oe += x * x;
      wet[c] = x * match_;
    }
    inLevel_ += 0.0011f * (ie - inLevel_);   // 20 ms
    outLevel_ += 0.0011f * (oe - outLevel_);
    const float a = std::max(std::fabs(in[0]), std::fabs(in[1]));
    env_ += (a > env_ ? 0.008f : 0.00018f) * (a - env_);
    peak_ = std::max(env_, peak_ * 0.999985f);
    if (env_ < 1e-15f) env_ = peak_ = 0.f;
    if (inLevel_ < 1e-15f) inLevel_ = 0.f;
    if (outLevel_ < 1e-15f) outLevel_ = 0.f;
    outL = tidy(limit(low[0] + wet[0]));
    outR = tidy(limit(low[1] + wet[1]));
  }
  static float tidy(float x) { return std::fabs(x) < 1e-15f ? 0.f : x; }

  Channel ch_[2];
  Coef bell_[kBells], low_, lp1_, hp1_;
  int shape_ = 0, old_ = 0;
  float melt_ = 0.f;
  float morph_ = 0.f, shift_ = 0.f, warp_ = 0.f, drive_ = 0.f, gain_ = 1.f, even_ = 1.f;
  float env_ = 0.f, peak_ = 0.f, inLevel_ = 0.f, outLevel_ = 0.f, match_ = 1.f;
  double beat_ = 0.0, bpm_ = 120.0;
  bool snap_ = true;
};

MPC_PLUGIN_ENTRY(WarpFX)
