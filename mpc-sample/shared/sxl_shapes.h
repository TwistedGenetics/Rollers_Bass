// sxl_shapes.h - the user's eight saved shapes and sixteen presets, one file each in the plugin's
// "data" folder on the card, shared by every copy of the synth that is open.
// A preset is every sound parameter by its id (so a later version can still
// read it), the recorder's lanes and the drawn LFO's shape.
// A shape is the recorder's lanes; the first is the one the drawn LFO uses.
//
// The audio thread only copies, and only when nobody else is busy (try_lock);
// a worker thread does the writing.
//
// Copyright (c) 2026 TwistedGenetics. BSD-3-Clause, see LICENSE.
#pragma once

#include "sxl_motion.h"

#include <dlfcn.h>
#include <sys/stat.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>

namespace sxl {

struct UserPreset {
  static constexpr int kMaxParams = 160, kNameLen = 8;
  bool used = false, curveOn = false;
  char name[kNameLen + 1] = {};
  bool has[kMaxParams] = {};     // which parameters the file knew
  float value[kMaxParams] = {};  // plain values
  Motion::Lane lane[Motion::kLanes];
  float curve[Motion::kPoints] = {};
};

class Shapes {
 public:
  static constexpr int kPresets = 16;
  static constexpr int kSlots = 8;
  // Never destroyed: a static's destructor would run at the host's exit, after
  // the plugin has been unloaded, and crash it.
  static Shapes &get() { static Shapes *s = new Shapes; return *s; }

  void open(std::vector<std::string> ids) {  // one more synth is running; its parameters' ids
    std::lock_guard<std::mutex> l(life_);
    if (users_++) return;
    ids_ = std::move(ids);
    readAll();
    run_ = true;
    worker_ = std::thread([this] { work(); });
  }
  void close() {
    std::lock_guard<std::mutex> l(life_);
    if (--users_) return;
    run_ = false;
    worker_.join();
  }

  // Audio thread. False: busy, ask again next time.
  bool copy(int slot, Motion::Lane *to) {
    std::unique_lock<std::mutex> l(data_, std::try_to_lock);
    if (!l) return false;
    std::copy(slot_[slot], slot_[slot] + Motion::kLanes, to);
    return true;
  }
  bool store(int slot, const Motion::Lane *from) {
    std::unique_lock<std::mutex> l(data_, std::try_to_lock);
    if (!l) return false;
    std::copy(from, from + Motion::kLanes, slot_[slot]);
    knob_[slot] = from[0].knob;
    dirty_[slot] = true;
    return true;
  }
  bool copy(int slot, UserPreset &to) {
    std::unique_lock<std::mutex> l(data_, std::try_to_lock);
    if (!l) return false;
    to = preset_[slot];
    return true;
  }
  bool store(int slot, const UserPreset &from) {
    std::unique_lock<std::mutex> l(data_, std::try_to_lock);
    if (!l) return false;
    preset_[slot] = from;
    showName(slot);
    dirtyPreset_[slot] = true;
    return true;
  }
  bool presetName(int slot, char *to) const {  // any thread. False: empty
    const uint64_t n = name_[slot];
    std::memcpy(to, &n, 8);
    to[8] = 0;
    return n != 0;
  }
  int knob(int slot) const { return knob_[slot]; }  // the first lane's, -1: empty

 private:
  Shapes() { for (auto &k : knob_) k = -1; for (auto &d : dirty_) d = false; for (auto &d : dirtyPreset_) d = false; for (auto &n : name_) n = 0; }

  // SXL runs the plugin from a folder in RAM where each file is a link to the
  // card: data/README.txt's link leads to the real folder.
  static std::string folder() {
    Dl_info i;
    if (!dladdr((void *)&Shapes::folder, &i) || !i.dli_fname) return "";
    std::string d = i.dli_fname;
    const size_t cut = d.rfind('/');
    d = (cut == std::string::npos ? std::string(".") : d.substr(0, cut)) + "/data";
    if (char *real = realpath((d + "/README.txt").c_str(), nullptr)) {
      d = real;
      free(real);
      d = d.substr(0, d.rfind('/'));
    } else {
      mkdir(d.c_str(), 0755);
    }
    return d;
  }
  std::string path(int slot) const { return dir_ + "/User " + std::to_string(slot + 1) + ".shape"; }

  std::string presetPath(int slot) const { return dir_ + "/Preset " + std::to_string(slot + 1) + ".preset"; }
  void showName(int s) {
    uint64_t n = 0;
    if (preset_[s].used) std::memcpy(&n, preset_[s].name, 8);
    name_[s] = n;
  }

