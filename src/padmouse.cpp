#include "padmouse.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "json.hpp"

#ifdef __linux__
#include <fcntl.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#endif
#ifndef _WIN32
#include <signal.h>
#include <unistd.h>
#endif

namespace vos {

namespace {

constexpr double kDead = 0.16;
constexpr double kSpeed = 1250;       // pixels a second with the stick all the way over
constexpr double kWheelSpeed = 1500;  // 120ths of a notch a second

// Slow near the middle for small targets, fast at the edge to cross the screen.
double curve(double len) {
  if (len <= kDead) return 0;
  const double t = std::min(1.0, (len - kDead) / (1 - kDead));
  return t * t * 0.85 + t * 0.15;
}

int whole(double& v) {
  const double w = std::trunc(v);
  v -= w;
  return static_cast<int>(w);
}

}  // namespace

PadMouse::Move PadMouse::step(const PadSticks& s, double dt) {
  dt = std::min(dt, 0.05);  // after a hitch, don't fling the pointer
  const double len = std::hypot(s.lx, s.ly), v = curve(len);
  if (v > 0) {
    x_ += s.lx / len * v * kSpeed * dt;
    y_ += s.ly / len * v * kSpeed * dt;
  } else {
    x_ = y_ = 0;
  }
  const double r = curve(std::fabs(s.ry));
  if (r > 0) w_ -= std::copysign(r, s.ry) * kWheelSpeed * dt;
  else w_ = 0;
  Move m;
  m.dx = whole(x_);
  m.dy = whole(y_);
  m.wheel = whole(w_);
  return m;
}

#ifdef __linux__

bool VirtualMouse::open(std::string& err) {
  if (fd_ >= 0) return true;
  fd_ = ::open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd_ < 0) {
    err = std::string("/dev/uinput: ") + std::strerror(errno);
    return false;
  }
  for (int t : {EV_KEY, EV_REL, EV_SYN}) ioctl(fd_, UI_SET_EVBIT, t);
  for (int b : {BTN_LEFT, BTN_RIGHT, BTN_SIDE}) ioctl(fd_, UI_SET_KEYBIT, b);
  for (int r : {REL_X, REL_Y, REL_WHEEL, REL_WHEEL_HI_RES}) ioctl(fd_, UI_SET_RELBIT, r);
  uinput_setup u{};
  u.id.bustype = BUS_VIRTUAL;
  u.id.vendor = 0x5a4f;
  u.id.product = 1;
  std::snprintf(u.name, sizeof u.name, "Volcano OS controller mouse");
  if (ioctl(fd_, UI_DEV_SETUP, &u) < 0 || ioctl(fd_, UI_DEV_CREATE) < 0) {
    err = std::string("could not make a mouse: ") + std::strerror(errno);
    ::close(fd_);
    fd_ = -1;
    return false;
  }
  wheelPart_ = 0;
  return true;
}

void VirtualMouse::close() {
  if (fd_ < 0) return;
  ioctl(fd_, UI_DEV_DESTROY);
  ::close(fd_);
  fd_ = -1;
}

void VirtualMouse::emit(int type, int code, int value) {
  input_event e{};
  e.type = static_cast<uint16_t>(type);
  e.code = static_cast<uint16_t>(code);
  e.value = value;
  if (::write(fd_, &e, sizeof e) < 0) return;  // nothing useful to do; the next one may work
}

void VirtualMouse::move(const PadMouse::Move& m) {
  if (fd_ < 0 || (!m.dx && !m.dy && !m.wheel)) return;
  if (m.dx) emit(EV_REL, REL_X, m.dx);
  if (m.dy) emit(EV_REL, REL_Y, m.dy);
  if (m.wheel) {
    emit(EV_REL, REL_WHEEL_HI_RES, m.wheel);
    wheelPart_ += m.wheel;
    if (const int n = wheelPart_ / 120) {  // whole notches as well, for anything that only knows those
      emit(EV_REL, REL_WHEEL, n);
      wheelPart_ -= n * 120;
    }
  }
  emit(EV_SYN, SYN_REPORT, 0);
}

void VirtualMouse::button(Button b, bool down) {
  if (fd_ < 0) return;
  emit(EV_KEY, b == Left ? BTN_LEFT : b == Right ? BTN_RIGHT : BTN_SIDE, down ? 1 : 0);
  emit(EV_SYN, SYN_REPORT, 0);
}

#else

bool VirtualMouse::open(std::string& err) {
  err = "only on the console";
  return false;
}
void VirtualMouse::close() {}
void VirtualMouse::emit(int, int, int) {}
void VirtualMouse::move(const PadMouse::Move&) {}
void VirtualMouse::button(Button, bool) {}

#endif

fs::path LoginBrowser::noteFile() {
  const char* run = std::getenv("XDG_RUNTIME_DIR");
  return run && *run ? fs::path(run) / "volcano-login-browser" : fs::path();
}

LoginBrowser LoginBrowser::parse(const std::string& note) {
  LoginBrowser b;
  const size_t nl = note.find('\n');
  if (nl == std::string::npos) return b;
  std::string dir = note.substr(nl + 1);
  while (!dir.empty() && dir.back() == '\n') dir.pop_back();
  const int pid = std::atoi(note.substr(0, nl).c_str());
  if (pid <= 1 || dir.empty() || dir[0] != '/') return b;
  b.pid = pid;
  b.profile = dir;
  return b;
}

LoginBrowser LoginBrowser::find() {
  std::string note;
  const fs::path f = noteFile();
  if (f.empty() || !readFile(f, note)) return {};
  LoginBrowser b = parse(note);
  return b.alive() ? b : LoginBrowser{};
}

bool LoginBrowser::alive() const {
#ifdef _WIN32
  return false;
#else
  if (pid <= 1 || ::kill(pid, 0) != 0) return false;
  std::string stat;  // it may have ended without anybody having collected it yet
  if (!readFile("/proc/" + std::to_string(pid) + "/stat", stat)) return true;
  const size_t end = stat.rfind(") ");
  return end == std::string::npos || end + 2 >= stat.size() || stat[end + 2] != 'Z';
#endif
}

void LoginBrowser::close() const {
#ifndef _WIN32
  if (pid > 1) ::kill(pid, SIGTERM);
#endif
}

int LoginBrowser::devToolsPort() const {
  std::string t;
  if (!pid || !readFile(profile / "DevToolsActivePort", t)) return 0;
  const int p = std::atoi(t.c_str());
  return p > 0 && p < 65536 ? p : 0;
}

std::string signInResult(const std::string& pagesJson) {
  const auto j = nlohmann::json::parse(pagesJson, nullptr, false);
  if (!j.is_array()) return {};
  static const std::string want = "https://remoteplay.dl.playstation.net/remoteplay/redirect?";
  for (auto& p : j) {
    if (!p.is_object() || !p.contains("url") || !p["url"].is_string()) continue;
    const std::string u = p["url"].get<std::string>();
    if (u.rfind(want, 0) == 0 && (u.find("?code=") != std::string::npos || u.find("&code=") != std::string::npos)) return u;
  }
  return {};
}

}  // namespace vos
