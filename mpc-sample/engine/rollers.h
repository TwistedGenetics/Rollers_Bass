#pragma once
// MPC Sample copy of core/rollers.h from the bandlimited-osc branch (dbbee01).
// Changed for the MPC (the NTS-1 and microKORG 2 units don't use this copy):
//   - the sample rate is a define (the synths run at 48 kHz, the MPC at 44.1)
//   - BLEND, DRIVE and CRUNCH reworked so the whole knob does something, DRIVE
//     has four types, and both work in SUB mode; new BITE, GROWL, SUB LEVEL,
//     SUB DIRT
//   - the sub comes out on its own, so the synth's filter never thins it
//   - the sub and the saws can each be tuned away from the note
/*
 * Rollers - jungle / drum & bass bass oscillator
 * for the Korg NTS-1 mkII and microKORG 2 (logue SDK)
 *
 * Signal flow:
 *
 *   note-on ──> pitch-drop envelope (whole oscillator) ──┐
 *                                                        v
 *   SUB   : sine / triangle / folded sine  ──────────────────────(clean)──┐
 *   UPPER : 2-4 detuned minBLEP saws with drift (REESE)                   │
 *           or PWM saw stack + attack pitch dip (HOOVER)                  ├─> blend ─> soft limit
 *           -> GROWL -> DRIVE -> CRUNCH -> pitch-tracked high-pass        │
 *              (keeps the fundamental for the sub) -> BITE ───────────────┘
 *
 * The key rule: drive and crunch only ever touch the upper band. The sub
 * stays solid so the low end holds up on a big system (SUB DIRT adds
 * harmonics to it, but keeps its fundamental).
 *
 * Shared by the NTS-1 mkII unit (one mono voice) and the microKORG 2 unit
 * (one Rollers instance per voice). Self-contained (no SDK headers; one
 * small generated table), so it also builds on a desktop for testing (see
 * test/render.cc).
 *
 * Band-limiting: the saws are naive ramps and every jump gets a band-limited
 * step (minBLEP) from a static 8-tap x 128-phase minimum-phase table made
 * offline (tools/gen_minblep.py -> core/minblep_table.h), short so a wrap
 * costs little on the microKORG 2. Folded harmonics stay near -95 dBc on a
 * high C (2-point polyBLEP: about -41 dBc).
 */

#include <stdint.h>
#include "minblep_table.h"

// Anonymous namespace: keeps DSP symbols internal so the unit only exports
// the logue SDK callbacks (same as Korg's examples).
namespace {

namespace rmath {

#ifndef ROLLERS_SAMPLE_RATE
#define ROLLERS_SAMPLE_RATE 48000.f
#endif
constexpr float kSR = ROLLERS_SAMPLE_RATE;
constexpr float kInvSR = 1.f / kSR;

inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
inline int clampi(int x, int lo, int hi) { return x < lo ? lo : (x > hi ? hi : x); }
inline float absf(float x) { return x < 0.f ? -x : x; }

inline float wrap01(float x) {
  x -= (float)(int32_t)x;
  if (x < 0.f) x += 1.f;
  return x;
}

// 2^x, ~2e-6 relative error (good enough for tuning; the SDK's fasterpow2f
// is ~3% out, which is half a semitone).
inline float pow2(float x) {
  if (x < -120.f) return 0.f;
  if (x > 120.f) x = 120.f;
  int32_t xi = (int32_t)x;
  if (x < (float)xi) --xi;
  const float g = x - (float)xi - 0.5f;  // -0.5 .. 0.5
  const float l = 0.6931472f * g;
  const float p = 1.f + l * (1.f + l * (0.5f + l * (0.16666667f + l * (0.041666668f + l * (0.008333334f + l * 0.0013888889f)))));
  union { float f; int32_t i; } s;
  s.i = (xi + 127) << 23;
  return p * s.f * 1.4142135f;
}

// sin(2*pi*x), x in cycles (any range). Error < 4e-6.
inline float sin2pi(float x) {
  x = wrap01(x);
  float sign = 1.f;
  if (x > 0.5f) {
    x -= 0.5f;
    sign = -1.f;
  }
  if (x > 0.25f) x = 0.5f - x;
  const float u = 6.2831853f * x;
  const float u2 = u * u;
  const float s = u * (1.f + u2 * (-0.16666667f + u2 * (0.008333334f + u2 * (-1.984127e-4f + u2 * 2.7557319e-6f))));
  return sign * s;
}

// Rational tanh approximation, hard-limited at +-1
inline float softclip(float x) {
  if (x > 3.f) return 1.f;
  if (x < -3.f) return -1.f;
  const float x2 = x * x;
  return x * (27.f + x2) / (27.f + 9.f * x2);
}

// Output limiter: transparent below 0.8, soft knee above, never exceeds 1
// (test/alias.cc measures the oscillators with the limiter out of the way)
#ifdef ROLLERS_TEST_NO_LIMIT
#define ROLLERS_LIMIT(y) (y)
#else
#define ROLLERS_LIMIT(y) limit(y)
#endif
inline float limit(float x) {
  const float a = absf(x);
  if (a <= 0.8f) return x;
  const float s = 0.8f + 0.2f * softclip((a - 0.8f) * 5.f);
  return x < 0.f ? -s : s;
}

// PolyBLAMP residual for a slope discontinuity
inline float blamp(float t, float dt) {
  if (t < dt) {
    t = t / dt - 1.f;
    return -(1.f / 3.f) * t * t * t;
  }
  if (t > 1.f - dt) {
    t = (t - 1.f) / dt + 1.f;
    return (1.f / 3.f) * t * t * t;
  }
  return 0.f;
}

// Band-limited steps for the saws: a ring of the coming samples' corrections.
// add(): a jump of d that happened `before` (0..1) samples ahead of the sample
// `ahead` samples from now (0 = the one take() gives next); the jump's time is
// rounded to the nearest of the table's 128 phases. take() once per sample.
struct BlepRing {
  static constexpr int kSize = 32;  // > taps + 1, a power of two
  float acc[kSize];
  int pos;
  void clear() {
    for (int i = 0; i < kSize; ++i) acc[i] = 0.f;
    pos = 0;
  }
  inline void add(int ahead, float d, float before) {
    int q = (int)(before * (float)kMinBlepPhases + 0.5f);  // nearest of 128 phases
    q = q < 0 ? 0 : (q > kMinBlepPhases ? kMinBlepPhases : q);
    const float *r = kMinBlep[q];
    const int p = pos + ahead;
    for (int k = 0; k < kMinBlepTaps; ++k) acc[(p + k) & (kSize - 1)] += d * r[k];
  }
  inline float take() {
    const float v = acc[pos];
    acc[pos] = 0.f;
    pos = (pos + 1) & (kSize - 1);
    return v;
  }
};

// Band-limited triangle, -1..1 (corners at t = 0 and t = 0.5)
inline float tri(float t, float dt) {
  float y = 1.f - 4.f * absf(t - 0.5f);
  y += 4.f * dt * (-blamp(t, dt) + blamp(wrap01(t + 0.5f), dt));
  return y;
}

inline float flushDenorm(float x) { return absf(x) < 1e-20f ? 0.f : x; }

}  // namespace rmath

class Rollers {
 public:
  enum Param {
    kBlend = 0,  // Knob A
    kDetune,     // Knob B
    kSubShape,   // Edit 1
    kDrop,       // Edit 2
    kDropTime,   // Edit 3
    kVoices,     // Edit 4
    kDrift,      // Edit 5
    kDrive,      // Edit 6
    kCrunch,     // Edit 7
    kMode,       // Edit 8
    kNumParams
  };

