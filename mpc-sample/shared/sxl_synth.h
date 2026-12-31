// sxl_synth.h - what the Korg synths supplied around the oscillator, for the
// MPC Sample ports: notes (mono / legato / poly), glide, velocity, pitch bend,
// amp envelope, filter with its own decay envelope, presets, output limiter.
//
// The same file is used by Rollers and Hoover. An engine plugs in by
// deriving from SxlSynth and implementing the five virtuals at the bottom.
//
// Copyright (c) 2026 TwistedGenetics. BSD-3-Clause, see LICENSE.
#pragma once

#include "mpc_plugin.h"
#include "dsp/adsr.h"
#include "dsp/svf.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace sxl {

constexpr float kRate = 44100.f;  // the MPC's fixed rate
constexpr int kChunk = 16;        // control rate: filter and pitch update every 16 samples

// Transparent below 0.8, soft knee above, never over 0.97.
inline float limit(float x) {
  if (!(x > -1e6f && x < 1e6f)) return 0.f;
  const float a = std::fabs(x);
  if (a <= 0.8f) return x;
  const float s = 0.8f + 0.17f * std::tanh((a - 0.8f) * (1.f / 0.17f));
  return x < 0.f ? -s : s;
}

// Held notes, last one first.
struct NoteStack {
  int note[64], n = 0;
  void clear() { n = 0; }
  void remove(int k) {
    int j = 0;
    for (int i = 0; i < n; ++i) if (note[i] != k) note[j++] = note[i];
    n = j;
  }
  void push(int k) {
    remove(k);
    if (n == 64) { std::memmove(note, note + 1, 63 * sizeof(int)); n = 63; }
    note[n++] = k;
  }
  int top() const { return n ? note[n - 1] : -1; }
};

enum PlayMode { kMono = 0, kLegato, kPoly };
enum FilterType { kLP24 = 0, kLP12, kBP, kHP };

// Values the base needs each block, in plain units. The plugin fills it in.
struct Common {
  float cutoff = 18000.f, reso = 0.f, envAmt = 0.f, envDecayMs = 200.f;
  int filterType = kLP24;
  float attackMs = 2.f, decayMs = 300.f, sustain = 1.f, releaseMs = 60.f;
  float velocity = 0.5f, volume = 0.7f;
  float glideMs = 0.f, bendRange = 2.f, transpose = 0.f;
  int playMode = kMono;
};

struct Voice {
  int key = -1;            // MIDI note it plays, -1 once released
  bool sustained = false;  // held by the pedal
  float cur = 60.f, target = 60.f, step = 0.f;  // glide, in semitones
  float vel = 1.f, velNow = 1.f;
  float fenv = 0.f;
  uint32_t age = 0;
  mpc::dsp::ADSR amp;
  mpc::dsp::SVF f1, f2;
};

class SxlSynth : public mpc::Plugin {
 public:
  static constexpr int kMaxPoly = 4;

  explicit SxlSynth(const mpc::PluginInfo &i) : mpc::Plugin(i) {
    for (Voice &v : v_) { v.amp.setSampleRate(kRate); v.f1.setSampleRate(kRate); v.f2.setSampleRate(kRate); }
  }

  void reset() override {
    for (Voice &v : v_) { v.key = -1; v.sustained = false; v.amp.reset(); v.f1.reset(); v.f2.reset(); v.fenv = 0.f; }
    stack_.clear();
    pedal_ = false;
    bend_ = bendNow_ = 0.f;
    preset_ = getInt(presetParam());  // a project load brings its own values
    readCommon(c_);
    cutNow_ = std::log2(c_.cutoff);
    volNow_ = c_.volume;
    engineReset();
  }

