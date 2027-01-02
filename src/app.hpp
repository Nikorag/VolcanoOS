#pragma once

#include <atomic>
#include <SDL.h>

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "api.hpp"
#include "apps.hpp"
#include "art.hpp"
#include "auth.hpp"
#include "auth_device.hpp"
#include "bridge.hpp"
#include "background.hpp"
#include "gfx.hpp"
#include "hub_pages.hpp"
#include "input.hpp"
#include "installer.hpp"
#include "netctl.hpp"
#include "osk.hpp"
#include "qr.hpp"
#include "overlay.hpp"
#include "padmouse.hpp"
#include "pages.hpp"
#include "pointer.hpp"
#include "prefs.hpp"
#include "runner.hpp"
#include "sfx.hpp"
#include "sysctl.hpp"
#include "system_pages.hpp"
#include "updater.hpp"
#include "widgets.hpp"
#include "util.hpp"
#include "webview.hpp"

namespace vos {

// One step of a --press script: an input, or something to wait for.
struct ScriptStep {
  enum Kind { Press, Wait, Settle, Type, Shot, Pad } kind = Press;
  Action action = Action::Accept;
  double secs = 0;   // Wait
  std::string text;  // Type: goes into the on-screen keyboard. Shot: file to write. Pad: Input::scriptPad.
};

struct Options {
  bool demo = false;          // offline fixture library, fake installs
  bool windowed = false;
  bool fullscreen = false;    // force fullscreen even if settings say otherwise
  bool lint = false;          // --ui-lint: exit non-zero if any prompt overlaps text/buttons (see Gfx::lintBox)
  int width = 1600, height = 900;
  std::string shotPath;       // render N frames, write a PNG, exit
  int shotFrame = 150;
  std::string fakeGame;       // demo: really spawn this executable for "native" launches (overlay testing)
  std::string screen;         // demo: "signin" | "menu" | "system"
  std::string app;            // open this app at start-up without a Zonto account (development)
  std::vector<ScriptStep> script;
  bool dev = false;           // --dev: run the script outside --demo and act on it without window focus
};

class App {
 public:
  explicit App(Options opt);
  ~App();
  int run();

 private:
  // ---- types --------------------------------------------------------------
  enum class Screen { Boot, SignIn, Home, Pages, Hub, System, App };
  enum class Kind { Install, Update, Play, PlayWeb, OpenApp, Installing, Running, Unavailable };
  struct Primary {
    Kind kind;
    std::string label;
    bool enabled;
  };
  enum class Filter { All, Installed, Web, Apps };
  static constexpr int kFilters = 4;
  struct Toast {
    std::string text;
    Color color;
    double born, until;
  };
  struct MenuItem {
    std::string label, sub;
    int id;
    bool enabled = true;
    bool danger = false;
  };
  struct Menu {
    bool open = false;
    std::string title, message;
    std::vector<MenuItem> items;
    int sel = 0;
    double openedAt = 0;
    std::function<void(int)> onPick;
  };
  struct CcItem {
    std::string label;
    int id;
    ui::Icon icon;
    bool enabled = true;
    bool danger = false;
  };
  struct ControlCenter {
    bool open = false;
    double openedAt = 0;
    int row = 1;   // 0 = status cards, 1 = action buttons
    int card = 0;  // focused card
    int sel = 0;   // focused action
    bool signedIn = false;
    std::vector<CcItem> items;
  };
  enum CcId { CcStore = 1, CcApps, CcDownloads, CcInbox, CcAchievements, CcSocial, CcProfile, CcRefresh, CcNetwork, CcBluetooth, CcSettings, CcSignOut, CcPower };
  enum class PanelRow { Resume, Type, Mouse, Volume, Switch, Quit };
  enum class SessionKind { None, Native, WebGame, App };
  struct Session {
    SessionKind kind = SessionKind::None;
    std::string slug, name;
    double start = 0, lastBeat = 0;
    bool selfReports = false;
  };

  // ---- lifecycle ------------------------------------------------------------
  bool initWindow();
  void loadSettings();
  void saveSettings();
  void boot();
  void frame(double now, float dt);
  void handleAction(Action a);

