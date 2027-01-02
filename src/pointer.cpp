#include "pointer.hpp"

#include <algorithm>
#include <cmath>

#include "util.hpp"

#ifdef __linux__
#include <fcntl.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#endif

namespace vos {

namespace {

constexpr float kDead = 0.16f;
[[maybe_unused]] constexpr float kMove = 750.f;     // a second, with the stick all the way over; the system nearly doubles it
[[maybe_unused]] constexpr float kScroll = 2200.f;  // 120 = one notch of a mouse wheel

}  // namespace

float Pointer::curve(float d) {
  d = std::min(1.f, std::fabs(d));
  if (d <= kDead) return 0;
  const float t = (d - kDead) / (1 - kDead);
  return 0.06f * t + 0.94f * t * t * t;
}

Input::PadInfo Pointer::merge(const std::vector<Input::PadInfo>& pads) {
  Input::PadInfo out;
  auto stick = [](float& x, float& y, float nx, float ny) {
    if (std::hypot(nx, ny) > std::hypot(x, y)) { x = nx; y = ny; }
  };
  for (auto& p : pads) {
    out.buttons |= p.buttons;
    stick(out.lx, out.ly, p.lx, p.ly);
    stick(out.rx, out.ry, p.rx, p.ry);
  }
  return out;
}

Pointer::~Pointer() {
  close();
#ifdef __linux__
  if (keys_ >= 0) ::close(keys_);
#endif
}

#ifdef __linux__

namespace {

struct Arrow { int button, code; };
constexpr Arrow kArrows[] = {{SDL_CONTROLLER_BUTTON_DPAD_UP, KEY_UP}, {SDL_CONTROLLER_BUTTON_DPAD_DOWN, KEY_DOWN},
                             {SDL_CONTROLLER_BUTTON_DPAD_LEFT, KEY_LEFT}, {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, KEY_RIGHT},
                             {SDL_CONTROLLER_BUTTON_Y, KEY_SPACE}};

void emit(int fd, int type, int code, int value) {
  input_event e{};
  e.type = static_cast<__u16>(type);
  e.code = static_cast<__u16>(code);
  e.value = value;
  if (write(fd, &e, sizeof e) != static_cast<ssize_t>(sizeof e)) {}  // full or gone: the next one will do
}

int device(const char* name, std::initializer_list<int> keys, std::initializer_list<int> axes) {
  const int fd = ::open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    logf("pointer: /dev/uinput: %s", std::strerror(errno));
    return -1;
  }
  ioctl(fd, UI_SET_EVBIT, EV_KEY);
  for (int k : keys) ioctl(fd, UI_SET_KEYBIT, k);
  if (axes.size()) ioctl(fd, UI_SET_EVBIT, EV_REL);
  for (int a : axes) ioctl(fd, UI_SET_RELBIT, a);
  uinput_setup s{};
  s.id.bustype = BUS_VIRTUAL;
  s.id.vendor = 0x5a56;
  s.id.product = axes.size() ? 1 : 2;
  std::snprintf(s.name, sizeof s.name, "%s", name);
  if (ioctl(fd, UI_DEV_SETUP, &s) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
    logf("pointer: could not create '%s': %s", name, std::strerror(errno));
    ::close(fd);
    return -1;
  }
  return fd;
}

}  // namespace

bool Pointer::possible() { return access("/dev/uinput", W_OK) == 0; }

bool Pointer::open(Back back) {
  back_ = back;
  if (mouse_ >= 0) return true;
  // No Enter or F10 here: a device with both is taken for a real keyboard (see Input::keyWatcherMain).
  if (keys_ < 0) keys_ = device("Volcano OS keys", {KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_SPACE, KEY_ESC, KEY_LEFTALT}, {});
  if (keys_ < 0) return false;
  mouse_ = device("Volcano OS pointer", {BTN_LEFT, BTN_RIGHT, BTN_MIDDLE}, {REL_X, REL_Y, REL_WHEEL, REL_HWHEEL, REL_WHEEL_HI_RES, REL_HWHEEL_HI_RES});
  held_ = 0;
  last_ = 0;
  restX_ = restY_ = restV_ = restH_ = 0;
  return mouse_ >= 0;
}

