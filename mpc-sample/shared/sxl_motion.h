// sxl_motion.h - records knob moves and plays them back in time.
//
// Rec LISTEN keeps going: each time a knob is moved, a new pass replaces that
// knob's moves, until you like it. Rec ARM does one pass. It waits: for the first knob move (LOOP), or the next note (NOTE, ONCE).
// Every knob moved during the pass gets a lane of its own; after Length it
// stops and plays. Arm again to add knobs, or to replace one's moves.
//
// A lane plays as an offset from where its knob was left when recording ended:
// untouched, it repeats exactly what was done; turned later, the knob shifts
// the whole move up or down.
//
// Copyright (c) 2026 TwistedGenetics. BSD-3-Clause, see LICENSE.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace sxl {

enum MotionParam { kRec = 0, kMLength, kMPlay, kMSpeed, kMDepth, kMClear, kNumMotionParams };
enum { kRecOff = 0, kRecArm, kRecOn, kRecListen };
enum { kPlayOff = 0, kPlayLoop, kPlayNote, kPlayOnce };
constexpr double kMBeats[] = {1, 2, 4, 8, 16, 32};
constexpr double kMSpeeds[] = {0.25, 0.5, 1, 2, 4};

struct Motion {
  static constexpr int kLanes = 6, kPoints = 256, kMaxKnobs = 160;
  struct Lane {
    int knob = -1;       // parameter number, -1: empty
    double beats = 8.0;  // each lane keeps the length it was recorded at
    float end = 0.f;     // the knob's position when recording ended
    float at[kPoints] = {};
  };
  Lane lane[kLanes];
  double songBeats = -1.0, freeBeats = 0.0, noteBeats = 1e9;
  int play = kPlayLoop;
  double speed = 1.0;
  float depth = 1.f;

  int count() const { int n = 0; for (const Lane &l : lane) n += l.knob >= 0; return n; }
  bool any() const { return count() > 0; }

  void move(int n, double sampleRate, double bpm, double song) {
    const double b = n * bpm / 60.0 / sampleRate;
    songBeats = song;
    freeBeats += b;
    noteBeats += b;
  }

  // 0..1 through a lane that lasts `beats`
  double phase(double beats) const {
    const double t = (play >= kPlayNote ? noteBeats : (songBeats >= 0.0 ? songBeats : freeBeats)) * speed / beats;
    if (play == kPlayOnce) return std::min(t, 1.0 - 1.0 / kPoints);
    return t - std::floor(t);
  }

  // The normalised position of a knob, given where it is on the screen.
  float position(int knob, float now) const {
    if (play == kPlayOff) return now;
    for (int i = 0; i < kLanes; ++i) {
      const Lane &l = lane[i];
      if (l.knob != knob || (recording && taking[i])) continue;
      const double x = phase(l.beats) * kPoints;
      const int a = std::min(kPoints - 1, (int)x);
      const int b = play == kPlayOnce ? std::min(kPoints - 1, a + 1) : (a + 1) % kPoints;
      const float v = l.at[a] + (l.at[b] - l.at[a]) * (float)(x - a);
      return std::min(1.f, std::max(0.f, now + (v - l.end) * depth));
    }
    return now;
  }

  // ---- recording ----
  bool recording = false, taking[kLanes] = {};
  double recBeats = 8.0, done = 0.0;
  int last = 0;                  // the point written last
  float before[kMaxKnobs] = {};  // each knob when the pass was armed
  float lastAt[kLanes] = {};

  void begin(double beats) {
    recording = true;
    recBeats = beats;
    done = 0.0;
    std::fill(taking, taking + kLanes, false);
    last = point();
  }
  int point() const { return std::min(kPoints - 1, (int)(phase(recBeats) * kPoints)); }

  Lane undo[kLanes];  // as it was before the last change
  void keep() { std::copy(lane, lane + kLanes, undo); }
  void swapUndo() { for (int i = 0; i < kLanes; ++i) std::swap(lane[i], undo[i]); newest = -1; }
  bool takingAny() const { bool t = false; for (bool x : taking) t = t || x; return recording && t; }
  int latest() const {
    if (newest >= 0 && lane[newest].knob >= 0) return newest;
    for (int i = kLanes - 1; i >= 0; --i) if (lane[i].knob >= 0) return i;
    return -1;
  }

