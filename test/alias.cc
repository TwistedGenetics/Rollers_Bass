// Alias measurement for Rollers, both engines (rollers.h: NTS-1 mkII,
// rollers_lean4.h: microKORG 2): each mode on a held note at 48 kHz with
// modulation off (detune 0 = the 2 saws 1 cent apart, drift, drop, drive,
// crunch 0), worst folded harmonic in dBc (see alias.h), at high C (C6,
// 1046.5 Hz) and C4 (261.6 Hz). The saw modes must stay below -90 dBc; the
// SUB shapes are reported. Then CPU per sample (desktop, relative only).
//
// The output stages are taken out of the way here (ROLLERS_TEST_NO_LIMIT):
// the full engine's limiter (soft above 0.8) and the lean engine's clamp at
// +-1. Two saws in phase reach them, and their own distortion folds back at
// about -57 to -60 dBc on a high C whatever the saws do.
//
// Build & run:  ./test/run.sh
#define ROLLERS_TEST_NO_LIMIT
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>
#include "alias.h"
#include "rollers_lean4.h"

static const int kSR = 48000;
static float noteW0(float note) { return 440.f * std::pow(2.f, (note - 69.f) / 12.f) / kSR; }

struct Case { const char *name; int mode, shape, blend; bool saws; };
static const Case kCases[] = {
    {"REESE", Rollers::kModeReese, Rollers::kSine, 1023, true},
    {"SUB+RS", Rollers::kModeSubReese, Rollers::kSine, 512, true},
    {"HOOVER", Rollers::kModeHoover, Rollers::kSine, 512, true},
    {"SUB tri", Rollers::kModeSub, Rollers::kTriangle, 0, false},
    {"SUB fold", Rollers::kModeSub, Rollers::kFolded, 0, false},
};
static const int kParams[Rollers::kNumParams] = {0, 0, 0, 0, 30, 2, 0, 0, 0, 0};

template <class E> static void setAll(E &e, const Case &c) {
  for (int i = 0; i < Rollers::kNumParams; ++i) e.setParam(i, kParams[i]);
  e.setParam(Rollers::kBlend, c.blend);
  e.setParam(Rollers::kSubShape, c.shape);
  e.setParam(Rollers::kMode, c.mode);
}

static std::vector<float> renderFull(const Case &c, float note, int len) {
  Rollers r;
  r.init();
  setAll(r, c);
  r.setPitch(noteW0(note));
  r.noteOn();
  const int skip = kSR;
  std::vector<float> x(skip + len);
  for (int a = 0; a < skip + len; a += 64) r.process(&x[a], 64);
  return std::vector<float>(x.begin() + skip, x.end());
}

static std::vector<float> renderLean(const Case &c, float note, int len) {
  static RollersGroup4 g;
  g.init(0x1234567u);
  setAll(g, c);
  const bool live[4] = {true, true, true, true};
  for (int j = 0; j < 4; ++j) { g.setPitch(j, noteW0(note)); g.noteOn(j, true); }
  const int skip = kSR;
  std::vector<float> x(skip + len);
  r4f buf[64];
  for (int a = 0; a < skip + len; a += 64) {
    g.render(live, buf, 64);
    for (int s = 0; s < 64; ++s) x[a + s] = buf[s][0];
  }
  return std::vector<float>(x.begin() + skip, x.end());
}

