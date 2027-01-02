// Updates to Volcano OS itself, without flashing the card again.
//
// Each release on GitHub has a bundle of the launcher, its assets and its start script. The console downloads it
// to <data>/system/<version>, checks it, and runs it from its next start on. The version in the card image stays
// where it is, and is what runs again if a new one doesn't start (image/.../volcano-session decides that).
//
// What a bundle needs from the rest of the system is one number, the image level. It is in the bundle's file name
// (volcano-os-0.3.0-aarch64-image1.tar.gz) and in /etc/volcano-image on the card. A release that needs a higher
// level than the card has can't be installed: that one does take a new card image.
#pragma once

#include <atomic>
#include <functional>
#include <set>
#include <string>
#include <thread>

#include "util.hpp"

namespace vos {

struct SystemRelease {
  std::string version, notes, url, sha256;
  uint64_t size = 0;
  int image = 0;  // the lowest image level it runs on
  explicit operator bool() const { return !version.empty(); }
};

class Updater {
 public:
  enum class State { Idle, Checking, Downloading, Ready };  // Ready = runs from the next start

  Updater(Pool& pool, MainQueue& main, bool demo);
  ~Updater();

  // Only on a console: elsewhere whoever installed Volcano OS looks after it.
  bool supported() const { return level_ > 0; }
  State state() const { return state_; }
  const SystemRelease& available() const { return available_; }      // newer, and runs on this card
  const SystemRelease& needsImage() const { return needsImage_; }    // newer still, but needs a new card image
  const std::string& error() const { return error_; }                // what went wrong last time
  float progress() const;
  bool fromUpdate() const;  // running a downloaded version, not the card's own

  void check(std::function<void(bool ok)> done);
  void download(std::function<void(bool ok)> done);
  void cancel() { cancel_ = true; }
  bool useBuiltIn();  // from the next start on
  // The launcher has been up long enough: this version is good. Also clears out the ones before it.
  void markHealthy();

  void demoScreen(const std::string& which);  // update | ready | flash

  // ---- pure, unit tested ----------------------------------------------------------------------------
  struct Choice {
    SystemRelease available, needsImage;
  };
  static Choice choose(const std::string& releases, const std::string& have, int level, const std::string& arch, const std::set<std::string>& failed);
  static bool parseAsset(const std::string& name, const std::string& version, const std::string& arch, int& image);

 private:
  std::string install(const SystemRelease& r);  // blocking; "" = done

  Pool& pool_;
  MainQueue& main_;
  bool demo_;
  int level_ = 0;
  State state_ = State::Idle;
  SystemRelease available_, needsImage_;
  std::string error_;
  std::thread worker_;
  std::atomic<bool> cancel_{false};
  std::atomic<uint64_t> done_{0}, total_{0};
};

}  // namespace vos
