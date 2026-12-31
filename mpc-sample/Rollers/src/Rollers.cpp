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
  kNumParams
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
static_assert(kNumPresets == 16, "16 presets");

class RollersSynth : public sxl::SxlSynth {
 public:
  static PluginInfo makeInfo() {
    PluginInfo i;
    i.name = "Rollers";
    i.vendor = "Twisted Genetics";
    i.uniqueId = MPC_FOURCC('T', 'G', 'r', 'l');
    i.version = 100;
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
    if (numParams() != kNumParams) mpc::log("Rollers: parameter count mismatch");
    for (int k = 0; k < kNumPresets; ++k) {
      std::vector<float> v(kPresets[k].v, kPresets[k].v + kNumSound);
      v.insert(v.end(), {2.f, (float)k, 0.f, 0.f});
      addProgram(kPresets[k].name, v);
    }
    osc_.init();
  }

  bool formatValue(int i, float v, std::string &out) override {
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
  void loadPreset(int p) override {
    for (int i = 0; i < kNumSound; ++i) set(i, kPresets[p].v[i]);
    set(kOctave, 0.f);
  }
  void readCommon(sxl::Common &c) override {
    c.cutoff = get(kCutoff); c.reso = get(kReso) * 0.01f;
    c.envAmt = get(kEnvAmt) * 0.01f; c.envDecayMs = get(kEnvDecay); c.filterType = getInt(kFiltType);
    c.attackMs = get(kAttack); c.decayMs = get(kDecay); c.sustain = get(kSustain) * 0.01f; c.releaseMs = get(kRelease);
    c.velocity = get(kVelocity) * 0.01f; c.volume = sxl::volumeGain(get(kVolume));
    c.glideMs = get(kGlide); c.playMode = getInt(kPlay); c.bendRange = get(kBend);
    c.transpose = 12.f * getInt(kOctave) + get(kFine) * 0.01f;
  }
  void readEngineParams() override {
    osc_.setParam(Rollers::kBlend, (int)std::lround(get(kBlend) * 10.23f));
    osc_.setParam(Rollers::kDetune, (int)std::lround(get(kDetune) * 10.23f));
    osc_.setParam(Rollers::kSubShape, getInt(kSubShape));
    osc_.setParam(Rollers::kDrop, getInt(kDrop));
    osc_.setParam(Rollers::kDropTime, getInt(kDropTime));
    osc_.setParam(Rollers::kVoices, getInt(kVoices));
    osc_.setParam(Rollers::kDrift, getInt(kDrift));
    osc_.setParam(Rollers::kDrive, getInt(kDrive));
    osc_.setParam(Rollers::kCrunch, getInt(kCrunch));
    osc_.setParam(Rollers::kMode, getInt(kMode));
  }
  void engineReset() override { osc_.init(); readEngineParams(); }
  void engineTrigger(int, bool) override { osc_.noteOn(); }
  void engineRender(int, float note, float *out, float *clean, int n) override {
    osc_.setPitch(440.f * std::exp2((note - 69.f) * (1.f / 12.f)) * (1.f / sxl::kRate));
    osc_.process(out, (uint32_t)n);
    for (int i = 0; i < n; ++i) clean[i] = 0.f;
  }

 private:
  Rollers osc_;
};

MPC_PLUGIN_ENTRY(RollersSynth)
