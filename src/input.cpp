#include "input.hpp"

#include <cmath>
#include <cstdlib>

#ifdef __linux__
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

#include "util.hpp"

namespace vos {

namespace {
constexpr float kStickOn = 0.55f;
constexpr float kStickOff = 0.35f;
constexpr double kRepeatFirst = 0.38;
constexpr double kRepeatRate = 0.105;
}  // namespace

void Input::init() {
  // Keep Home working while a game has focus, whatever the environment says.
  SDL_SetHintWithPriority(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1", SDL_HINT_OVERRIDE);
#ifdef __linux__
  // Read controllers through the kernel (/dev/input), as games do, and not through hidraw: only there can they be
  // kept from the game while the menu is up (see applyExclusive).
  SDL_SetHintWithPriority(SDL_HINT_JOYSTICK_HIDAPI, "0", SDL_HINT_DEFAULT);
#endif
  SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "1");
  if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER | SDL_INIT_HAPTIC) != 0) logf("controllers: %s", SDL_GetError());
  SDL_AddEventWatch(onSdlEvent, this);

  // Optional community mapping database next to the binary or in the data dir.
  for (const fs::path& p : {assetDir() / "gamecontrollerdb.txt", dataDir() / "gamecontrollerdb.txt"}) {
    std::error_code ec;
    if (fs::exists(p, ec)) SDL_GameControllerAddMappingsFromFile(p.string().c_str());
  }
  for (int i = 0; i < SDL_NumJoysticks(); ++i)
    if (SDL_IsGameController(i)) openPad(i);
  startKeyWatcher();
#ifdef __linux__
  padThread_ = std::thread([this] {
    while (!padStop_) {
      const bool on = padWatch_;
      if (on) {
        SDL_JoystickUpdate();  // locks against the main thread doing the same
        chordPoll();
        applyExclusive();  // here too, so that a menu slow to open doesn't let the next press through to the game
      }
      SDL_Delay(on ? 12 : 100);
    }
  });
#endif
}

int SDLCALL Input::onSdlEvent(void* self, SDL_Event* e) {
  Input& in = *static_cast<Input*>(self);
  if (e->type == SDL_CONTROLLERDEVICEREMOVED) {
    std::lock_guard<std::mutex> l(in.chordM_);
    in.chord_.forget(e->cdevice.which);
    return 0;
  }
  if (e->type != SDL_CONTROLLERBUTTONDOWN && e->type != SDL_CONTROLLERBUTTONUP) return 0;
  const bool start = e->cbutton.button == SDL_CONTROLLER_BUTTON_START;
  if (!start && e->cbutton.button != SDL_CONTROLLER_BUTTON_BACK) return 0;
  std::lock_guard<std::mutex> l(in.chordM_);
  switch (in.chord_.button(e->cbutton.which, start ? HomeChord::Button::Start : HomeChord::Button::Select,
                           e->type == SDL_CONTROLLERBUTTONDOWN, e->cbutton.timestamp / 1000.0)) {
    case HomeChord::Result::StartTap: in.chordQ_.push_back(Action::Start); break;
    case HomeChord::Result::SelectTap: in.chordQ_.push_back(Action::Select); break;
    case HomeChord::Result::Home: in.chordQ_.push_back(Action::Home); break;
    default: break;
  }
  return 0;
}

void Input::chordPoll() {
  std::lock_guard<std::mutex> l(chordM_);
  if (chord_.poll(SDL_GetTicks() / 1000.0)) chordQ_.push_back(Action::Home);
}

#ifdef __linux__
void Input::startKeyWatcher() {
  keyStop_ = false;
  keyThread_ = std::thread([this] { keyWatcherMain(); });
}

void Input::stopKeyWatcher() {
  keyStop_ = true;
  if (keyThread_.joinable()) keyThread_.join();
}

