// Controller-first input. Every device collapses to the same small set of
// actions so screens never care what's plugged in. Gamepads are primary; the
// keyboard maps onto the same actions so the launcher is usable without one.
#pragma once

#include <SDL.h>

#include <atomic>
#include <deque>
#include <functional>
#include <mutex>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "chord.hpp"

namespace vos {

enum class Action {
  Up, Down, Left, Right,
  Accept,   // A / Cross / Enter
  Back,     // B / Circle / Esc
  X,        // X / Square  - options
  Y,        // Y / Triangle - refresh
  LB, RB,   // shoulders   - switch filter
  Start,    // menu
  Select,   // back/view
  Home,     // Guide, or Start+Select held: leave the current game / open the system menu
};

enum class PadStyle { Keyboard, Xbox, PlayStation, Nintendo };

class Input {
 public:
  void init();
  void shutdown();

  // Feed every SDL event through here. Returns true if it was consumed.
  bool handle(const SDL_Event& e);
  // Per-frame: stick/dpad repeat and chord timing.
  void update(double now);
  bool poll(Action& out);
  void push(Action a) { q_.push_back(a); }
  void clear() { q_.clear(); }

  // Linux: while a game owns the keyboard focus the launcher gets no key events, so F10 is read
  // straight from the keyboard devices (/dev/input) and becomes Action::Home. Only armed on request.
  void setBackgroundHotkey(bool armed) { bgArmed_ = armed; }

  // Linux: while a game has the screen, watch the controllers from a thread of their own. The main loop can be
  // held up for a second at a time by the compositor, and then a held Start + Select came and went unseen.
  void setBackgroundPads(bool on) { padWatch_ = on; }

  // The running app has its own use for the Guide button: only Start + Select is Home then.
  void setGuideReserved(bool on) { guideReserved_ = on; }
  // Linux: keep the controllers to ourselves, so that a game reading them in the background doesn't act on
  // presses meant for the menu drawn over it. Takes effect (and ends) once every button is up, so the game
  // never sees half a press.
  void setExclusive(bool on) { wantExclusive_ = on; }
  bool exclusive() const { return exclusive_; }

  PadStyle style() const { return style_; }
  bool hasPad() const { return !pads_.empty(); }
  int padCount() const { return static_cast<int>(pads_.size()); }
  // Small haptic tick on the active pad (no-op without rumble support).
  void tick(float strength = 0.25f, int ms = 30);
  double lastActivity() const { return lastActivity_; }
  void noteActivity(double now) { lastActivity_ = now; }
  void setHaptics(bool on) { haptics_ = on; }
  // Called with every tick(), so interface sounds follow the same feedback points.
  std::function<void(float strength)> onTick;

  struct PadInfo {
    std::string name;
    PadStyle style = PadStyle::Xbox;
    bool wireless = false;
    int battery = -1;  // rough percent, -1 unknown
    uint32_t buttons = 0;  // bit n = SDL_CONTROLLER_BUTTON n is down
    float lx = 0, ly = 0, rx = 0, ry = 0, lt = 0, rt = 0;
  };
  std::vector<PadInfo> pads() const;

  // Test scripts: work a pretend controller through SDL, so everything above is exercised for real.
  // "+a" / "-a" press and release a button (SDL's names), "lefttrigger=1" moves an axis. The first
  // call plugs the controller in; "unplug" takes it out.
  bool scriptPad(const std::string& step);

 private:
  struct Held {
    bool down = false;
    double next = 0;
  };
  void press(Action a, double now);
  void setDir(int idx, bool down, double now);
  void trigger(int i, float v, Action a, double now);
  bool trigDown_[2] = {false, false};
  void openPad(int deviceIndex);
  void closePad(SDL_JoystickID id);
  void refreshStyle();

  std::map<SDL_JoystickID, SDL_GameController*> pads_;
  std::mutex padsM_;  // held to change pads_, and to use it off the main thread
  std::deque<Action> q_;
  Held dir_[4];  // up, down, left, right
  float axisX_ = 0, axisY_ = 0;
  bool stickDown_[4] = {false, false, false, false};
  // Start and Select go through SDL's event watch, which runs on whichever thread read the controller.
  std::mutex chordM_;
  HomeChord chord_;
  std::deque<Action> chordQ_;
  static int SDLCALL onSdlEvent(void* self, SDL_Event* e);
  void chordPoll();
  std::thread padThread_;
  std::atomic<bool> padStop_{false}, padWatch_{false};
  void startKeyWatcher();
  void stopKeyWatcher();
  void keyWatcherMain();
  std::thread keyThread_;
  [[maybe_unused]] std::atomic<bool> keyStop_{false};
  std::atomic<bool> bgArmed_{false};
  std::atomic<int> bgHome_{0};
  bool guideReserved_ = false;
  std::atomic<bool> wantExclusive_{false}, exclusive_{false};
  void applyExclusive();
  int virtualIndex_ = -1;
  SDL_Joystick* virtual_ = nullptr;
  PadStyle style_ = PadStyle::Keyboard;
  double lastActivity_ = 0;
  double now_ = 0;
  bool haptics_ = true;
};

}  // namespace vos