  // ---- account / library ------------------------------------------------------
  void startSignIn();         // phone sign-in (device code); falls back to the browser flow
  void startBrowserSignIn();
  void onSignedIn(const Credentials& creds);
  void resolveAccount(bool again = false);
  void signOut();
  void refreshLibrary(bool quiet);
  void applyLibrary(std::vector<GameEntry> g);
  void loadCachedLibrary();
  void rebuildView();
  void syncDevice();
  void loadDemo();

  // ---- game actions -------------------------------------------------------------
  Primary primaryFor(const GameEntry& g) const;
  void doPrimary(const GameEntry& g);
  void install(const GameEntry& g);
  void launchNative(const GameEntry& g);
  void launchWeb(const GameEntry& g, const std::string& ticketedUrl = {});  // url: already recorded and ticketed
  void playInvite(const hub::AcceptedInvite& a);
  void joinServer(const std::string& slug, const hub::ServerAddress& a);
  const GameEntry* gameBySlug(const std::string& slug) const;
  std::vector<const GameEntry*> updates() const;
  // Environment for the next launch of a game (the lobby or server the player chose to join).
  std::map<std::string, std::pair<double, GameProcess::Env>> joinEnv_;
  void endSession(bool crashed, int code);
  void pollSession(double now);
  const GameEntry* selected() const;
  void selectSlug(const std::string& slug);

  // ---- ui -------------------------------------------------------------------------
  void drawBoot(double now);
  void drawSignIn(double now);
  void drawDeviceSignIn(double now);
  void drawHome(double now, float dt);
  void drawTopBar(double now);
  void drawPages(double now);
  void drawSystem(double now);
  void drawHub(double now);
  void drawSaver(double now);
  void drawHero(const GameEntry* g, double now);
  void drawInfo(const GameEntry* g, double now);
  void drawShelf(double now, float dt);
  void drawTile(const GameEntry& g, float cx, float cy, float size, float focus, double now, bool selected);
  void drawHints(double now);
  void openControlCenter();
  void handleControlCenter(Action a);
  void drawControlCenter(double now);
  void drawTitleBar(const std::string& title);
  float drawPowerBadge(float right, float cy, double now);  // returns the new right edge
  void drawToasts(double now);
  void drawMenu(double now);
  void drawSession(double now);
  void drawMark(float cx, float cy, float size, double now) { drawMarkOn(gfx_, cx, cy, size, now); }
  void drawMarkOn(Gfx& g, float cx, float cy, float size, double now);
  void drawBadge(const GameEntry& g, float cx, float cy, float r, double now);

  // ---- apps (see apps.hpp) -------------------------------------------------------------------
  void initApps();
  static bool isAppSlug(const std::string& slug) { return slug.rfind("app:", 0) == 0; }
  AppModule* appFor(const std::string& slug) const;
  bool onHome(const std::string& slug) const;
  std::vector<AppCard> appCards() const;
  void openApp(AppModule* app);
  bool appsPageOpen() const { return screen_ == Screen::Hub && hub_->view() == HubPages::View::Apps; }  // it shows how installs are doing
  void showApp(AppModule* app);  // its screen, and where leaving it goes
  void leaveApp();
  bool launchApp(const AppLaunch& l);
  void stopApp();
  std::string appProfile_;  // the browser profile of the running app, if it runs in a browser
  void appendApps(std::vector<GameEntry>& g) const;
  void openAppMenu(const GameEntry& g);
  void uninstallApp(const std::string& slug, bool forget);
  void pollUpdater(double now);      // Volcano OS itself
  void checkAppUpdates(bool asked);  // asks each installed app's project whether there is a newer release
  bool newer(const GameEntry& g, const Installed& in) const;  // is g.build an update for what's on disk?
  void startTyping();  // on-screen keyboard over the running app
  void typeIntoSession(double now);
  void setPointer(bool on);  // the controller as a mouse, for the running app
  std::map<std::string, BuildInfo> appLatest_;  // by slug, once known
  double appCheckAt_ = -1e9;
  double updateCheckAt_ = 0;  // when to look for a new Volcano OS next
  std::string updateTold_;    // the version the player has been told about
  bool healthy_ = false;      // this version has been running long enough to trust it
  std::string typeText_;   // waiting for the overlay to get out of the way
  std::atomic<int> sessionNo_{0};  // counts sessions that have ended, for the thread that types
  double typeAt_ = 0;

