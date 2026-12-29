// Linux overlay: a second window that covers the screen, and exists only while the in-game menu is open.
//
// The launcher can't raise its own window over a game: the console's compositor (cage) and the Steam Deck's Gaming
// Mode (gamescope) both ignore the request. Both put a *newly mapped* window of the same program on top and give it
// the keyboard, and go back to the game when it is destroyed. So the menu is a new window each time.
//
// On an X11 or XWayland desktop (the Deck's Desktop Mode) a new window may be kept behind a fullscreen game to stop
// it stealing the keyboard. There the menu is a window the window manager leaves alone (override-redirect, as
// tooltips and menus are), which is always on top and never takes the keyboard. The controller still works it.
//
// VOS_OVERLAY_WINDOW: 1 = new window, 0 = none (draw the menu in the launcher's window), unset = decide as above.
#ifdef __linux__

#include <SDL.h>
#if __has_include(<X11/Xlib.h>)
#include <SDL_syswm.h>
#endif

#include <algorithm>
#include <cstdlib>
#include <string>

#include "overlay.hpp"
#include "util.hpp"

namespace vos {

namespace {

class SdlOverlay : public OverlayWindow {
 public:
  enum class Mode { NewWindow, Gamescope, AboveAll };
  SdlOverlay(Mode mode, SDL_Window* launcher) : mode_(mode), launcher_(launcher) {}
  ~SdlOverlay() override { destroy(); }

  void present(const void* pixels, int w, int h, int pitch) override {
    if (!win_ && !create()) return;
    if (!tex_ || w != tw_ || h != th_) {
      if (tex_) SDL_DestroyTexture(tex_);
      tex_ = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
      if (tex_) SDL_SetTextureBlendMode(tex_, SDL_BLENDMODE_BLEND);
      tw_ = w;
      th_ = h;
    }
    if (!tex_) return;
    SDL_UpdateTexture(tex_, nullptr, pixels, pitch);
    SDL_SetRenderDrawColor(ren_, 11, 9, 8, 255);  // theme::bg: the menu is drawn over a dark backdrop
    SDL_RenderClear(ren_);
    SDL_RenderCopy(ren_, tex_, nullptr, nullptr);
    SDL_RenderPresent(ren_);
  }

  void show(bool visible) override {
    if (!visible) destroy();
  }
  bool visible() const override { return win_ != nullptr; }
  bool coversGame() const override { return true; }
  bool expectsFocus() const override { return mode_ != Mode::AboveAll; }
  bool canSwitch() const override { return mode_ == Mode::AboveAll; }
  // A window manager that guards against windows stealing the keyboard (KDE's does) refuses SDL_RaiseWindow, which
  // asks as an application: controller presses don't count as using the launcher's window. The player did choose this
  // from a menu, so ask as a taskbar does.
  void bringLauncherForward() override {
#if defined(SDL_VIDEO_DRIVER_X11)
    SDL_SysWMinfo wm;
    SDL_VERSION(&wm.version);
    if (mode_ != Mode::AboveAll || !SDL_GetWindowWMInfo(launcher_, &wm) || wm.subsystem != SDL_SYSWM_X11) return;
    static void* const lib = SDL_LoadObject("libX11.so.6");  // SDL has it loaded already
    if (!lib) return;
    const auto intern = reinterpret_cast<decltype(&XInternAtom)>(SDL_LoadFunction(lib, "XInternAtom"));
    const auto root = reinterpret_cast<decltype(&XDefaultRootWindow)>(SDL_LoadFunction(lib, "XDefaultRootWindow"));
    const auto send = reinterpret_cast<decltype(&XSendEvent)>(SDL_LoadFunction(lib, "XSendEvent"));
    const auto flush = reinterpret_cast<decltype(&XFlush)>(SDL_LoadFunction(lib, "XFlush"));
    if (!intern || !root || !send || !flush) return;
    Display* const d = wm.info.x11.display;
    XEvent e{};
    e.xclient.type = ClientMessage;
    e.xclient.window = wm.info.x11.window;
    e.xclient.message_type = intern(d, "_NET_ACTIVE_WINDOW", False);
    e.xclient.format = 32;
    e.xclient.data.l[0] = 2;  // from a pager or taskbar
    send(d, root(d), False, SubstructureNotifyMask | SubstructureRedirectMask, &e);
    flush(d);
#endif
  }
  const char* name() const override {
    return mode_ == Mode::Gamescope ? "new window (gamescope)" : mode_ == Mode::AboveAll ? "above all windows" : "new window";
  }
  uint32_t windowId() const override { return win_ ? SDL_GetWindowID(win_) : 0; }

 private:
  bool create() {
    if (mode_ == Mode::AboveAll) {
      SDL_Rect r{0, 0, 1280, 720};
      SDL_GetDisplayBounds(std::max(0, SDL_GetWindowDisplayIndex(launcher_)), &r);
      win_ = SDL_CreateWindow("Volcano OS menu", r.x, r.y, r.w, r.h,
                              SDL_WINDOW_TOOLTIP | SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALWAYS_ON_TOP | SDL_WINDOW_SKIP_TASKBAR);
    } else {
      win_ = SDL_CreateWindow("Volcano OS menu", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, 1280, 720,
                              SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_BORDERLESS);
    }
    if (!win_) {
      logf("overlay window: %s", SDL_GetError());
      return false;
    }
    ren_ = SDL_CreateRenderer(win_, -1, SDL_RENDERER_ACCELERATED);
    if (!ren_) ren_ = SDL_CreateRenderer(win_, -1, SDL_RENDERER_SOFTWARE);
    if (!ren_) {
      logf("overlay renderer: %s", SDL_GetError());
      destroy();
      return false;
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    SDL_ShowCursor(SDL_DISABLE);
    int w = 0, h = 0;
    SDL_GetWindowSize(win_, &w, &h);
    logf("menu window open: %s, %dx%d", name(), w, h);
    return true;
  }
  void destroy() {
    if (tex_) SDL_DestroyTexture(tex_);
    if (ren_) SDL_DestroyRenderer(ren_);
    if (win_) SDL_DestroyWindow(win_);
    tex_ = nullptr;
    ren_ = nullptr;
    win_ = nullptr;
    tw_ = th_ = 0;
  }

  const Mode mode_;
  SDL_Window* const launcher_;
  SDL_Window* win_ = nullptr;
  SDL_Renderer* ren_ = nullptr;
  SDL_Texture* tex_ = nullptr;
  int tw_ = 0, th_ = 0;
};

}  // namespace

static std::string env(const char* name) {
  const char* v = std::getenv(name);
  return v ? v : "";
}

std::unique_ptr<OverlayWindow> createOverlayWindow(SDL_Window* launcher) {
  using Mode = SdlOverlay::Mode;
  const std::string on = env("VOS_OVERLAY_WINDOW");
  if (on == "0") return nullptr;
  if (on == "1") return std::make_unique<SdlOverlay>(Mode::NewWindow, launcher);
  const char* d = SDL_GetCurrentVideoDriver();
  const std::string driver = d ? d : "";
  if (driver != "x11" && driver != "wayland") return nullptr;
  if (!env("GAMESCOPE_WAYLAND_DISPLAY").empty() || env("XDG_CURRENT_DESKTOP") == "gamescope" ||
      (!env("SteamGamepadUI").empty() && env("XDG_CURRENT_DESKTOP").empty()))
    return std::make_unique<SdlOverlay>(Mode::Gamescope, launcher);
  return std::make_unique<SdlOverlay>(driver == "x11" ? Mode::AboveAll : Mode::NewWindow, launcher);
}

}  // namespace vos

#endif
