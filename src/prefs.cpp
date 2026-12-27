#include "prefs.hpp"

#include <algorithm>

#include "json.hpp"

namespace vos {

using nlohmann::json;

std::string Prefs::serialize() const {
  return json{{"fullscreen", fullscreen}, {"uiSounds", uiSounds},           {"uiVolume", uiVolume},
              {"haptics", haptics},       {"reducedMotion", reducedMotion}, {"clock24", clock24},
              {"idleMinutes", idleMinutes}, {"pinned", pinned}}
      .dump(2);
}

Prefs Prefs::parse(const std::string& text) {
  Prefs p;
  json j = json::parse(text, nullptr, false);
  if (!j.is_object()) return p;
  auto b = [&](const char* k, bool& v) {
    if (auto it = j.find(k); it != j.end() && it->is_boolean()) v = it->get<bool>();
  };
  auto n = [&](const char* k, int& v, int lo, int hi) {
    if (auto it = j.find(k); it != j.end() && it->is_number()) v = static_cast<int>(std::max<double>(lo, std::min<double>(hi, it->get<double>())));
  };
  b("fullscreen", p.fullscreen);
  b("uiSounds", p.uiSounds);
  n("uiVolume", p.uiVolume, 0, 100);
  b("haptics", p.haptics);
  b("reducedMotion", p.reducedMotion);
  b("clock24", p.clock24);
  n("idleMinutes", p.idleMinutes, 0, 120);
  if (auto it = j.find("pinned"); it != j.end() && it->is_array())
    for (auto& e : *it)
      if (e.is_string() && p.pinned.size() < 200) p.pinned.push_back(e.get<std::string>());
  return p;
}

bool Prefs::isPinned(const std::string& slug) const { return std::find(pinned.begin(), pinned.end(), slug) != pinned.end(); }

void Prefs::setPinned(const std::string& slug, bool on) {
  pinned.erase(std::remove(pinned.begin(), pinned.end(), slug), pinned.end());
  if (on) pinned.push_back(slug);
}

Prefs& prefs() {
  static Prefs p;
  return p;
}

void loadPrefs() {
  std::string text;
  if (readFile(dataDir() / "settings.json", text)) prefs() = Prefs::parse(text);
}

void savePrefs() {
  if (!writeFileAtomic(dataDir() / "settings.json", prefs().serialize())) logf("could not save settings");
}

}  // namespace vos
