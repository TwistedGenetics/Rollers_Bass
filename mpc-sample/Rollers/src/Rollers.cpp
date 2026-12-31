// Rollers for the Akai MPC Sample (MPC SXL) - the NTS-1 mkII engine as a mono
// bass synth. The oscillator is mpc-sample/engine/rollers.h; everything around
// it (envelopes, filter, glide...) is mpc-sample/shared/sxl_synth.h.
//
// Copyright (c) 2026 TwistedGenetics. BSD-3-Clause, see LICENSE.
//
// Parameters are in screen order, three to a page (K1 K2 K3). Ids, order and
// the uid are permanent once projects use them: append new ones at the end.

#define ROLLERS_SAMPLE_RATE 44100.f

#include "../../shared/sxl_synth.h"
#include "../../engine/rollers.h"

using namespace mpc;

enum Params {
  kBlend, kDetune, kCutoff,       // MAIN
  kMode, kDrive, kCrunch,         // DIRT
  kReso, kEnvAmt, kEnvDecay,      // FILTER
  kDrop, kDropTime, kSubShape,    // DROP
  kVoices, kDrift, kFiltType,     // REESE
  kAttack, kDecay, kSustain,      // AMP
  kRelease, kVelocity, kVolume,   // AMP 2
  kGlide, kPlay, kBend,           // PLAY
  kPreset, kOctave, kFine,        // PRESET
  kNumParams                      // then sxl_mod.h's: LFOs, drawn LFO, matrix, steps, then sxl_motion.h's
};
constexpr int kNumSound = kPlay + 1;  // what a preset sets

struct Preset { const char *name; float v[kNumSound]; };
enum { SUB, REESE, SUBRS, HOOV };
enum { SINE, TRI, FOLD };
enum { LP24, LP12, BP, HP };
enum { MONO, LEG };

static const Preset kPresets[] = {
#include "presets.inc"
};
constexpr int kNumPresets = (int)(sizeof(kPresets) / sizeof(kPresets[0]));
static_assert(kNumPresets == 24, "24 presets");

// The last eight presets move: what each one's LFOs do. The first 16 have none.
enum { CUT = sxl::kDstCutoff, RES = sxl::kDstReso, VOL = sxl::kDstVolume, R1 = sxl::kDstL1Rate, BLD = sxl::kDstEngine, DET, DRV, CRN };
static sxl::ModSpec modOf(int preset) {
  using namespace sxl;
  ModSpec m;
  switch (preset) {
    case 16:  // Wobble 1/8
      m.lfo1 = {kSine, rateFor("1/8"), kSyncTrig}; m.phase1 = 75;
      m.slot[0] = {kSrcLfo1, CUT, 42}; m.slot[1] = {kSrcLfo1, DRV, 20};
      break;
    case 17:  // Slow Sweep
      m.lfo1 = {kTri, rateFor("4 BARS"), kSync}; m.lfo2 = {kSine, rateAt(0.11f), kFree};
      m.slot[0] = {kSrcLfo1, CUT, 38}; m.slot[1] = {kSrcLfo2, DET, 25};
      break;
    case 18:  // Drawn Growl
      m.shape = kGrowl; m.drawRate = rateFor("1 BAR"); m.smooth = 45;
      m.slot[0] = {kSrcDraw, CUT, 40}; m.slot[1] = {kSrcDraw, DRV, 30}; m.slot[2] = {kSrcVelocity, RES, 15};
      break;
    case 19:  // Stepper
      m.shape = kRandomT; m.drawRate = rateFor("1 BAR");
      m.slot[0] = {kSrcDraw, CUT, 45}; m.slot[1] = {kSrcKey, CUT, 15};
      break;
    case 20:  // Gated Rs
      m.shape = kGate; m.length = 8; m.drawRate = rateFor("1/2"); m.smooth = 12; m.lfo1 = {kSine, rateFor("2 BARS"), kSync};
      m.slot[0] = {kSrcDraw, VOL, 85}; m.slot[1] = {kSrcLfo1, CUT, 25};
      break;
    case 21:  // Talker
      m.shape = kWub; m.drawRate = rateFor("1/2"); m.drawRun = kSyncTrig; m.smooth = 60;
      m.slot[0] = {kSrcDraw, CUT, 30}; m.slot[1] = {kSrcDraw, CRN, 40};
      break;
    case 22:  // Speeding Up
      m.lfo1 = {kSine, rateAt(3.f), kTrig}; m.phase1 = 75; m.lfo2 = {kSawUp, rateFor("1/2"), kSyncOne};
      m.slot[0] = {kSrcLfo1, CUT, 38}; m.slot[1] = {kSrcLfo2, R1, 50};
      break;
    case 23:  // Random 16
      m.lfo1 = {kSampleHold, rateFor("1/16"), kSync}; m.lfo2 = {kWander, rateAt(0.4f), kFree};
      m.slot[0] = {kSrcLfo1, CUT, 35}; m.slot[1] = {kSrcLfo2, DET, 30};
      break;
    default: break;
  }
  return m;
}


