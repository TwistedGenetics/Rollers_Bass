// sxl_synth.h - what the Korg synths supplied around the oscillator, for the
// MPC Sample ports: notes (mono / legato / poly), glide, velocity, pitch bend,
// amp envelope, filter with its own decay envelope, LFOs and mod matrix
// (sxl_mod.h), presets, output limiter.
//
// The same file is used by Rollers and Hoover. An engine plugs in by
// deriving from SxlSynth and implementing the five virtuals at the bottom.
//
// Copyright (c) 2026 TwistedGenetics. BSD-3-Clause, see LICENSE.
#pragma once

#include "mpc_plugin.h"
#include "sxl_mod.h"
#include "sxl_motion.h"
#include "sxl_shapes.h"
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
  float fAttackMs = 0.f, fSustain = 0.f, fReleaseMs = 400.f, envVel = 0.f, keyTrack = 0.f;
  bool fEvery = false;     // the filter envelope restarts on overlapping notes too
};

struct Voice {
  int key = -1;            // MIDI note it plays, -1 once released
  bool sustained = false;  // held by the pedal
  float cur = 60.f, target = 60.f, step = 0.f;  // glide, in semitones
  float vel = 1.f, velNow = 1.f;
  float fenv = 0.f;        // the filter envelope, 0..1
  bool frise = false;      // still in its attack
  uint32_t age = 0;
  mpc::dsp::ADSR amp;
  mpc::dsp::SVF f1, f2;
  // modulation
  bool fresh = false;      // its first chunk is still to come
  float random = 0.f;      // new for every note
  float volMod = 1.f;      // as it was at the end of the last chunk
  float engine1[kMaxEngineDest] = {}, round1[4] = {}, round2[4] = {};
  float engine[kMaxEngineDest] = {};  // smoothed offsets for the engine's own destinations
};

class SxlSynth : public mpc::Plugin {
 public:
  static constexpr int kMaxPoly = 4;

  explicit SxlSynth(const mpc::PluginInfo &i) : mpc::Plugin(i) {
    for (Voice &v : v_) { v.amp.setSampleRate(kRate); v.f1.setSampleRate(kRate); v.f2.setSampleRate(kRate); }
  }
  ~SxlSynth() override { if (opened_) Shapes::get().close(); }

  void reset() override {
    for (Voice &v : v_) { v.key = -1; v.sustained = false; v.amp.reset(); v.f1.reset(); v.f2.reset(); v.fenv = 0.f; }
    if (staged_) { std::copy(loaded_, loaded_ + Motion::kLanes, mo_.lane); mo_.newest = -1; staged_ = false; curveOn_ = stagedCurve_; std::copy(loadedCurve_, loadedCurve_ + Motion::kPoints, curve_); }
    mo_.recording = false;
    startButtons();
    rec_ = kRecOff;  // (Rec itself stays as it was saved: motion() starts it afresh)
    settling_ = false;
    what_ = 0;
    whatMine_ = 0;
    readMotion();
    stack_.clear();
    pedal_ = false;
    bend_ = bendNow_ = 0.f;
    preset_ = getInt(presetParam());  // a project load brings its own values
    readCommon(c_);
    cutNow_ = std::log2(c_.cutoff);
    volNow_ = c_.volume;
    engineReset();
    for (Lfo *l : {&l1_, &l2_, &draw_}) { l->pos = 0.0; l->seed = 1u; l->out = 0.f; }
    wasSong_ = false;
    wheel_ = pressure_ = 0.f;
    syncDrawing();  // the project's own steps, not the template's
  }

  void process(mpc::ProcessContext &ctx) override {
    // The Preset knob: load the preset's sound (never on a project load).
    const int p = getInt(presetParam());
    if (p != preset_) {
      if (p >= factoryPresets()) {
        loadMine(p - factoryPresets());  // (busy: again next block)
      } else {
        preset_ = p;
        loadPreset(p);
        if (movesFromPreset_) {  // they belonged to the sound that has just gone
          mo_.keep();
          mo_.clear();
          const std::vector<float> d = motionDefaults();
          for (int i : {kMPlay, kMSpeed, kMDepth}) set(moBase() + i, d[(size_t)i]);
          movesFromPreset_ = false;
        }
        syncDrawing();
        curveOn_ = false;
        snapshot();  // the preset moved the knobs, not a hand
      }
      redraw_ = true;
    }
    myPresets(ctx.numFrames);
    drawing();
    shapes(ctx.numFrames);
    motion(ctx);
    readMod(ctx.transport);
    if (sinceDraw_ < 1000000) sinceDraw_ += ctx.numFrames;
    if (redraw_ && sinceDraw_ > 4410) {  // ten times a second is plenty
      redraw_ = false;
      sinceDraw_ = 0;
      requestDisplayUpdate();
    }
    const int oldMode = c_.playMode;
    readKnobs();
    if (c_.playMode != oldMode) releaseAll();

    const bool moving = mo_.any() && mo_.play != kPlayOff;
    int ev = 0, since = 0;
    for (int pos = 0; pos < ctx.numFrames;) {
      while (ev < ctx.numMidiEvents && ctx.midi[ev].sampleOffset <= pos) midi(ctx.midi[ev++]);
      int n = std::min(kChunk, ctx.numFrames - pos);
      if (ev < ctx.numMidiEvents) n = std::min(n, ctx.midi[ev].sampleOffset - pos);
      const bool playing = ctx.transport.valid && ctx.transport.playing && ctx.transport.ppqValid;
      const double song = playing ? std::max(0.0, ctx.transport.ppqPos + pos * bpm_ / 60.0 / kRate) : -1.0;
      mo_.move(n, kRate, bpm_, song);
      if (moving && (since += n) >= 64) { since = 0; readMod(ctx.transport); readKnobs(); }  // recorded moves: every 1.5 ms
      moveLfos(n, song);
      renderChunk(ctx.outputs[0] + pos, ctx.outputs[1] + pos, n);
      pos += n;
    }
    if (mo_.recording && mo_.take(ctx.numFrames * bpm_ / 60.0 / kRate, [this](int k) { return getNormalised(k); })) {
      if (getInt(moBase() + kMPlay) == kPlayOff) set(moBase() + kMPlay, kPlayLoop);
      if (rec_ == kRecListen) { settling_ = true; still_ = 0; }  // and keep listening
      else set(moBase() + kRec, rec_ = kRecOff);
      redraw_ = true;
    }
  }