  enum Mode { kModeSub = 0, kModeReese, kModeSubReese, kModeHoover, kNumModes };
  enum SubShape { kSine = 0, kTriangle, kFolded, kNumShapes };

  static constexpr int kMaxVoices = 4;
  static constexpr int kMinVoices = 2;

  // switch rather than pointer tables: no data relocations in the unit
  static const char *modeName(int i) {
    switch (i) {
      case kModeSub: return "SUB";
      case kModeReese: return "REESE";
      case kModeSubReese: return "SUB+RS";
      default: return "HOOVER";
    }
  }
  static const char *shapeName(int i) {
    switch (i) {
      case kSine: return "SINE";
      case kTriangle: return "TRI";
      default: return "FOLD";
    }
  }

  void init(uint32_t seed = 0x1234567u) {
    rng_ = seed ? seed : 0x1234567u;
    p_[kBlend] = 0.55f;
    p_[kDetune] = 0.4f;
    p_[kDrop] = 0.2f;
    p_[kDropTime] = 0.3f;
    p_[kDrift] = 0.3f;
    p_[kDrive] = 0.25f;
    p_[kCrunch] = 0.f;
    p_[kSubShape] = p_[kVoices] = p_[kMode] = 0.f;  // unused (ints below)
    shape_ = kSine;
    voices_ = want_voices_ = 3;
    mode_ = want_mode_ = kModeSubReese;
    fade_in_ = false;
    w0_ = 55.f * rmath::kInvSR;
    lfo_ = 0.f;
    mod_blend_ = mod_detune_ = mod_drive_ = mod_crunch_ = 0.f;
    first_block_ = true;
    // Free-running Reese phases start spread out so the first note doesn't
    // begin with all saws in phase (a big, comb-filtered transient).
    for (int i = 0; i < kMaxVoices; ++i) {
      ph_[i] = rand01();
      pw_ph_[i] = rand01();
      drift_t_[i] = rand01();
      drift_a_[i] = rand11();
      drift_b_[i] = rand11();
      ratio_z_[i] = 1.f;
      last_t2_[i] = -1.f;
      pw_z_[i] = -1.f;
    }
    blep_.clear();
    reset();
  }

  void reset() {
    sub_ph_ = 0.f;
    old_ph_ = xfade_ = 0.f;
    drop_env_ = 0.f;
    hoov_env_ = 0.f;
    hp_ic1_ = hp_ic2_ = 0.f;
    dc_x1_ = dc_y1_ = 0.f;
    lp_z_ = 0.f;
    hold_acc_ = 1.f;
    hold_val_ = 0.f;
  }