  void openGameMenu();
  void openSystemMenu();
  void openPage(PageTab t);
  void openHub();  // show whatever screen hub_ was just pointed at
  void askSignOut();
  void resetConsole();
  void applyPrefs();
  void runScript(double now);
  ui::ShowMenu showMenu();
  std::vector<PanelRow> panelRows() const;
  void panelVolume(int d);
  void openSystem(SysTab t);
  void closeSystem();
  void checkFirstRunNetwork();
  void openConfirm(const std::string& title, const std::string& msg, const std::string& okLabel,
                   std::function<void()> onOk);
  void closeMenu() { menu_.open = false; }
  void toast(const std::string& text, Color c = theme::text, double secs = 4.0);
  void setFullscreen(bool on);
  bool saveShot(const std::string& path);

  // ---- in-game overlay ----------------------------------------------------------
  struct GameToast {
    std::string kind, title, body;
    double born, until;
  };
  void initOverlay();
  void shutdownOverlay();
  void beginSession();
  void onGameEvent(const GameEvent& e);
  void openPanel();
  // restoreGame: with no native overlay window the panel lives in the launcher window, so closing
  // it must send the launcher out of the way again, or the game stays hidden behind it.
  void closePanel(bool restoreGame = true);
  void panelAction();
  void pollInbox(double now);
  void pollPower(double now);
  void pollLoginBrowser(double now);
  void leaveLoginBrowser();
  // The browser an app opened to sign in, while it is up: the controller is a mouse in it.
  LoginBrowser login_;
  VirtualMouse mouse_;
  PadMouse padMouse_;
  double loginCheckAt_ = 0, loginAskAt_ = 0, loginMovedAt_ = 0;
  uint32_t loginButtons_ = 0;
  bool loginAsking_ = false;
  std::string loginResult_;  // the address it finished on, which the app wants pasted. Never logged: it holds a key.
  void renderOverlay(double now);
  void drawGameToasts(Gfx& g, double now);
  void drawPanel(Gfx& g, double now);

  // ---- state -------------------------------------------------------------------------
  Options opt_;
  SDL_Window* win_ = nullptr;
  SDL_Renderer* ren_ = nullptr;
  Gfx gfx_;
  Input input_;
  MainQueue main_;
  std::unique_ptr<SysCtl> sysctl_;
  std::unique_ptr<NetCtl> netctl_;  // declared before pool_ so queued jobs never outlive it
  std::unique_ptr<Pool> pool_;
  Api api_;
  std::unique_ptr<Installer> installer_;
  std::unique_ptr<Updater> updater_;
  std::unique_ptr<Art> art_;
  std::unique_ptr<Pages> pages_;
  std::unique_ptr<SystemPages> sys_;
  std::unique_ptr<HubPages> hub_;
  Sfx sfx_;
  std::unique_ptr<AppContext> appCtx_;
  std::vector<std::unique_ptr<AppModule>> apps_;
  AppModule* activeApp_ = nullptr;   // the app whose screen is open
  AppModule* sessionApp_ = nullptr;  // the app whose player process is running
  Screen sysReturn_ = Screen::Home;  // where Back from the system screen goes
  Screen appReturn_ = Screen::Home;  // the same for an app's screen: Home or the Apps page
  Osk osk_;
  Background bg_;
  SignInFlow signin_;
  DeviceSignIn device_;
  SDL_Texture* qrTex_ = nullptr;  // QR of the current verification URL, 1 px per module
  int qrSize_ = 0;
  std::string qrFor_;
  std::unique_ptr<WebView> web_;
  GameProcess proc_;
  Pointer pointer_;  // open = the running app has the controller as its mouse
  bool pointerWaits_ = false;  // until every button is up: a press that was meant for something else

  bool running_ = true;
  bool fullscreen_ = true;
  Screen screen_ = Screen::Boot;
  double screenSince_ = 0;
  std::string bootStatus_ = "STARTING";
  std::string signInError_;
  bool signInBusy_ = false;