void Input::keyWatcherMain() {
  std::vector<int> fds;
  double lastScan = -10;
  auto monotonic = [] { return static_cast<double>(SDL_GetTicks64()) / 1000.0; };
  auto testBit = [](const unsigned char* bits, int n) { return (bits[n / 8] >> (n % 8)) & 1; };
  while (!keyStop_) {
    // (Re)scan for keyboards every few seconds so hot-plugged ones work: any event device that
    // reports an Enter key and F10 is a keyboard (not a mouse, pad or power button).
    const double t = monotonic();
    if (t - lastScan > 3.0) {
      lastScan = t;
      for (int fd : fds) ::close(fd);
      fds.clear();
      if (DIR* d = opendir("/dev/input")) {
        while (dirent* de = readdir(d)) {
          if (std::string(de->d_name).rfind("event", 0) != 0) continue;
          int fd = ::open((std::string("/dev/input/") + de->d_name).c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
          if (fd < 0) continue;
          unsigned char keys[KEY_MAX / 8 + 1] = {};
          if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys) >= 0 && testBit(keys, KEY_ENTER) && testBit(keys, KEY_F10))
            fds.push_back(fd);
          else
            ::close(fd);
        }
        closedir(d);
      }
    }
    if (fds.empty()) {
      SDL_Delay(500);
      continue;
    }
    std::vector<pollfd> pfds;
    for (int fd : fds) pfds.push_back({fd, POLLIN, 0});
    if (::poll(pfds.data(), pfds.size(), 250) <= 0) continue;
    for (auto& p : pfds) {
      if (p.revents & (POLLERR | POLLHUP | POLLNVAL)) {
        lastScan = -10;  // a keyboard went away: rescan
        continue;
      }
      if (!(p.revents & POLLIN)) continue;
      input_event ev;
      while (::read(p.fd, &ev, sizeof ev) == static_cast<ssize_t>(sizeof ev)) {
        // value 1 = key down (2 is auto-repeat). Only while the launcher has asked for it.
        if (ev.type == EV_KEY && ev.code == KEY_F10 && ev.value == 1 && bgArmed_) ++bgHome_;
      }
    }
  }
  for (int fd : fds) ::close(fd);
}
#else
void Input::startKeyWatcher() {}
void Input::stopKeyWatcher() {}
void Input::keyWatcherMain() {}
#endif

void Input::shutdown() {
  stopKeyWatcher();
  padStop_ = true;
  if (padThread_.joinable()) padThread_.join();
  SDL_DelEventWatch(onSdlEvent, this);
  if (virtual_) scriptPad("unplug");
  for (auto& [id, pad] : pads_) SDL_GameControllerClose(pad);
  pads_.clear();
}

void Input::openPad(int index) {
  SDL_GameController* pad = SDL_GameControllerOpen(index);
  if (!pad) return;
  SDL_JoystickID id = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad));
  if (pads_.count(id)) {
    SDL_GameControllerClose(pad);
    return;
  }
  {
    std::lock_guard<std::mutex> l(padsM_);
    pads_[id] = pad;
  }
  const char* path = nullptr;
#if SDL_VERSION_ATLEAST(2, 24, 0)
  path = SDL_GameControllerPath(pad);
#endif
  const char* name = SDL_GameControllerName(pad);
  logf("controller connected: %s [%04x:%04x] %s", name ? name : "?", SDL_GameControllerGetVendor(pad),
       SDL_GameControllerGetProduct(pad), path ? path : "");
  refreshStyle();
}

void Input::closePad(SDL_JoystickID id) {
  auto it = pads_.find(id);
  if (it == pads_.end()) return;
  logf("controller gone");
  {
    std::lock_guard<std::mutex> l(padsM_);
    SDL_GameControllerClose(it->second);
    pads_.erase(it);
  }
  for (auto& d : dir_) d.down = false;
  axisX_ = axisY_ = 0;
  refreshStyle();
}