  // Note-on: fire the pitch drop and hoover dip, and restart the sub at zero
  // phase so every note has the same punch. If the previous note is still
  // sounding (legato), the old sub keeps running and is crossfaded out over
  // 8 ms so the restart doesn't click.
  void noteOn() {
    old_ph_ = sub_ph_;
    xfade_ = 1.f;
    sub_ph_ = 0.f;
    drop_env_ = 1.f;
    hoov_env_ = 1.f;
  }

  // w0: fundamental in cycles per sample
  void setPitch(float w0) { w0_ = w0; }
  // The sub and the saws on their own, in semitones from the note (MPC only)
  void setSplit(float sub, float top) {
    sub_r_ = sub == 0.f ? 1.f : rmath::pow2(sub * (1.f / 12.f));
    top_r_ = top == 0.f ? 1.f : rmath::pow2(top * (1.f / 12.f));
  }
  // Blend modulation, -1..1 (NTS-1 shape LFO)
  void setShapeLfo(float lfo) { lfo_ = lfo; }
  // microKORG 2 virtual patch offsets, roughly -1..1
  void setMod(float blend, float detune, float drive, float crunch) {
    mod_blend_ = blend;
    mod_detune_ = detune;
    mod_drive_ = drive;
    mod_crunch_ = crunch;
  }

  void setParam(int id, int32_t value) {
    switch (id) {
      case kBlend:
      case kDetune:
        p_[id] = value * (1.f / 1023.f);
        break;
      case kSubShape:
        shape_ = rmath::clampi(value, 0, kNumShapes - 1);
        break;
      // MODE and VOICES switch whole signal paths on and off, so the change
      // is deferred: process() fades out, switches, then fades back in.
      case kVoices:
        want_voices_ = rmath::clampi(value, kMinVoices, kMaxVoices);
        break;
      case kMode:
        want_mode_ = rmath::clampi(value, 0, kNumModes - 1);
        break;
      default:
        if (id > kSubShape && id < kNumParams) p_[id] = value * 0.01f;
        break;
    }
  }

  // Writes frames samples to out[0], out[stride], ... scaled by gain.
  enum DriveType { kWarm = 0, kHard, kFold, kFuzz };
  // All 0..1 (sub_level: 1 = as is, up to 2), already modulated.
  // Called once per process() of `frames`: 6 ms of smoothing, so knobs don't zipper.
  void setGrit(int type, float bite, float growl, float sub_level, float sub_dirt, uint32_t frames) {
    const float k = first_block_ ? 1.f : 1.f - rmath::pow2(-1.442695f * (float)frames * rmath::kInvSR / 0.006f);
    drive_type_ = type;
    bite_t_ = near(bite_t_, rmath::clampf(bite, 0.f, 1.f), k);
    growl_t_ = near(growl_t_, rmath::clampf(growl, 0.f, 1.f), k);
    sublev_t_ = near(sublev_t_, rmath::clampf(sub_level, 0.f, 2.f), k);
    subdirt_t_ = near(subdirt_t_, rmath::clampf(sub_dirt, 0.f, 1.f), k);
  }
  static float near(float x, float to, float k) {
    x += (to - x) * k;
    return rmath::absf(to - x) < 1e-4f ? to : x;
  }

  // One waveshaper; x already has the drive's gain on it. d: the knob.
  static inline float shape(int type, float x, float d, float g) {
    using namespace rmath;
    switch (type) {
      case kHard: return clampf(x, -1.f, 1.f);
      case kFold: return sin2pi(0.25f * clampf(x, -7.f, 7.f));
      case kFuzz: {  // a hard clip with an octave-up (rectified) copy
        const float r = clampf((absf(x) / g - 0.3f) * (3.f + 5.f * d), -1.f, 1.f);
        return (1.f - 0.55f * d) * clampf(x, -1.f, 1.f) + 0.7f * d * r;
      }
      default: return softclip(x + 0.5f * d) - softclip(0.5f * d);  // a little lopsided: even harmonics
    }
  }
  static inline float driveGain(int type, float d) {
    // FOLD needs less: 4 folds is plenty
    return rmath::pow2(d * (type == kFold ? 4.2f : 6.2f));
  }
  // Level after the shaper, for a saw as loud as ours: DRIVE changes the tone, not the volume.
  static float driveLevel(int type, float d) {
    float e = 0.f, m = 0.f;
    const float g = driveGain(type, d);
    for (int i = 0; i < 32; ++i) {
      const float y = shape(type, 0.8f * ((i + 0.5f) * (1.f / 16.f) - 1.f) * g, d, g);
      e += y * y; m += y;
    }
    e = e * (1.f / 32.f) - m * m * (1.f / 1024.f);
    return e;
  }

