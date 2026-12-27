// What the player chose in Settings, kept in <data>/settings.json.
#pragma once

#include <string>
#include <vector>

#include "util.hpp"

namespace vos {

struct Prefs {
  bool fullscreen = true;
  bool uiSounds = true;
  int uiVolume = 60;  // 0-100, the interface sounds only
  bool haptics = true;
  bool reducedMotion = false;
  bool clock24 = true;
  int idleMinutes = 5;       // dim to the screensaver after this long; 0 = never
  std::vector<std::string> pinned;  // game slugs kept at the front of the library

  std::string serialize() const;
  bool isPinned(const std::string& slug) const;
  void setPinned(const std::string& slug, bool on);
  static Prefs parse(const std::string& json);  // unknown or bad values keep their default
};

// The live settings. Main thread only.
Prefs& prefs();
void loadPrefs();
void savePrefs();

}  // namespace vos