  // The recorded moves live in the project beside the parameters.
  void saveExtraState(std::vector<uint8_t> &out) override {
    Motion::save(mo_.lane, out);
    if (!curveOn_) return;
    for (float c : curve_) { const int x = (int)std::lround((c + 1.f) * 32767.f); out.push_back((uint8_t)x); out.push_back((uint8_t)(x >> 8)); }
  }
  void loadExtraState(const uint8_t *data, size_t size) override {
    stagedCurve_ = size == Motion::kBytes + 2 * Motion::kPoints;
    if (stagedCurve_) {
      size = Motion::kBytes;
      for (int i = 0; i < Motion::kPoints; ++i) loadedCurve_[i] = (float)(data[size + 2 * i] | data[size + 2 * i + 1] << 8) * (1.f / 32767.f) - 1.f;
    }
    staged_ = Motion::load(data, size, numParams(), loaded_);  // reset() takes it, on the audio thread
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

  // What the whole sound goes through before Volume. Just a sum, unless the synth says otherwise.
  // low: the parts that went round the filter. Puts the sum in out.
  virtual void bus(float *out, const float *low, int n) { for (int i = 0; i < n; ++i) out[i] += low[i]; }
  // Stereo: what to add on the left and take from the right, after bus(). false: mono.
  virtual bool sides(float *, int) { return false; }

  // ---- modulation ----
  // Where its parameters start, and the engine's own destinations: names (8
  // letters at most) in the order engineRender finds them in v_[i].engine.
  virtual int modBase() const = 0;
  virtual std::vector<std::string> engineDests() const = 0;

  // Call once, after the synth's own parameters. Units are in the value text.
  void addModParams() {
    using namespace mpc;
    const std::vector<float> d = ModSpec().values();
    const std::vector<std::string> shapes = {"SINE", "TRI", "SAW UP", "SAW DOWN", "SQUARE", "S+H", "RANDOM", "PLUCK"};
    const std::vector<std::string> runs = {"FREE", "TRIG", "ONE SHOT", "SYNC", "SYNC TRG", "SYNC ONE"};
    for (const char *n : {"L1", "L2"}) {
      const std::string id = n[1] == '1' ? "l1" : "l2", nm = n;
      addParam(choiceParam((id + "shape").c_str(), (nm + " Shape").c_str(), shapes, 0));
      addParam(floatParam((id + "rate").c_str(), (nm + " Rate").c_str(), 0, 1, 0.5f, "", 3));
      addParam(choiceParam((id + "run").c_str(), (nm + " Run").c_str(), runs, 0));
    }
    addParam(floatParam("l1phase", "L1 Phase", 0, 100, 0, "", 0));
    addParam(floatParam("l2phase", "L2 Phase", 0, 100, 0, "", 0));
    addParam(floatParam("fadein", "Fade In", 0, 4000, 0, "", 0, 0.4f));
    addParam(intParam("dstep", "Step", 1, kSteps, 1));
    addParam(floatParam("dlevel", "Level", -100, 100, 0, "", 0));
    addParam(choiceParam("pen", "Pen", {"UP", "DRAW"}, 0));
    addParam(choiceParam("template", "Template", {"CUSTOM", "FLAT", "RAMP UP", "RAMP DN", "TRIANGLE", "SINE", "STAIRS", "GATE",
                                                  "WUB", "GROWL", "ZIGZAG", "RANDOM", "USER 1", "USER 2", "USER 3", "USER 4",
                                                  "USER 5", "USER 6", "USER 7", "USER 8"}, kFlat));
    addParam(intParam("dlength", "Steps", 2, kSteps, 16));
    addParam(floatParam("dsmooth", "Smooth", 0, 100, 0, "", 0));
    addParam(floatParam("drate", "D Rate", 0, 1, d[kDRate], "", 3));
    addParam(choiceParam("drun", "D Run", runs, kSync));
    addParam(floatParam("dphase", "D Phase", 0, 100, 0, "", 0));
    std::vector<std::string> dst = {"OFF", "CUTOFF", "RESO", "PITCH", "VOLUME", "L1 RATE", "L2 RATE", "D RATE"};
    for (const std::string &e : engineDests()) dst.push_back(e);
    numDest_ = (int)dst.size();
    for (int i = 1; i <= kSlots; ++i) {
      const std::string k = std::to_string(i);
      addParam(choiceParam(("m" + k + "src").c_str(), ("Source " + k).c_str(), {"OFF", "LFO 1", "LFO 2", "DRAWN", "FILT ENV", "AMP ENV", "VELOCITY",
                                                             "KEY", "WHEEL", "PRESSURE", "RANDOM"}, 0));
      addParam(choiceParam(("m" + k + "dst").c_str(), ("Dest " + k).c_str(), dst, 0));
      addParam(floatParam(("m" + k + "amt").c_str(), ("Amount " + k).c_str(), -100, 100, 0, "", 0));
    }
    for (int i = 0; i < kSteps; ++i)
      addParam(floatParam(("s" + std::to_string(i + 1)).c_str(), ("S" + std::to_string(i + 1)).c_str(), -100, 100, d[(size_t)(kStep0 + i)], "", 0));
  }

  // The recorder's parameters: after the ones above.
  int moBase() const { return modBase() + kNumModParams; }
  void addMotionParams() {
    using namespace mpc;
    addParam(choiceParam("rec", "Rec", {"OFF", "ARM", "REC", "LISTEN"}, kRecOff));
    addParam(choiceParam("mlength", "Length", {"1 BEAT", "2 BEATS", "1 BAR", "2 BARS", "4 BARS", "8 BARS"}, 3));
    addParam(choiceParam("mplay", "Playback", {"OFF", "LOOP", "NOTE", "ONCE"}, kPlayLoop));
    addParam(choiceParam("mspeed", "Speed", {"x1/4", "x1/2", "x1", "x2", "x4"}, 2));
    addParam(floatParam("mdepth", "Depth", 0, 200, 100, "", 0));
    addParam(choiceParam("mclear", "Clear", {"LAST", "-", "ALL"}, 1));
  }
  // The rest of the filter envelope. A preset gives a decay and a velocity.
  enum { kFAttack = 0, kFDecay, kFSustain, kFRelease, kKeyTrack, kFTrig, kNumFilterParams };
  void addFilterParams(const std::vector<float> &d) {
    using namespace mpc;
    addParam(floatParam("fattack", "F Attack", 0, 2000, d[kFAttack], "", 0, 0.35f));
    addParam(logParam("envdecay", "F Decay", 10, 4000, d[kFDecay], "", 0));
    addParam(floatParam("fsustain", "F Sustain", 0, 100, d[kFSustain], "", 0));
    addParam(logParam("frelease", "F Release", 10, 4000, d[kFRelease], "", 0));
    addParam(floatParam("keytrack", "Key Track", 0, 100, d[kKeyTrack], "", 0));
    addParam(choiceParam("ftrig", "F Trig", {"AS PLAY", "EVERY"}, (int)d[kFTrig]));
  }
  bool formatFilter(int k, float v, std::string &out) const;
  void readFilter(Common &c, int base) const {
    c.fAttackMs = live(base + kFAttack);
    c.envDecayMs = live(base + kFDecay);
    c.fSustain = live(base + kFSustain) * 0.01f;
    c.fReleaseMs = live(base + kFRelease);
    c.keyTrack = live(base + kKeyTrack) * 0.01f;
    c.fEvery = getInt(base + kFTrig) == 1;
  }
  // Saved shapes: a slot, what to do with it, and undo.
  // Buttons on knobs: see rested().
  enum { kSlot = 0, kStore, kUndo, kNumShapeParams };
  virtual int shapeBase() const = 0;
  void addShapeParams() {
    using namespace mpc;
    addParam(intParam("slot", "Slot", 1, Shapes::kSlots, 1));
    addParam(choiceParam("store", "Store", {"LOAD", "-", "SAVE"}, 1));
    addParam(choiceParam("undo", "Undo", {"-", "UNDO"}, 0));
  }
  bool formatShape(int k, float v, std::string &out) const {
    if (k == kStore) return said(kBtnStore, shapeBase() + kStore, v, v < 0.5f ? "LOADED" : "SAVED", out);
    if (k == kUndo) return said(kBtnUndo, shapeBase() + kUndo, v, "DONE", out);
    if (k != kSlot) return false;
    const int s = std::min(Shapes::kSlots, std::max(1, (int)std::lround(v))), knob = Shapes::get().knob(s - 1);
    out = std::to_string(s) + " ";
    if (knob < 0 || knob >= numParams()) out += "Empty";
    else out += param(knob).name.substr(0, 6);
    return true;
  }
  // The user's presets: a slot, load or save, and a name. They are also on the
  // Preset knob, after the factory ones.
  enum { kMySlot = 0, kMyStore, kMyName, kNumMyParams };
  int myBase() const { return shapeBase() + kNumShapeParams; }
  virtual int factoryPresets() const = 0;
  static void addMyNames(std::vector<std::string> &names) { for (int i = 1; i <= Shapes::kPresets; ++i) names.push_back("U" + std::to_string(i)); }
  void addMyParams() {
    using namespace mpc;
    addParam(intParam("myslot", "My Preset", 1, Shapes::kPresets, 1));
    addParam(choiceParam("mystore", "Load/Save", {"LOAD", "-", "SAVE"}, 1));
    addParam(choiceParam("myname", "Name", {"AUTO", "Bass", "Sub", "Reese", "Roller", "Wobble", "Growl", "Rude", "Dark", "Dirty", "Heavy", "Stab",
                                            "808", "Hoover", "Lead", "Weird", "Tune 1", "Tune 2", "Tune 3", "Tune 4"}, 0));
    std::vector<std::string> ids;
    for (int i = 0; i < numParams(); ++i) ids.push_back(param(i).id);
    Shapes::get().open(ids);
    opened_ = true;
  }
  static std::string myText(int slot) {
    char n[UserPreset::kNameLen + 1];
    std::string t = "U" + std::to_string(slot + 1) + " " + (Shapes::get().presetName(slot, n) ? n : "Empty");
    return t.substr(0, 11);
  }
  bool formatMy(int k, float v, std::string &out) const {
    if (k == kMyStore) return said(kBtnMine, myBase() + kMyStore, v, v < 0.5f ? "LOADED" : "SAVED", out);
    if (k != kMySlot) return false;
    out = myText(std::min(Shapes::kPresets, std::max(1, (int)std::lround(v))) - 1);
    return true;
  }
  bool formatPreset(float v, std::string &out) const {
    const int s = (int)std::lround(v) - factoryPresets();
    if (s < 0) return false;
    out = myText(std::min(Shapes::kPresets - 1, s));
    return true;
  }
  static std::vector<float> motionDefaults() { return {kRecOff, 3, kPlayLoop, 2, 100, 1}; }
  bool formatMotion(int k, float v, std::string &out) {
    if (k == kMClear) return said(kBtnClear, moBase() + kMClear, v, "DONE", out);
    if (k == kMDepth) { out = std::to_string((int)std::lround(v)) + "%"; return true; }
    if (k == kRec && v > 2.5f && mo_.takingAny()) { out = "REC"; return true; }
    if (k == kRec && v < 0.5f && mo_.any()) {  // how many knobs it holds
      const int n = mo_.count();
      out = std::to_string(n) + (n == 1 ? " KNOB" : " KNOBS");
      return true;
    }
    return false;
  }
  // A parameter's value with any recorded move on top. The engine reads these.
  float live(int i) const {
    return mo_.any() && mo_.play != kPlayOff ? param(i).toPlain(mo_.position(i, getNormalised(i))) : get(i);
  }

  // SAW UP -> Saw Up: capitals are half as wide again, so this can be shown
  // much bigger. LFO, S+H, L1 and the like stay as they are.
  static std::string title(const std::string &t) {
    std::string o = t;
    for (size_t a = 0; a < o.size();) {
      size_t b = o.find(' ', a);
      if (b == std::string::npos) b = o.size();
      const std::string w = o.substr(a, b - a);
      if (w != "LFO" && w != "RP" && w.find_first_of("0123456789+") == std::string::npos)
        for (size_t i = a + 1; i < b; ++i) o[i] = (char)std::tolower((unsigned char)o[i]);
      a = b + 1;
    }
    return o;
  }
  // Value text for the parameters above; k is counted from modBase().
  bool formatMod(int k, float v, std::string &out) {
    char b[16];
    const int n = (int)std::lround(v);
    switch (k) {
      case kL1Rate: case kL2Rate: case kDRate:
        if (inBeats(getInt(modBase() + k + 1))) { out = kDivs[divOf(v)].name; return true; }
        std::snprintf(b, sizeof(b), hzOf(v) < 1.f ? "%.2f Hz" : (hzOf(v) < 10.f ? "%.1f Hz" : "%.0f Hz"), (double)hzOf(v));
        out = b;
        return true;
      case kL1Phase: case kL2Phase: case kDPhase: case kDSmooth: std::snprintf(b, sizeof(b), "%d%%", n); out = b; return true;
      case kFadeIn:
        if (n < 1000) std::snprintf(b, sizeof(b), "%d ms", n);
        else std::snprintf(b, sizeof(b), "%.1f s", (double)v * 0.001);
        out = b;
        return true;
      case kDStep: case kDLength: out = std::to_string(n); return true;
      default: break;
    }
    if (k == kDLevel || k >= kStep0 || (k >= kSlot0 && (k - kSlot0) % 3 == 2)) {
      std::snprintf(b, sizeof(b), n > 0 ? "+%d%%" : "%d%%", n);
      out = b;
      return true;
    }
    const mpc::Param &p = param(modBase() + k);
    if (p.kind == mpc::Param::Kind::Choice && k != kPen) { out = title(p.choices[(size_t)std::min((int)p.choices.size() - 1, std::max(0, n))]); return true; }
    return false;
  }

  Voice v_[kMaxPoly];

 private:
  // The DRAW page. Level always sets the chosen step. With the pen down,
  // turning Step draws that level into every step it passes.
  void drawing() {
    const int base = modBase();
    const int t = getInt(base + kTemplate), len = getInt(base + kDLength);
    if (t != template_ || len != length_) {  // a new template, or the same one over more or fewer steps
      const bool fresh = t != template_;
      if (t >= kUser1 && fresh && !takeCurve(t - kUser1)) return;  // the store is busy: next block
      if (fresh) ++drawSeed_;
      template_ = t;
      curveOn_ = t >= kUser1;
      length_ = len;
      if (t != kCustom) {
        float s[kSteps];
        if (curveOn_) for (int i = 0; i < kSteps; ++i) s[i] = 100.f * curve_[std::min(Motion::kPoints - 1, (int)(((float)(i % len) + 0.5f) * Motion::kPoints / (float)len))];
        else drawTemplate(t, len, drawSeed_, s);
        for (int i = 0; i < kSteps; ++i) set(base + kStep0 + i, s[i]);
        set(base + kDLevel, s[step_ - 1]);
        level_ = get(base + kDLevel);
      }
      redraw_ = true;
    }
    const int st = getInt(base + kDStep);
    const float lv = get(base + kDLevel);
    const bool levelMoved = lv != level_;
    if (st != step_) {
      if (getInt(base + kPen) == 1) {
        const int dir = st > step_ ? 1 : -1;
        for (int i = step_; i != st + dir; i += dir) set(base + kStep0 + i - 1, lv);
        hand();
      } else {
        set(base + kDLevel, get(base + kStep0 + st - 1));  // show the step it is on
      }
      step_ = st;
      level_ = get(base + kDLevel);
      redraw_ = true;
    } else if (levelMoved) {
      set(base + kStep0 + st - 1, lv);
      level_ = lv;
      hand();
      redraw_ = true;
    }
  }
  void readKnobs() {
    readCommon(c_);
    if (kill_) { c_.releaseMs = 4.f; kill_ = activeVoices() > 0; }
    readEngineParams();
    for (Voice &v : v_) v.amp.set(c_.attackMs, c_.decayMs, c_.sustain, c_.releaseMs);
  }

  // What can be recorded: every smooth control of the synth, the LFOs and the matrix.
  bool recordable(int i) const {
    const int k = i - modBase();
    return (k < kStep0 || k >= kNumModParams + kNumMotionParams) && k != kDLevel && param(i).kind == mpc::Param::Kind::Float;
  }
  void snapshot() { for (int i = 0; i < std::min((int)Motion::kMaxKnobs, numParams()); ++i) mo_.before[i] = getNormalised(i); }
  void readMotion() {
    const int b = moBase();
    if (!mo_.recording) {  // one pass, one clock
      mo_.play = getInt(b + kMPlay);
      mo_.speed = kMSpeeds[getInt(b + kMSpeed)];
    }
    mo_.depth = get(b + kMDepth) * 0.01f;
  }
  void motion(const mpc::ProcessContext &ctx) {
    const int b = moBase(), rec = getInt(b + kRec);
    const int clear = rested(kBtnClear, b + kMClear, 1, ctx.numFrames) + 1;  // 1 LAST, 3 ALL
    readMotion();
    if (clear) {
      if (mo_.recording) { mo_.recording = false; set(b + kRec, rec_ = kRecOff); }
      if (mo_.any()) mo_.keep();
      if (clear == 3) mo_.clear(); else mo_.clearLast();
      say(kBtnClear, kSayDone);
      redraw_ = true;
      return;
    }
    const mpc::Transport &t = ctx.transport;
    mo_.songBeats = t.valid && t.playing && t.ppqValid ? std::max(0.0, t.ppqPos) : -1.0;
    if (rec != rec_) {
      if (rec == kRecOff && mo_.recording) mo_.finish([this](int k) { return getNormalised(k); });  // stopped by hand
      if (rec != kRecOff && rec_ == kRecOff) snapshot();
      if (rec == kRecOn && !mo_.recording) mo_.begin(kMBeats[getInt(b + kMLength)]);
      rec_ = rec;
      settling_ = false;
      redraw_ = true;
    }
    if (rec_ == kRecOff) return;
    if (rec_ == kRecListen && settling_) {
      // The hand often runs on past the end of the pass. That isn't a new take:
      // wait until every knob has been still for a quarter of a second.
      still_ += ctx.numFrames;
      for (int i = 0; i < std::min((int)Motion::kMaxKnobs, numParams()); ++i) {
        const float now = getNormalised(i);
        if (now == mo_.before[i]) continue;
        mo_.before[i] = now;
        if (!recordable(i)) continue;
        still_ = 0;
        for (Motion::Lane &l : mo_.lane) if (l.knob == i) l.end = now;  // nor does it shift the take
      }
      if (still_ < kRate * 0.25f) return;
      settling_ = false;
    }
    if (rec_ == kRecListen && mo_.play >= kPlayNote && !mo_.recording) { snapshot(); return; }  // from the next note
    if (rec_ == kRecArm && mo_.play >= kPlayNote && !mo_.recording) {  // the note starts it
      snapshot();
      return;
    }
    for (int i = 0; i < std::min((int)Motion::kMaxKnobs, numParams()); ++i) {
      const float now = getNormalised(i);
      if (std::fabs(now - mo_.before[i]) < 1e-5f || !recordable(i)) continue;
      if (!mo_.recording || (rec_ == kRecListen && mo_.play < kPlayNote && !mo_.takingAny())) startRec();
      mo_.moved(i, mo_.before[i]);
      movesFromPreset_ = false;  // now they are the player's own
      mo_.before[i] = now;
    }
  }
  void startRec() {
    mo_.begin(kMBeats[getInt(moBase() + kMLength)]);
    if (rec_ != kRecListen) set(moBase() + kRec, rec_ = kRecOn);
    redraw_ = true;
  }

  void syncDrawing() {
    const int b = modBase();
    template_ = getInt(b + kTemplate); length_ = getInt(b + kDLength); step_ = getInt(b + kDStep); level_ = get(b + kDLevel);
  }
  void hand() { set(modBase() + kTemplate, (float)kCustom); template_ = kCustom; curveOn_ = false; }

  // A saved shape for the drawn LFO: its first lane, stretched to full height,
  // at the length it was recorded.
  bool takeCurve(int slot) {
    if (!Shapes::get().copy(slot, work_)) return false;
    const Motion::Lane &l = work_[0];
    float lo = 1.f, hi = 0.f;
    for (float v : l.at) { lo = std::min(lo, v); hi = std::max(hi, v); }
    const bool ok = l.knob >= 0 && hi - lo > 0.001f;
    for (int i = 0; i < Motion::kPoints; ++i) curve_[i] = ok ? 2.f * (l.at[i] - lo) / (hi - lo) - 1.f : 0.f;
    if (ok && inBeats(getInt(modBase() + kDRun)))
      for (int d = 0; d < kNumDivs; ++d) if (std::fabs(kDivs[d].beats - l.beats) < 0.01) set(modBase() + kDRate, ((float)d + 0.5f) / (float)kNumDivs);
    return true;
  }

  // The SHAPES page.
  // A knob used as a button. The MPC Sample's knobs have end stops and are
  // shared by every page, so the first touch can land anywhere. Nothing happens
  // on the way past: an action fires when the knob has rested on it for 0.6 s,
  // once, and is armed again by going back to "-". Returns what it rested on.
  enum { kBtnClear = 0, kBtnStore, kBtnUndo, kBtnMine, kNumButtons };
  enum { kSayNothing = 0, kSayDone, kSayEmpty };
  struct Button { int zone = 0, still = 0; float at = 0.f; bool fired = true; };
  int rested(int id, int p, int rest, int frames) {
    Button &b = btn_[id];
    const int zone = getInt(p);
    const float v = getNormalised(p);
    if (zone != b.zone) { b.zone = zone; b.fired = zone == rest; b.still = 0; b.at = v; say(id, kSayNothing); }
    if (std::fabs(v - b.at) > 0.02f) { b.at = v; b.still = 0; }
    if (b.fired) return -1;
    b.still += frames;
    if (b.still < (int)(0.6f * kRate)) return -1;
    b.fired = true;
    return zone;
  }
  void say(int id, int what) {  // kept with the position it is about
    const int w = what == kSayNothing ? 0 : what | btn_[id].zone << 4;
    if (say_[id].exchange(w) != w) redraw_ = true;
  }
  void startButtons() {  // a project never presses one by itself
    const int p[kNumButtons] = {moBase() + kMClear, shapeBase() + kStore, shapeBase() + kUndo, myBase() + kMyStore};
    for (int i = 0; i < kNumButtons; ++i) { btn_[i] = Button(); btn_[i].zone = getInt(p[i]); btn_[i].at = getNormalised(p[i]); say_[i] = kSayNothing; }
  }
  // What a button says once it has done its job, if v is where it stands.
  bool said(int id, int p, float v, const char *done, std::string &out) const {
    const int w = say_[id];
    if (w == kSayNothing || (int)std::lround(v) != w >> 4 || getInt(p) != w >> 4) return false;
    out = (w & 15) == kSayDone ? done : "EMPTY";
    return true;
  }

  void shapes(int frames) {
    const int b = shapeBase();
    const int store = rested(kBtnStore, b + kStore, 1, frames);
    if (store >= 0 && !what_) what_ = store == 0 ? 2 : 1;
    if (getInt(b + kSlot) != slotSeen_) { slotSeen_ = getInt(b + kSlot); say(kBtnStore, kSayNothing); }
    bool ok = false;
    const int what = what_;
    if (rested(kBtnUndo, b + kUndo, 0, frames) > 0) {
      say(kBtnUndo, kSayDone);
      stopPass();
      mo_.swapUndo();
      movesFromPreset_ = false;
      knobsToMoves();
    }
    if (!what) return;
    if (mo_.takingAny()) return;  // the take isn't finished: it stays on SAVE until it is
    const int slot = getInt(b + kSlot) - 1;
    if (what == 1) {
      const int first = mo_.latest();
      if (first >= 0) {
        std::copy(mo_.lane, mo_.lane + Motion::kLanes, work_);
        std::swap(work_[0], work_[first]);
        if (!Shapes::get().store(slot, work_)) return;
        ok = true;
        if (template_ == kUser1 + slot) template_ = -1;  // the drawn LFO is using it: take the new one
      }
    } else {
      if (!Shapes::get().copy(slot, work_)) return;
      if (work_[0].knob >= 0) {
        ok = true;
        stopPass();
        mo_.keep();
        for (int i = 0; i < Motion::kLanes; ++i) {
          mo_.lane[i] = work_[i];
          if (work_[i].knob >= numParams() || (work_[i].knob >= 0 && !recordable(work_[i].knob))) mo_.lane[i].knob = -1;
        }
        mo_.newest = 0;
        movesFromPreset_ = false;
        if (getInt(moBase() + kMPlay) == kPlayOff) set(moBase() + kMPlay, kPlayLoop);
        knobsToMoves();
      }
    }
    what_ = 0;
    say(kBtnStore, ok ? kSayDone : kSayEmpty);
    redraw_ = true;
  }
  // ---- the user's presets ----
  bool inPreset(int i) const {  // everything but the buttons and what they point at
    const int k = i - moBase();
    return i != presetParam() && k != kRec && k != kMClear && (i < shapeBase() || i >= myBase() + kNumMyParams);  // the engine may have more after them
  }
  void loadMine(int slot) {
    if (!Shapes::get().copy(slot, mine_)) return;
    preset_ = factoryPresets() + slot;
    set(presetParam(), (float)preset_);
    if (!mine_.used) return;  // empty: the sound stays as it is
    mo_.recording = false;
    if (rec_ == kRecOn) set(moBase() + kRec, rec_ = kRecOff);
    for (int i = 0; i < numParams(); ++i)
      if (inPreset(i)) set(i, mine_.has[i] ? mine_.value[i] : param(i).def);
    mo_.keep();
    std::copy(mine_.lane, mine_.lane + Motion::kLanes, mo_.lane);
    for (Motion::Lane &l : mo_.lane) if (l.knob >= numParams() || (l.knob >= 0 && !recordable(l.knob))) l.knob = -1;
    mo_.newest = -1;
    movesFromPreset_ = true;
    std::copy(mine_.curve, mine_.curve + Motion::kPoints, curve_);
    curveOn_ = mine_.curveOn;
    syncDrawing();
    snapshot();
  }
  void myPresets(int frames) {
    const int b = myBase();
    const int store = rested(kBtnMine, b + kMyStore, 1, frames);
    if (store >= 0 && !whatMine_) whatMine_ = store == 0 ? 2 : 1;
    if (getInt(b + kMySlot) != mySeen_) { mySeen_ = getInt(b + kMySlot); say(kBtnMine, kSayNothing); }
    if (!whatMine_ || mo_.takingAny()) return;
    const int slot = getInt(b + kMySlot) - 1;
    if (whatMine_ == 2) {
      preset_ = -1;
      loadMine(slot);
      if (preset_ < 0) { preset_ = getInt(presetParam()); return; }  // busy: next block
    } else {
      mine_ = UserPreset();
      mine_.used = true;
      nameMine(getInt(b + kMyName));
      for (int i = 0; i < numParams(); ++i) if (inPreset(i)) { mine_.has[i] = true; mine_.value[i] = get(i); }
      std::copy(mo_.lane, mo_.lane + Motion::kLanes, mine_.lane);
      std::copy(curve_, curve_ + Motion::kPoints, mine_.curve);
      mine_.curveOn = curveOn_;
      if (!Shapes::get().store(slot, mine_)) return;
      preset_ = factoryPresets() + slot;  // the Preset knob now shows it
      set(presetParam(), (float)preset_);
      movesFromPreset_ = true;
    }
    say(kBtnMine, mine_.used ? kSayDone : kSayEmpty);
    whatMine_ = 0;
    redraw_ = true;
  }
  void nameMine(int choice) {  // AUTO: after the preset it started from
    const int s = preset_ - factoryPresets();
    if (choice > 0) std::strncpy(mine_.name, param(myBase() + kMyName).choices[(size_t)choice].c_str(), UserPreset::kNameLen);
    else if (s < 0) std::strncpy(mine_.name, param(presetParam()).choices[(size_t)std::max(0, preset_)].c_str(), UserPreset::kNameLen);
    else if (!Shapes::get().presetName(s, mine_.name)) std::strncpy(mine_.name, "Mine", UserPreset::kNameLen);
    for (int i = UserPreset::kNameLen - 1; i > 0 && (mine_.name[i] == ' ' || !mine_.name[i]); --i) mine_.name[i] = 0;
  }

  void stopPass() {
    if (mo_.recording) mo_.finish([this](int k) { return getNormalised(k); });
    if (rec_ == kRecOn) set(moBase() + kRec, rec_ = kRecOff);
  }
  void knobsToMoves() {  // each knob back where its recording left it, so it plays exactly as it did
    for (const Motion::Lane &l : mo_.lane) if (l.knob >= 0) set(l.knob, param(l.knob).toPlain(l.end));
    snapshot();
    redraw_ = true;
  }

  void readMod(const mpc::Transport &t) {
    if (t.valid && t.tempoValid && t.bpm > 10.0 && t.bpm < 1000.0) bpm_ = t.bpm;
    const int b = modBase();
    auto read = [&](Lfo &l, int shape, int rate, int run, int phase) {
      if (shape >= 0) l.shape = getInt(b + shape);
      l.rate = live(b + rate);
      l.run = getInt(b + run);
      l.phase = live(b + phase) * 0.01f;
    };
    read(l1_, kL1Shape, kL1Rate, kL1Run, kL1Phase);
    read(l2_, kL2Shape, kL2Rate, kL2Run, kL2Phase);
    read(draw_, -1, kDRate, kDRun, kDPhase);
    l1_.id = 1u; l2_.id = 2u;
    for (int i = 0; i < kSteps; ++i) steps_[i] = live(b + kStep0 + i) * 0.01f;
    draw_.steps = steps_;
    draw_.curve = curveOn_ ? curve_ : nullptr;
    draw_.length = getInt(b + kDLength);
    draw_.smooth = live(b + kDSmooth) * 0.01f;
    fadeMs_ = live(b + kFadeIn);
    any_ = false;
    for (int i = 0; i < kSlots; ++i) {
      Slot &s = slot_[i];
      s.src = getInt(b + kSlot0 + i * 3);
      s.dst = getInt(b + kSlot0 + i * 3 + 1);
      s.amt = live(b + kSlot0 + i * 3 + 2) * 0.01f;
      if (s.src == kSrcOff || s.dst == kDstOff || s.dst >= numDest_) s.amt = 0.f;
      any_ = any_ || s.amt != 0.f;
    }
    // the Rate text changes between beats and Hz with Run
    const int beats = inBeats(l1_.run) | inBeats(l2_.run) << 1 | inBeats(draw_.run) << 2;
    if (beats != beats_) { beats_ = beats; redraw_ = true; }
  }

  void moveLfos(int n, double songBeats) {
    // Our own beat clock, drawn to the song's: a song position that moves in steps doesn't shake the LFOs.
    beat_ += n * bpm_ / 60.0 / kRate;
    const double off = songBeats - beat_;
    if (songBeats < 0.0) wasSong_ = false;
    else { beat_ = !wasSong_ || std::fabs(off) > 0.1 ? songBeats : beat_ + off * 0.01; wasSong_ = true; songBeats = beat_; }
    float r1 = 1.f, r2 = 1.f, rd = 1.f;
    if (any_)
      for (const Slot &s : slot_) {
        if (s.dst < kDstL1Rate || s.dst > kDstDrawRate || s.amt == 0.f) continue;
        const float f = std::exp2(3.f * s.amt * source(s.src, v_[0]));  // up to 3 octaves
        (s.dst == kDstL1Rate ? r1 : (s.dst == kDstL2Rate ? r2 : rd)) *= f;
      }
    l1_.advance(n, kRate, bpm_, songBeats, r1, true);
    l2_.advance(n, kRate, bpm_, songBeats, r2, true);
    draw_.advance(n, kRate, bpm_, songBeats, rd, true);
    fade_ = fadeMs_ < 1.f ? 1.f : std::min(1.f, fade_ + (float)n / (fadeMs_ * 0.001f * kRate));
  }

  float source(int s, const Voice &v) const {
    switch (s) {
      case kSrcLfo1: return l1_.out * fade_;
      case kSrcLfo2: return l2_.out * fade_;
      case kSrcDraw: return draw_.out * fade_;
      case kSrcFiltEnv: return v.fenv;
      case kSrcAmpEnv: return v.amp.level();
      case kSrcVelocity: return v.velNow;
      case kSrcKey: return clampf((v.cur - 48.f) * (1.f / 24.f), -1.5f, 2.f);  // 0 at C2
      case kSrcWheel: return wheel_;
      case kSrcPressure: return pressure_;
      case kSrcRandom: return v.random;
      default: return 0.f;
    }
  }

  struct ModOut { float cutoff = 0.f, reso = 0.f, pitch = 0.f, volume = 1.f; };
  ModOut modulate(Voice &v, int n, bool fresh) {
    ModOut o;
    float eng[kMaxEngineDest] = {};
    if (any_)
      for (const Slot &s : slot_) {
        if (s.amt == 0.f) continue;
        const float x = source(s.src, v), m = s.amt * x;
        switch (s.dst) {
          case kDstCutoff: o.cutoff += 5.f * m; break;                             // octaves
          case kDstReso: o.reso += m; break;
          case kDstPitch: o.pitch += 24.f * s.amt * std::fabs(s.amt) * x; break;   // fine near 0, 2 octaves at most
          case kDstVolume: {  // turns down only: tremolo, gates
            const float u = oneSided(s.src) ? x : 0.5f + 0.5f * x, a = std::fabs(s.amt);
            o.volume *= clampf(1.f - a * (s.amt > 0.f ? 1.f - u : u), 0.f, 1.f);
            break;
          }
          default: if (s.dst >= kDstEngine) eng[std::min(kMaxEngineDest - 1, s.dst - kDstEngine)] += m; break;
        }
      }
    const float k = fresh ? 1.f : 1.f - std::exp(-(float)n / (0.002f * kRate));
    for (int i = 0; i < kMaxEngineDest; ++i) { v.engine1[i] += (eng[i] - v.engine1[i]) * k; v.engine[i] += (v.engine1[i] - v.engine[i]) * k; }
    // Each note rounds it for itself, twice over, just under 2 ms: sharp LFO edges and restarts don't click, and a new note starts right on the shape.
    const float e = fresh ? 1.f : 1.f - std::exp(-(float)n / (0.0018f * kRate));
    float *to[4] = {&o.cutoff, &o.reso, &o.pitch, &o.volume};
    for (int i = 0; i < 4; ++i) { v.round1[i] += (*to[i] - v.round1[i]) * e; v.round2[i] += (v.round1[i] - v.round2[i]) * e; *to[i] = v.round2[i]; }
    return o;
  }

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
    if (!trigger) {
      if (c_.fEvery && vel > 0) startFilterEnv(v, false);
      return;
    }
    v.vel = vel * (1.f / 127.f);
    if (fresh) { v.velNow = v.vel; v.f1.reset(); v.f2.reset(); }
    startFilterEnv(v, fresh);
    v.amp.noteOn();
    v.random = noise(++noteCount_, 99u);
    v.fresh = fresh;
    for (Lfo *l : {&l1_, &l2_, &draw_}) if (perNote(l->run)) l->restart();
    fade_ = 0.f;
    const bool idle = !mo_.recording || (rec_ == kRecListen && !mo_.takingAny());
    if (idle) mo_.noteBeats = 0.0;  // a pass isn't cut short by the next note
    if ((rec_ == kRecArm || (rec_ == kRecListen && !settling_)) && mo_.play >= kPlayNote && idle) startRec();
    engineTrigger(i, fresh);
  }

