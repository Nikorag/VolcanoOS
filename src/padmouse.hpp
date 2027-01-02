// A controller as a mouse, for the one place on the console that needs it: the web browser chiaki-ng opens
// to sign in to PlayStation Network. Web games never get this.
//
// PadMouse turns stick and button positions into mouse movement and is plain arithmetic, so it is tested.
// VirtualMouse is a mouse the kernel believes in (Linux uinput), so pages see real clicks.
// LoginBrowser finds that browser and reads which page it is on.
#pragma once

#include <cstdint>
#include <string>

#include "util.hpp"

namespace vos {

struct PadSticks {
  float lx = 0, ly = 0, rx = 0, ry = 0;  // -1..1, down is positive
};

class PadMouse {
 public:
  struct Move {
    int dx = 0, dy = 0;     // pixels
    int wheel = 0;          // 120ths of a notch, up is positive
  };
  // dt in seconds. Fractions of a pixel carry over, so a gentle push still moves.
  Move step(const PadSticks& s, double dt);
  void reset() { x_ = y_ = w_ = 0; }

 private:
  double x_ = 0, y_ = 0, w_ = 0;
};

class VirtualMouse {
 public:
  enum Button { Left, Right, Back };
  ~VirtualMouse() { close(); }
  bool open(std::string& err);  // false off Linux, or without access to /dev/uinput
  void close();
  bool isOpen() const { return fd_ >= 0; }
  void move(const PadMouse::Move& m);
  void button(Button b, bool down);

 private:
  void emit(int type, int code, int value);
  int fd_ = -1;
  [[maybe_unused]] int wheelPart_ = 0;
};

// The console's xdg-open leaves a note of the browser it started: its process id and profile folder.
struct LoginBrowser {
  int pid = 0;
  fs::path profile;
  static fs::path noteFile();
  static LoginBrowser parse(const std::string& note);
  static LoginBrowser find();  // pid 0 = none open
  bool alive() const;
  void close() const;
  int devToolsPort() const;    // 0 until the browser has written it
};

// From the browser's list of pages: the address PlayStation Network sends a finished sign-in to, or empty.
std::string signInResult(const std::string& pagesJson);

}  // namespace vos