static PadStyle styleOf(SDL_GameController* pad) {
  switch (SDL_GameControllerGetType(pad)) {
    case SDL_CONTROLLER_TYPE_PS3:
    case SDL_CONTROLLER_TYPE_PS4:
    case SDL_CONTROLLER_TYPE_PS5: return PadStyle::PlayStation;
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return PadStyle::Nintendo;
    default: return PadStyle::Xbox;
  }
}

void Input::refreshStyle() { style_ = pads_.empty() ? PadStyle::Keyboard : styleOf(pads_.begin()->second); }

std::vector<Input::PadInfo> Input::pads() const {
  std::vector<PadInfo> out;
  for (auto& [id, pad] : pads_) {
    PadInfo p;
    const char* n = SDL_GameControllerName(pad);
    p.name = n ? n : "Controller";
    p.style = styleOf(pad);
    switch (SDL_JoystickCurrentPowerLevel(SDL_GameControllerGetJoystick(pad))) {
      case SDL_JOYSTICK_POWER_EMPTY: p.wireless = true; p.battery = 5; break;
      case SDL_JOYSTICK_POWER_LOW: p.wireless = true; p.battery = 20; break;
      case SDL_JOYSTICK_POWER_MEDIUM: p.wireless = true; p.battery = 60; break;
      case SDL_JOYSTICK_POWER_FULL: p.wireless = true; p.battery = 100; break;
      default: break;
    }
    for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX && b < 32; ++b)
      if (SDL_GameControllerGetButton(pad, static_cast<SDL_GameControllerButton>(b))) p.buttons |= 1u << b;
    auto axis = [pad = pad](SDL_GameControllerAxis a) { return SDL_GameControllerGetAxis(pad, a) / 32767.f; };
    p.lx = axis(SDL_CONTROLLER_AXIS_LEFTX);
    p.ly = axis(SDL_CONTROLLER_AXIS_LEFTY);
    p.rx = axis(SDL_CONTROLLER_AXIS_RIGHTX);
    p.ry = axis(SDL_CONTROLLER_AXIS_RIGHTY);
    p.lt = axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT);
    p.rt = axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
    out.push_back(std::move(p));
  }
  return out;
}

bool Input::scriptPad(const std::string& step) {
#if SDL_VERSION_ATLEAST(2, 0, 14)
  if (!virtual_) {
    virtualIndex_ = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER, SDL_CONTROLLER_AXIS_MAX, SDL_CONTROLLER_BUTTON_MAX, 0);
    if (virtualIndex_ < 0 || !(virtual_ = SDL_JoystickOpen(virtualIndex_))) {
      logf("virtual controller: %s", SDL_GetError());
      return false;
    }
    SDL_JoystickSetVirtualAxis(virtual_, SDL_CONTROLLER_AXIS_TRIGGERLEFT, -32768);  // raw triggers rest at the bottom
    SDL_JoystickSetVirtualAxis(virtual_, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, -32768);
  }
  if (step == "unplug") {
    SDL_JoystickClose(virtual_);
    virtual_ = nullptr;
    return SDL_JoystickDetachVirtual(virtualIndex_) == 0;
  }
  if (const size_t eq = step.find('='); eq != std::string::npos) {
    const SDL_GameControllerAxis ax = SDL_GameControllerGetAxisFromString(step.substr(0, eq).c_str());
    if (ax == SDL_CONTROLLER_AXIS_INVALID) return false;
    double v = std::atof(step.c_str() + eq + 1);
    if (ax == SDL_CONTROLLER_AXIS_TRIGGERLEFT || ax == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) v = v * 2 - 1;
    return SDL_JoystickSetVirtualAxis(virtual_, ax, static_cast<Sint16>(std::max(-1.0, std::min(1.0, v)) * 32767)) == 0;
  }
  if (step.size() < 2 || (step[0] != '+' && step[0] != '-')) return step == "plug";
  const SDL_GameControllerButton b = SDL_GameControllerGetButtonFromString(step.c_str() + 1);
  return b != SDL_CONTROLLER_BUTTON_INVALID && SDL_JoystickSetVirtualButton(virtual_, b, step[0] == '+') == 0;
