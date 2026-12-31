// sxl_shapes.h - the user's eight saved shapes, one file each in the plugin's
// "data" folder on the card, shared by every copy of the synth that is open.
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

class Shapes {
 public:
  static constexpr int kSlots = 8;
  // Never destroyed: a static's destructor would run at the host's exit, after
  // the plugin has been unloaded, and crash it.
  static Shapes &get() { static Shapes *s = new Shapes; return *s; }

  void open() {  // one more synth is running
    std::lock_guard<std::mutex> l(life_);
    if (users_++) return;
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
  int knob(int slot) const { return knob_[slot]; }  // the first lane's, -1: empty

 private:
  Shapes() { for (auto &k : knob_) k = -1; for (auto &d : dirty_) d = false; }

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

  void readAll() {
    dir_ = folder();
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
  void work() {
    while (true) {
      const bool last = !run_;
      for (int s = 0; s < kSlots; ++s) {
        if (!dirty_[s].exchange(false)) continue;
        std::vector<uint8_t> b;
        { std::lock_guard<std::mutex> l(data_); Motion::save(slot_[s], b); }
        // whole file first, then swap it in: a power cut leaves the old one
        const std::string to = path(s), tmp = to + ".tmp";
        FILE *f = std::fopen(tmp.c_str(), "wb");
        if (!f) continue;
        bool ok = std::fwrite(b.data(), 1, b.size(), f) == b.size();
        ok = std::fclose(f) == 0 && ok;
        if (!ok || std::rename(tmp.c_str(), to.c_str()) != 0) std::remove(tmp.c_str());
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
};

}  // namespace sxl
