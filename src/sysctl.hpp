// Console hardware and OS settings that aren't networking: sound output (PipeWire's wpctl),
// time zone (timedatectl) and health readings (/proc, /sys). Demo fixtures elsewhere.
// Every call may block: run them on the worker pool.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "netctl.hpp"
#include "util.hpp"

namespace vos {

struct AudioSink {
  int id = 0;
  std::string name;
  bool active = false;
};

struct AudioState {
  bool supported = false;
  int volume = 0;  // percent
  bool muted = false;
  std::vector<AudioSink> sinks;
};

// What a Raspberry Pi says about its power. Two separate signs of trouble: the voltage falling below 4.63 V
// (it slows down, and may corrupt the card or drop out), and, from the Pi 5 on, a supply that never offered
// enough current in the first place, which shows before anything has gone wrong.
struct PowerState {
  bool pi = false;     // nothing here is known on other computers
  bool low = false;    // too low at some point in the last couple of seconds
  int supplyMa = 0;    // what the supply offers; 0 unknown
  bool weakSupply() const { return supplyMa > 0 && supplyMa < 3000; }  // 3 A runs a Pi 5, with less for USB
};
PowerState readPower(const fs::path& root = "/");  // `root` for tests
std::string supplyAdvice(const std::string& model);  // "5V 5A (27W)"

// When to say something about it, and how loudly.
class PowerWatch {
 public:
  enum class Level { Fine, Weak, Low };
  enum class Alert { None, WeakSupply, Dropped };
  Alert update(const PowerState& s, double now);  // what to tell the player now, if anything
  Level level(double now) const;

 private:
  PowerState last_;
  bool toldWeak_ = false;
  double lowAt_ = -1e9, toldLowAt_ = -1e9;
};

struct SysStats {
  std::string model, os;
  double cpuTemp = -1;  // Celsius, -1 unknown
  int fanRpm = -1;
  PowerState power;
  bool powerDropped = false;  // it has been too low since the launcher started
  uint64_t memTotal = 0, memUsed = 0;
  double uptime = -1;  // seconds
};

class SysCtl {
 public:
  virtual ~SysCtl() = default;
  virtual AudioState audio() = 0;
  virtual NetOp setVolume(int percent) = 0;
  virtual NetOp setMuted(bool m) = 0;
  virtual NetOp setSink(int id) = 0;

  virtual std::string timezone() = 0;                // "" = can't be changed here
  virtual std::vector<std::string> timezones() = 0;  // "Europe/London", ...
  virtual NetOp setTimezone(const std::string& tz) = 0;

  virtual SysStats stats() = 0;
  virtual PowerState power() { return {}; }  // cheap: read every second
};

std::unique_ptr<SysCtl> createSysCtl(bool demo, bool demoLowPower = false);

// Exposed for tests: the Audio > Sinks block of `wpctl status`, and `wpctl get-volume`.
std::vector<AudioSink> parseWpctlSinks(const std::string& out);
bool parseWpctlVolume(const std::string& out, int& percent, bool& muted);

}  // namespace vos
