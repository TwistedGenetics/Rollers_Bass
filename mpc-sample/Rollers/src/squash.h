// squash.h - one knob of hard compression, then a soft clip.
//
// The sub and the grit are levelled separately, each pushed towards one
// loudness from both sides, so the grit never ducks the sub and every note
// comes out the same size. Then the two run into a clipper together.
//
// Copyright (c) 2026 TwistedGenetics. BSD-3-Clause, see LICENSE.
#pragma once

#include <algorithm>
#include <cmath>

struct Squash {
  float amount = 0.f;
  float gritGain() const { return high_.gain; }

  // x: the grit, and the result. sub: the clean low end.
  void process(float *x, const float *sub, int n, float want) {
    want = amount + (want - amount) * (1.f - std::exp(-(float)n / (0.006f * kRate)));  // no zipper
    if (want < 1e-4f) want = 0.f;
    mix(x, sub, n, want);
    // lopsided drive leaves the waveform off centre: 8 Hz high-pass
    for (int i = 0; i < n; ++i) {
      dc_ += 0.00114f * (x[i] - dc_);
      x[i] -= dc_;
    }
    if (std::fabs(dc_) < 1e-15f) dc_ = 0.f;
  }

 private:
  void mix(float *x, const float *sub, int n, float want) {
    const float step = (want - amount) / (float)n;
    if (want <= 0.f && amount <= 0.f) {  // off: keep listening, so turning it up doesn't jump
      for (int i = 0; i < n; ++i) { low_.follow(sub[i]); high_.follow(x[i]); x[i] += sub[i]; }
      low_.gain = high_.gain = 1.f;
      low_.slope = high_.slope = 0.f;
      return;
    }
    for (int i = 0; i < n; ++i) {
      amount += step;
      low_.follow(sub[i]);
      high_.follow(x[i]);
      // gains move once every 8 samples and glide between
      if ((count_++ & 7) == 0) { low_.aim(amount, 0.50f, 2.5f); high_.aim(amount, 0.62f, 6.f); }
      low_.gain += low_.slope;
      high_.gain += high_.slope;
      const float y = sub[i] * low_.gain + x[i] * high_.gain;
      // the clip: rounds the peaks over harder as it closes
      const float push = 1.f + 1.2f * amount;
      const float c = std::tanh(y * push) * ((1.f + 0.35f * amount) / (0.5f + 0.5f * push));
      x[i] = y + std::min(1.f, amount * 4.f) * (c - y);
    }
    amount = want;
  }

  static constexpr float kRate = 44100.f;
  struct Band {
    float up, down, env = 0.f, gain = 1.f, slope = 0.f;
    Band(float attackMs, float releaseMs)
        : up(1.f - std::exp(-1.f / (attackMs * 0.001f * kRate))), down(1.f - std::exp(-1.f / (releaseMs * 0.001f * kRate))) {}
    void follow(float x) {
      const float a = std::fabs(x);
      env += (a > env ? up : down) * (a - env);
      if (env < 1e-15f) env = 0.f;
    }
    // Towards `level` from above without limit, from below by at most `lift` times.
    void aim(float amount, float level, float lift) {
      const float full = level / std::max(env, 0.02f);
      const float g = std::min(std::pow(full, 0.9f * amount), 1.f + (lift - 1.f) * amount);
      slope = (g - gain) * 0.125f;
    }
  };
  Band low_{4.f, 140.f}, high_{0.8f, 60.f};
  float dc_ = 0.f;
  unsigned count_ = 0;
};