int main() {
  int bad = 0;
  printf("== aliasing: worst folded harmonic, dBc (48 kHz, modulation off) ==\n");
  for (int eng = 0; eng < 2; ++eng)
    for (const Case &c : kCases)
      for (float note : {84.f, 60.f}) {
        const double f = 440.0 * std::pow(2.0, (note - 69.0) / 12.0);
        // the two saws sit 0.5 cent either side: a long window tells their folds apart
        const int len = c.saws ? 1 << 18 : 1 << 15;
        const std::vector<float> x = eng ? renderLean(c, note, len) : renderFull(c, note, len);
        std::vector<double> fs;
        if (c.saws && c.mode == Rollers::kModeReese) {
          fs.push_back(f * std::pow(2.0, -0.5 / 1200.0));
          fs.push_back(f * std::pow(2.0, 0.5 / 1200.0));
        } else {
          fs.push_back(alias::findFund(x, f, kSR));  // (the sub, at the note)
          if (c.saws) {
            fs.push_back(f * std::pow(2.0, -0.5 / 1200.0));
            fs.push_back(f * std::pow(2.0, 0.5 / 1200.0));
          }
        }
        const double d = alias::worstFold(x, fs, kSR);
        const bool ok = !c.saws || d < -90.0;
        if (!ok) ++bad;
        printf("  %-11s %-8s note %3d (%7.1f Hz): %7.1f dBc  %s\n", eng ? "lean (mk2)" : "full (NTS)", c.name, (int)note, f, d,
               ok ? "ok" : "FAIL");
      }

  // DC: a naive ramp with minimum-phase steps sits slope x the step's mean lag
  // off centre unless lowered by it (kMinBlepDelay = the table's residual area
  // averaged over phases). Both engines use this ramp, step and table; the
  // outputs themselves are DC-blocked, so check the saw on its own: a C7
  // saw built exactly as rollers.h does must average ~0.
  {
    rmath::BlepRing ring;
    ring.clear();
    const float dt = noteW0(96.f);
    float ph = 0.123f;
    double m = 0, m0 = 0;
    const int len = 48000 * 4;
    for (int i = 0; i < len; ++i) {
      const float s = 2.f * ph - 1.f;
      float tn = ph + dt;
      if (tn >= 1.f) {
        tn -= 1.f;
        ring.add(1, -2.f, tn / dt);
      }
      ph = tn;
      const float y = s + ring.take();
      m += y - 2.f * kMinBlepDelay * dt;
      m0 += y;
    }
    m /= len;
    m0 /= len;
    const bool ok = std::fabs(m) < 1e-3;
    if (!ok) ++bad;
    printf("== DC: band-limited saw at C7, mean %+.2e (%+.2e without the offset)  %s\n", m, m0, ok ? "ok" : "FAIL");
  }

  printf("== speed: HOOVER 4 saws, drive + crunch, high notes (desktop, relative only) ==\n");
  {
    Rollers r;
    r.init();
    const int p[Rollers::kNumParams] = {560, 410, 0, 20, 30, 4, 30, 60, 40, Rollers::kModeHoover};
    for (int i = 0; i < Rollers::kNumParams; ++i) r.setParam(i, p[i]);
    r.setPitch(noteW0(76));
    r.noteOn();
    float buf[64];
    const int blocks = 20000;
    auto t0 = std::chrono::steady_clock::now();
    for (int b = 0; b < blocks; ++b) r.process(buf, 64);
    double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
    printf("  full (NTS-1 mkII), 1 voice: %.1f ns per sample\n", ns / (blocks * 64.0));
    static RollersGroup4 g[2];
    const bool live[4] = {true, true, true, true};
    for (auto &gg : g) {
      gg.init(0x1234567u);
      for (int i = 0; i < Rollers::kNumParams; ++i) gg.setParam(i, p[i]);
      for (int j = 0; j < 4; ++j) { gg.setPitch(j, noteW0(72.f + 3 * j)); gg.noteOn(j, true); }
    }
    r4f vb[64];
    t0 = std::chrono::steady_clock::now();
    for (int b = 0; b < blocks; ++b) { g[0].render(live, vb, 64); g[1].render(live, vb, 64); }
    ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
    printf("  lean (microKORG 2), 8 voices: %.1f ns per sample\n", ns / (blocks * 64.0));
  }
  printf(bad ? "FAILED (%d)\n" : "aliasing ok\n", bad);
  return bad ? 1 : 0;
}