  void write(const UserPreset &p, std::vector<uint8_t> &b) const {
    auto put = [&b](const void *d, size_t n) { const uint8_t *c = (const uint8_t *)d; b.insert(b.end(), c, c + n); };
    put("TGP1", 4);
    put(p.name, 8);
    const uint16_t n = (uint16_t)ids_.size();
    put(&n, 2);
    for (size_t i = 0; i < ids_.size(); ++i) {
      const uint8_t len = p.has[i] ? (uint8_t)ids_[i].size() : 0;  // 0: not part of the sound
      put(&len, 1);
      if (!len) continue;
      put(ids_[i].data(), len);
      put(&p.value[i], 4);
    }
    Motion::save(p.lane, b);
    const uint8_t on = p.curveOn;
    put(&on, 1);
    if (on) put(p.curve, sizeof(p.curve));
  }
  bool read(const std::vector<uint8_t> &b, UserPreset &p) const {
    size_t at = 0;
    auto get = [&](void *d, size_t n) { if (n > b.size() - at) return false; std::memcpy(d, b.data() + at, n); at += n; return true; };
    char tag[4];
    uint16_t n = 0;
    if (!get(tag, 4) || std::memcmp(tag, "TGP1", 4) != 0 || !get(p.name, 8) || !get(&n, 2)) return false;
    p.name[8] = 0;
    for (char &c : p.name) if (c && (c < 32 || c > 126)) c = '?';
    if (!p.name[0]) p.name[0] = '?';
    for (int k = 0; k < n; ++k) {
      uint8_t len = 0;
      char id[256];
      float v = 0.f;
      if (!get(&len, 1)) return false;
      if (!len) continue;
      if (!get(id, len) || !get(&v, 4)) return false;
      for (size_t i = 0; i < ids_.size(); ++i)
        if (ids_[i].size() == len && std::memcmp(ids_[i].data(), id, len) == 0 && std::isfinite(v)) { p.has[i] = true; p.value[i] = v; }
    }
    if (b.size() - at < Motion::kBytes || !Motion::load(b.data() + at, Motion::kBytes, (int)ids_.size(), p.lane)) return false;
    at += Motion::kBytes;
    uint8_t on = 0;
    if (!get(&on, 1)) return false;
    if (on && !get(p.curve, sizeof(p.curve))) return false;
    for (float &c : p.curve) c = c > -1.f && c < 1.f ? c : (c >= 1.f ? 1.f : (c <= -1.f ? -1.f : 0.f));
    p.curveOn = on != 0;
    p.used = true;
    return true;
  }

  void readAll() {
    dir_ = folder();
    for (int s = 0; s < kPresets; ++s) {
      if (dirtyPreset_[s]) continue;
      std::vector<uint8_t> b(65536);
      size_t n = 0;
      if (FILE *f = std::fopen(presetPath(s).c_str(), "rb")) { n = std::fread(b.data(), 1, b.size(), f); std::fclose(f); }
      b.resize(n);
      UserPreset p;
      if (!read(b, p)) p = UserPreset();
      std::lock_guard<std::mutex> l(data_);
      preset_[s] = p;
      showName(s);
    }
    for (int s = 0; s < kSlots; ++s) {
      if (dirty_[s]) continue;
      Motion::Lane lanes[Motion::kLanes];
      std::vector<uint8_t> b(Motion::kBytes + 1);
      size_t n = 0;
      if (FILE *f = std::fopen(path(s).c_str(), "rb")) { n = std::fread(b.data(), 1, b.size(), f); std::fclose(f); }
      const bool ok = Motion::load(b.data(), n, Motion::kMaxKnobs, lanes);
      std::lock_guard<std::mutex> l(data_);
      for (int i = 0; i < Motion::kLanes; ++i) slot_[s][i] = ok ? lanes[i] : Motion::Lane();
      knob_[s] = slot_[s][0].knob;
    }
  }
  // Whole file first, then swap it in: a power cut leaves the old one.
  static void writeFile(const std::string &to, const std::vector<uint8_t> &b) {
    const std::string tmp = to + ".tmp";
    FILE *f = std::fopen(tmp.c_str(), "wb");
    if (!f) return;
    bool ok = std::fwrite(b.data(), 1, b.size(), f) == b.size();
    ok = std::fclose(f) == 0 && ok;
    if (!ok || std::rename(tmp.c_str(), to.c_str()) != 0) std::remove(tmp.c_str());
  }
  void work() {
    while (true) {
      const bool last = !run_;
      for (int s = 0; s < kSlots; ++s) {
        if (!dirty_[s].exchange(false)) continue;
        std::vector<uint8_t> b;
        { std::lock_guard<std::mutex> l(data_); Motion::save(slot_[s], b); }
        writeFile(path(s), b);
      }
      for (int s = 0; s < kPresets; ++s) {
        if (!dirtyPreset_[s].exchange(false)) continue;
        std::vector<uint8_t> b;
        { std::lock_guard<std::mutex> l(data_); write(preset_[s], b); }
        writeFile(presetPath(s), b);
      }
      if (last) return;
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
  }

  std::mutex life_, data_;
  int users_ = 0;
  std::string dir_;
  std::thread worker_;
  std::atomic<bool> run_{false}, dirty_[kSlots];
  std::atomic<int> knob_[kSlots];
  Motion::Lane slot_[kSlots][Motion::kLanes];
  std::vector<std::string> ids_;
  UserPreset preset_[kPresets];
  std::atomic<bool> dirtyPreset_[kPresets];
  std::atomic<uint64_t> name_[kPresets];
};

}  // namespace sxl
