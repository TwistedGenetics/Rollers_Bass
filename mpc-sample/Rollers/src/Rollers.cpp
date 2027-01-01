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
#include "squash.h"
#include "warp.h"

using namespace mpc;

enum Params {
  kBlend, kDetune, kCutoff,       // MAIN
  kMode, kDrive, kCrunch,         // DIRT
  kReso, kEnvAmt, kEnvVel,        // FILTER
  kDrop, kDropTime, kSubShape,    // DROP
  kVoices, kDrift, kFiltType,     // REESE
  kAttack, kDecay, kSustain,      // AMP
  kRelease, kVelocity, kVolume,   // AMP 2
  kGlide, kPlay, kBend,           // PLAY
  kPreset, kOctave, kFine,        // PRESET
  kNumParams                      // then sxl_mod.h's: LFOs, drawn LFO, matrix, steps, then sxl_motion.h's
};
constexpr int kNumSound = kPlay + 1;  // what a preset sets

// Added in v0.4.0, so they come after everything else.
enum Extra { xType, xBite, xGrowl, xSquash, xSubLevel, xSubDirt, kNumExtra };  // DIRT 2, WEIGHT
constexpr int kExtra = kNumParams + sxl::kNumModParams + sxl::kNumMotionParams;

struct Preset { const char *name; float v[kNumSound]; float x[kNumExtra]; };
enum { WARM, HARD, FOLDT, FUZZ };
enum { SUB, REESE, SUBRS, HOOV };
enum { SINE, TRI, FOLD };
enum { LP24, LP12, BP, HP };
enum { MONO, LEG };

static const Preset kPresets[] = {
#include "presets.inc"
};
constexpr int kNumPresets = (int)(sizeof(kPresets) / sizeof(kPresets[0]));
static_assert(kNumPresets == 32, "32 presets");

// The last eight presets move: what each one's LFOs do. The first 16 have none.
enum { CUT = sxl::kDstCutoff, RES = sxl::kDstReso, VOL = sxl::kDstVolume, R1 = sxl::kDstL1Rate, BLD = sxl::kDstEngine, DET, DRV, CRN, BIT, GRW, SBL };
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


// The filter envelope's own parameters, after everything else.
constexpr int kFilter = kExtra + kNumExtra;
constexpr int kShapes = kFilter + 6;  // and the saved shapes'
constexpr int kTune = kShapes + 6;    // after those and MY PRESETS (v0.7.0)
enum { tSub, tTop, tFine, kNumTune };
constexpr int kWarp = kTune + kNumTune;  // v0.8.0
enum { wAmount, wShape, wMorph, wFreq, wDrive, wWidth, kNumWarp };
constexpr float kWarpDefault[kNumWarp] = {0.f, 0.f, 30.f, 0.f, 25.f, 0.f};
// The table's EDec column is the filter decay; that slot's knob is Env Vel.
static std::vector<float> soundOf(int p) {
  std::vector<float> v(kPresets[p].v, kPresets[p].v + kNumSound);
  v[kEnvVel] = std::round(0.7f * v[kVelocity]);
  return v;
}
static std::vector<float> filterOf(int p) {
  const float decay = kPresets[p].v[kEnvVel];
  return {0.f, decay, 0.f, decay, 0.f, 0.f};
}

