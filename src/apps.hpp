// Apps framework: self-contained "apps" (a media player, ...) that live beside games on Home. Ones that
// have to be installed first are on the Apps page until they are.
//
// An app owns its own screens and its own account/state. The launcher gives it a context (drawing,
// artwork, a worker pool, toasts, the on-screen keyboard) and a way to hand the screen to an external
// player process. While that process runs the launcher keeps the controller and relays button presses
// back to the app, so the app can drive the player (seek, pause, subtitles, ...).
//
// Adding an app: derive from AppModule, implement the pure virtuals, register it in App::initApps().
#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "art.hpp"
#include "gfx.hpp"
#include "input.hpp"
#include "installer.hpp"
#include "pointer.hpp"
#include "runner.hpp"
#include "util.hpp"

namespace vos {

// What an app asks the launcher to run.
struct AppLaunch {
  std::string title;              // shown in the in-game menu
  fs::path exe;                   // absolute path to the player
  fs::path workdir;
  std::vector<std::string> args;  // joined and quoted by the launcher
  GameProcess::Env env;
  std::string log = "mpv.log";     // file name in the logs folder
};

struct AppContext {
  Gfx& gfx;
  Art& art;
  Pool& pool;
  MainQueue& main;
  bool demo = false;
  std::function<void(const std::string& text, Color color)> toast;
  // On-screen keyboard: title, initial text, max length, result (not called on cancel).
  std::function<void(const std::string& title, const std::string& initial, size_t maxLen,
                     std::function<void(const std::string&)> done)> text;
  // Hand the screen to a player process. Returns false (and toasts) if it could not start.
  std::function<bool(const AppLaunch&)> launch;
  std::function<void(const std::string& title, const std::string& msg, const std::string& okLabel,
                     std::function<void()> onOk)> confirm;
  std::function<fs::path(const std::string& slug)> installDir;  // where an installable app is; empty if it isn't
  std::function<void()> leave;     // close the app's screen, back to Home
  std::function<void()> stop;      // end the running session, as if the player had chosen to
  std::function<void(bool on)> pointer;  // the controller as a mouse, for the running app (see AppModule::pointer)
  std::function<bool()> stopping;  // the session that just ended was stopped on purpose
};

class AppModule {
 public:
  struct Info {
    std::string id;       // stable, lower-case: "jellyfin"
    std::string name;     // "Jellyfin"
    std::string tagline;  // one line under the name on Home
    std::string blurb;    // a few lines on Home
    std::string artUrl;   // file:// URL of the tile artwork ("" = generated placeholder)
    Color accent;
  };

  // For an app that isn't part of Volcano OS: where to get it. The launcher offers it on the Apps page and
  // handles installing, updating and removing it. Once installed it is on Home.
  struct Package {
    InstallSource source;
    uint64_t approxBytes = 0;  // shown before the real size is known
    std::string unsupported;   // why it can't run on this machine; empty = it can
    std::string credit;        // whose it is
    std::string versionOf;     // what has the version number, when that isn't the app itself
    bool updates() const { return source.format != InstallSource::Local; }  // has versions at all
  };

  explicit AppModule(AppContext& c) : c_(c) {}
  virtual ~AppModule() = default;

  virtual Info info() const = 0;
  // Called every time the player opens the app from Home.
  virtual void open() = 0;
  // Returns true when the app wants to close (Back at its top level).
  virtual bool handle(Action a) = 0;
  virtual void draw(double now, float dt, PadStyle style) = 0;
  // Once per frame while the app is on screen or a playback session is running.
  virtual void tick(double now) {}
  // Fixture data for --demo and screenshots.
  virtual void loadDemo() {}
  // --demo --screen <app>-<variant>: jump to a named state for screenshots.
  virtual void demoScreen(const std::string& variant) {}
  // "Signed in as ..." style line for Home's status card; empty = none.
  virtual std::string status() const { return {}; }
  virtual const Package* package() const { return nullptr; }  // null = built in
  virtual void openGuide() { open(); }                        // "How it works" in the app's menu
  virtual void forget() {}  // remove what it keeps outside <data>/app-data/<id>; uninstalled for good

  // ---- playback session (the app launched a player through AppContext::launch) ------------------
  // A press arrived while the player has the screen. Return true if it was used.
  virtual bool sessionAction(Action a) { return false; }
  virtual void sessionTick(double now) {}
  virtual void sessionEnded(int exitCode) {}
  // The Guide button belongs to the app while it runs (it still sees every press itself); the Volcano OS
  // menu is then on Start + Select only.
  virtual bool ownsGuideButton() const { return false; }
  // An app with no on-screen keyboard: the command that types its standard input into the focused window.
  // Not empty = the in-game menu offers "Type text".
  virtual std::vector<std::vector<std::string>> typeSteps() const { return {}; }
  // It opens a web browser to sign in, which the player then needs a mouse for (see padmouse.hpp).
  virtual bool signsInWithBrowser() const { return false; }
  // The app is made for a mouse: the controller works one while it runs (see pointer.hpp). Offered = only once the
  // player turns it on in the in-game menu.
  enum class PointerUse { None, Offered, On };
  virtual PointerUse pointer() const { return PointerUse::None; }
  virtual Pointer::Back pointerBack() const { return Pointer::Back::Browser; }
  // Short line for the in-game menu ("Episode 3 · 12:41 / 44:10").
  virtual std::string sessionStatus() const { return {}; }

 protected:
  AppContext& c_;
};

}  // namespace vos
