#include "sysctl.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>

#include "cmd.hpp"
#include "util.hpp"

namespace vos {

std::vector<AudioSink> parseWpctlSinks(const std::string& out) {
  // Audio
  //  ├─ Sinks:
  //  │  *   46. Built-in Audio Digital Stereo (HDMI) [vol: 0.40]
  //  │      52. USB Headset                          [vol: 1.00 MUTED]
  //  ├─ Sources:
  std::vector<AudioSink> sinks;
  bool audio = false, in = false;
  for (const std::string& l : lines(out)) {
    const unsigned char c0 = static_cast<unsigned char>(l[0]);
    if (c0 < 0x80 && c0 != ' ') {  // a top-level heading
      audio = l.rfind("Audio", 0) == 0;
      in = false;
      continue;
    }
    if (!audio) continue;
    if (l.find("Sinks:") != std::string::npos) { in = true; continue; }
    if (!l.empty() && l.back() == ':') { in = false; continue; }
    if (!in) continue;
    size_t d = l.find_first_of("0123456789");
    if (d == std::string::npos) continue;
    size_t e = d;
    while (e < l.size() && l[e] >= '0' && l[e] <= '9') ++e;
    if (e >= l.size() || l[e] != '.') continue;
    AudioSink s;
    s.id = std::atoi(l.substr(d, e - d).c_str());
    s.active = l.find('*') < d;
    std::string name = l.substr(e + 1);
    if (size_t v = name.rfind("[vol:"); v != std::string::npos) name.resize(v);
    s.name = trim(name);
    if (!s.name.empty()) sinks.push_back(std::move(s));
  }
  return sinks;
}

bool parseWpctlVolume(const std::string& out, int& percent, bool& muted) {
  size_t p = out.find("Volume:");
  if (p == std::string::npos) return false;
  // Not strtod: it reads the decimal point in the current locale's style.
  int whole = 0, frac = 0, digits = 0;
  if (std::sscanf(out.c_str() + p + 7, " %d.%n%2d", &whole, &digits, &frac) < 1) return false;
  const std::string tail = out.substr(p + 7);
  if (size_t dot = tail.find('.'); dot != std::string::npos && dot + 2 <= tail.size() &&
      (dot + 2 == tail.size() || tail[dot + 2] < '0' || tail[dot + 2] > '9'))
    frac *= 10;  // "0.4"
  percent = whole * 100 + frac;
  muted = out.find("MUTED", p) != std::string::npos;
  return true;
}

namespace {

NetOp good() { return NetOp{true, {}}; }
NetOp fail(std::string e) { return NetOp{false, std::move(e)}; }

std::string slurp(const fs::path& p) {
  std::string s;
  readFile(p, s);
  while (!s.empty() && s.back() == '\0') s.pop_back();  // device-tree strings
  return trim(s);
}

class SystemSysCtl : public SysCtl {
 public:
  AudioState audio() override {
    AudioState a;
    CmdResult v = runCmd({"wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@"}, 4);
    if (v.code != 0 || !parseWpctlVolume(v.out, a.volume, a.muted)) return a;
    a.supported = true;
    a.sinks = parseWpctlSinks(runCmd({"wpctl", "status"}, 4).out);
    return a;
  }
  NetOp setVolume(int p) override {
    p = std::max(0, std::min(100, p));
    return done(runCmd({"wpctl", "set-volume", "@DEFAULT_AUDIO_SINK@", std::to_string(p) + "%"}, 4), "COULDN'T CHANGE THE VOLUME");
  }
  NetOp setMuted(bool m) override {
    return done(runCmd({"wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", m ? "1" : "0"}, 4), "COULDN'T MUTE THE SOUND");
  }
  NetOp setSink(int id) override {
    return done(runCmd({"wpctl", "set-default", std::to_string(id)}, 4), "COULDN'T SWITCH SOUND OUTPUT");
  }