void Pointer::close() {
  if (mouse_ < 0) return;
  release();
  ::close(mouse_);
  mouse_ = -1;
}

void Pointer::key(int code) {
  const bool alt = code == KEY_LEFT;  // Alt + Left
  if (alt) emit(keys_, EV_KEY, KEY_LEFTALT, 1);
  emit(keys_, EV_KEY, code, 1);
  emit(keys_, EV_SYN, SYN_REPORT, 0);
  emit(keys_, EV_KEY, code, 0);
  if (alt) emit(keys_, EV_KEY, KEY_LEFTALT, 0);
  emit(keys_, EV_SYN, SYN_REPORT, 0);
}

void Pointer::hold(uint32_t buttons) {
  const uint32_t changed = buttons ^ held_;
  held_ = buttons;
  if (!changed) return;
  auto is = [&](int b) { return (buttons >> b & 1u) != 0; };
  auto moved = [&](int b) { return (changed >> b & 1u) != 0; };
  if (moved(SDL_CONTROLLER_BUTTON_A)) {
    emit(mouse_, EV_KEY, BTN_LEFT, is(SDL_CONTROLLER_BUTTON_A));
    emit(mouse_, EV_SYN, SYN_REPORT, 0);
  }
  if (moved(SDL_CONTROLLER_BUTTON_B) && is(SDL_CONTROLLER_BUTTON_B)) key(back_ == Back::Escape ? KEY_ESC : KEY_LEFT);
  for (auto& a : kArrows)
    if (moved(a.button)) {
      emit(keys_, EV_KEY, a.code, is(a.button));
      emit(keys_, EV_SYN, SYN_REPORT, 0);
    }
}

void Pointer::release() {
  if (mouse_ >= 0) hold(0);
  last_ = 0;
}

void Pointer::update(const Input::PadInfo& p, double now) {
  if (mouse_ < 0) return;
  hold(p.buttons);
  const float dt = last_ > 0 ? static_cast<float>(std::min(0.05, now - last_)) : 0.f;
  last_ = now;
  // The direction is the stick's own; only how far it is pushed goes through the curve.
  auto speed = [](float x, float y, float top, float& vx, float& vy) {
    const float d = std::hypot(x, y), v = curve(d) * top;
    vx = d > 0 ? x / d * v : 0;
    vy = d > 0 ? y / d * v : 0;
  };
  auto whole = [](float& rest, float add) {
    rest += add;
    const int n = static_cast<int>(rest);
    rest -= static_cast<float>(n);
    return n;
  };
  float vx, vy, sx, sy;
  speed(p.lx, p.ly, kMove, vx, vy);
  speed(p.rx, p.ry, kScroll, sx, sy);
  const int dx = whole(restX_, vx * dt), dy = whole(restY_, vy * dt), v = whole(restV_, -sy * dt), h = whole(restH_, sx * dt);
  if (dx) emit(mouse_, EV_REL, REL_X, dx);
  if (dy) emit(mouse_, EV_REL, REL_Y, dy);
  if (v) emit(mouse_, EV_REL, REL_WHEEL_HI_RES, v);
  if (h) emit(mouse_, EV_REL, REL_HWHEEL_HI_RES, h);
  if (dx || dy || v || h) emit(mouse_, EV_SYN, SYN_REPORT, 0);
}

#else

bool Pointer::possible() { return false; }
bool Pointer::open(Back) { return false; }
void Pointer::close() {}
void Pointer::key(int) {}
void Pointer::hold(uint32_t) {}
void Pointer::release() {}
void Pointer::update(const Input::PadInfo&, double) {}

#endif

}  // namespace vos