class RollersSynth : public sxl::SxlSynth {
 public:
  static PluginInfo makeInfo() {
    PluginInfo i;
    i.name = "Rollers";
    i.vendor = "Twisted Genetics";
    i.uniqueId = MPC_FOURCC('T', 'G', 'r', 'l');
    i.version = 300;
    i.isInstrument = true;
    i.numInputs = 0;
    i.numOutputs = 2;
    return i;
  }

  RollersSynth() : SxlSynth(makeInfo()) {
    const float *d = kPresets[0].v;
    // Units are part of the value text (formatValue), so the unit label stays empty.
    // Blend is parameter 0, which the host nudges on every load: it is only
    // read inside process(), so that is silent.
    addParam(floatParam("blend", "Blend", 0, 100, d[kBlend], "", 0));
    addParam(floatParam("detune", "Detune", 0, 100, d[kDetune], "", 0));
    addParam(logParam("cutoff", "Cutoff", 40, 18000, d[kCutoff], "", 0));
    addParam(choiceParam("mode", "Mode", {"SUB", "REESE", "SUB+RS", "HOOVER"}, (int)d[kMode]));
    addParam(floatParam("drive", "Drive", 0, 100, d[kDrive], "", 0));
    addParam(floatParam("crunch", "Crunch", 0, 100, d[kCrunch], "", 0));
    addParam(floatParam("reso", "Reso", 0, 100, d[kReso], "", 0));
    addParam(floatParam("envamt", "Env Amt", -100, 100, d[kEnvAmt], "", 0));
    addParam(logParam("envdecay", "Env Decay", 10, 4000, d[kEnvDecay], "", 0));
    addParam(floatParam("drop", "Drop", 0, 100, d[kDrop], "", 0));
    addParam(floatParam("droptime", "Drop Time", 0, 100, d[kDropTime], "", 0));
    addParam(choiceParam("subshape", "Sub", {"SINE", "TRI", "FOLD"}, (int)d[kSubShape]));
    addParam(intParam("voices", "Voices", 2, 4, (int)d[kVoices]));
    addParam(floatParam("drift", "Drift", 0, 100, d[kDrift], "", 0));
    addParam(choiceParam("filttype", "Filter", {"LP 24", "LP 12", "BAND", "HIGH"}, (int)d[kFiltType]));
    addParam(logParam("attack", "Attack", 1, 4000, d[kAttack], "", 0));
    addParam(logParam("decay", "Decay", 5, 8000, d[kDecay], "", 0));
    addParam(floatParam("sustain", "Sustain", 0, 100, d[kSustain], "", 0));
    addParam(logParam("release", "Release", 4, 8000, d[kRelease], "", 0));
    addParam(floatParam("velocity", "Velocity", 0, 100, d[kVelocity], "", 0));
    addParam(floatParam("volume", "Volume", 0, 100, d[kVolume], "", 0));
    addParam(floatParam("glide", "Glide", 0, 1000, d[kGlide], "", 0, 0.5f));
    addParam(choiceParam("play", "Play", {"MONO", "LEGATO"}, (int)d[kPlay]));
    addParam(intParam("bend", "Bend", 0, 24, 2, ""));
    std::vector<std::string> names;
    for (const Preset &p : kPresets) names.push_back(p.name);
    addParam(choiceParam("preset", "Preset", names, 0));
    addParam(intParam("octave", "Octave", -3, 3, 0));
    addParam(floatParam("fine", "Fine", -100, 100, 0, "", 0));
    addModParams();
    addMotionParams();
    if (numParams() != kNumParams + sxl::kNumModParams + sxl::kNumMotionParams) mpc::log("Rollers: parameter count mismatch");
    for (int k = 0; k < kNumPresets; ++k) {
      std::vector<float> v(kPresets[k].v, kPresets[k].v + kNumSound);
      v.insert(v.end(), {2.f, (float)k, 0.f, 0.f});
      const std::vector<float> m = modOf(k).values();
      v.insert(v.end(), m.begin(), m.end());
      const std::vector<float> r = motionDefaults();
      v.insert(v.end(), r.begin(), r.end());
      addProgram(kPresets[k].name, v);
    }
    osc_.init();
  }