  void moved(int knob, float was) {  // this knob moves for the first time in this pass
    int pick = -1;
    for (int i = 0; i < kLanes; ++i) {
      if (lane[i].knob != knob) continue;
      if (taking[i]) return;
      pick = i;
    }
    for (int i = 0; i < kLanes && pick < 0; ++i) if (lane[i].knob < 0) pick = i;
    if (pick < 0) return;  // full
    if (!takingAny()) keep();
    Lane &l = lane[pick];
    std::fill(l.at, l.at + kPoints, was);
    l.beats = recBeats;
    l.knob = knob;
    taking[pick] = true;
    lastAt[pick] = was;
    newest = pick;
  }

  // Once per block, after move(). beats: how far the block went. True when the pass is over.
  template <class Now> bool take(double beats, Now now) {
    done += beats * speed;
    const bool over = done >= recBeats;
    const int p = point();
    int steps = p - last;
    if (steps < 0 && play != kPlayOnce) steps += kPoints;
    if (steps > kPoints / 4) steps = 0;  // the song jumped
    for (int i = 0; i < kLanes; ++i) {
      if (!taking[i]) continue;
      const float v = now(lane[i].knob);
      for (int k = 1; k <= steps; ++k) lane[i].at[(last + k) % kPoints] = lastAt[i] + (v - lastAt[i]) * (float)k / (float)steps;
      if (steps) lastAt[i] = v;
    }
    last = p;
    if (over) finish(now);
    return over;
  }
  template <class Now> void finish(Now now) {
    for (int i = 0; i < kLanes; ++i) {
      if (!taking[i]) continue;
      lane[i].end = now(lane[i].knob);
      // stopped early: the rest of the length holds where the knob was left
      const int rest = (int)((1.0 - std::min(1.0, done / recBeats)) * kPoints);
      for (int k = 1; k <= rest && (play != kPlayOnce || last + k < kPoints); ++k) lane[i].at[(last + k) % kPoints] = lane[i].end;
      taking[i] = false;
    }
    recording = false;
  }

  int newest = -1;
  void clearLast() {
    if (newest < 0 || lane[newest].knob < 0) for (int i = 0; i < kLanes; ++i) if (lane[i].knob >= 0) newest = i;
    if (newest >= 0) lane[newest].knob = -1;
    newest = -1;
  }
  void clear() { for (Lane &l : lane) l.knob = -1; newest = -1; }

  // ---- in the project ----
  static constexpr size_t kLaneBytes = 12 + 2 * kPoints, kBytes = 4 + kLanes * kLaneBytes;
  static void save(const Lane *from, std::vector<uint8_t> &out) {
    out.insert(out.end(), {'M', 'O', 'V', '1'});
    for (int i = 0; i < kLanes; ++i) {
      const Lane &l = from[i];
      const int32_t k = l.knob;
      const float b = (float)l.beats;
      uint8_t raw[12];
      std::memcpy(raw, &k, 4); std::memcpy(raw + 4, &b, 4); std::memcpy(raw + 8, &l.end, 4);
      out.insert(out.end(), raw, raw + 12);
      for (float v : l.at) {
        const int x = (int)std::lround(v * 65535.f);
        out.push_back((uint8_t)x); out.push_back((uint8_t)(x >> 8));
      }
    }
  }
  static bool load(const uint8_t *d, size_t size, int numKnobs, Lane *to) {
    if (size != kBytes || std::memcmp(d, "MOV1", 4) != 0) return false;
    d += 4;
    for (int i = 0; i < kLanes; ++i) {
      int32_t k; float b, e;
      std::memcpy(&k, d, 4); std::memcpy(&b, d + 4, 4); std::memcpy(&e, d + 8, 4);
      d += 12;
      const bool ok = k >= 0 && k < numKnobs && b >= 0.5f && b <= 64.f && e >= 0.f && e <= 1.f;
      to[i].knob = ok ? k : -1;
      to[i].beats = ok ? b : 8.0;
      to[i].end = ok ? e : 0.f;
      for (float &v : to[i].at) { v = (float)(d[0] | d[1] << 8) * (1.f / 65535.f); d += 2; }
    }
    return true;
  }
};

}  // namespace sxl