#else
  (void)step;
  return false;
#endif
}

void Input::press(Action a, double now) {
  q_.push_back(a);
  lastActivity_ = now;
}

void Input::setDir(int idx, bool down, double now) {
  Held& h = dir_[idx];
  if (down && !h.down) {
    h.down = true;
    h.next = now + kRepeatFirst;
    press(static_cast<Action>(idx), now);
  } else if (!down) {
    h.down = false;
  }
}

// One press per pull: the axis reports many values on the way down.
void Input::trigger(int i, float v, Action a, double now) {
  if (v > 0.6f && !trigDown_[i]) {
    trigDown_[i] = true;
    press(a, now);
  } else if (v < 0.4f) {
    trigDown_[i] = false;
  }
}

bool Input::handle(const SDL_Event& e) {
  double now = nowSeconds();
  switch (e.type) {
    case SDL_CONTROLLERDEVICEADDED:
      openPad(e.cdevice.which);
      return true;
    case SDL_CONTROLLERDEVICEREMOVED:
      closePad(e.cdevice.which);
      return true;

    case SDL_CONTROLLERBUTTONDOWN: {
      switch (e.cbutton.button) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP: setDir(0, true, now); break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: setDir(1, true, now); break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: setDir(2, true, now); break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: setDir(3, true, now); break;
        case SDL_CONTROLLER_BUTTON_A: press(Action::Accept, now); break;
        case SDL_CONTROLLER_BUTTON_B: press(Action::Back, now); break;
        case SDL_CONTROLLER_BUTTON_X: press(Action::X, now); break;
        case SDL_CONTROLLER_BUTTON_Y: press(Action::Y, now); break;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: press(Action::LB, now); break;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: press(Action::RB, now); break;
        case SDL_CONTROLLER_BUTTON_GUIDE:
          if (!guideReserved_) press(Action::Home, now);
          break;
        default: break;  // Start and Select: see onSdlEvent
      }
      if (style_ == PadStyle::Keyboard) refreshStyle();
      return true;
    }
    case SDL_CONTROLLERBUTTONUP: {
      switch (e.cbutton.button) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP: setDir(0, false, now); break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: setDir(1, false, now); break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: setDir(2, false, now); break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: setDir(3, false, now); break;
        default: break;
      }
      return true;
    }
    case SDL_CONTROLLERAXISMOTION: {
      float v = e.caxis.value / 32767.f;
      if (e.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX) axisX_ = v;
      else if (e.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY) axisY_ = v;
      else if (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT) trigger(0, v, Action::LB, now);
      else if (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) trigger(1, v, Action::RB, now);
      return true;
    }

    case SDL_KEYDOWN: {
      style_ = pads_.empty() ? PadStyle::Keyboard : style_;
      bool repeat = e.key.repeat != 0;
      switch (e.key.keysym.sym) {
        case SDLK_UP: case SDLK_w: press(Action::Up, now); return true;
        case SDLK_DOWN: case SDLK_s: press(Action::Down, now); return true;
        case SDLK_LEFT: case SDLK_a: press(Action::Left, now); return true;
        case SDLK_RIGHT: case SDLK_d: press(Action::Right, now); return true;
        default: break;
      }
      if (repeat) return true;
      switch (e.key.keysym.sym) {
        case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE: press(Action::Accept, now); return true;
        case SDLK_ESCAPE: case SDLK_BACKSPACE: press(Action::Back, now); return true;
        case SDLK_x: press(Action::X, now); return true;
        case SDLK_y: case SDLK_r: case SDLK_F5: press(Action::Y, now); return true;
        case SDLK_q: case SDLK_PAGEUP: press(Action::LB, now); return true;
        case SDLK_e: case SDLK_PAGEDOWN: press(Action::RB, now); return true;
        case SDLK_TAB: case SDLK_m: press(Action::Start, now); return true;
        case SDLK_F10: case SDLK_HOME: press(Action::Home, now); return true;
        default: return false;
      }
    }
    default:
      return false;
  }
}

