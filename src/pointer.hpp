// A mouse worked by the controller, for apps that are web pages made for one (see AppModule::pointer).
// On Linux it is a real input device (/dev/uinput), so any program takes it for a mouse someone plugged in, and
// an actual mouse works beside it. Elsewhere there is none: those computers have a mouse.
//
//   left stick  move          A      click (hold to drag)    d-pad  arrow keys
//   right stick scroll        B      back                    Y      space (play / pause)
#pragma once

#include "input.hpp"

namespace vos {

class Pointer {
 public:
  enum class Back { Browser, Escape };  // what B is: the browser's own Back, or the Esc key

  Pointer() = default;
  Pointer(const Pointer&) = delete;
  Pointer& operator=(const Pointer&) = delete;
  ~Pointer();

  static bool possible();
  bool open(Back back);  // false if this machine doesn't let us
  void close();          // the mouse goes, and the cursor with it
  bool isOpen() const { return mouse_ >= 0; }

  // Call often (about 120 times a second) with what the controllers are doing.
  void update(const Input::PadInfo& pad, double now);
  void release();  // let go of every button

  // How fast a stick pushed this far moves, 0 to 1: still at rest, slow for small corrections.
  static float curve(float deflection);
  static Input::PadInfo merge(const std::vector<Input::PadInfo>& pads);  // any controller will do

 private:
  void key(int code);
  void hold(uint32_t buttons);

  int mouse_ = -1;
  // Made with the first mouse and kept until the launcher ends: a seat that loses its only keyboard also loses
  // the keyboard focus, and the launcher would believe it is in the background.
  [[maybe_unused]] int keys_ = -1;
  [[maybe_unused]] Back back_ = Back::Browser;
  [[maybe_unused]] uint32_t held_ = 0;
  [[maybe_unused]] double last_ = 0;
  [[maybe_unused]] float restX_ = 0, restY_ = 0, restV_ = 0, restH_ = 0;  // fractions not sent yet
};

}  // namespace vos