  // sub_out: the sub on its own (out then has the rest).
  void process(float *out, float *sub_out, uint32_t frames) {
    const uint32_t stride = 1;
    const float gain = 1.f;
    using namespace rmath;
    if (frames == 0) return;
    const float inv_frames = 1.f / (float)frames;
    if (first_block_) {
      mode_ = want_mode_;
      voices_ = want_voices_;
    }
    // Pending MODE / VOICES change: fade this block out, switch afterwards
    const bool switching = want_mode_ != mode_ || want_voices_ != voices_;
    float fade = 1.f, d_fade = 0.f;
    if (switching) {
      d_fade = -inv_frames;
    } else if (fade_in_) {
      fade = 0.f;
      d_fade = inv_frames;
      fade_in_ = false;
    }
    const int mode = mode_;
    const int nv = voices_;
    const bool has_sub = mode != kModeReese;
    const bool has_upper = mode != kModeSub;
    const bool hoover = mode == kModeHoover;
    const float w0 = clampf(w0_ * sub_r_, 0.f, 0.45f), w0t = clampf(w0_ * top_r_, 0.f, 0.45f);  // the sub's, the saws'

    // ---- Envelopes: pitch drop (whole osc) and hoover attack dip ----
    // Drop time 0..100% -> time constant 5 ms .. ~800 ms
    const float drop_oct = p_[kDrop] * 2.f;  // up to 2 octaves above the note
    const float tau = 0.005f * pow2(p_[kDropTime] * 7.3f);
    const float drop_k = pow2(-1.442695f * kInvSR / tau);  // exp(-1/(tau*sr))
    const float hoov_k = pow2(-20.6099f * kInvSR);         // exp(-1/(0.07*sr)): 70 ms
    const float hoov_semi = -7.f;                          // starts a fifth below

    // ---- Reese detune + drift (per voice, per block) ----
    const float d = clampf(p_[kDetune] + mod_detune_, 0.f, 1.f);
    const float det_cents = 0.5f + 45.f * d * d;
    const float drift = p_[kDrift];
    float drift_hz = 0.f;
    if (drift > 0.f) drift_hz = 0.05f * pow2(drift * 6.3f);  // 0.05 .. ~4 Hz
    const float drift_cents = 2.f + 0.5f * det_cents;
    // fixed-size arrays copied with explicit stores: a variable-length copy
    // loop compiles to a memcpy call, which the unit shouldn't depend on
    float ratio_t[kMaxVoices] = {1.f, 1.f, 1.f, 1.f};
    for (int v = 0; v < nv; ++v) {
      float c = det_cents * spread(nv, v);
      if (drift_hz > 0.f) {
        // each voice wanders at its own slightly different speed
        drift_t_[v] += drift_hz * (0.8f + 0.13f * v) * frames * kInvSR;
        if (drift_t_[v] >= 1.f) {
          drift_t_[v] -= (float)(int32_t)drift_t_[v];
          drift_a_[v] = drift_b_[v];
          drift_b_[v] = rand11();
        }
        const float t = drift_t_[v];
        const float s = t * t * (3.f - 2.f * t);  // smoothstep between random targets
        c += drift_cents * (drift_a_[v] + s * (drift_b_[v] - drift_a_[v]));
      }
      ratio_t[v] = pow2(c * (1.f / 1200.f));
    }
    if (first_block_) copy4(ratio_z_, ratio_t);
    float ratio[kMaxVoices], d_ratio[kMaxVoices];
    copy4(ratio, ratio_z_);
    d_ratio[0] = (ratio_t[0] - ratio[0]) * inv_frames;
    d_ratio[1] = (ratio_t[1] - ratio[1]) * inv_frames;
    d_ratio[2] = (ratio_t[2] - ratio[2]) * inv_frames;
    d_ratio[3] = (ratio_t[3] - ratio[3]) * inv_frames;

    // Hoover PWM LFOs (one per voice, follows the drift rate). Slow, so the
    // pulse widths are worked out once per block.
    const float pwm_hz = 0.25f + drift_hz * 0.5f;
    // (ramped across the block: a width that steps each block is a small
    // un-band-limited jump in the twin saw, about -84 dBc on a C4)
    float pw[kMaxVoices] = {0.5f, 0.5f, 0.5f, 0.5f};
    float d_pw[kMaxVoices] = {0.f, 0.f, 0.f, 0.f};
    if (hoover) {
      for (int v = 0; v < nv; ++v) {
        const float pw_t = 0.5f + 0.38f * sin2pi(pw_ph_[v]);
        pw[v] = pw_z_[v] < 0.f ? pw_t : pw_z_[v];
        d_pw[v] = (pw_t - pw[v]) * inv_frames;
        pw_z_[v] = pw_t;
        pw_ph_[v] += pwm_hz * (1.f + 0.31f * v) * frames * kInvSR;
        pw_ph_[v] -= (float)(int32_t)pw_ph_[v];
      }
    }
    for (int v = hoover ? nv : 0; v < kMaxVoices; ++v) pw_z_[v] = -1.f;

    // Upper-band gain by voice count (keeps the level steady when it changes)
    const float upper_norm = hoover ? (nv == 2 ? 0.42f : (nv == 3 ? 0.34f : 0.29f))
                                    : (nv == 2 ? 0.62f : (nv == 3 ? 0.52f : 0.45f));

    // ---- Pitch-tracked split: high-pass the upper band just above the note
    // so the sub owns the fundamental (SUB+REESE and HOOVER only).
    const bool split = has_sub && has_upper;
    float hp_a1 = 0.f, hp_a2 = 0.f, hp_a3 = 0.f;
    const float hp_k = 1.4142135f;
    if (split) {
      // follow the pitch drop too, so the sub keeps the fundamental mid-glide
      const float wd = drop_env_ > 1e-4f ? w0 * pow2(drop_oct * drop_env_) : w0;
      const float fc = clampf(wd * 1.4f, 20.f * kInvSR, 1000.f * kInvSR);
      const float x = 3.1415927f * fc;
      const float g = x * (1.f + x * x * (0.33333334f + x * x * 0.13333334f));  // tan(x)
      hp_a1 = 1.f / (1.f + g * (g + hp_k));
      hp_a2 = g * hp_a1;
      hp_a3 = g * hp_a2;
    }

    // ---- Block-ramped controls ----
    float blend_t = clampf(p_[kBlend] + lfo_ * 0.5f + mod_blend_, 0.f, 1.f);
    float drive_t = clampf(p_[kDrive] + mod_drive_, 0.f, 1.f);
    const float crunch_t = clampf(p_[kCrunch] + mod_crunch_, 0.f, 1.f);
    // REESE mode: Knob A is a tone control (one-pole low-pass, 150 Hz .. open)
    float tone_t = 1.f;
    if (mode == kModeReese) {
      const float fc = 150.f * pow2(blend_t * 7.f);
      tone_t = clampf(1.f - pow2(-9.0647f * fc * kInvSR), 0.f, 1.f);  // 1 - exp(-2*pi*fc/sr)
    }
    if (first_block_) {
      blend_z_ = blend_t;
      drive_z_ = drive_t;
      crunch_z_ = crunch_t;
      tone_z_ = tone_t;
      first_block_ = false;
    }
    float blend = blend_z_, drv = drive_z_, crn = crunch_z_, tone = tone_z_;
    const float d_blend = (blend_t - blend) * inv_frames;
    const float d_drv = (drive_t - drv) * inv_frames;
    const float d_crn = (crunch_t - crn) * inv_frames;
    const float d_tone = (tone_t - tone) * inv_frames;

    float sub_ph = sub_ph_;
    float old_ph = old_ph_, xfade = xfade_;
    float drop_env = drop_env_, hoov_env = hoov_env_;
    float ic1 = hp_ic1_, ic2 = hp_ic2_;
    float dcx = dc_x1_, dcy = dc_y1_, lpz = lp_z_;
    float hacc = hold_acc_, hval = hold_val_;
    float ph[kMaxVoices];
    copy4(ph, ph_);
    // the PWM twin saws' phase at the last sample (-1: not running, start fresh)
    float last2[kMaxVoices];
    for (int v = 0; v < kMaxVoices; ++v) {
      float l = last_t2_[v];
      if (hoover && v < nv && l < 0.f) l = wrap01(ph[v] + pw[v]);
      last2[v] = (hoover && v < nv) ? l : -1.f;
    }
    // minBLEP steps lag the naive ramp by kMinBlepDelay samples: lower each
    // saw by slope x delay so the DC stays where the polyBLEP saws had it
    const float dc_k = 2.f * kMinBlepDelay;

    // Per-block drive and crunch settings (the wet amounts still ramp per sample)
    // SUB mode has only a sine to work on: BITE, GROWL and CRUNCH need some harmonics
    if (!has_upper) drive_t = clampf(drive_t + 0.4f * (bite_t_ + growl_t_) + 0.25f * crunch_t, 0.f, 1.f);
    if (drive_t != level_for_ || drive_type_ != level_type_) {
      level_for_ = drive_t;
      level_type_ = drive_type_;
      level_ = 0.52f * (1.f + 0.6f * drive_t) * approxInvSqrt(driveLevel(drive_type_, drive_t));
      gain_ = driveGain(drive_type_, drive_t);
    }
    if (gain_z_ < 0.f) { gain_z_ = gain_; level_z_ = level_; bite_ = bite_t_; growl_ = growl_t_; sublev_ = sublev_t_; subdirt_ = subdirt_t_; shaper_ = drive_type_; }
    if (shaper_ != drive_type_) { shaper_was_ = shaper_; shaper_ = drive_type_; shaper_x_ = 1.f; }
    float drv_g = gain_z_, drv_l = level_z_;
    const float d_g = (gain_ - drv_g) * inv_frames, d_l = (level_ - drv_l) * inv_frames;
    const float d_bite = (bite_t_ - bite_) * inv_frames, d_growl = (growl_t_ - growl_) * inv_frames;
    const float d_sublev = (sublev_t_ - sublev_) * inv_frames, d_subdirt = (subdirt_t_ - subdirt_) * inv_frames;
    // BLEND: even steps in loudness. The grit rises 26 dB up to the middle and
    // stays; from there the sub fades. (ramped, like everything else)
    const float grit_t = blend_t <= 0.f ? 0.f : clampf(blend_t * 50.f, 0.f, 1.f) * pow2(-4.3f * clampf(1.f - 2.f * blend_t, 0.f, 1.f));
    const float subg_t = clampf((1.f - blend_t) * 2.f, 0.f, 1.f);
    if (grit_ < 0.f) { grit_ = grit_t; subg_ = subg_t; }
    const float d_grit = (grit_t - grit_) * inv_frames, d_subg = (subg_t - subg_) * inv_frames;
    const float crn_rate = pow2(-1.f - crunch_t * 4.f);    // 22 kHz .. 1.4 kHz
    const float crn_q = pow2(6.f - crunch_t * 5.f);        // 7 bits .. barely 2
    const float pre_k = 1.f - pow2(-9.0647f * 700.f * kInvSR);
    // BITE: a resonant band in the growl range
    const float bw = 3.1415927f * 1150.f * kInvSR, bg = bw * (1.f + bw * bw * 0.33333334f), bk = 0.7f;
    const float ba1 = 1.f / (1.f + bg * (bg + bk)), ba2 = bg * ba1;
    // where the harmonics made from the bare sub start (SUB mode)
    const float low_k = 1.f - pow2(-9.0647f * clampf(w0 / kInvSR * 1.5f, 30.f, 2000.f) * kInvSR);
    const float crn_inv_q = 1.f / crn_q;

    for (uint32_t i = 0; i < frames; ++i) {
      blend += d_blend;
      drv += d_drv;
      crn += d_crn;
      tone += d_tone;

      // pitch drop: multiplier 2^(oct * env), env decays to 0
      float pm = 1.f;
      if (drop_env > 1e-4f) {
        if (drop_oct > 0.f) pm = pow2(drop_oct * drop_env);
        drop_env *= drop_k;
      } else {
        drop_env = 0.f;
      }
      const float w = clampf(w0 * pm, 0.f, 0.45f), wt = clampf(w0t * pm, 0.f, 0.45f);

      // ---------------- SUB ----------------
      float sub = 0.f, body = 0.f, raw = 0.f;
      if (has_sub) {
        sub = subWave(sub_ph, w);
        if (xfade > 0.f) {
          // legato restart: fade the still-running previous cycle out
          sub += xfade * (subWave(old_ph, w) - sub);
          old_ph += w;
          if (old_ph >= 1.f) old_ph -= 1.f;
          xfade -= 125.f * kInvSR;  // 8 ms
        }
        if (mode == kModeSub && blend > 0.f) {
          // SUB mode: Knob A adds a clean 2nd harmonic ("body")
          body = 0.6f * blend * sin2pi(2.f * sub_ph);
        }
        raw = sub;
        subdirt_ += d_subdirt;
        if (subdirt_ > 0.f) {
          // lopsided saturation: 2nd, 3rd... harmonics over a fundamental that stays put
          const float g = 1.f + 7.f * subdirt_, b = 0.45f * subdirt_;
          const float s = (softclip(sub * g + b) - softclip(b)) * (1.f / (1.f + 0.1f * subdirt_));
          sub += clampf(subdirt_ * 5.f, 0.f, 1.f) * (s - sub);
        }
        sub_ph += w;
        if (sub_ph >= 1.f) sub_ph -= 1.f;
      }

      // ---------------- UPPER ----------------
      float up = 0.f;
      bite_ += d_bite;
      growl_ += d_growl;
      drv_g += d_g;
      drv_l += d_l;
      if (!has_upper) up = raw * 0.6f;  // SUB mode: the grit is made from the sub itself
      if (has_upper) {
        float wu = wt;
        if (hoover) {
          if (hoov_env > 1e-4f) {
            wu = clampf(wt * pow2(hoov_semi * (1.f / 12.f) * hoov_env), 0.f, 0.45f);
            hoov_env *= hoov_k;
          } else {
            hoov_env = 0.f;
          }
        }
        for (int v = 0; v < nv; ++v) {
          ratio[v] += d_ratio[v];
          const float dt = clampf(wu * ratio[v], 1e-6f, 0.45f);
          const float t = ph[v];
          float s = 2.f * t - 1.f - dc_k * dt;  // naive saw; its jumps go in blep_
          float jump = -2.f;
          if (hoover) {
            // PWM: saw minus a phase-shifted saw is a pulse; width wanders per voice.
            // s + 0.5 (s - saw(t2)) = 1.5 saw(t) - 0.5 saw(t2)
            pw[v] += d_pw[v];
            float t2 = t + pw[v];
            if (t2 >= 1.f) t2 -= 1.f;
            s += 0.5f * (s - (2.f * t2 - 1.f - dc_k * dt));
            jump = -3.f;
            // the twin's wraps, found against its last sample (pw steps
            // between blocks, so it can also cross the edge backwards)
            const float d2 = t2 - last2[v];
            if (d2 < -0.5f) blep_.add(0, 1.f, t2 / (d2 + 1.f));
            else if (d2 > 0.5f) blep_.add(0, -1.f, (1.f - t2) / (1.f - d2));
            last2[v] = t2;
          }
          up += s;
          float tn = t + dt;
          if (tn >= 1.f) {
            tn -= 1.f;
            blep_.add(1, jump, tn / dt);  // wrapped before the next sample
          }
          ph[v] = tn;
        }
        up += blep_.take();
        up *= upper_norm;

        if (mode == kModeReese) {
          // REESE only: keep the full low end; Knob A is a tone control
          lpz += tone * (up - lpz);
          up = lpz;
        }
      } else {
        blep_.take();  // (keep the ring moving: no stale steps when the saws return)
      }

      {
        // GROWL: every other cycle ducks, which adds a rough octave below
        // (in tune, unlike an LFO)
        growl_ph_ += 0.5f * (has_upper ? wt : w);
        if (growl_ph_ >= 1.f) growl_ph_ -= 1.f;
        if (growl_ > 0.f) {
          const float c = 0.5f + 0.5f * softclip(3.f * sin2pi(growl_ph_));
          up *= 1.f + growl_ * (0.35f - 1.25f * c);
        }

        // DRIVE: on the upper band only, level compensated. The highs go in
        // hotter, so more drive is rougher and not duller. Two shaper steps a
        // sample keep the worst of the aliasing out.
        pre_ += pre_k * (up - pre_);
        const float hot = up + 1.6f * drv * (up - pre_);
        if (drv > 0.f) {
          const float a = 0.5f * (hot + hot_z_) * drv_g, b = hot * drv_g;
          float sat = 0.5f * (shape(shaper_, a, drv, drv_g) + shape(shaper_, b, drv, drv_g));
          if (shaper_x_ > 0.f) sat += shaper_x_ * (shape(shaper_was_, b, drv, drv_g) - sat);
          sat *= drv_l;
          up += clampf(drv * 12.f, 0.f, 1.f) * (sat - up);
        }
        shaper_x_ = shaper_x_ > 0.f ? shaper_x_ - 200.f * kInvSR : 0.f;  // a new type fades in over 5 ms
        hot_z_ = hot;

        // CRUNCH: sample-and-hold rate reduction + bit reduction (S950-ish
        // and well beyond). The aliasing here is deliberate.
        if (crn > 0.001f) {
          hacc += crn_rate;
          if (hacc >= 1.f) {
            hacc -= (float)(int32_t)hacc;
            const float x = up * crn_q;
            const int32_t xi = (int32_t)(x + (x >= 0.f ? 0.5f : -0.5f));
            hval = (float)xi * crn_inv_q;
          }
          // fade in the crunch over the first few percent so it never jumps
          const float wet = clampf(crn * 20.f, 0.f, 1.f);
          up += wet * (hval - up);
        } else {
          hacc = 1.f;
          hval = up;
        }

        if (split) {
          // the sub owns the fundamental: 4-pole, two SVFs high-pass (Simper), Q = 0.707
          const float v3 = up - ic2;
          const float v1 = hp_a1 * ic1 + hp_a2 * v3;
          const float v2 = ic2 + hp_a2 * ic1 + hp_a3 * v3;
          ic1 = 2.f * v1 - ic1;
          ic2 = 2.f * v2 - ic2;
          up = up - hp_k * v1 - v2;
          const float w3 = up - ic4_;
          const float w1 = hp_a1 * ic3_ + hp_a2 * w3;
          const float w2 = ic4_ + hp_a2 * ic3_ + hp_a3 * w3;
          ic3_ = 2.f * w1 - ic3_;
          ic4_ = 2.f * w2 - ic4_;
          up = up - hp_k * w1 - w2;
        }

        // BITE
        {
          const float v3 = up - bic2_;
          const float v1 = ba1 * bic1_ + ba2 * v3;
          const float v2 = bic2_ + bg * v1;
          bic1_ = 2.f * v1 - bic1_;
          bic2_ = 2.f * v2 - bic2_;
          up += bite_ * (3.2f * bk * v1 - 0.25f * up);
        }

        // DC blocker (~10 Hz): drive on an asymmetric (high-passed) saw
        // stack creates a DC offset, so take it out last.
        const float y = up - dcx + 0.9987f * dcy;
        dcx = up;
        dcy = y;
        up = y;
      }

      // ---------------- MIX ----------------
      float y;
      if (mode == kModeSub) {
        // only what the grit controls add: the sub's own fundamental is taken out twice
        low1_ += low_k * (up - low1_);
        low2_ += low_k * (up - low1_ - low2_);
        const float dirt = clampf(4.f * (drv + crn + bite_ + growl_), 0.f, 1.f);
        y = 0.6f * body + 1.2f * dirt * (up - low1_ - low2_);
        sub *= 0.6f;
      } else if (mode == kModeReese) {
        y = up * 0.7f;
      } else {
        grit_ += d_grit;
        subg_ += d_subg;
        y = up * grit_ * 1.1f;
        sub *= 0.55f * subg_;
      }
      sublev_ += d_sublev;
      fade += d_fade;
      out[i * stride] = y * fade * gain;
      sub_out[i] = sub * sublev_ * fade;
    }

    // ---- store state ----
    // land exactly on the targets
    bite_ = bite_t_; growl_ = growl_t_; sublev_ = sublev_t_; subdirt_ = subdirt_t_;
    grit_ = grit_t; subg_ = subg_t; gain_z_ = gain_; level_z_ = level_;
    pre_ = flushDenorm(pre_); bic1_ = flushDenorm(bic1_); bic2_ = flushDenorm(bic2_);
    ic3_ = flushDenorm(ic3_); ic4_ = flushDenorm(ic4_);
    low1_ = flushDenorm(low1_); low2_ = flushDenorm(low2_);
    sub_ph_ = sub_ph;
    old_ph_ = old_ph;
    xfade_ = xfade > 0.f ? xfade : 0.f;
    drop_env_ = drop_env;
    hoov_env_ = hoov_env;
    hp_ic1_ = flushDenorm(ic1);
    hp_ic2_ = flushDenorm(ic2);
    dc_x1_ = flushDenorm(dcx);
    dc_y1_ = flushDenorm(dcy);
    lp_z_ = flushDenorm(lpz);
    hold_acc_ = hacc;
    hold_val_ = hval;
    copy4(ph_, ph);
    copy4(last_t2_, last2);
    copy4(ratio_z_, ratio_t);
    if (switching) {
      mode_ = want_mode_;
      voices_ = want_voices_;
      hp_ic1_ = hp_ic2_ = dc_x1_ = dc_y1_ = 0.f;
      lp_z_ = ic3_ = ic4_ = bic1_ = bic2_ = low1_ = low2_ = 0.f;
      fade_in_ = true;
    }
    blend_z_ = blend_t;
    drive_z_ = drive_t;
    crunch_z_ = crunch_t;
    tone_z_ = tone_t;
  }

