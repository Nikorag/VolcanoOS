// A transparent, click-through, always-on-top window that shows the Volcano OS
// overlay (toasts + the in-game menu) above a running game. The launcher draws
// into a software surface with the same widgets as everything else and hands
// the pixels here.
#pragma once

#include <cstdint>
#include <memory>

struct SDL_Window;

namespace vos {

class OverlayWindow {
 public:
  virtual ~OverlayWindow() = default;
  // Pixels are ARGB8888 (SDL_PIXELFORMAT_ARGB8888), non-premultiplied.
  virtual void present(const void* pixels, int width, int height, int pitch) = 0;
  virtual void show(bool visible) = 0;
  virtual bool visible() const = 0;
  // True for an overlay that hides the game, and may take its keyboard focus (Linux): it must only appear for
  // the menu, never for a passing toast.
  virtual bool coversGame() const { return false; }
  // Should get keyboard focus when shown. If it doesn't, it is probably not on the screen.
  virtual bool expectsFocus() const { return false; }
  // Whether the launcher's own window can be put in front of a running game.
  virtual bool canSwitch() const { return true; }
  // Asks for the launcher's window to go in front of the game, where raising it isn't enough.
  virtual void bringLauncherForward() {}
  virtual const char* name() const { return "native"; }
  // SDL window id of that window (0 if none), so focus events for it can be told apart from the launcher's.
  virtual uint32_t windowId() const { return 0; }
};

// nullptr where there is no native implementation: the launcher then draws the
// overlay inside its own window instead. `launcher`: the menu goes on the display that window is on.
std::unique_ptr<OverlayWindow> createOverlayWindow(SDL_Window* launcher);

}  // namespace vos