class RollersSynth : public sxl::SxlSynth {
 public:
  static PluginInfo makeInfo() {
    PluginInfo i;
    i.name = "Rollers";
    i.vendor = "Twisted Genetics";
    i.uniqueId = MPC_FOURCC('T', 'G', 'r', 'l');
    i.version = 800;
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
    addParam(floatParam("envvel", "Env Vel", 0, 100, soundOf(0)[kEnvVel], "", 0));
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
    addMyNames(names);
    addParam(choiceParam("preset", "Preset", names, 0));
    addParam(intParam("octave", "Octave", -3, 3, 0));
    addParam(floatParam("fine", "Fine", -100, 100, 0, "", 0));
    addModParams();
    addMotionParams();
    const float *x = kPresets[0].x;
    addParam(choiceParam("drivetype", "Type", {"WARM", "HARD", "FOLD", "FUZZ"}, (int)x[xType]));
    addParam(floatParam("bite", "Bite", 0, 100, x[xBite], "", 0));
    addParam(floatParam("growl", "Growl", 0, 100, x[xGrowl], "", 0));
    addParam(floatParam("squash", "Squash", 0, 100, x[xSquash], "", 0));
    addParam(floatParam("sublevel", "Sub Level", 0, 100, x[xSubLevel], "", 0));
    addParam(floatParam("subdirt", "Sub Dirt", 0, 100, x[xSubDirt], "", 0));
    addFilterParams(filterOf(0));
    addShapeParams();
    addMyParams();
    addParam(intParam("subpitch", "Sub Pitch", -24, 24, 0));
    addParam(intParam("toppitch", "Top Pitch", -24, 24, 0));
    addParam(floatParam("topfine", "Top Fine", -100, 100, 0, "", 0));
    static_assert(kNumShapeParams + kNumMyParams == 6, "kTune");
    std::vector<std::string> shapes;
    for (const warp::Shape &s : warp::kShapes) shapes.push_back(s.name);
    addParam(floatParam("warp", "Warp", 0, 100, 0, "", 0));
    addParam(choiceParam("warpshape", "Shape", shapes, 0));
    addParam(floatParam("morph", "Morph", 0, 100, 30, "", 0));
    addParam(floatParam("warpfreq", "W Freq", -24, 24, 0, "", 0));
    addParam(floatParam("warpdrive", "W Drive", 0, 100, 25, "", 0));
    addParam(floatParam("width", "Width", 0, 100, 0, "", 0));
    if (numParams() != kWarp + kNumWarp) mpc::log("Rollers: parameter count mismatch");
    for (int k = 0; k < kNumPresets; ++k) {
      std::vector<float> v = soundOf(k);
      v.insert(v.end(), {2.f, (float)k, 0.f, 0.f});
      const std::vector<float> m = modOf(k).values();
      v.insert(v.end(), m.begin(), m.end());
      const std::vector<float> r = motionDefaults();
      v.insert(v.end(), r.begin(), r.end());
      v.insert(v.end(), kPresets[k].x, kPresets[k].x + kNumExtra);
      const std::vector<float> f = filterOf(k);
      v.insert(v.end(), f.begin(), f.end());
      v.insert(v.end(), {1.f, 1.f, 0.f, 1.f, 1.f, 0.f});  // SHAPES, MY PRESETS
      v.insert(v.end(), {0.f, 0.f, 0.f});             // TUNE
      v.insert(v.end(), kWarpDefault, kWarpDefault + kNumWarp);
      addProgram(kPresets[k].name, v);
    }
    osc_.init();
  }

