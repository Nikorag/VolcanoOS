// The Settings sections that are lists of options (Sound, Display, Storage), the controller
// tester, and the System page. Wi-Fi, Bluetooth and the shared frame are in system_pages.cpp.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

#include "prefs.hpp"
#include "cmd.hpp"
#include "system_pages.hpp"

namespace vos {

using ui::label;
using ui::Option;

namespace {

constexpr float kHomeM = 72.f;
constexpr float kMainX = 532.f;
constexpr float kMainTop = 140.f;
constexpr float kMainBottom = 970.f;

Option header(const std::string& s) {
  Option o;
  o.kind = Option::Header;
  o.label = s;
  return o;
}

void card(Gfx& g, float x, float y, float w, float h, float r = 28) {
  g.rrect(x, y, w, h, r, Color(255, 244, 236, 13));
  g.rrectLine(x, y, w, h, r, 1.2f, theme::line);
}

uint64_t dirSize(const fs::path& p) {
  uint64_t n = 0;
  std::error_code ec;
  fs::recursive_directory_iterator it(p, fs::directory_options::skip_permission_denied, ec), end;
  while (!ec && it != end) {
    std::error_code fe;
    if (it->is_regular_file(fe) && !it->is_symlink(fe)) n += static_cast<uint64_t>(it->file_size(fe));
    it.increment(ec);
  }
  return n;
}

std::string uptimeText(double s) {
  if (s < 0) return "-";
  const int m = static_cast<int>(s / 60);
  if (m >= 48 * 60) return std::to_string(m / 1440) + " days";
  if (m >= 60) return std::to_string(m / 60) + "h " + std::to_string(m % 60) + "m";
  return std::to_string(m) + " min";
}

std::string cityOf(const std::string& tz) {
  const size_t p = tz.find('/');
  std::string c = p == std::string::npos ? tz : tz.substr(p + 1);
  for (char& ch : c)
    if (ch == '_') ch = ' ';
  if (size_t q = c.find('/'); q != std::string::npos) c = c.substr(q + 1) + ", " + c.substr(0, q);
  return c;
}

}  // namespace

// ---- lists ---------------------------------------------------------------------------------

std::vector<Option> SystemPages::options() {
  switch (tab_) {
    case SysTab::Sound: return soundOptions();
    case SysTab::Display: return displayOptions();
    case SysTab::Storage: return storageOptions();
    default: return {};
  }
}

bool SystemPages::handleOptions(Action a) {
  std::vector<Option> o = options();
  const int n = static_cast<int>(o.size());
  auto focusable = [&](int i) { return i >= 0 && i < n && o[i].kind != Option::Header; };
  oSel_ = std::max(0, std::min(oSel_, n - 1));
  while (oSel_ < n && !focusable(oSel_)) ++oSel_;
  if (!focusable(oSel_)) {
    if (a == Action::Left) { railFocus_ = true; h_.tick(); }
    return false;
  }
  if (a == Action::Up || a == Action::Down) {
    const int d = a == Action::Down ? 1 : -1;
    int s = oSel_ + d;
    while (s >= 0 && s < n && !focusable(s)) s += d;
    if (focusable(s)) { oSel_ = s; h_.tick(); }
    return false;
  }
  const Option& cur = o[oSel_];
  const bool dial = cur.enabled && (cur.kind == Option::Slider || cur.kind == Option::Choice);
  if (a == Action::Left || a == Action::Right) {
    const int d = a == Action::Right ? 1 : -1;
    const bool stop = !dial || (cur.kind == Option::Slider ? (d < 0 ? cur.value <= 0 : cur.value >= 100) : (d < 0 ? cur.atStart : cur.atEnd));
    if (!stop) {
      cur.act(d);
      h_.tick();
    } else if (d < 0) {  // nothing further that way: back to the section list
      railFocus_ = true;
      h_.tick();
    }
  } else if (a == Action::Accept && cur.enabled && cur.act && cur.kind != Option::Slider) {
    cur.act(cur.kind == Option::Choice ? (cur.atEnd ? 0 : 1) : 0);
    h_.tick();
  }
  return false;
}

void SystemPages::drawOptions(double now) {
  const float x0 = kMainX, w = g_.W() - kHomeM - kMainX;
  float y = kMainTop;
  if (tab_ == SysTab::Storage) y = drawStorageHead(y);
  const std::vector<Option> o = options();
  const int n = static_cast<int>(o.size());
  int sel = std::max(0, std::min(oSel_, n - 1));
  while (sel < n && o[sel].kind == Option::Header) ++sel;
  std::vector<float> hs;
  for (auto& x : o) hs.push_back(x.height());
  const float room = kMainBottom - y;
  int first = ui::windowStart(hs, std::min(sel, n - 1), room);
  if (first == 1 && o[0].kind == Option::Header && sel <= 1) first = 0;
  for (int i = first; i < n; ++i) {
    if (y + hs[i] > kMainBottom + 12) break;
    ui::option(g_, o[i], x0, y, w, !railFocus_ && i == sel);
    y += hs[i];
  }
  if ((tab_ == SysTab::Sound && !audioLoaded_) || (tab_ == SysTab::Storage && !storageLoaded_)) ui::spinner(g_, x0 + w / 2, y + 60, 18, now);
}

// ---- sound -----------------------------------------------------------------------------------

void SystemPages::refreshAudio() {
  if (audioPoll_ || volBusy_ || volDirty_) return;
  audioPoll_ = true;
  lastAudio_ = nowSeconds();
  pool_.run<AudioState>(main_, [this] { return sys_.audio(); }, [this](AudioState a) {
    audioPoll_ = false;
    audioLoaded_ = true;
    if (!volBusy_ && !volDirty_) audio_ = std::move(a);  // don't jump back under a moving slider
  });
}

// One wpctl call in flight at a time; the newest value wins.
void SystemPages::applyVolume() {
  volDirty_ = true;
  if (volBusy_) return;
  volBusy_ = true;
  volDirty_ = false;
  pool_.run<NetOp>(
      main_, [this, v = audio_.volume, m = audio_.muted] {
        NetOp r = sys_.setVolume(v);
        return r.ok ? sys_.setMuted(m) : r;
      },
      [this](NetOp r) {
        volBusy_ = false;
        lastAudio_ = nowSeconds();
        if (!r.ok) {
          volDirty_ = false;
          return bad(r.error);
        }
        if (volDirty_) applyVolume();
        else if (h_.soundTest) h_.soundTest();
      });
}

std::vector<Option> SystemPages::soundOptions() {
  std::vector<Option> o;
  if (audioLoaded_ && !audio_.supported) {
    Option none;
    none.label = "System volume";
    none.sub = "This system's volume isn't controlled from here. Use your TV or amplifier.";
    none.enabled = false;
    o.push_back(none);
  } else if (audioLoaded_) {
    Option v;
    v.kind = Option::Slider;
    v.label = "Volume";
    v.sub = "Everything: games, video and music";
    v.value = audio_.volume;
    v.act = [this](int d) {
      audio_.volume = std::max(0, std::min(100, audio_.volume / 5 * 5 + d * 5));
      if (d > 0) audio_.muted = false;
      applyVolume();
    };
    o.push_back(v);
    Option m;
    m.kind = Option::Toggle;
    m.label = "Mute";
    m.on = audio_.muted;
    m.act = [this](int) {
      audio_.muted = !audio_.muted;
      applyVolume();
    };
    o.push_back(m);
    if (!audio_.sinks.empty()) o.push_back(header("Play sound through"));
    for (const AudioSink& s : audio_.sinks) {
      Option r;
      r.kind = Option::Radio;
      r.label = s.name;
      r.on = s.active;
      r.act = [this, id = s.id](int) {
        for (auto& x : audio_.sinks) x.active = x.id == id;
        pool_.run<NetOp>(main_, [this, id] { return sys_.setSink(id); }, [this](NetOp r) {
          if (!r.ok) bad(r.error);
          audioPoll_ = false;
          refreshAudio();
        });
      };
      o.push_back(r);
    }
  }
  o.push_back(header("Volcano OS"));
  Option t;
  t.kind = Option::Toggle;
  t.label = "Interface sounds";
  t.sub = "Clicks and chimes as you move around";
  t.on = prefs().uiSounds;
  t.act = [this](int) {
    prefs().uiSounds = !prefs().uiSounds;
    h_.prefsChanged();
  };
  o.push_back(t);
  Option v;
  v.kind = Option::Slider;
  v.label = "Interface volume";
  v.value = prefs().uiVolume;
  v.enabled = prefs().uiSounds;
  v.act = [this](int d) {
    prefs().uiVolume = std::max(0, std::min(100, prefs().uiVolume + d * 10));
    h_.prefsChanged();
  };
  o.push_back(v);
  return o;
}

// ---- display ----------------------------------------------------------------------------------

std::vector<Option> SystemPages::displayOptions() {
  std::vector<Option> o;
  static const int mins[] = {0, 2, 5, 10, 20, 30};
  constexpr int nm = 6;
  int at = 0;
  for (int i = 0; i < nm; ++i)
    if (prefs().idleMinutes >= mins[i]) at = i;
  Option s;
  s.kind = Option::Choice;
  s.label = "Screensaver";
  s.sub = "Dims the picture when nobody is playing, to protect the TV";
  s.text = at ? "After " + std::to_string(mins[at]) + " minutes" : "Never";
  s.atStart = at == 0;
  s.atEnd = at == nm - 1;
  s.act = [this, at](int d) {
    prefs().idleMinutes = mins[std::max(0, std::min(nm - 1, d == 0 ? 0 : at + d))];
    h_.prefsChanged();
  };
  o.push_back(s);
  Option m;
  m.kind = Option::Toggle;
  m.label = "Reduce motion";
  m.sub = "Stills the background and skips sliding and fading";
  m.on = prefs().reducedMotion;
  m.act = [this](int) { prefs().reducedMotion = !prefs().reducedMotion; h_.prefsChanged(); };
  o.push_back(m);
  Option f;
  f.kind = Option::Toggle;
  f.label = "Full screen";
  f.on = prefs().fullscreen;
  f.act = [this](int) { prefs().fullscreen = !prefs().fullscreen; h_.prefsChanged(); };
  o.push_back(f);
  o.push_back(header("Date and time"));
  Option c;
  c.kind = Option::Toggle;
  c.label = "24-hour clock";
  c.on = prefs().clock24;
  c.act = [this](int) { prefs().clock24 = !prefs().clock24; h_.prefsChanged(); };
  o.push_back(c);
  Option z;
  z.label = "Time zone";
  z.sub = tz_.empty() ? "Set by the computer Volcano OS is running on" : "Used for the clock on every screen";
  z.text = tz_.empty() ? "" : tz_;
  z.enabled = !tz_.empty();
  z.act = [this](int) { pickTimezone(); };
  o.push_back(z);
  return o;
}

void SystemPages::pickTimezone() {
  if (zones_.empty()) {
    pool_.run<std::vector<std::string>>(main_, [this] { return sys_.timezones(); }, [this](std::vector<std::string> z) {
      if (z.empty()) return bad("COULDN'T LIST THE TIME ZONES");
      zones_ = std::move(z);
      pickTimezone();
    });
    return;
  }
  std::vector<std::string> regions;
  for (auto& z : zones_) {
    std::string r = z.substr(0, z.find('/'));
    if (r == "Etc" || r == "SystemV" || r == "posix" || r == "right") continue;
    if (z.find('/') == std::string::npos && z != "UTC") continue;  // legacy aliases such as "GB", "PST8PDT"
    if (std::find(regions.begin(), regions.end(), r) == regions.end()) regions.push_back(r);
  }
  std::vector<ui::MenuChoice> m;
  for (auto& r : regions) m.push_back({r, ""});
  h_.menu("Time zone", m, [this, regions](int i) { pickCity(regions[static_cast<size_t>(i)]); });
}

void SystemPages::pickCity(const std::string& region) {
  std::vector<std::string> z;
  for (auto& s : zones_)
    if (s == region || s.rfind(region + "/", 0) == 0) z.push_back(s);
  auto set = [this](const std::string& tz) {
    pool_.run<NetOp>(main_, [this, tz] { return sys_.setTimezone(tz); }, [this, tz](NetOp r) {
      if (!r.ok) return bad(r.error);
#ifndef _WIN32
      tzset();  // the clock re-reads /etc/localtime
#endif
      tz_ = tz;
      ok("TIME ZONE SET TO " + upper(cityOf(tz)));
    });
  };
  if (z.size() == 1) return set(z[0]);
  std::vector<ui::MenuChoice> m;
  for (auto& s : z) m.push_back({cityOf(s), ""});
  h_.menu(region, m, [z, set](int i) { set(z[static_cast<size_t>(i)]); });
}

// ---- storage ------------------------------------------------------------------------------------

void SystemPages::refreshStorage() {
  if (storageBusy_) return;
  storageBusy_ = true;
  struct Snap { std::vector<std::pair<StoredGame, uint64_t>> games; uint64_t free = 0, total = 0; };
  pool_.run<Snap>(
      main_,
      [games = h_.storedGames ? h_.storedGames() : std::vector<StoredGame>{}] {
        Snap s;
        for (auto& g : games) s.games.emplace_back(g, dirSize(g.dir));
        std::sort(s.games.begin(), s.games.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        std::error_code ec;
        const fs::space_info sp = fs::space(dataDir(), ec);
        if (!ec) { s.free = sp.available; s.total = sp.capacity; }
        return s;
      },
      [this](Snap s) {
        storageBusy_ = false;
        storageLoaded_ = true;
        stored_ = std::move(s.games);
        diskFree_ = s.free;
        diskTotal_ = s.total;
      });
}

float SystemPages::drawStorageHead(float y) {
  const float x0 = kMainX, w = g_.W() - kHomeM - kMainX;
  card(g_, x0, y, w, 168, 32);
  uint64_t games = 0;
  for (auto& s : stored_) games += s.second;
  g_.text(storageLoaded_ ? humanBytes(diskFree_) + " free" : "Checking storage", x0 + 34, y + 26, ui::label(34, theme::text));
  if (diskTotal_) {
    g_.text("of " + humanBytes(diskTotal_), x0 + w - 34, y + 38, ui::label(20, theme::dim, false, Align::Right));
    const float bw = w - 68, by = y + 88;
    const float used = static_cast<float>(diskTotal_ - diskFree_) / diskTotal_, gf = std::min(used, static_cast<float>(games) / diskTotal_);
    g_.rrect(x0 + 34, by, bw, 14, 7, Color(247, 241, 236, 36));
    if (used > 0) g_.rrect(x0 + 34, by, std::max(14.f, bw * used), 14, 7, Color(169, 157, 148));
    if (gf > 0) g_.rrect(x0 + 34, by, std::max(14.f, bw * gf), 14, 7, theme::magma);
    g_.circle(x0 + 41, y + 130, 6, theme::magma);
    const std::string gl = "Games " + humanBytes(games);
    g_.text(gl, x0 + 56, y + 118, ui::label(18, theme::dim, false));
    const float ox = x0 + 56 + g_.measure(gl, ui::label(18, theme::dim, false)).x + 34;
    g_.circle(ox, y + 130, 6, Color(169, 157, 148));
    const uint64_t other = diskTotal_ - diskFree_ > games ? diskTotal_ - diskFree_ - games : 0;
    g_.text("System and other " + humanBytes(other), ox + 15, y + 118, ui::label(18, theme::dim, false));
  }
  return y + 168 + 14;
}

std::vector<Option> SystemPages::storageOptions() {
  std::vector<Option> o;
  if (!storageLoaded_) return o;
  o.push_back(header(stored_.empty() ? "No games installed" : "Installed games"));
  for (auto& [g, size] : stored_) {
    Option r;
    r.label = g.name;
    r.sub = "Version " + g.version;
    r.text = size ? humanBytes(size) : "";
    r.act = [this, g = g, size = size](int) {
      h_.menu(g.name, {{"Uninstall", "Frees " + humanBytes(size) + ". Your progress stays with your account.", true, true}}, [this, g](int) {
        h_.confirm("UNINSTALL " + upper(g.name) + "?", "The game files will be removed from this console. Your progress stays with your account.", "UNINSTALL", [this, g] {
          h_.uninstall(g.slug);
          refreshStorage();
        });
      });
    };
    o.push_back(r);
  }
  return o;
}

// ---- controllers -----------------------------------------------------------------------------------

bool SystemPages::handlePads(Action a) {
  if (padTest_) return false;  // shown on the diagram, not acted on; drawPads() watches for the exit
  if (oSel_ == 1 && (a == Action::Accept || a == Action::Left || a == Action::Right)) {
    prefs().haptics = !prefs().haptics;
    if (h_.prefsChanged) h_.prefsChanged();
    h_.tick();
  } else if (a == Action::Accept) {
    if (!h_.pads || h_.pads().empty()) {
      open(SysTab::Bluetooth);
    } else {
      padTest_ = true;
      padExit_ = 0;
    }
    h_.tick();
  } else if (a == Action::Down || a == Action::Up) {
    const int s = a == Action::Down ? 1 : 0;
    if (s != oSel_) { oSel_ = s; h_.tick(); }
  }
  return false;
}

void SystemPages::drawPads(double now) {
  const float x0 = kMainX, w = g_.W() - kHomeM - kMainX;
  float y = kMainTop;
  const std::vector<Input::PadInfo> pads = h_.pads ? h_.pads() : std::vector<Input::PadInfo>{};

  // Leave the test by holding B (or by unplugging the pad).
  if (padTest_) {
    const bool hold = !pads.empty() && (pads[0].buttons & (1u << SDL_CONTROLLER_BUTTON_B));
    if (!hold) padExit_ = 0;
    else if (padExit_ == 0) padExit_ = now;
    if (pads.empty() || (hold && now - padExit_ > 1.0)) {
      padTest_ = false;
      padExit_ = 0;
    }
  }

  Option t;
  if (pads.empty()) {
    t.label = "No controller connected";
    t.sub = "Pair one over Bluetooth, or plug one into a USB port";
    t.text = "Bluetooth";
  } else {
    t.label = padTest_ ? "Testing. Press anything." : "Test controller";
    t.sub = padTest_ ? "Hold the Back button for a second to finish" : "See every button, stick and trigger respond";
  }
  ui::option(g_, t, x0, y, w, !railFocus_ && oSel_ == 0);
  y += t.height() + 8;
  Option v;
  v.kind = Option::Toggle;
  v.label = "Vibration";
  v.sub = "In Volcano OS menus. Games decide for themselves.";
  v.on = prefs().haptics;
  ui::option(g_, v, x0, y, w, !railFocus_ && oSel_ == 1);
  y += v.height() + 8;

  for (size_t i = 0; i < pads.size() && i < 4; ++i) {
    const Input::PadInfo& p = pads[i];
    const float h = i == 0 ? 480 : 76;
    if (y + h > kMainBottom + 10) break;
    card(g_, x0, y, w, h);
    ui::icon(g_, ui::Icon::Gamepad, x0 + 48, y + 38, 32, Color(158, 194, 255));
    g_.text(g_.ellipsize(p.name, ui::label(22, theme::text), w - 420), x0 + 84, y + 24, ui::label(22, theme::text));
    std::string st = p.battery < 0 ? "Connected" : "Battery " + std::string(p.battery > 90 ? "full" : p.battery > 40 ? "good" : p.battery > 10 ? "low" : "nearly empty");
    g_.text(st, x0 + w - 30, y + 26, ui::label(18, p.battery >= 0 && p.battery <= 20 ? theme::warn : theme::dim, false, Align::Right));
    if (i > 0) { y += h + 10; continue; }

    // Live diagram.
    const float cx = x0 + w / 2, cy = y + 286;
    auto down = [&](int b) { return (p.buttons & (1u << b)) != 0; };
    auto dot = [&](float dx, float dy, float r, bool on) {
      g_.circle(cx + dx, cy + dy, r, on ? theme::magma : Color(247, 241, 236, 30));
      g_.ring(cx + dx, cy + dy, r, 2, on ? Color(255, 255, 255) : theme::line);
    };
    auto bar = [&](float dx, float dy, float bw, float bh, bool on) {
      g_.rrect(cx + dx - bw / 2, cy + dy - bh / 2, bw, bh, std::min(bw, bh) / 2.4f, on ? theme::magma : Color(247, 241, 236, 30));
    };
    g_.rrectLine(cx - 290, cy - 120, 580, 240, 110, 2.5f, Color(247, 241, 236, 60));
    auto stick = [&](float dx, float sx, float sy, bool press) {
      g_.ring(cx + dx, cy + 62, 46, 2.5f, theme::line);
      g_.circle(cx + dx + sx * 26, cy + 62 + sy * 26, 27, press ? theme::magma : std::hypot(sx, sy) > 0.2f ? theme::ember : Color(120, 108, 100));
    };
    stick(-95, p.lx, p.ly, down(SDL_CONTROLLER_BUTTON_LEFTSTICK));
    stick(95, p.rx, p.ry, down(SDL_CONTROLLER_BUTTON_RIGHTSTICK));
    bar(-195, -62, 28, 40, down(SDL_CONTROLLER_BUTTON_DPAD_UP));
    bar(-195, 14, 28, 40, down(SDL_CONTROLLER_BUTTON_DPAD_DOWN));
    bar(-233, -24, 40, 28, down(SDL_CONTROLLER_BUTTON_DPAD_LEFT));
    bar(-157, -24, 40, 28, down(SDL_CONTROLLER_BUTTON_DPAD_RIGHT));
    dot(195, -64, 21, down(SDL_CONTROLLER_BUTTON_Y));
    dot(195, 16, 21, down(SDL_CONTROLLER_BUTTON_A));
    dot(155, -24, 21, down(SDL_CONTROLLER_BUTTON_X));
    dot(235, -24, 21, down(SDL_CONTROLLER_BUTTON_B));
    dot(-55, -44, 13, down(SDL_CONTROLLER_BUTTON_BACK));
    dot(55, -44, 13, down(SDL_CONTROLLER_BUTTON_START));
    dot(0, -44, 19, down(SDL_CONTROLLER_BUTTON_GUIDE));
    bar(-195, -146, 150, 24, down(SDL_CONTROLLER_BUTTON_LEFTSHOULDER));
    bar(195, -146, 150, 24, down(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER));
    ui::progressBar(g_, cx - 270, cy - 190, 150, 14, p.lt, theme::magma, Color(247, 241, 236, 36));
    ui::progressBar(g_, cx + 120, cy - 190, 150, 14, p.rt, theme::magma, Color(247, 241, 236, 36));
    if (padTest_ && padExit_ > 0) ui::progressBar(g_, cx - 100, cy + 160, 200, 8, static_cast<float>(now - padExit_), theme::ember);
    y += h + 10;
  }

  if (y + 60 < kMainBottom) {
    const std::string menuTip = "Hold Start and Select together during a game to open the Volcano OS menu.";
    g_.text(g_.ellipsize(menuTip, ui::label(18, theme::faint, false), w - 16), x0 + 8, y + 12, ui::label(18, theme::faint, false));
  }
}

// ---- system ----------------------------------------------------------------------------------------

void SystemPages::refreshStatus() {
  lastStatus_ = nowSeconds();
  struct Snap { NetStatus net; SysStats sys; };
  pool_.run<Snap>(main_, [this] { return Snap{net_.status(), sys_.stats()}; }, [this](Snap s) {
    st_ = s.net;
    stats_ = s.sys;
    stLoaded_ = true;
  });
}

// 0 restart, 1 shut down, 2 quit to desktop, 3 reset.
std::vector<int> SystemPages::powerButtons() const {
  if (h_.quit) return {0, 1, 2, 3};
  return {0, 1, 3};
}

bool SystemPages::handleAbout(Action a) {
  const std::vector<int> buttons = powerButtons();
  const int kButtons = static_cast<int>(buttons.size());
  if (a == Action::Left || a == Action::Right || a == Action::Up || a == Action::Down) {
    int s = aSel_;
    if (a == Action::Up) s = canUpdate() ? kUpdate : 0;
    else if (a == Action::Down) s = std::max(0, aSel_);
    else if (aSel_ != kUpdate) s = std::max(0, std::min(kButtons - 1, aSel_ + (a == Action::Right ? 1 : -1)));
    if (s != aSel_) {
      aSel_ = s;
      h_.tick();
    }
    return false;
  }
  if (a != Action::Accept) return false;
  if (aSel_ == kUpdate) {
    updateButton();
    return false;
  }
  const int id = buttons[static_cast<size_t>(std::min(aSel_, kButtons - 1))];
  if (id == 2) {
    if (h_.quit) h_.quit();
    return false;
  }
  if (id == 3) {
    h_.confirm("RESET THIS CONSOLE?",
               "Signs out, uninstalls every game and puts all settings back to how they started. Wi-Fi and Bluetooth stay set up, and your account keeps its library and progress.",
               "RESET", [this] { h_.resetConsole(); });
    return false;
  }
  if (!net_.canPower()) return false;
  const bool reboot = id == 0;
  h_.confirm(reboot ? "RESTART THE CONSOLE?" : "SHUT DOWN THE CONSOLE?",
             reboot ? "Any running game will be closed." : "Wait for the light to stop blinking before you unplug it.",
             reboot ? "RESTART" : "SHUT DOWN", [this, reboot] {
               pool_.run<NetOp>(main_, [this, reboot] { return net_.power(reboot); }, [this](NetOp r) {
                 if (!r.ok) bad(r.error);
               });
             });
  return false;
}

// What a release says about itself, short enough for a line in a menu: its first line of plain text.
static std::string releaseLine(const SystemRelease& r) {
  for (const std::string& l : lines(r.notes)) {
    std::string t;
    for (char c : trim(l))
      if (c != '*' && c != '`') t += c;
    t = trim(t);
    if (t.rfind("- ", 0) == 0) t = t.substr(2);
    if (!t.empty() && t[0] != '#' && l.find("](") == std::string::npos && l.find("://") == std::string::npos) return t;
  }
  return {};
}

void SystemPages::updateButton() {
  Updater& u = *h_.updater;
  const SystemRelease r = u.available();
  const std::string size = r.size ? humanBytes(r.size) + " to download" : "";
  auto go = [this] {
    h_.updater->download([this](bool done) {
      if (done) ok("The update is ready. Restart to use it.");
      else if (!h_.updater->error().empty()) bad(h_.updater->error());
    });
  };
  auto check = [this] {
    h_.updater->check([this](bool worked) {
      if (!worked) return bad(h_.updater->error());
      if (!h_.updater->available() && !h_.updater->needsImage()) ok("Volcano OS is up to date");  // otherwise the page says so
    });
  };
  // Running an update, so there is a version in the card image to go back to.
  auto back = [this] {
    h_.confirm("GO BACK TO THE CARD'S OWN VERSION?", "Restarts as the version this card was flashed with. Your games, apps and settings stay, and you can update again later.", "GO BACK", [this] {
      if (h_.updater->useBuiltIn()) h_.restartUpdated();
      else bad("That didn't work. Try again.");
    });
  };
  switch (u.state()) {
    case Updater::State::Checking: return;
    case Updater::State::Downloading:
      return h_.menu("Updating Volcano OS", {{"Keep going", ""}, {"Stop the download", "", true, true}}, [this](int i) {
        if (i == 1) h_.updater->cancel();
      });
    case Updater::State::Ready:
      return h_.menu("Volcano OS " + r.version + " is ready", {{"Restart now", "It takes a few seconds"}, {"Later", "It's used from the next start on"}}, [this](int i) {
        if (i == 0) h_.restartUpdated();
      });
    case Updater::State::Idle: break;
  }
  if (!r && !u.fromUpdate()) return check();
  std::vector<ui::MenuChoice> m = {{"Check for updates", ""}};
  if (r) {
    const std::string what = releaseLine(r);
    m[0] = {"Install it", size + (size.empty() || what.empty() ? "" : "  \xC2\xB7  ") + what};
  }
  if (u.fromUpdate()) m.push_back({"Go back to the card's own version", ""});
  h_.menu(r ? "Volcano OS " + r.version : "Volcano OS " VOS_VERSION, m, [r, go, check, back](int i) {
    if (i == 1) return back();
    r ? go() : check();
  });
}

void SystemPages::drawUpdateButton(float x, float y, float w, float h, double now) {
  const Updater& u = *h_.updater;
  const bool on = !railFocus_ && aSel_ == kUpdate, offer = u.available() && u.state() != Updater::State::Downloading;
  g_.rrect(x, y, w, h, h / 2, offer ? theme::magma : Color(255, 244, 236, on ? 23 : 10));
  if (on) ui::focusRing(g_, x, y, w, h, h / 2);
  else if (!offer) g_.rrectLine(x, y, w, h, h / 2, 1.2f, theme::line);
  std::string s = "Check for updates";
  switch (u.state()) {
    case Updater::State::Checking: s = "Checking"; break;
    case Updater::State::Downloading: {
      const int pc = static_cast<int>(u.progress() * 100);
      s = pc >= 100 ? "Checking the download" : "Downloading " + std::to_string(pc) + "%";
      break;
    }
    case Updater::State::Ready: s = "Restart to update"; break;
    case Updater::State::Idle:
      if (u.available()) s = "Install " + u.available().version;
      break;
  }
  const Color c = offer ? Color(255, 255, 255) : theme::text;
  const TextStyle t = ui::label(20, c, true, Align::Center);
  s = g_.ellipsize(s, t, w - 72);
  g_.text(s, x + w / 2, y + h / 2 - g_.measure(s, t).y / 2, t);
  if (u.state() == Updater::State::Checking || u.state() == Updater::State::Downloading) ui::spinner(g_, x + 30, y + h / 2, 9, now);
}

void SystemPages::drawAbout(double now, PadStyle st) {
  (void)st;
  const float x0 = kMainX, w = g_.W() - kHomeM - kMainX;
  float y = kMainTop;
  card(g_, x0, y, w, 150, 32);
  const float lw = g_.logo(x0 + 34 + 48, y + 75, 76);
  const float tx = x0 + 34 + std::max(lw, 96.f) + 28;
  g_.text("Volcano OS", tx, y + 32, ui::label(34, theme::text));
  std::string about = "Version " VOS_VERSION;
  if (!stats_.model.empty()) about += "  \xC2\xB7  " + stats_.model;
  const float ubw = canUpdate() ? 320 : 0;
  if (ubw > 0) drawUpdateButton(x0 + w - 34 - ubw, y + 43, ubw, 64, now);
  g_.text(g_.ellipsize(about, ui::label(20, theme::dim, false), w - (tx - x0) - 34 - (ubw > 0 ? ubw + 24 : 0)), tx, y + 84, ui::label(20, theme::dim, false));
  y += 150 + 16;

  const float gap = 14, cw = (w - 2 * gap) / 3;
  int k = 0;
  auto cell = [&](const char* name, const std::string& v, Color c = theme::text) {
    const float cx = x0 + (k % 3) * (cw + gap), cy = y + (k / 3) * (98 + gap);
    g_.rrect(cx, cy, cw, 98, 24, Color(255, 244, 236, 10));
    g_.text(name, cx + 26, cy + 18, ui::label(17, theme::faint, false));
    g_.text(g_.ellipsize(v, ui::label(23, c), cw - 52), cx + 26, cy + 50, ui::label(23, c));
    ++k;
  };
  const std::string ip = !st_.wiredIp.empty() ? st_.wiredIp : st_.wifiIp;
  // Joined to a network is not the same as getting an answer over it.
  const bool answers = !h_.reachable || h_.reachable();
  cell("Network", st_.online ? (!answers ? "Can't reach Zonto" : st_.wiredConnected ? "Ethernet" : st_.ssid) : st_.supported ? "Offline" : "Managed by this computer",
       !st_.online ? theme::text : answers ? theme::ok : theme::warn);
  cell("IP address", ip.empty() ? "-" : ip);
  char b[64];
  std::snprintf(b, sizeof b, "%.0f\xC2\xB0""C", stats_.cpuTemp);
  std::string temp = stats_.cpuTemp < 0 ? "-" : b;
  if (stats_.fanRpm >= 0) temp += stats_.fanRpm == 0 ? ", fan resting" : ", fan " + std::to_string(stats_.fanRpm) + " rpm";
  cell("Temperature", temp, stats_.cpuTemp >= 80 ? theme::err : stats_.cpuTemp >= 70 ? theme::warn : theme::text);
  cell("Memory", stats_.memTotal ? humanBytes(stats_.memUsed) + " of " + humanBytes(stats_.memTotal) : "-");
  cell("On for", uptimeText(stats_.uptime));
  const PowerState& p = stats_.power;
  const bool weak = p.low || stats_.powerDropped || p.weakSupply();
  std::string supply = !p.pi ? "-" : p.low ? "Too low now" : weak ? "Too weak" : "Good";
  if (p.supplyMa > 0) {
    std::snprintf(b, sizeof b, " (%.3g A)", p.supplyMa / 1000.0);
    supply += b;
  }
  cell("Power supply", supply, p.low ? theme::err : weak ? theme::warn : theme::text);
  y += 2 * (98 + gap);
  if (weak) {
    const std::string tip = "Use a " + supplyAdvice(stats_.model) + " supply. A weak one slows the console down and can corrupt saves.";
    g_.text(g_.ellipsize(tip, ui::label(18, theme::warn, false), w - 16), x0 + 8, y, ui::label(18, theme::warn, false));
  }
  else if (canUpdate() && h_.updater->needsImage()) {
    const std::string tip = "Volcano OS " + h_.updater->needsImage().version + " is out, but needs the card to be flashed again. See github.com/Nikorag/VolcanoOS.";
    g_.text(g_.ellipsize(tip, ui::label(18, theme::warn, false), w - 16), x0 + 8, y, ui::label(18, theme::warn, false));
  }
  else
    g_.text(g_.ellipsize("Data folder: " + dataDir().string(), ui::label(18, theme::faint, false), w - 16), x0 + 8, y, ui::label(18, theme::faint, false));
  y += 44;

  g_.text("Power", x0 + 8, y, ui::label(20, theme::dim));
  y += 38;
  const bool can = net_.canPower();
  static const char* titles[4] = {"Restart", "Shut down", "Quit to desktop", "Reset console"};
  static const ui::Icon icons[4] = {ui::Icon::Restart, ui::Icon::Power, ui::Icon::Quit, ui::Icon::Trash};
  const std::vector<int> buttons = powerButtons();
  const int n = static_cast<int>(buttons.size());
  const float bw = (w - (n - 1) * gap) / n;
  for (int k = 0; k < n; ++k) {
    const int i = buttons[static_cast<size_t>(k)];
    const float bx = x0 + k * (bw + gap);
    const bool on = !railFocus_ && aSel_ == k, usable = i >= 2 || can;
    g_.rrect(bx, y, bw, 118, 28, Color(255, 244, 236, on ? 23 : 10));
    if (on) ui::focusRing(g_, bx, y, bw, 118, 28);
    else g_.rrectLine(bx, y, bw, 118, 28, 1.2f, theme::line);
    const Color c = !usable ? theme::faint : i == 3 ? theme::err : theme::text;
    ui::icon(g_, icons[i], bx + bw / 2, y + 42, 30, c);
    g_.text(g_.ellipsize(titles[i], ui::label(20, c), bw - 20), bx + bw / 2, y + 74, ui::label(20, c, true, Align::Center));
  }
  if (!can) g_.text("Restart and shut down aren't available on this system.", x0 + 8, y + 118 + 16, ui::label(18, theme::faint, false));
}

}  // namespace vos