 private:
  inline float subWave(float ph, float w) const {
    using namespace rmath;
    switch (shape_) {
      case kTriangle:
        return tri(ph, w);
      case kFolded:
        // light sine fold: adds odd harmonics so the sub reads on small speakers
        return sin2pi(0.25f * 1.25f * sin2pi(ph));
      default:
        return sin2pi(ph);
    }
  }

  static inline void copy4(float *dst, const float *src) {
    dst[0] = src[0];
    dst[1] = src[1];
    dst[2] = src[2];
    dst[3] = src[3];
  }

  // Symmetric detune positions, -1..1
  static inline float spread(int n, int v) {
    if (n == 2) return v == 0 ? -1.f : 1.f;
    if (n == 3) return (float)(v - 1);
    return -1.f + (float)v * (2.f / 3.f);
  }

  inline uint32_t rnd() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return rng_;
  }
  inline float rand01() { return (float)(rnd() >> 8) * (1.f / 16777216.f); }
  inline float rand11() { return rand01() * 2.f - 1.f; }

  float p_[kNumParams];
  int shape_, voices_, mode_, want_voices_, want_mode_;
  bool fade_in_;
  float w0_, lfo_;
  float sub_r_ = 1.f, top_r_ = 1.f;
  float mod_blend_, mod_detune_, mod_drive_, mod_crunch_;
  bool first_block_;
  uint32_t rng_;