  void startFilterEnv(Voice &v, bool fresh) {
    if (c_.fAttackMs < 0.5f) { v.fenv = 1.f; v.frise = false; return; }
    if (fresh) v.fenv = 0.f;  // else it climbs from where it is
    v.frise = true;
  }
  void moveFilterEnv(Voice &v, int n, float decay, float releasing) {
    if (v.key < 0 && !v.sustained) {
      v.frise = false;
      v.fenv *= releasing;
    } else if (v.frise) {
      v.fenv += (float)n / (c_.fAttackMs * 0.001f * kRate);
      if (v.fenv >= 1.f) { v.fenv = 1.f; v.frise = false; }
    } else {
      v.fenv = c_.fSustain + (v.fenv - c_.fSustain) * decay;
    }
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
    } else if (e.isAftertouch() || e.status() == 0xA0) {  // whole channel, or one pad
      pressure_ = (float)e.data[e.isAftertouch() ? 1 : 2] * (1.f / 127.f);
    } else if (e.isController() && e.controller() == 1) {
      wheel_ = (float)e.controllerValue() * (1.f / 127.f);
    } else if (e.isController() && e.controller() == 64) {
      pedal_ = e.controllerValue() >= 64;
      if (!pedal_) for (Voice &v : v_) if (v.sustained) release(v);
    }
  }

  static float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }

  void renderChunk(float *out, float *right, int n) {
    float low[kChunk] = {};
    for (int i = 0; i < n; ++i) out[i] = 0.f;
    const float k = 1.f - std::exp(-(float)n / (0.006f * kRate));  // 6 ms smoothing
    bendNow_ += (bend_ - bendNow_) * k;
    cutNow_ += (std::log2(c_.cutoff) - cutNow_) * k;
    const float vol0 = volNow_;
    volNow_ += (c_.volume - volNow_) * k;
    const float fk = std::exp(-(float)n / (c_.envDecayMs * 0.001f * kRate));
    const float fr = std::exp(-(float)n / (c_.fReleaseMs * 0.001f * kRate));

    for (int i = 0; i < kMaxPoly; ++i) {
      Voice &v = v_[i];
      if (!v.amp.isActive()) continue;

      if (v.step != 0.f) {  // glide
        v.cur += v.step * n;
        if ((v.step > 0.f) == (v.cur >= v.target)) { v.cur = v.target; v.step = 0.f; }
      }
      const bool fresh = v.fresh;
      v.fresh = false;
      const ModOut mod = modulate(v, n, fresh);
      if (fresh) v.volMod = mod.volume;
      const float dVolMod = (mod.volume - v.volMod) / (float)n;
      float buf[kChunk], clean[kChunk];
      engineRender(i, v.cur + c_.transpose + bendNow_ * c_.bendRange + mod.pitch, buf, clean, n);

      // velocity: level, and how far the filter opens
      v.velNow += (v.vel - v.velNow) * k;
      const float soft = 1.f - v.velNow;
      const float level = (1.f - c_.velocity * soft) * (1.f - 0.5f * c_.velocity * soft);
      const float oct = c_.envAmt * 6.f * v.fenv * (1.f - c_.envVel * soft) + c_.keyTrack * (v.cur - 48.f) * (1.f / 12.f);
      moveFilterEnv(v, n, fk, fr);
      const float hz = clampf(std::exp2(cutNow_ + oct + mod.cutoff), 20.f, 20000.f);
      const float res = clampf(c_.reso + mod.reso, 0.f, 1.f) * 0.93f;
      const bool four = c_.filterType == kLP24;
      v.f1.set(hz, four ? res * 0.35f : res);
      if (four) v.f2.set(hz, res);
      float vm = v.volMod;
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
        vm += dVolMod;
        const float g = v.amp.process() * level * vm;
        out[s] += y * g;
        low[s] += clean[s] * g;
      }
      v.volMod = mod.volume;
    }
    bus(out, low, n);
    float side[kChunk];
    const bool wide = sides(side, n);
    const float dv = (volNow_ - vol0) / (float)n;
    for (int i = 0; i < n; ++i) out[i] *= vol0 + dv * (float)(i + 1);
    for (int i = 0; i < n; ++i) out[i] = tidy(out[i]);
    if (!wide) { std::memcpy(right, out, sizeof(float) * (size_t)n); return; }
    for (int i = 0; i < n; ++i) {  // the sides get the room the middle leaves, so mono stays the same however loud it is
      const float room = std::max(1e-4f, 0.97f - std::fabs(out[i])), s = room * std::tanh(side[i] * (vol0 + dv * (float)(i + 1)) / room);
      right[i] = out[i] - s;
      out[i] += s;
    }
  }
  static float tidy(float x) { return std::fabs(x) < 1e-15f ? 0.f : limit(x); }  // no denormals

  Common c_;
  NoteStack stack_;
  bool pedal_ = false, kill_ = false;
  float bend_ = 0.f, bendNow_ = 0.f, cutNow_ = 14.f, volNow_ = 0.5f;
  uint32_t clock_ = 0;
  int preset_ = 0;

  struct Slot { int src = 0, dst = 0; float amt = 0.f; };
  Slot slot_[kSlots];
  Lfo l1_, l2_, draw_;
  float steps_[kSteps] = {};
  float wheel_ = 0.f, pressure_ = 0.f, fade_ = 1.f, fadeMs_ = 0.f, level_ = 0.f;
  double beat_ = 0.0;
  bool any_ = false, wasSong_ = false, redraw_ = false;
  int numDest_ = 0, template_ = 0, length_ = 16, step_ = 1, beats_ = -1, sinceDraw_ = 0;
  Motion mo_;
  Motion::Lane loaded_[Motion::kLanes];
  Motion::Lane work_[Motion::kLanes];
  float curve_[Motion::kPoints] = {}, loadedCurve_[Motion::kPoints] = {};
  bool staged_ = false, stagedCurve_ = false, curveOn_ = false, settling_ = false;
  int still_ = 0, slotSeen_ = 1, mySeen_ = 1;
  Button btn_[kNumButtons];
  std::atomic<int> say_[kNumButtons] = {};
  std::atomic<int> what_{0}, whatMine_{0};  // 1 save, 2 load
  UserPreset mine_;
  bool movesFromPreset_ = false, opened_ = false;
  int rec_ = kRecOff;
  uint32_t noteCount_ = 0, drawSeed_ = 1;
  double bpm_ = 120.0;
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
inline bool SxlSynth::formatFilter(int k, float v, std::string &out) const {
  switch (k) {
    case kFAttack: case kFDecay: case kFRelease: out = msText(v); return true;
    case kFSustain: case kKeyTrack: out = pct(v); return true;
    default: out = v < 0.5f ? "As Play" : "Every"; return true;
  }
}
inline float volumeGain(float pc) { const float x = pc * 0.01f; return x * x * 1.6f; }

}  // namespace sxl