  std::string timezone() override {
    CmdResult r = runCmd({"timedatectl", "show", "-p", "Timezone", "--value"}, 5);
    return r.code == 0 ? firstLine(r.out) : std::string();
  }
  std::vector<std::string> timezones() override {
    CmdResult r = runCmd({"timedatectl", "list-timezones"}, 8);
    return r.code == 0 ? lines(r.out) : std::vector<std::string>{};
  }
  NetOp setTimezone(const std::string& tz) override {
    if (tz.empty() || tz[0] == '-') return fail("UNKNOWN TIME ZONE");
    return done(runCmd({"timedatectl", "--no-ask-password", "set-timezone", tz}, 8), "COULDN'T CHANGE THE TIME ZONE");
  }

  SysStats stats() override {
    SysStats s;
    s.model = slurp("/proc/device-tree/model");
    for (auto& l : lines(slurp("/etc/os-release")))
      if (l.rfind("PRETTY_NAME=", 0) == 0) {
        s.os = l.substr(12);
        s.os.erase(std::remove(s.os.begin(), s.os.end(), '"'), s.os.end());
      }
    if (std::string t = slurp("/sys/class/thermal/thermal_zone0/temp"); !t.empty()) s.cpuTemp = std::atol(t.c_str()) / 1000.0;
    if (std::string u = slurp("/proc/uptime"); !u.empty()) s.uptime = static_cast<double>(std::atol(u.c_str()));
    uint64_t avail = 0;
    for (auto& l : lines(slurp("/proc/meminfo"))) {
      unsigned long long kb = 0;
      if (std::sscanf(l.c_str(), "MemTotal: %llu", &kb) == 1) s.memTotal = kb * 1024;
      else if (std::sscanf(l.c_str(), "MemAvailable: %llu", &kb) == 1) avail = kb * 1024;
    }
    if (s.memTotal > avail) s.memUsed = s.memTotal - avail;
    std::error_code ec;
    for (auto& d : fs::directory_iterator("/sys/class/hwmon", ec)) {
      if (std::string f = slurp(d.path() / "fan1_input"); !f.empty()) s.fanRpm = std::atoi(f.c_str());
    }
    s.power = power();
    s.powerDropped = dropped_;
    return s;
  }

  PowerState power() override {
    const PowerState p = readPower();
    if (p.low) dropped_ = true;
    return p;
  }

 private:
  std::atomic<bool> dropped_{false};
  static NetOp done(const CmdResult& r, const char* what) {
    if (r.code == 0) return good();
    logf("%s: %d %s", what, r.code, firstLine(r.out).c_str());
    return fail(what);
  }
};

class NoSysCtl : public SysCtl {
 public:
  AudioState audio() override { return {}; }
  NetOp setVolume(int) override { return no(); }
  NetOp setMuted(bool) override { return no(); }
  NetOp setSink(int) override { return no(); }
  std::string timezone() override { return {}; }
  std::vector<std::string> timezones() override { return {}; }
  NetOp setTimezone(const std::string&) override { return no(); }
  SysStats stats() override { return {}; }