  bool formatValue(int i, float v, std::string &out) override {
    if (i == kPreset) return formatPreset(v, out);
    if (i == kWarp + wShape) return false;
    if (i >= kWarp) { out = i == kWarp + wFreq ? sxl::signedText(v, " st") : sxl::pct(v); return true; }
    if (i >= kTune) { out = sxl::signedText(v, i == kTune + tFine ? " ct" : " st"); return true; }
    if (i >= kShapes + kNumShapeParams) return formatMy(i - kShapes - kNumShapeParams, v, out);
    if (i >= kShapes) return formatShape(i - kShapes, v, out);
    if (i >= kFilter) return formatFilter(i - kFilter, v, out);
    if (i == kExtra + xType) return false;
    if (i >= kExtra) { out = sxl::pct(v); return true; }
    if (i >= moBase()) return formatMotion(i - moBase(), v, out);
    if (i >= kNumParams) return formatMod(i - kNumParams, v, out);
    switch (i) {
      case kCutoff: out = sxl::hzText(v); return true;
      case kAttack: case kDecay: case kRelease: case kGlide: out = sxl::msText(v); return true;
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
  int factoryPresets() const override { return kNumPresets; }
  int modBase() const override { return kNumParams; }
  int shapeBase() const override { return kShapes; }
  std::vector<std::string> engineDests() const override { return {"BLEND", "DETUNE", "DRIVE", "CRUNCH", "BITE", "GROWL", "SUB LEV", "SUB PIT", "TOP PIT", "MORPH", "W FREQ", "WIDTH"}; }
  void loadPreset(int p) override {
    const std::vector<float> v = soundOf(p), f = filterOf(p);
    for (int i = 0; i < kNumSound; ++i) set(i, v[(size_t)i]);
    for (int i = 0; i < kNumFilterParams; ++i) set(kFilter + i, f[(size_t)i]);
    set(kOctave, 0.f);
    for (int i = 0; i < kNumTune; ++i) set(kTune + i, 0.f);
    for (int i = 0; i < kNumWarp; ++i) set(kWarp + i, kWarpDefault[i]);
    for (int i = 0; i < kNumExtra; ++i) set(kExtra + i, kPresets[p].x[i]);
    const std::vector<float> m = modOf(p).values();
    for (int i = 0; i < sxl::kNumModParams; ++i) set(kNumParams + i, m[(size_t)i]);
  }
  void readCommon(sxl::Common &c) override {
    c.cutoff = live(kCutoff); c.reso = live(kReso) * 0.01f;
    c.envAmt = live(kEnvAmt) * 0.01f; c.envVel = live(kEnvVel) * 0.01f; c.filterType = getInt(kFiltType);
    readFilter(c, kFilter);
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
  void engineReset() override { osc_ = Rollers(); osc_.init(); readEngineParams(); squash_ = Squash(); squash_.amount = live(kExtra + xSquash) * 0.01f; warp_ = warp::Warp(); wide_ = warp::Wide(); }
  void bus(float *out, const float *low, int n) override {
    using warp::clampf;
    warp_.process(out, n, live(kWarp + wAmount) * 0.01f, getInt(kWarp + wShape), clampf(live(kWarp + wMorph) * 0.01f + mod_[0], 0.f, 1.f),
                  live(kWarp + wFreq) * (1.f / 12.f) + 2.f * mod_[1], live(kWarp + wDrive) * 0.01f);
    std::copy(out, out + n, top_);
    squash_.process(out, low, n, live(kExtra + xSquash) * 0.01f);
  }
  bool sides(float *side, int n) override {
    return wide_.process(side, top_, n, squash_.gritGain(), warp::clampf(live(kWarp + wWidth) * 0.01f + mod_[2], 0.f, 1.f));
  }
  void engineTrigger(int, bool) override { osc_.noteOn(); }
  void engineRender(int v, float note, float *out, float *clean, int n) override {
    const float *m = v_[v].engine;
    std::copy(m + 9, m + 12, mod_);  // for the warp and the width, which come after the voice
    osc_.setMod(m[0], m[1], m[2], m[3]);
    osc_.setPitch(440.f * std::exp2((note - 69.f) * (1.f / 12.f)) * (1.f / sxl::kRate));
    // From the matrix up to two octaves, fine near 0, like PITCH.
    osc_.setSplit(std::round(live(kTune + tSub)) + 24.f * m[7] * std::fabs(m[7]),
                  std::round(live(kTune + tTop)) + live(kTune + tFine) * 0.01f + 24.f * m[8] * std::fabs(m[8]));
    osc_.setGrit(getInt(kExtra + xType), live(kExtra + xBite) * 0.01f + m[4], live(kExtra + xGrowl) * 0.01f + m[5],
                 live(kExtra + xSubLevel) * 0.02f + 2.f * m[6], live(kExtra + xSubDirt) * 0.01f, (uint32_t)n);
    osc_.process(out, clean, (uint32_t)n);  // the sub goes round the filter
  }

 private:
  Rollers osc_;
  Squash squash_;
  warp::Warp warp_;
  warp::Wide wide_;
  float mod_[3] = {}, top_[sxl::kChunk] = {};
};

MPC_PLUGIN_ENTRY(RollersSynth)