  float sub_ph_;
  float old_ph_, xfade_;
  float ph_[kMaxVoices], pw_ph_[kMaxVoices];
  float pw_z_[kMaxVoices];     // the PWM twins' offset at the end of the last block (-1: off)
  float last_t2_[kMaxVoices];  // the PWM twin saws' phase at the last sample (-1: off)
  rmath::BlepRing blep_;       // the saws' band-limited step corrections
  float drift_t_[kMaxVoices], drift_a_[kMaxVoices], drift_b_[kMaxVoices];
  float ratio_z_[kMaxVoices];
  float drop_env_, hoov_env_;
  float hp_ic1_, hp_ic2_;
  float dc_x1_, dc_y1_, lp_z_;
  float hold_acc_, hold_val_;
  float blend_z_, drive_z_, crunch_z_, tone_z_;

  // 1/sqrt without libm, a couple of percent is fine
  static float approxInvSqrt(float x) {
    if (x < 1e-6f) x = 1e-6f;
    union { float f; int32_t i; } s;
    s.f = x;
    s.i = 0x5f3759df - (s.i >> 1);
    return s.f * (1.5f - 0.5f * x * s.f * s.f);
  }

  int drive_type_ = 0, level_type_ = -1, shaper_ = 0, shaper_was_ = 0;
  float shaper_x_ = 0.f;
  float bite_t_ = 0.f, growl_t_ = 0.f, sublev_t_ = 1.f, subdirt_t_ = 0.f;
  float bite_ = 0.f, growl_ = 0.f, sublev_ = 1.f, subdirt_ = 0.f, grit_ = -1.f, subg_ = 1.f;
  float level_for_ = -1.f, level_ = 1.f, gain_ = 1.f, gain_z_ = -1.f, level_z_ = 1.f;
  float growl_ph_ = 0.f, pre_ = 0.f, hot_z_ = 0.f, bic1_ = 0.f, bic2_ = 0.f, low1_ = 0.f, low2_ = 0.f, ic3_ = 0.f, ic4_ = 0.f;
};

}  // namespace