 private:
  static NetOp no() { return fail("NOT AVAILABLE ON THIS SYSTEM"); }
};

class DemoSysCtl : public SysCtl {
 public:
  AudioState audio() override {
    std::lock_guard<std::mutex> l(m_);
    return a_;
  }
  NetOp setVolume(int p) override {
    std::lock_guard<std::mutex> l(m_);
    a_.volume = std::max(0, std::min(100, p));
    return good();
  }
  NetOp setMuted(bool m) override {
    std::lock_guard<std::mutex> l(m_);
    a_.muted = m;
    return good();
  }
  NetOp setSink(int id) override {
    std::lock_guard<std::mutex> l(m_);
    for (auto& s : a_.sinks) s.active = s.id == id;
    return good();
  }
  std::string timezone() override {
    std::lock_guard<std::mutex> l(m_);
    return tz_;
  }
  std::vector<std::string> timezones() override {
    return {"America/Los_Angeles", "America/New_York", "Asia/Tokyo", "Australia/Sydney", "Europe/Berlin", "Europe/London", "Europe/Paris", "UTC"};
  }
  NetOp setTimezone(const std::string& tz) override {
    std::lock_guard<std::mutex> l(m_);
    tz_ = tz;
    return good();
  }
  SysStats stats() override {
    SysStats s;
    s.model = "Raspberry Pi 5 Model B Rev 1.0";
    s.os = "Debian GNU/Linux 12 (bookworm)";
    s.cpuTemp = 52.4;
    s.fanRpm = 2850;
    s.memTotal = 8ull << 30;
    s.memUsed = 1900ull << 20;
    s.uptime = 3 * 3600 + 12 * 60;
    s.power = power();
    s.powerDropped = s.power.low;
    return s;
  }
  PowerState power() override { return lowPower_ ? PowerState{true, true, 1500} : PowerState{true, false, 5000}; }
  explicit DemoSysCtl(bool lowPower) : lowPower_(lowPower) {}

 private:
  bool lowPower_;
  std::mutex m_;
  AudioState a_{true, 60, false, {{46, "HDMI (Living room TV)", true}, {52, "USB Headset", false}, {61, "WH-1000XM4", false}}};
  std::string tz_ = "Europe/London";
};

}  // namespace

PowerState readPower(const fs::path& root) {
  PowerState s;
  s.pi = slurp(root / "proc/device-tree/model").rfind("Raspberry Pi", 0) == 0;
  if (!s.pi) return s;
  std::string raw;  // a big-endian 32-bit number of milliamps, put there by the Pi 5's boot firmware
  if (readFile(root / "proc/device-tree/chosen/power/max_current", raw) && raw.size() == 4) {
    uint32_t ma = 0;
    for (char c : raw) ma = ma << 8 | static_cast<unsigned char>(c);
    if (ma <= 20000) s.supplyMa = static_cast<int>(ma);
  }
  std::error_code ec;
  for (fs::directory_iterator it(root / "sys/class/hwmon", ec), end; !ec && it != end; it.increment(ec))
    if (slurp(it->path() / "name") == "rpi_volt" && slurp(it->path() / "in0_lcrit_alarm") == "1") s.low = true;
  return s;
}

std::string supplyAdvice(const std::string& model) {
  for (const char* five : {"Raspberry Pi 5", "Compute Module 5"})  // the 500 too
    if (model.find(five) != std::string::npos) return "5V 5A (27W)";
  return "5V 3A (15W)";
}

PowerWatch::Alert PowerWatch::update(const PowerState& s, double now) {
  last_ = s;
  if (s.low) {
    lowAt_ = now;
    if (now - toldLowAt_ < 600) return Alert::None;  // it tends to come and go: once is enough for a while
    toldLowAt_ = now;
    toldWeak_ = true;  // same advice
    return Alert::Dropped;
  }
  if (!s.weakSupply() || toldWeak_) return Alert::None;
  toldWeak_ = true;
  return Alert::WeakSupply;
}

PowerWatch::Level PowerWatch::level(double now) const {
  if (now - lowAt_ < 10) return Level::Low;
  return last_.weakSupply() || now - lowAt_ < 600 ? Level::Weak : Level::Fine;
}

std::unique_ptr<SysCtl> createSysCtl(bool demo, bool demoLowPower) {
  if (demo) return std::make_unique<DemoSysCtl>(demoLowPower);
#ifdef __linux__
  return std::make_unique<SystemSysCtl>();
#else
  // Same switch as netctl: test the real backend against fake tools off-Linux.
  const char* force = std::getenv("VOS_NETCTL");
  if (force && std::string(force) == "system") return std::make_unique<SystemSysCtl>();
  return std::make_unique<NoSysCtl>();
#endif
}

}  // namespace vos