  Player player_;
  bool offline_ = false;     // Zonto hasn't answered twice running, whatever the Wi-Fi says
  int netFails_ = 0;
  double reachAt_ = 0;       // when to try again; 0 = nothing to try
  void reached();
  void unreached();
  void pollConnection(double now);
  bool loadingLibrary_ = false;
  std::vector<GameEntry> games_;
  std::vector<int> view_;
  Filter filter_ = Filter::All;
  int sel_ = 0;
  float cam_ = 0;
  std::unordered_map<std::string, float> focusAnim_;
  struct HitRect { float x, y, w, h; int idx; };
  std::vector<HitRect> hits_;

  std::string heroCur_, heroPrev_, heroLive_;  // wanted / fading out / shown (ready)
  double heroSince_ = 0, heroWantAt_ = 0;
  std::string heroWant_;  // what the cursor is on right now (heroCur_ follows after a short rest)
  float infoSlide_ = 1;
  std::string infoSlug_;

  // Overlay state. When the platform has no native overlay window the same
  // content is drawn inside the launcher window instead.
  std::unique_ptr<GameBridge> bridge_;
  std::unique_ptr<OverlayWindow> overlayWin_;
  SDL_Surface* ovSurf_ = nullptr;
  SDL_Renderer* ovRen_ = nullptr;
  Gfx ovGfx_;
  bool ovReady_ = false;
  std::deque<GameToast> gameToasts_;
  bool panel_ = false, quitArmed_ = false;
  bool panelSeen_ = false, panelRetried_ = false;  // the menu's window has had the keyboard / was opened twice
  void watchPanel(double now);
  void logSetup();
  int panelSel_ = 0;
  double panelOpened_ = 0;
  std::string gameStatus_;
  std::vector<std::pair<std::string, std::string>> panelFriends_;
  double lastInvitePoll_ = 0, evTokens_ = 5, evLast_ = 0;
  AudioState panelAudio_;
  PowerWatch power_;
  std::string powerAdvice_;  // which supply this model wants
  double powerAt_ = 0;
  bool powerBusy_ = false, powerNone_ = false;  // a reading is on its way / this isn't a Raspberry Pi
  bool panelVolBusy_ = false, panelVolDirty_ = false;
  int inboxCount_ = 0;
  std::vector<Notification> notes_;  // what the toasts said, for the inbox
  double lastHello_ = 0;             // presence refresh while browsing

  Session sess_;
  bool launching_ = false;
  // While a game or the browser has the screen, the launcher must not act on the controller it
  // keeps reading in the background (that is how Home works over a game), or the player's
  // presses in the game would also press buttons here. Tracked from SDL focus events.
  bool windowFocused_ = true;
  bool covered_ = false;  // the game is over our window, going by how long showing a frame on it took
  bool redraw_ = false;  // the hidden window needs one more frame (it was uncovered or resized)
  bool mainFocused_ = true, overlayFocused_ = false;  // windowFocused_ = either of these
  double inputGraceUntil_ = 0;  // drop non-Home input until then (just after a session or a focus change)
  double lastLaunchAt_ = 0;
  Menu menu_;
  ControlCenter cc_;
  NetStatus ccNet_;
  bool ccNetLoaded_ = false;
  int homeFocus_ = 1;  // Home cursor row: 0 filter tabs, 1 library tiles, 2 action buttons
  int homeAct_ = 0;    // in the action row: 0 primary, 1 options
  std::deque<Toast> toasts_;

  uint64_t frameNo_ = 0;
  double startTime_ = 0;
  size_t scriptPos_ = 0;
  double scriptAt_ = 0;
  SDL_Texture* shotTex_ = nullptr;  // --shot renders here, at exactly the size asked for
  int exitCode_ = 0;
  bool saver_ = false;
  bool stopAsked_ = false;  // the player quit the game from the menu
  double stopAskedAt_ = 0;
  bool panelDemo_ = false;  // --demo --screen panel: a session with no process behind it
  bool fullscreenPref_ = true;
  double saverSince_ = 0;
  double lastMouseMove_ = 0;
};

}  // namespace vos