  void process(mpc::ProcessContext &ctx) override {
    // The Preset knob: load the preset's sound (never on a project load).
    const int p = getInt(presetParam());
    if (p != preset_) {
      preset_ = p;
      loadPreset(p);
      requestDisplayUpdate();
    }
    const Common old = c_;
    readCommon(c_);
    if (c_.playMode != old.playMode) releaseAll();
    if (kill_) { c_.releaseMs = 4.f; kill_ = activeVoices() > 0; }
    readEngineParams();
    for (Voice &v : v_) v.amp.set(c_.attackMs, c_.decayMs, c_.sustain, c_.releaseMs);

    int ev = 0;
    for (int pos = 0; pos < ctx.numFrames;) {
      while (ev < ctx.numMidiEvents && ctx.midi[ev].sampleOffset <= pos) midi(ctx.midi[ev++]);
      int n = std::min(kChunk, ctx.numFrames - pos);
      if (ev < ctx.numMidiEvents) n = std::min(n, ctx.midi[ev].sampleOffset - pos);
      renderChunk(ctx.outputs[0] + pos, n);
      std::memcpy(ctx.outputs[1] + pos, ctx.outputs[0] + pos, sizeof(float) * (size_t)n);  // mono
      pos += n;
    }
  }

  int activeVoices() const {
    int n = 0;
    for (const Voice &v : v_) n += v.amp.isActive();
    return n;
  }

 protected:
  // ---- the engine ----
  virtual int presetParam() const = 0;
  virtual void loadPreset(int p) = 0;
  virtual void readCommon(Common &c) = 0;
  virtual void readEngineParams() = 0;
  virtual void engineReset() = 0;
  // Note-on for voice v. fresh: the voice was silent.
  virtual void engineTrigger(int v, bool fresh) = 0;
  // Render n (<= kChunk) samples at a MIDI pitch. clean[] skips the filter.
  virtual void engineRender(int v, float note, float *out, float *clean, int n) = 0;

  Voice v_[kMaxPoly];

 private:
  void start(int i, int key, int vel, bool trigger) {
    Voice &v = v_[i];
    const bool fresh = !v.amp.isActive();
    v.key = key;
    v.sustained = false;
    v.target = (float)key;
    const float frames = c_.glideMs * 0.001f * kRate;
    if (fresh || c_.playMode == kPoly || frames < 1.f) {
      v.cur = v.target;
      v.step = 0.f;
    } else {
      v.step = (v.target - v.cur) / frames;
    }
    v.age = ++clock_;
    if (!trigger) return;
    v.vel = vel * (1.f / 127.f);
    if (fresh) { v.velNow = v.vel; v.f1.reset(); v.f2.reset(); }
    v.fenv = 1.f;
    v.amp.noteOn();
    engineTrigger(i, fresh);
  }

  void release(Voice &v) { v.key = -1; v.sustained = false; v.amp.noteOff(); }
  void releaseAll() {
    for (Voice &v : v_) release(v);
    stack_.clear();
  }

  void noteOn(int key, int vel) {
    if (kill_) { kill_ = false; for (Voice &v : v_) v.amp.setRelease(c_.releaseMs); }
    if (c_.playMode == kPoly) {
      int pick = -1;
      for (int i = 0; i < kMaxPoly; ++i) if (v_[i].key == key) pick = i;                 // the same note again
      for (int i = 0; i < kMaxPoly && pick < 0; ++i) if (!v_[i].amp.isActive()) pick = i;  // a silent voice
      if (pick < 0) {                                                                     // else the oldest, released first
        for (int i = 0; i < kMaxPoly; ++i)
          if (pick < 0 || (v_[i].key < 0) > (v_[pick].key < 0) ||
              ((v_[i].key < 0) == (v_[pick].key < 0) && v_[i].age < v_[pick].age)) pick = i;
      }
      start(pick, key, vel, true);
      return;
    }
    const bool held = v_[0].key >= 0;
    stack_.push(key);
    start(0, key, vel, c_.playMode == kMono || !held);
  }

  void noteOff(int key) {
    if (c_.playMode == kPoly) {
      for (Voice &v : v_)
        if (v.key == key) { if (pedal_) v.sustained = true; else release(v); }
      return;
    }
    stack_.remove(key);
    Voice &v = v_[0];
    if (v.key != key) return;
    if (stack_.n) start(0, stack_.top(), 0, false);  // back to the note still held, no retrigger
    else if (pedal_) v.sustained = true;
    else release(v);
  }