// SDL has each controller's /dev/input/event* open; grabbing that same descriptor makes us its only reader.
// (Controllers SDL drives through hidraw instead can't be grabbed, which is why init() asks it not to.)
void Input::applyExclusive() {
#if defined(__linux__) && SDL_VERSION_ATLEAST(2, 24, 0)
  std::lock_guard<std::mutex> l(padsM_);
  if (wantExclusive_ == exclusive_) return;
  for (auto& [id, pad] : pads_)
    for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; ++b)
      if (SDL_GameControllerGetButton(pad, static_cast<SDL_GameControllerButton>(b))) return;
  std::vector<std::string> paths;
  for (auto& [id, pad] : pads_)
    if (const char* p = SDL_GameControllerPath(pad)) paths.push_back(p);
  const bool on = wantExclusive_;
  int grabbed = 0;
  if (DIR* d = opendir("/proc/self/fd")) {
    while (dirent* e = readdir(d)) {
      char target[256];
      const ssize_t n = readlinkat(dirfd(d), e->d_name, target, sizeof target - 1);
      if (n <= 0) continue;
      target[n] = 0;
      for (auto& p : paths)
        if (p == target && ioctl(std::atoi(e->d_name), EVIOCGRAB, on ? 1 : 0) == 0) ++grabbed;
    }
    closedir(d);
  }
  exclusive_ = on;
  logf("controllers %s (%d)", exclusive_ ? "held for the menu" : "shared with the game again", grabbed);
#endif
}

void Input::update(double now) {
  now_ = now;
  applyExclusive();
  if (bgHome_.exchange(0) > 0 && bgArmed_) press(Action::Home, now);
  // Left stick -> directions, with hysteresis (on at 0.55, off at 0.35) so a
  // wobble around the threshold doesn't double-fire. A stick direction shares
  // the repeat slot with the dpad; the first to arrive owns the timer.
  struct Dir { int idx; bool on; bool off; };
  const Dir d[4] = {
      {0, axisY_ < -kStickOn, axisY_ > -kStickOff},
      {1, axisY_ > kStickOn, axisY_ < kStickOff},
      {2, axisX_ < -kStickOn, axisX_ > -kStickOff},
      {3, axisX_ > kStickOn, axisX_ < kStickOff},
  };
  for (const auto& x : d) {
    if (x.on && !stickDown_[x.idx]) {
      stickDown_[x.idx] = true;
      if (!dir_[x.idx].down) setDir(x.idx, true, now);
    } else if (x.off && stickDown_[x.idx]) {
      stickDown_[x.idx] = false;
      setDir(x.idx, false, now);
    }
  }
  // Auto-repeat for anything held.
  for (int i = 0; i < 4; ++i) {
    Held& h = dir_[i];
    if (h.down && now >= h.next) {
      h.next = now + kRepeatRate;
      press(static_cast<Action>(i), now);
    }
  }
  // Start + Select held together = Home, for pads whose Guide button the OS eats.
  chordPoll();
  std::deque<Action> chord;
  {
    std::lock_guard<std::mutex> l(chordM_);
    chord.swap(chordQ_);
  }
  for (Action a : chord) press(a, now);
}

bool Input::poll(Action& out) {
  if (q_.empty()) return false;
  out = q_.front();
  q_.pop_front();
  return true;
}

void Input::tick(float strength, int ms) {
  if (onTick) onTick(strength);
  if (!haptics_) return;
  for (auto& [id, pad] : pads_) {
    Uint16 s = static_cast<Uint16>(std::fmin(1.f, std::fmax(0.f, strength)) * 65535);
    SDL_GameControllerRumble(pad, s, s, static_cast<Uint32>(ms));
  }
}

}  // namespace vos