  bool formatValue(int i, float v, std::string &out) override {
    if (i >= moBase()) return formatMotion(i - moBase(), v, out);
    if (i >= kNumParams) return formatMod(i - kNumParams, v, out);
    switch (i) {
      case kCutoff: out = sxl::hzText(v); return true;
      case kEnvDecay: case kAttack: case kDecay: case kRelease: case kGlide: out = sxl::msText(v); return true;
      case kEnvAmt: out = sxl::signedText(v, "%"); return true;
      case kOctave: out = sxl::signedText(v); return true;
      case kFine: out = sxl::signedText(v, " ct"); return true;
      case kBend: out = std::to_string((int)std::lround(v)) + " st"; return true;
      case kMode: case kSubShape: case kVoices: case kFiltType: case kPlay: case kPreset: return false;
      default: out = sxl::pct(v); return true;
    }
  }

 protected:
  int presetParam() const override { return kPreset; }
  int modBase() const override { return kNumParams; }
  std::vector<std::string> engineDests() const override { return {"BLEND", "DETUNE", "DRIVE", "CRUNCH"}; }
  void loadPreset(int p) override {
    for (int i = 0; i < kNumSound; ++i) set(i, kPresets[p].v[i]);
    set(kOctave, 0.f);
    const std::vector<float> m = modOf(p).values();
    for (int i = 0; i < sxl::kNumModParams; ++i) set(kNumParams + i, m[(size_t)i]);
  }
  void readCommon(sxl::Common &c) override {
    c.cutoff = live(kCutoff); c.reso = live(kReso) * 0.01f;
    c.envAmt = live(kEnvAmt) * 0.01f; c.envDecayMs = live(kEnvDecay); c.filterType = getInt(kFiltType);
    c.attackMs = live(kAttack); c.decayMs = live(kDecay); c.sustain = live(kSustain) * 0.01f; c.releaseMs = live(kRelease);
    c.velocity = live(kVelocity) * 0.01f; c.volume = sxl::volumeGain(live(kVolume));
    c.glideMs = live(kGlide); c.playMode = getInt(kPlay); c.bendRange = live(kBend);
    c.transpose = 12.f * getInt(kOctave) + live(kFine) * 0.01f;
  }
  void readEngineParams() override {
    osc_.setParam(Rollers::kBlend, (int)std::lround(live(kBlend) * 10.23f));
    osc_.setParam(Rollers::kDetune, (int)std::lround(live(kDetune) * 10.23f));
    osc_.setParam(Rollers::kSubShape, getInt(kSubShape));
    osc_.setParam(Rollers::kDrop, (int)std::lround(live(kDrop)));
    osc_.setParam(Rollers::kDropTime, (int)std::lround(live(kDropTime)));
    osc_.setParam(Rollers::kVoices, getInt(kVoices));
    osc_.setParam(Rollers::kDrift, (int)std::lround(live(kDrift)));
    osc_.setParam(Rollers::kDrive, (int)std::lround(live(kDrive)));
    osc_.setParam(Rollers::kCrunch, (int)std::lround(live(kCrunch)));
    osc_.setParam(Rollers::kMode, getInt(kMode));
  }
  void engineReset() override { osc_.init(); readEngineParams(); }
  void engineTrigger(int, bool) override { osc_.noteOn(); }
  void engineRender(int v, float note, float *out, float *clean, int n) override {
    const float *m = v_[v].engine;
    osc_.setMod(m[0], m[1], m[2], m[3]);
    osc_.setPitch(440.f * std::exp2((note - 69.f) * (1.f / 12.f)) * (1.f / sxl::kRate));
    osc_.process(out, (uint32_t)n);
    for (int i = 0; i < n; ++i) clean[i] = 0.f;
  }

 private:
  Rollers osc_;
};

MPC_PLUGIN_ENTRY(RollersSynth)