  void midi(const mpc::MidiEvent &e) {
    if (e.isNoteOn()) noteOn(e.note(), e.velocity());
    else if (e.isNoteOff()) noteOff(e.note());
    else if (e.isPitchBend()) bend_ = clampf(e.pitchBend() * (1.f / 8191.f), -1.f, 1.f);
    else if (e.isAllNotesOff()) {
      releaseAll();
      if (e.controller() == 120) kill_ = true;  // all sound off: a 4 ms release
      for (Voice &v : v_) if (kill_) v.amp.setRelease(4.f);
    } else if (e.isController() && e.controller() == 64) {
      pedal_ = e.controllerValue() >= 64;
      if (!pedal_) for (Voice &v : v_) if (v.sustained) release(v);
    }
  }

  static float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }

  void renderChunk(float *out, int n) {
    for (int i = 0; i < n; ++i) out[i] = 0.f;
    const float k = 1.f - std::exp(-(float)n / (0.006f * kRate));  // 6 ms smoothing
    bendNow_ += (bend_ - bendNow_) * k;
    cutNow_ += (std::log2(c_.cutoff) - cutNow_) * k;
    const float vol0 = volNow_;
    volNow_ += (c_.volume - volNow_) * k;
    const float fk = std::exp(-(float)n / (c_.envDecayMs * 0.001f * kRate));

    for (int i = 0; i < kMaxPoly; ++i) {
      Voice &v = v_[i];
      if (!v.amp.isActive()) continue;

      if (v.step != 0.f) {  // glide
        v.cur += v.step * n;
        if ((v.step > 0.f) == (v.cur >= v.target)) { v.cur = v.target; v.step = 0.f; }
      }
      float buf[kChunk], clean[kChunk];
      engineRender(i, v.cur + c_.transpose + bendNow_ * c_.bendRange, buf, clean, n);

      // velocity: level, and how far the filter opens
      v.velNow += (v.vel - v.velNow) * k;
      const float soft = 1.f - v.velNow;
      const float level = (1.f - c_.velocity * soft) * (1.f - 0.5f * c_.velocity * soft);
      const float oct = c_.envAmt * 6.f * v.fenv * (1.f - 0.7f * c_.velocity * soft);
      v.fenv *= fk;
      const float hz = clampf(std::exp2(cutNow_ + oct), 20.f, 20000.f);
      const float res = c_.reso * 0.93f;
      const bool four = c_.filterType == kLP24;
      v.f1.set(hz, four ? res * 0.35f : res);
      if (four) v.f2.set(hz, res);
      const float dv = (volNow_ - vol0) / (float)n;
      float vol = vol0;
      for (int s = 0; s < n; ++s) {
        float lp, bp, hp;
        v.f1.processAll(buf[s], lp, bp, hp);
        float y;
        switch (c_.filterType) {
          case kLP12: y = lp; break;
          case kBP: y = bp * 1.4f; break;
          case kHP: y = hp; break;
          default: y = v.f2.process(lp, mpc::dsp::SVF::Mode::Lowpass); break;
        }
        vol += dv;
        out[s] += (y + clean[s]) * v.amp.process() * level * vol;
      }
    }
    for (int i = 0; i < n; ++i) out[i] = limit(out[i]);
  }

  Common c_;
  NoteStack stack_;
  bool pedal_ = false, kill_ = false;
  float bend_ = 0.f, bendNow_ = 0.f, cutNow_ = 14.f, volNow_ = 0.5f;
  uint32_t clock_ = 0;
  int preset_ = 0;
};

// Shared parameter helpers
inline std::string pct(float v) { return std::to_string((int)std::lround(v)) + "%"; }
inline std::string hzText(float v) {
  char b[16];
  if (v < 1000.f) std::snprintf(b, sizeof(b), "%d Hz", (int)std::lround(v));
  else std::snprintf(b, sizeof(b), "%.1f k", v * 0.001f);
  return b;
}
inline std::string msText(float v) {
  char b[16];
  if (v < 1000.f) std::snprintf(b, sizeof(b), "%d ms", (int)std::lround(v));
  else std::snprintf(b, sizeof(b), "%.1f s", v * 0.001f);
  return b;
}
inline std::string signedText(float v, const char *unit = "") {
  char b[24];
  const int n = (int)std::lround(v);
  std::snprintf(b, sizeof(b), n > 0 ? "+%d%s" : "%d%s", n, unit);
  return b;
}
inline float volumeGain(float pc) { const float x = pc * 0.01f; return x * x * 1.6f; }

}  // namespace sxl
