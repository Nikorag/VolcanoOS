// Console hardware and OS settings that aren't networking: sound output (PipeWire's wpctl),
// time zone (timedatectl) and health readings (/proc, /sys). Demo fixtures elsewhere.
// Every call may block: run them on the worker pool.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "netctl.hpp"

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

struct SysStats {
  std::string model, os;
  double cpuTemp = -1;  // Celsius, -1 unknown
  int fanRpm = -1;
  bool lowVoltage = false;  // the Pi has seen its supply sag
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
};

std::unique_ptr<SysCtl> createSysCtl(bool demo);

// Exposed for tests: the Audio > Sinks block of `wpctl status`, and `wpctl get-volume`.
std::vector<AudioSink> parseWpctlSinks(const std::string& out);
bool parseWpctlVolume(const std::string& out, int& percent, bool& muted);

}  // namespace vos
