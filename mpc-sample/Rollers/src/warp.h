// warp.h - the Warp effect's morphing filter for the top of the sound, and the stereo width.
//
// The shapes and the sound are WarpFX's (mpc-sample/WarpFX): six bells and a low-pass that move
// together between three snapshots. Here it is mono, and LFOs reach it through the matrix.
// Below 100 Hz goes round it, for REESE mode, which has no separate sub.
//
// Copyright (c) 2026-2027 TwistedGenetics. BSD-3-Clause, see LICENSE.
#pragma once

#include <algorithm>
#include <cmath>

namespace warp {
constexpr float kRate = 44100.f, kPi = 3.14159265f;
constexpr int kBells = 6;
inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }

struct Frame { float f[kBells], g[kBells], q[kBells], lp, lq; };  // Hz, dB, Q
struct Shape { const char *name; Frame at[3]; };

static const Shape kShapes[] = {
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
inline void flush(Svf &s) { if (std::fabs(s.a) < 1e-15f) s.a = 0.f; if (std::fabs(s.b) < 1e-15f) s.b = 0.f; }

class Warp {
 public:
  Warp() { lp1_.low(100.f, 0.70711f); hp1_.high(100.f, 0.70711f); }

  // All 0..1, freq in octaves. Once a chunk, then the samples. At amount 0 the sound isn't touched.
  void process(float *x, int n, float amount, int shape, float morph, float freq, float drive) {
    const bool on = amount > 0.f;
    if (!on && in_ <= 0.f) { snap_ = true; return; }
    move(n, on ? amount : warp_, shape, morph, freq, drive);
    const float step = (on ? 1.f : -1.f) * (1.f / (0.01f * kRate));  // in and out over 10 ms
    for (int i = 0; i < n; ++i) {
      in_ = clampf(in_ + step, 0.f, 1.f);
      x[i] += in_ * (sample(x[i]) - x[i]);
    }
    for (Svf &s : bells_) flush(s);
    for (Svf &s : split_) flush(s);
    flush(lps_);
  }

 private:
  void move(int n, float amount, int shape, float morph, float freq, float drive) {
    const float k = snap_ ? 1.f : 1.f - std::exp(-(float)n / (0.004f * kRate));
    if (snap_) {
      for (Svf &s : bells_) s = Svf();
      for (Svf &s : split_) s = Svf();
      lps_ = Svf();
      inLevel_ = outLevel_ = 0.f; match_ = 1.f; melt_ = 0.f; shape_ = old_ = shape;
      snap_ = false;
    }
    morph_ += (morph - morph_) * k;
    shift_ += (freq - shift_) * k;
    warp_ += (amount - warp_) * k;
    drive_ += (drive - drive_) * k;
    if (melt_ > 0.f) melt_ = std::max(0.f, melt_ - (float)n / (0.05f * kRate));  // a new shape melts in over 50 ms
    else if (shape != shape_) { old_ = shape_; shape_ = shape; melt_ = 1.f; }
    const float mix = melt_ * melt_ * (3.f - 2.f * melt_);
    const float x = clampf(morph_, 0.f, 1.f) * 2.f;
    const int a = x < 1.f ? 0 : 1;
    const float y = x - (float)a;
    auto blend = [&](auto of) {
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
    even_ = 1.f / std::max(0.25f, std::tanh(0.35f * gain_) * (1.f / 0.35f));
    const float r = inLevel_ > 1e-4f ? clampf(std::sqrt(inLevel_ / std::max(outLevel_, 1e-9f)), 0.03f, 8.f) : match_;
    match_ += (r - match_) * (1.f - std::exp(-(float)n / (0.010f * kRate)));
  }
  float sample(float in) {
    const float wet = clampf(drive_ * 10.f, 0.f, 1.f);
    const float low = lp1_.run(split_[1], lp1_.run(split_[0], in));
    const float high = hp1_.run(split_[3], hp1_.run(split_[2], in));
    float x = high + wet * (std::tanh(high * gain_) * even_ - high);
    for (int i = 0; i < 3; ++i) x = bell_[i].run(bells_[i], x);
    x += warp_ * wet * (std::tanh(x * 1.2f) * (1.f / 1.2f) - x);  // the first peaks growl into the next
    for (int i = 3; i < kBells; ++i) x = bell_[i].run(bells_[i], x);
    x = low_.run(lps_, x);
    inLevel_ += 0.0011f * (high * high - inLevel_);  // 20 ms
    outLevel_ += 0.0011f * (x * x - outLevel_);
    if (inLevel_ < 1e-15f) inLevel_ = 0.f;
    if (outLevel_ < 1e-15f) outLevel_ = 0.f;
    return low + x * match_;
  }

  Svf bells_[kBells], split_[4], lps_;
  Coef bell_[kBells], low_, lp1_, hp1_;
  int shape_ = 0, old_ = 0;
  float melt_ = 0.f, in_ = 0.f;
  float morph_ = 0.f, shift_ = 0.f, warp_ = 0.f, drive_ = 0.f, gain_ = 1.f, even_ = 1.f;
  float inLevel_ = 0.f, outLevel_ = 0.f, match_ = 1.f;
  bool snap_ = true;
};

// Two slowly wandering copies of the top, one taken from the other: added on the left and taken
// away on the right, so the middle (and the sub) stays as it was and mono loses nothing.
class Wide {
 public:
  Wide() { hp_.high(170.f, 0.70711f); }
  // top: what it is made from, times `gain` (the squash's). Gives the side; false: none.
  bool process(float *side, const float *top, int n, float gain, float want) {
    const float w0 = width_;
    width_ += (want - width_) * (1.f - std::exp(-(float)n / (0.006f * kRate)));
    if (want <= 0.f && width_ < 1e-4f) width_ = 0.f;
    const bool on = w0 > 0.f || width_ > 0.f;
    for (int i = 0; i < n; ++i) {
      line_[at_ & kMask] = top[i] * gain;
      if (on) {
        const float a = read(0.0062f + 0.0014f * wave(a_)), b = read(0.0107f + 0.0017f * wave(b_));
        side[i] = (w0 + (width_ - w0) * (float)(i + 1) / (float)n) * hp_.run(t_, hp_.run(s_, 0.7f * (a - b)));
      }
      ++at_;
      if ((a_ += 0.23f / kRate) >= 1.f) a_ -= 1.f;
      if ((b_ += 0.31f / kRate) >= 1.f) b_ -= 1.f;
    }
    if (!on) s_ = t_ = Svf();
    flush(s_);
    flush(t_);
    return on;
  }

 private:
  static constexpr unsigned kMask = 1023;
  static float wave(float p) { const float t = p < 0.5f ? 4.f * p - 1.f : 3.f - 4.f * p; return t * (1.5f - 0.5f * t * t); }  // a round triangle
  float read(float s) const {
    const float d = s * kRate;
    const unsigned k = (unsigned)d;
    const float f = d - (float)k, x = line_[(at_ - k) & kMask], y = line_[(at_ - k - 1) & kMask];
    return x + (y - x) * f;
  }
  float line_[kMask + 1] = {}, width_ = 0.f, a_ = 0.f, b_ = 0.4f;
  unsigned at_ = 0;
  Coef hp_;
  Svf s_, t_;
};
}  // namespace warp
