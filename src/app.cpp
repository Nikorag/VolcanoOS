#include "app.hpp"

#include <cctype>
#include <SDL_image.h>
#include <SDL_ttf.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "http.hpp"
#include "cmd.hpp"
#include "ext_apps.hpp"
#include "jellyfin_app.hpp"
#include "packages.hpp"
#include "romm_app.hpp"
#include "web_apps.hpp"
#include "json.hpp"
#include "tokenstore.hpp"
#include "webview_util.hpp"
#include "widgets.hpp"

#ifdef _WIN32
#include <winsock2.h>
#else
#include <unistd.h>
#endif

namespace vos {

using nlohmann::json;

namespace {

std::string hostName() {
#ifdef _WIN32
  const char* n = std::getenv("COMPUTERNAME");
  return n ? n : "Windows PC";
#else
  char buf[256] = {0};
  if (gethostname(buf, sizeof buf - 1) == 0 && buf[0]) {
    std::string s = buf;
    if (auto dot = s.find('.'); dot != std::string::npos) s.resize(dot);
    return s;
  }
  return "Unknown device";
#endif
}

}  // namespace

App::App(Options o) : opt_(std::move(o)) {}
App::~App() = default;

// ---- lifecycle ----------------------------------------------------------------

void App::loadSettings() {
  if (!opt_.demo) loadPrefs();
  fullscreen_ = fullscreenPref_ = prefs().fullscreen;
  if (opt_.windowed) fullscreen_ = false;
  if (opt_.fullscreen) fullscreen_ = true;
  if (!opt_.shotPath.empty() && !opt_.fullscreen) fullscreen_ = false;
}

void App::saveSettings() {
  if (!opt_.demo) savePrefs();
}

// Settings changed (or were just loaded): make everything that reads a copy follow.
void App::applyPrefs() {
  input_.setHaptics(prefs().haptics);
  // Only when the setting itself changes: --windowed must survive someone moving the volume slider.
  const bool flipped = prefs().fullscreen != fullscreenPref_;
  fullscreenPref_ = prefs().fullscreen;
  if (win_ && flipped && prefs().fullscreen != fullscreen_ && opt_.shotPath.empty()) {
    fullscreen_ = prefs().fullscreen;
    SDL_SetWindowFullscreen(win_, fullscreen_ ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
  }
}

bool App::initWindow() {
  Uint32 flags = SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_RESIZABLE;
  if (fullscreen_) flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
  win_ = SDL_CreateWindow("Zonto Volcano", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, opt_.width, opt_.height, flags);
  if (!win_) {
    logf("window: %s", SDL_GetError());
    return false;
  }
  ren_ = SDL_CreateRenderer(win_, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
  if (!ren_) ren_ = SDL_CreateRenderer(win_, -1, SDL_RENDERER_SOFTWARE);
  if (!ren_) {
    logf("renderer: %s", SDL_GetError());
    return false;
  }
  SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
  gfx_.lintEnable(opt_.lint);
  return gfx_.init(win_, ren_);
}

void App::setFullscreen(bool on) {
  prefs().fullscreen = on;
  applyPrefs();
  saveSettings();
}

int App::run() {
  httpGlobalInit();
  SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
  SDL_SetHint(SDL_HINT_VIDEO_MAC_FULLSCREEN_SPACES, "0");  // instant, no Spaces animation
  // Never minimise ourselves when a game or the browser takes focus: we must still be there (and
  // raisable) when it closes. We minimise deliberately, only to get out of a game's way.
  SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
#ifdef __linux__
  // Under the console's kiosk compositor (cage) we're a Wayland client. A hint, not
  // SDL_VIDEODRIVER in the environment, so games we launch still choose for themselves.
  // On a desktop (the Deck's Desktop Mode) X11 comes first: only there can the in-game menu go above a game.
  if (!std::getenv("SDL_VIDEODRIVER") && std::getenv("WAYLAND_DISPLAY"))
    SDL_SetHint(SDL_HINT_VIDEODRIVER, isConsole() || !std::getenv("DISPLAY") ? "wayland,x11" : "x11,wayland");
#endif
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_TIMER) != 0) {
    logf("SDL_Init: %s", SDL_GetError());
    return 1;
  }
  if (TTF_Init() != 0) {
    logf("TTF_Init: %s", TTF_GetError());
    return 1;
  }
  IMG_Init(IMG_INIT_PNG | IMG_INIT_JPG | IMG_INIT_WEBP);
  SDL_DisableScreenSaver();  // a launcher on a TV shouldn't blank mid-menu

  pool_ = std::make_unique<Pool>(4);
  // Access tokens last ~1h and refresh tokens rotate: persist each new pair before it's used,
  // and when the server rejects the refresh token, send the player back to sign-in.
  api_.onCredentials = [](const Credentials& c) {
    if (!tokenstore::save(c.serialize())) logf("could not persist refreshed credentials");
  };
  api_.onSessionLost = [this] {
    main_.post([this] {
      signOut();
      signInError_ = "YOUR SIGN-IN EXPIRED. SIGN IN AGAIN.";
    });
  };
  installer_ = std::make_unique<Installer>(api_, main_);
  installer_->setDemo(opt_.demo);
  loadSettings();
  if (!initWindow()) return 1;
  art_ = std::make_unique<Art>(gfx_, *pool_, main_);
  Pages::Hooks hooks;
  hooks.toast = [this](const std::string& t, Color c) { toast(t, c, 5); };
  hooks.text = [this](const std::string& title, const std::string& init, size_t max,
                      std::function<void(const std::string&)> done) {
    osk_.show(title, init, max, std::move(done));
    SDL_StartTextInput();
  };
  hooks.confirm = [this](const std::string& t, const std::string& m, const std::string& ok, std::function<void()> fn) {
    openConfirm(t, m, ok, std::move(fn));
  };
  hooks.menu = showMenu();
  hooks.openGame = [this](const std::string& slug) {
    hub_->openGame(slug);
    openHub();
  };
  hooks.renamed = [this](const std::string& tag) { player_.gamertag = tag; };
  hooks.unauthorized = [this] {
    signOut();
    signInError_ = "YOUR SIGN-IN EXPIRED. SIGN IN AGAIN.";
  };
  hooks.tick = [this] { input_.tick(0.1f, 12); };
  pages_ = std::make_unique<Pages>(gfx_, api_, *art_, *pool_, main_, std::move(hooks));
  initApps();
  netctl_ = createNetCtl(opt_.demo);
  sysctl_ = createSysCtl(opt_.demo, opt_.screen.rfind("low-power", 0) == 0);
  SystemPages::Hooks sh;
  sh.toast = [this](const std::string& t, Color c) { toast(t, c, 5); };
  sh.text = [this](const std::string& title, const std::string& init, size_t max, std::function<void(const std::string&)> done) {
    osk_.show(title, init, max, std::move(done));
    SDL_StartTextInput();
  };
  sh.confirm = [this](const std::string& t, const std::string& m, const std::string& ok, std::function<void()> fn) {
    openConfirm(t, m, ok, std::move(fn));
  };
  sh.tick = [this] { input_.tick(0.1f, 12); };
  // Joined Wi-Fi from the sign-in screen (first boot): go straight back and show the phone code + QR.
  sh.wifiConnected = [this] {
    if (screen_ != Screen::System || sysReturn_ != Screen::SignIn || api_.hasToken() || signInBusy_) return;
    closeSystem();
    startSignIn();
  };
  sh.menu = showMenu();
  sh.pads = [this] { return input_.pads(); };
  sh.prefsChanged = [this] {
    applyPrefs();
    saveSettings();
  };
  sh.soundTest = [this] { if (prefs().uiSounds) sfx_.play(Sfx::Accept, prefs().uiVolume); };
  sh.storedGames = [this] {
    std::vector<StoredGame> out;
    for (auto& [slug, version] : installer_->installs()) {
      const GameEntry* g = gameBySlug(slug);
      const Installed* in = installer_->installed(slug);
      if (in) out.push_back({slug, g ? g->name : slug, version, in->root()});
    }
    return out;
  };
  sh.uninstall = [this](const std::string& slug) {
    const GameEntry* g = gameBySlug(slug);
    const std::string name = upper(g ? g->name : slug);
    if (sess_.slug == slug) return toast("CLOSE " + name + " FIRST", theme::warn);
    if (!installer_->uninstall(slug)) return toast("COULDN'T UNINSTALL " + name, theme::err);
    toast(name + " UNINSTALLED", theme::dim);
    syncDevice();
    rebuildView();
  };
  sh.resetConsole = [this] { resetConsole(); };
  if (!isConsole()) sh.quit = [this] { running_ = false; };
  sh.reachable = [this] { return !offline_; };
  updater_ = std::make_unique<Updater>(*pool_, main_, opt_.demo);
  sh.updater = updater_.get();
  sh.restartUpdated = [this] {
    if (sess_.kind != SessionKind::None) return toast("CLOSE " + upper(sess_.name) + " FIRST", theme::warn);
    for (auto& j : installer_->jobs())
      if (j->active()) return toast("WAIT FOR DOWNLOADS TO FINISH FIRST", theme::warn);
    if (opt_.demo) return toast("DEMO: WOULD RESTART", theme::ok);
    running_ = false;  // the system starts the launcher again, and that picks the version
  };
  sys_ = std::make_unique<SystemPages>(gfx_, *netctl_, *sysctl_, *pool_, main_, std::move(sh));
  HubPages::Hooks hh;
  hh.toast = [this](const std::string& t, Color c) { toast(t, c, 5); };
  hh.text = [this](const std::string& title, const std::string& init, size_t max, std::function<void(const std::string&)> done) {
    osk_.show(title, init, max, std::move(done));
    SDL_StartTextInput();
  };
  hh.confirm = [this](const std::string& t, const std::string& m, const std::string& ok, std::function<void()> fn) { openConfirm(t, m, ok, std::move(fn)); };
  hh.menu = showMenu();
  hh.unauthorized = [this] {
    signOut();
    signInError_ = "YOUR SIGN-IN EXPIRED. SIGN IN AGAIN.";
  };
  hh.tick = [this] { input_.tick(0.1f, 12); };
  hh.game = [this](const std::string& slug) { return gameBySlug(slug); };
  hh.primary = [this](const std::string& slug) -> std::pair<std::string, bool> {
    const GameEntry* g = gameBySlug(slug);
    if (!g) return {"Not in your library", false};
    const Primary p = primaryFor(*g);
    return {p.label, p.enabled};
  };
  hh.runPrimary = [this](const std::string& slug) {
    if (const GameEntry* g = gameBySlug(slug)) doPrimary(*g);
  };
  hh.refreshLibrary = [this] { refreshLibrary(true); };
  hh.playInvite = [this](const hub::AcceptedInvite& a) { playInvite(a); };
  hh.joinServer = [this](const std::string& slug, const hub::ServerAddress& a) { joinServer(slug, a); };
  hh.inboxCount = [this](int n) { inboxCount_ = n; };
  hh.notifications = [this]() -> const std::vector<Notification>& { return notes_; };
  hh.updates = [this] { return updates(); };
  hh.update = [this](const std::string& slug) {
    if (sess_.slug == slug) return toast("CLOSE IT FIRST", theme::warn);
    if (const GameEntry* g = gameBySlug(slug)) install(*g);
  };
  hh.apps = [this] { return appCards(); };
  hh.appMenu = [this](const std::string& slug) {
    if (const GameEntry* g = gameBySlug(slug)) openAppMenu(*g);
  };
  hub_ = std::make_unique<HubPages>(gfx_, api_, *art_, *installer_, *pool_, main_, std::move(hh));
  bg_.init();
  input_.init();
  // Interface sounds follow the haptic feedback points: light = moving, firm = chosen.
  input_.onTick = [this](float strength) {
    if (!prefs().uiSounds || sess_.kind != SessionKind::None) return;
    sfx_.play(strength < 0.18f ? Sfx::Move : strength < 0.45f ? Sfx::Accept : Sfx::Success, prefs().uiVolume);
  };
  applyPrefs();
  web_ = createWebView();
  web_->setMessageHandler([this](const std::string& json) {
    GameEvent e;
    if (GameBridge::parse(json, e)) onGameEvent(e);
  });
  initOverlay();
  if (fullscreen_) SDL_ShowCursor(SDL_DISABLE);

  installer_->onFinished = [this](const std::string& slug, bool ok, bool cancelled, const std::string& msg) {
    std::string name = slug;
    for (auto& g : games_)
      if (g.slug == slug) name = g.name;
    if (ok) {
      if (!appsPageOpen()) toast(upper(name) + (isAppSlug(slug) ? " IS INSTALLED" : " IS READY TO PLAY"), theme::ok);
      if (const Installed* in = installer_->installed(slug); in && isAppSlug(slug)) {
        BuildInfo& b = appLatest_[slug];  // what the install found may be newer than the last check
        b.version = in->version;
        for (auto& g : games_)
          if (g.slug == slug) { g.build.version = in->version; g.hasBuild = true; }
      }
      input_.tick(0.5f, 80);
      syncDevice();
      if (!opt_.app.empty() && slug == "app:" + opt_.app && screen_ == Screen::Home) openApp(appFor(slug));
    } else if (cancelled) {
      toast("INSTALL CANCELLED", theme::dim);
    } else {
      toast(upper(name) + ": " + msg, theme::err, 7);
    }
    rebuildView();
  };

  startTime_ = nowSeconds();
  if (!opt_.demo) installer_->scan();
  boot();

  double last = nowSeconds();
  int stalls = 0;
  while (running_) {
    double now = nowSeconds();
    if (sess_.kind != SessionKind::None && now - last > 0.4 && ++stalls <= 20)
      logf("held up for %.0f ms during a session", (now - last) * 1000);
    float dt = static_cast<float>(std::min(0.1, now - last));
    last = now;

    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      switch (e.type) {
        case SDL_QUIT: running_ = false; break;
        case SDL_WINDOWEVENT: {
          // The overlay (a second window on Linux) counts as "us" having the screen.
          const bool isOverlay = overlayWin_ && overlayWin_->windowId() != 0 && e.window.windowID == overlayWin_->windowId();
          // (On a desktop. Where the menu needs the focus the game covers us completely, and that frame would hold it up.)
          if ((e.window.event == SDL_WINDOWEVENT_EXPOSED || e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) && overlayWin_ && !overlayWin_->expectsFocus()) redraw_ = true;
          if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
            (isOverlay ? overlayFocused_ : mainFocused_) = false;
            const bool was = windowFocused_;
            windowFocused_ = mainFocused_ || overlayFocused_;
            if (was && !windowFocused_) logf("launcher lost focus (session=%d)", static_cast<int>(sess_.kind));
          } else if (e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
            (isOverlay ? overlayFocused_ : mainFocused_) = true;
            if (isOverlay && !panelSeen_ && panel_) logf("menu has the screen after %.0f ms", (now - panelOpened_) * 1000);
            if (isOverlay) panelSeen_ = true;
            if (!windowFocused_) {
              if (!isOverlay) inputGraceUntil_ = now + 0.4;  // the press that brought us back isn't ours to act on
              logf("launcher gained focus (session=%d)", static_cast<int>(sess_.kind));
            }
            windowFocused_ = true;
          }
          break;
        }
        case SDL_MOUSEMOTION:
          lastMouseMove_ = now;
          input_.noteActivity(now);
          saver_ = false;
          if (fullscreen_) SDL_ShowCursor(SDL_ENABLE);
          break;
        case SDL_MOUSEWHEEL:
          input_.push(e.wheel.y > 0 || e.wheel.x < 0 ? Action::Left : Action::Right);
          break;
        case SDL_MOUSEBUTTONDOWN:
          if (screen_ == Screen::Home && !menu_.open && sess_.kind == SessionKind::None && e.button.button == SDL_BUTTON_LEFT) {
            // Map window pixels -> UI units and hit-test the shelf.
            int ww, wh, ow, oh;
            SDL_GetWindowSize(win_, &ww, &wh);
            SDL_GetRendererOutputSize(ren_, &ow, &oh);
            float px = e.button.x * (static_cast<float>(ow) / ww) / gfx_.scale();
            float py = e.button.y * (static_cast<float>(oh) / wh) / gfx_.scale();
            for (auto& h : hits_) {
              if (px >= h.x && px <= h.x + h.w && py >= h.y && py <= h.y + h.h) {
                homeFocus_ = 1;
                if (h.idx == sel_) input_.push(Action::Accept);
                else sel_ = h.idx;
                break;
              }
            }
          }
          break;
        case SDL_TEXTINPUT:
          input_.noteActivity(now);
          if (osk_.isOpen()) osk_.typeText(e.text.text);
          break;
        case SDL_KEYDOWN:
          if (osk_.isOpen()) {
            // Physical keyboard types straight into the on-screen keyboard.
            SDL_Keycode k = e.key.keysym.sym;
            if (k == SDLK_BACKSPACE) { osk_.backspace(); continue; }
            if (k == SDLK_RETURN || k == SDLK_KP_ENTER) { osk_.submit(); SDL_StopTextInput(); continue; }
            if (k == SDLK_ESCAPE) { osk_.cancel(); SDL_StopTextInput(); continue; }
            if (k < 0x80 && k >= 32 && !(e.key.keysym.mod & KMOD_CTRL)) continue;  // text arrives via SDL_TEXTINPUT
          }
          if (e.key.keysym.sym == SDLK_F11 || (e.key.keysym.sym == SDLK_RETURN && (e.key.keysym.mod & KMOD_ALT))) {
            setFullscreen(!fullscreen_);
            continue;
          }
          input_.handle(e);
          break;
        default: input_.handle(e); break;
      }
    }
    if (fullscreen_ && now - lastMouseMove_ > 2.5) SDL_ShowCursor(SDL_DISABLE);

    runScript(now);
    // Nobody has touched anything for a while: protect the TV.
    if (sess_.kind != SessionKind::None) input_.noteActivity(now);
    const double idleFor = now - std::max(startTime_, input_.lastActivity());
    if (!saver_ && opt_.shotPath.empty() && prefs().idleMinutes > 0 && idleFor > prefs().idleMinutes * 60.0) {
      saver_ = true;
      saverSince_ = now;
    }

    // While a game has the screen, F10 (read straight from the keyboard device) opens the Volcano OS menu.
    input_.setBackgroundHotkey(!opt_.demo && sess_.kind != SessionKind::None && !windowFocused_);
    input_.setBackgroundPads(sess_.kind != SessionKind::None && !panelDemo_);
    // The controller is the menu's alone while that is open, and a mouse and nothing else while it is one.
    input_.setExclusive(sess_.kind != SessionKind::None && (pointer_.isOpen() || (overlayWin_ && (panel_ || osk_.isOpen() || login_.pid))));
    input_.update(now);
    Action a;
    while (input_.poll(a)) handleAction(a);
    main_.drain();
    pollSession(now);
    pollInbox(now);
    pollPower(now);
    pollUpdater(now);
    pollConnection(now);
    pollLoginBrowser(now);
    if (screen_ == Screen::App && activeApp_ && sess_.kind == SessionKind::None) activeApp_->tick(now);
    if (pointer_.isOpen()) {
      const Input::PadInfo pad = Pointer::merge(input_.pads());
      pointerWaits_ = panel_ || osk_.isOpen() || (pointerWaits_ && pad.buttons);
      if (pointerWaits_) pointer_.release();
      else pointer_.update(pad, now);
    }

    if (!opt_.shotPath.empty()) {
      // Off-screen, so the picture is exactly --size whatever the window or display did to it.
      if (!shotTex_) shotTex_ = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, opt_.width, opt_.height);
      SDL_SetRenderTarget(ren_, shotTex_);
    }
    const bool last_ = !opt_.shotPath.empty() && static_cast<int>(frameNo_) + 1 >= opt_.shotFrame;
    gfx_.lintStrict(last_);
    // Hidden behind a browser, a redraw waits about 100 ms for the compositor. The pointer can't.
    const bool pointing = (login_.pid || (pointer_.isOpen() && (!mainFocused_ || covered_))) && !panel_ && !osk_.isOpen() &&
                          !(overlayWin_ && overlayWin_->visible());
    // Nobody can see our own window behind a game, and showing a frame on it can take the compositor a second.
    // Only on Linux, and only if the menu has a window of its own to be drawn in.
    bool hidden = false;
#ifdef __linux__
    hidden = overlayWin_ && ovReady_ && sess_.kind != SessionKind::None && (!mainFocused_ || covered_) && !panelDemo_ && !redraw_ && opt_.shotPath.empty();
#endif
    if (hidden || pointing) renderOverlay(now);
    else {
      redraw_ = false;
      frame(now, dt);
      // With no keyboard plugged in the console's compositor never tells us we lost the screen, but a frame on a
      // window nobody can see takes it a second. (Less for a mouse, which that would make jerky: but not before the
      // app has had time to open, because until then our window is the one on the screen.)
      const double slow = pointer_.isOpen() && now - sess_.start > 3 ? 0.08 : 0.5;
      if (sess_.kind != SessionKind::None && overlayWin_ && overlayWin_->expectsFocus() && nowSeconds() - now > slow) covered_ = true;
    }
    watchPanel(now);
    ++frameNo_;
    if (last_) {
      if (!saveShot(opt_.shotPath)) exitCode_ = 4;
      running_ = false;
    }
    if (!opt_.shotPath.empty()) SDL_Delay(12);  // nothing paces us off-screen, and animations run on real time
    // A running game doesn't need us at 60 fps.
    if (pointing) SDL_Delay(8);
    else if (hidden) SDL_Delay(panel_ || osk_.isOpen() ? 16 : 30);  // nothing is drawn: this is only how soon the menu opens
    else if (sess_.kind != SessionKind::None) SDL_Delay((panel_ || !gameToasts_.empty()) ? 30 : 90);
  }

  // ---- teardown ----------------------------------------------------------------
  sfx_.shutdown();
  SDL_SetRenderTarget(ren_, nullptr);
  if (shotTex_) SDL_DestroyTexture(shotTex_);
  signin_.cancel();
  device_.cancel();
  if (qrTex_) SDL_DestroyTexture(qrTex_);
  qrTex_ = nullptr;
  bridge_.reset();
  if (overlayWin_) overlayWin_->show(false);
  if (web_ && web_->isOpen()) web_->close();
  if (sess_.kind != SessionKind::None && api_.hasToken() && !opt_.demo) {
    api_.presence(std::nullopt);  // don't leave "now playing" behind
  }
  // Background jobs use everything below, so they have to be over before any of it goes away.
  netctlShutdown();  // cancel any scan/connect so the pool can drain
  pool_.reset();
  hub_.reset();
  installer_.reset();
  updater_.reset();
  sys_.reset();
  pages_.reset();
  shutdownOverlay();
  art_.reset();
  gfx_.shutdown();
  input_.shutdown();
  if (ren_) SDL_DestroyRenderer(ren_);
  if (win_) SDL_DestroyWindow(win_);
  IMG_Quit();
  TTF_Quit();
  SDL_Quit();
  httpGlobalCleanup();
  if (opt_.lint && gfx_.lintViolations() > 0) {
    logf("UI LINT: %d violation(s)", gfx_.lintViolations());
    return 3;
  }
  return exitCode_;
}

// Reads the current render target before anything else is drawn. False if there was nothing to see.
bool App::saveShot(const std::string& path) {
  int w = 0, h = 0;
  if (SDL_Texture* t = SDL_GetRenderTarget(ren_)) SDL_QueryTexture(t, nullptr, nullptr, &w, &h);
  else SDL_GetRendererOutputSize(ren_, &w, &h);
  SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
  if (!s) return false;
  bool ok = SDL_RenderReadPixels(ren_, nullptr, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch) == 0;
  if (!ok) logf("screenshot failed: %s", SDL_GetError());
  if (ok) {
    bool blank = true;
    const Uint32 first = *static_cast<Uint32*>(s->pixels) | 0xff000000u;
    for (int y = 0; y < h; ++y) {
      Uint32* row = reinterpret_cast<Uint32*>(static_cast<Uint8*>(s->pixels) + y * s->pitch);
      for (int x = 0; x < w; ++x) {
        row[x] |= 0xff000000u;
        blank = blank && row[x] == first;
      }
    }
    ok = IMG_SavePNG(s, path.c_str()) == 0;
    if (!ok) logf("screenshot failed: %s", IMG_GetError());
    else if (blank) { logf("screenshot %s is blank", path.c_str()); ok = false; }
    else logf("screenshot written: %s (%dx%d)", path.c_str(), w, h);
  }
  SDL_FreeSurface(s);
  return ok;
}

void App::runScript(double now) {
  if (!(opt_.demo || opt_.dev || !opt_.app.empty()) || scriptPos_ >= opt_.script.size() || frameNo_ <= 20) return;
  const ScriptStep& st = opt_.script[scriptPos_];
  if (scriptAt_ == 0) scriptAt_ = now;
  switch (st.kind) {
    case ScriptStep::Press:
      if (frameNo_ % 6 != 0) return;
      input_.noteActivity(now);
      input_.push(st.action);
      break;
    case ScriptStep::Wait:
      if (now - scriptAt_ < st.secs) return;
      break;
    case ScriptStep::Settle:  // nothing loading, installing or playing (or 60 s went by)
      if (now - scriptAt_ < 0.7) return;
      if ((screen_ == Screen::Boot || signInBusy_ || loadingLibrary_ || launching_ || sess_.kind != SessionKind::None || !installer_->jobs().empty()) && now - scriptAt_ < 60) return;
      break;
    case ScriptStep::Type:
      if (osk_.isOpen()) {
        osk_.typeText(st.text);
        osk_.submit();
        SDL_StopTextInput();
      } else {
        logf("script: nothing to type into");
      }
      break;
    case ScriptStep::Pad:
      if (frameNo_ % 6 != 0) return;
      if (!input_.scriptPad(st.text)) logf("script: controller step '%s' failed", st.text.c_str());
      break;
    case ScriptStep::Shot:
      if (opt_.shotPath.empty()) {
        if (!shotTex_) shotTex_ = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, opt_.width, opt_.height);
        SDL_SetRenderTarget(ren_, shotTex_);
        frame(now, 0.016f);
        saveShot(st.text);
        SDL_SetRenderTarget(ren_, nullptr);
      }
      break;
  }
  ++scriptPos_;
  scriptAt_ = 0;
  if (scriptPos_ == opt_.script.size() && opt_.dev) running_ = false;
}

// ---- account ------------------------------------------------------------------

void App::boot() {
  screenSince_ = nowSeconds();
  if (opt_.demo) {
    loadDemo();
    screen_ = (opt_.screen == "signin" || opt_.screen == "signin-phone") ? Screen::SignIn : Screen::Home;
    if (opt_.screen == "signin-phone") startSignIn();  // demo: fixture code, no network
    pages_->loadDemo();
    hub_->loadDemo();
    if (opt_.screen == "system") openSystemMenu();
    if (opt_.screen == "achievements") openPage(PageTab::Achievements);
    if (opt_.screen == "social") openPage(PageTab::Social);
    if (opt_.screen == "profile") openPage(PageTab::Profile);
    if (opt_.screen == "wifi") openSystem(SysTab::Wifi);
    if (opt_.screen == "bluetooth") openSystem(SysTab::Bluetooth);
    if (opt_.screen.rfind("about-", 0) == 0) updater_->demoScreen(opt_.screen.substr(6));
    if (opt_.screen.rfind("about", 0) == 0 || opt_.screen == "low-power-about") openSystem(SysTab::About);
    if (opt_.screen == "sound") openSystem(SysTab::Sound);
    if (opt_.screen == "display") openSystem(SysTab::Display);
    if (opt_.screen == "storage") openSystem(SysTab::Storage);
    if (opt_.screen == "controllers") openSystem(SysTab::Controllers);
    if (opt_.screen == "saver") {
      saver_ = true;
      saverSince_ = nowSeconds() - 5;
    }
    if (opt_.screen == "panel" || opt_.screen == "low-power-game") {  // the in-game menu, drawn in the launcher because no game is running
      sess_.kind = SessionKind::Native;
      sess_.slug = "carve-the-fate";
      sess_.name = "Carve The Fate";
      sess_.start = nowSeconds() - 754;
      panelDemo_ = true;
      openPanel();
    }
    if (opt_.screen == "apps") {
      hub_->openApps();
      openHub();
    }
    for (const char* n : {"game", "game-achievements", "game-boards", "game-notes", "game-servers", "store", "product", "product-buy", "inbox", "downloads"})
      if (opt_.screen == n) {
        hub_->demoScreen(n);
        openHub();
      }
    if (opt_.screen.rfind("jellyfin", 0) == 0) {  // jellyfin | jellyfin-setup | jellyfin-code
      if (AppModule* a = appFor("app:jellyfin")) {
        openApp(a);
        a->demoScreen(opt_.screen.size() > 9 ? opt_.screen.substr(9) : "");
      }
    }
    for (auto& app : apps_) {  // ID | ID-problem | ID-tile (its place on the Apps page) | ID-menu | ID-panel | ...
      if (!app->package()) continue;
      const std::string n = app->info().id, slug = "app:" + n;
      if (opt_.screen.rfind(n, 0) != 0) continue;
      const std::string what = opt_.screen.size() > n.size() + 1 ? opt_.screen.substr(n.size() + 1) : "";
      const GameEntry* g = gameBySlug(slug);
      AppModule* a = appFor(slug);
      if (!a || !g) continue;
      if (what == "tile" || what == "menu") {
        hub_->openApps(slug);
        openHub();
        if (what == "menu") openAppMenu(*g);
      } else if (what == "panel") {
        sess_.kind = SessionKind::App;
        sess_.slug = slug;
        sess_.name = g->name;
        sess_.start = nowSeconds() - 754;
        sessionApp_ = a;
        panelDemo_ = true;
        openPanel();
      } else {
        showApp(a);
        a->demoScreen(what);
      }
    }
    return;
  }
  if (!opt_.app.empty()) {  // development: straight into an app, no Zonto account needed
    screen_ = Screen::Home;
    const std::string slug = "app:" + opt_.app;
    AppModule* a = appFor(slug);
    if (a && a->package() && !installer_->installed(slug)) installer_->start(slug, a->info().name, {}, a->package()->source);  // opens when done
    else if (a) openApp(a);
    else logf("--app: no such app '%s'", opt_.app.c_str());
    return;
  }
  auto tok = tokenstore::load();
  if (!tok) {
    screen_ = Screen::SignIn;
    checkFirstRunNetwork();
    return;
  }
  api_.setCredentials(Credentials::parse(*tok));
  bootStatus_ = "CONNECTING";
  resolveAccount();
}

// again: a retry in the background, which leaves the sign-in screen alone until there is an answer.
void App::resolveAccount(bool again) {
  bootStatus_ = "CONNECTING";
  if (screen_ != Screen::Home && !again) screen_ = Screen::Boot;
  signInBusy_ = true;
  pool_->run<Result<Player>>(
      main_, [this] { return api_.me(); },
      [this](Result<Player> r) {
        signInBusy_ = false;
        if (r.ok) {
          player_ = r.value;
          reached();
          json j = {{"id", player_.id}, {"gamertag", player_.gamertag}, {"level", player_.level}};
          writeFileAtomic(dataDir() / "player.json", j.dump());
          screen_ = Screen::Home;
          screenSince_ = nowSeconds();
          loadCachedLibrary();
          refreshLibrary(true);
          lastInvitePoll_ = 0;
        } else if (r.unauthorized()) {
          reached();
          tokenstore::clear();
          api_.setToken("");
          signInError_ = "YOUR SIGN-IN EXPIRED. SIGN IN AGAIN.";
          screen_ = Screen::SignIn;
          screenSince_ = nowSeconds();
        } else if (r.unreachable()) {
          std::string text;
          json j;
          if (readFile(dataDir() / "player.json", text)) j = json::parse(text, nullptr, false);
          if (j.is_object() && j.contains("gamertag")) {
            player_.id = j.value("id", int64_t(0));
            player_.gamertag = j.value("gamertag", "");
            player_.level = j.value("level", 0);
            screen_ = Screen::Home;
            screenSince_ = nowSeconds();
            loadCachedLibrary();
            unreached();  // often just the Wi-Fi still joining: another try follows in seconds
          } else {
            signInError_ = "CAN'T REACH ZONTO. CHECK YOUR CONNECTION.";
            if (screen_ != Screen::SignIn) screenSince_ = nowSeconds();
            screen_ = Screen::SignIn;
            unreached();
          }
        } else {
          reached();
          signInError_ = upper(r.error);
          screen_ = Screen::SignIn;
          screenSince_ = nowSeconds();
        }
      });
}

static std::string deviceName() {
  std::string n = "Zonto Volcano";
#ifndef _WIN32
  char host[128] = {};
  if (gethostname(host, sizeof host - 1) == 0 && host[0]) n += std::string(" (") + host + ")";
#endif
  return n;
}

void App::startSignIn() {
  signInError_.clear();
  if (opt_.demo) return device_.startDemo();
  device_.start(api_.base(), deviceName());
}

void App::startBrowserSignIn() {
  signInError_.clear();
  device_.reset();
  signin_.start(api_.base());
}

void App::onSignedIn(const Credentials& creds) {
  tokenstore::save(creds.serialize());
  api_.setCredentials(creds);
  resolveAccount();
}

void App::signOut() {
  if (web_ && web_->isOpen()) web_->close();
  tokenstore::clear();
  api_.setToken("");
  std::error_code ec;
  fs::remove(dataDir() / "player.json", ec);
  fs::remove(dataDir() / "library.json", ec);
  games_.clear();
  view_.clear();
  if (pages_) pages_->reset();
  if (hub_) hub_->reset();
  notes_.clear();
  joinEnv_.clear();
  menu_ = Menu{};
  cc_.open = false;
  osk_.cancel();
  player_ = {};
  screen_ = Screen::SignIn;
  screenSince_ = nowSeconds();
  signInError_.clear();
}

// ---- library --------------------------------------------------------------------

void App::loadCachedLibrary() {
  std::string text;
  if (readFile(dataDir() / "library.json", text)) applyLibrary(Api::parseLibrary(text));
}

void App::refreshLibrary(bool quiet) {
  if (opt_.demo) {
    if (!quiet) toast("LIBRARY UP TO DATE", theme::dim, 2.5);
    return;
  }
  if (loadingLibrary_ || !api_.hasToken()) return;
  loadingLibrary_ = true;
  using R = std::pair<Result<std::vector<GameEntry>>, std::string>;
  pool_->run<R>(
      main_,
      [this] {
        std::string raw;
        auto r = api_.library(&raw);
        return R{std::move(r), std::move(raw)};
      },
      [this, quiet](R r) {
        loadingLibrary_ = false;
        auto& res = r.first;
        if (res.ok) {
          reached();
          writeFileAtomic(dataDir() / "library.json", r.second);
          applyLibrary(std::move(res.value));
          checkAppUpdates(false);
          if (!quiet) toast("LIBRARY UP TO DATE", theme::dim, 2.5);
        } else if (res.unauthorized()) {
          reached();
          signOut();
          signInError_ = "YOUR SIGN-IN EXPIRED. SIGN IN AGAIN.";
        } else if (res.unreachable()) {
          const bool known = offline_;
          unreached();
          if (!quiet && offline_ == known) toast("NO ANSWER FROM ZONTO. TRYING AGAIN SOON.", theme::warn, 4);
        } else {
          reached();
          toast(upper(res.error), theme::err, 6);
        }
      });
}

// ---- connection -------------------------------------------------------------------
// "Offline" means Zonto didn't answer, not that the Wi-Fi is down. One lost request proves nothing, so it takes
// two; and it never sticks, because we keep asking until there is an answer.

void App::reached() {
  netFails_ = 0;
  reachAt_ = 0;
  if (!offline_) return;
  offline_ = false;
  logf("connection: Zonto answers again");
  if (screen_ == Screen::Home) toast("BACK ONLINE", theme::ok, 3);
}

void App::unreached() {
  static const double wait[] = {3, 5, 10, 20, 30};
  ++netFails_;
  reachAt_ = nowSeconds() + wait[std::min(netFails_, 5) - 1];
  if (netFails_ < 2 || offline_) return;
  offline_ = true;
  logf("connection: no answer from Zonto");
  if (screen_ == Screen::Home) toast("CAN'T REACH ZONTO. SHOWING YOUR LAST LIBRARY.", theme::warn, 5);
}

void App::pollConnection(double now) {
  if (reachAt_ == 0 || now < reachAt_ || opt_.demo || !api_.hasToken()) return;
  if (loadingLibrary_ || signInBusy_ || sess_.kind != SessionKind::None || screen_ == Screen::Boot) return;
  const bool known = !player_.gamertag.empty();
  if (!known && screen_ != Screen::SignIn) return;
  reachAt_ = 0;  // set again if this try fails too
  if (known) refreshLibrary(true);
  else resolveAccount(true);
}

void App::applyLibrary(std::vector<GameEntry> g) {
  std::string keep;
  if (const GameEntry* s = selected()) keep = s->slug;
  // Pinned first, then recently played, then never-played alphabetically.
  std::stable_sort(g.begin(), g.end(), [](const GameEntry& a, const GameEntry& b) {
    const bool pa = prefs().isPinned(a.slug), pb = prefs().isPinned(b.slug);
    if (pa != pb) return pa;
    if (a.lastPlayedAt != b.lastPlayedAt) return a.lastPlayedAt > b.lastPlayedAt;
    return upper(a.name) < upper(b.name);
  });
  appendApps(g);
  games_ = std::move(g);
  rebuildView();
  if (!keep.empty())
    for (size_t i = 0; i < view_.size(); ++i)
      if (games_[view_[i]].slug == keep) sel_ = static_cast<int>(i);
  syncDevice();
}

void App::rebuildView() {
  std::string keep;
  if (const GameEntry* s = selected()) keep = s->slug;
  view_.clear();
  for (size_t i = 0; i < games_.size(); ++i) {
    const GameEntry& g = games_[i];
    bool ok = true;
    const bool isApp = isAppSlug(g.slug);
    if (isApp && !onHome(g.slug)) continue;  // it's on the Apps page
    if (filter_ == Filter::Installed) ok = !isApp && installer_->installed(g.slug) != nullptr;
    else if (filter_ == Filter::Web) ok = !isApp && g.isWeb();
    else if (filter_ == Filter::Apps) ok = isApp;
    if (ok) view_.push_back(static_cast<int>(i));
  }
  // What can't run on this machine goes to the end, whatever it was sorted by.
  std::stable_partition(view_.begin(), view_.end(), [this](int i) { return primaryFor(games_[i]).kind != Kind::Unavailable; });
  sel_ = std::min(sel_, std::max(0, static_cast<int>(view_.size()) - 1));
  if (!keep.empty())
    for (size_t i = 0; i < view_.size(); ++i)
      if (games_[view_[i]].slug == keep) sel_ = static_cast<int>(i);
}

// Home has the apps that are ready to use. The rest wait on the Apps page.
bool App::onHome(const std::string& slug) const {
  const AppModule* a = appFor(slug);
  return a && (!a->package() || installer_->installed(slug));
}

const GameEntry* App::gameBySlug(const std::string& slug) const {
  for (auto& g : games_)
    if (g.slug == slug) return &g;
  return nullptr;
}

std::vector<const GameEntry*> App::updates() const {
  std::vector<const GameEntry*> out;
  for (auto& g : games_)
    if (const Installed* i = installer_->installed(g.slug); i && newer(g, *i)) out.push_back(&g);
  return out;
}

void App::selectSlug(const std::string& slug) {
  for (size_t i = 0; i < view_.size(); ++i)
    if (games_[static_cast<size_t>(view_[i])].slug == slug) sel_ = static_cast<int>(i);
}

const GameEntry* App::selected() const {
  if (view_.empty() || sel_ < 0 || sel_ >= static_cast<int>(view_.size())) return nullptr;
  return &games_[view_[sel_]];
}

void App::syncDevice() {
  if (opt_.demo || !api_.hasToken()) return;
  fs::path keyFile = dataDir() / "device.json";
  std::string key;
  std::string text;
  if (readFile(keyFile, text)) {
    json j = json::parse(text, nullptr, false);
    if (j.is_object()) key = j.value("deviceKey", "");
  }
  // The API accepts 8-64 letters, digits or dashes; base64url's '_' is not allowed, so older keys regenerate.
  auto valid = [](const std::string& k) {
    if (k.size() < 8 || k.size() > 64) return false;
    for (char c : k) if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-') return false;
    return true;
  };
  if (!valid(key)) {
    key = randomToken(18);
    for (char& c : key) if (c == '_') c = '-';
    writeFileAtomic(keyFile, json{{"deviceKey", key}}.dump());
  }
  auto [platform, arch] = buildTarget();
  json installs = json::array();
  for (auto& [slug, version] : installer_->installs())
    if (!isAppSlug(slug)) installs.push_back({{"slug", slug}, {"version", version}});  // apps aren't Zonto's business
  json body = {{"deviceKey", key}, {"name", hostName()}, {"platform", platform},
               {"arch", arch},     {"launcherVersion", VOS_VERSION}, {"installs", installs}};
  pool_->submit([this, b = body.dump()] {
    auto r = api_.syncDevice(b);
    if (!r.ok) logf("device sync: %s", r.error.c_str());
  });
}

// ---- demo fixtures ----------------------------------------------------------------

void App::loadDemo() {
  auto mk = [](const char* slug, const char* name, const char* tags, const char* blurb, bool build, const char* ver,
               uint64_t size, bool web, int mins, int au, int at, const char* last) {
    GameEntry g;
    g.slug = slug;
    g.name = name;
    g.tags = tags;
    g.blurb = blurb;
    g.hasBuild = build;
    g.build.version = ver;
    g.build.exePath = build ? "game" : "";
    g.build.sizeBytes = size;
    if (web) g.playUrl = std::string("https://example.invalid/") + slug;
    g.minutesPlayed = mins;
    g.achUnlocked = au;
    g.achTotal = at;
    g.lastPlayedAt = last;
    return g;
  };
  std::vector<GameEntry> g = {
      mk("carve-the-fate", "Carve The Fate", "ACTION · ROGUELIKE",
         "Hack through a drowned kingdom one decision at a time. Every blade you forge rewrites the tide, and every death carves a little more of the map.",
         true, "1.4.0", 1288490188ull, false, 1830, 7, 24, "2026-10-28T20:11:00Z"),
      mk("peggy", "Peggy!", "PUZZLE · COZY",
         "A pinball-flavoured puzzle about a very determined hedgehog and a very large pile of buttons.", true, "2.1.0",
         412000000ull, true, 640, 12, 12, "2026-10-26T18:00:00Z"),
      mk("cycic-citizen", "Cycic Citizen", "SIM · CITY",
         "Build a bike-first city from a single cobbled road. Keep everyone moving, dry and mildly smug.", true, "0.9.2",
         905000000ull, false, 95, 2, 18, "2026-10-20T09:30:00Z"),
      mk("fruit-heist", "Fruit Heist", "ARCADE · CO-OP",
         "Four thieves, one orchard, zero chill. Plan the job, grab the pears, and get out before the farmer wakes.", true,
         "1.0.3", 220000000ull, true, 0, 0, 9, ""),
      mk("hungry-birds", "Hungry Birds", "CASUAL · FREE",
         "Feed the flock before the sun sets. Playable instantly in your browser.", false, "", 0, true, 210, 4, 8,
         "2026-10-15T12:00:00Z"),
      mk("pine", "Pine", "ADVENTURE · NARRATIVE",
         "A quiet walk through a forest that remembers you. Short, strange and worth the whole afternoon.", true, "1.0.0",
         160000000ull, false, 45, 1, 6, "2026-10-01T22:45:00Z"),
      mk("signal-decay", "Signal Decay", "SURVIVAL · HORROR",
         "Keep the relay alive. Whatever is on the other end is getting louder.", true, "1.4.0", 2100000000ull, false, 0,
         0, 20, ""),
      mk("dust-choir", "Dust Choir", "MUSIC · EXPLORATION",
         "Sing the desert awake. A game about resonance, patience, and very large instruments.", false, "", 0, false, 0,
         0, 14, ""),
  };
  // Real public artwork, so screenshots exercise text legibility over busy images.
  const std::string art = "https://storage.googleapis.com/zontohub-game-art/games/";
  auto setArt = [&](const char* slug, const char* logo, const char* hero) {
    for (auto& e : g)
      if (e.slug == slug) {
        if (*logo) e.logoUrl = art + logo;
        if (*hero) e.heroUrl = art + hero;
      }
  };
  setArt("carve-the-fate", "carve-the-fate/hd-carve-art.jpg", "carve-the-fate/hd-carve-hero.jpg");
  setArt("peggy", "peggy/hd-peggy-art.jpg", "peggy/hd-peggy-hero.jpg");
  setArt("cycic-citizen", "cycic-citizen/hd-cycic-art.jpg", "cycic-citizen/hd-cycic-hero.jpg");
  setArt("hungry-birds", "hungrybirds/hd-birds-art.jpg", "hungrybirds/hd-birds-hero.jpg");
  setArt("pine", "pine/hd-pine-art.jpg", "");
  applyLibrary(std::move(g));
  player_.gamertag = "Nikorag";
  player_.level = 14;
  if (auto* i = installer_.get()) {
    Installed a;
    a.slug = "carve-the-fate"; a.version = "1.3.0"; a.exePath = "game";
    i->injectInstalled(a);  // update available
    Installed b;
    b.slug = "peggy"; b.version = "2.1.0"; b.exePath = "game";
    i->injectInstalled(b);
    Installed c;
    c.slug = "pine"; c.version = "1.0.0"; c.exePath = "game";
    i->injectInstalled(c);
  }
  rebuildView();
}

// ---- toasts ------------------------------------------------------------------------

void App::toast(const std::string& text, Color c, double secs) {
  double now = nowSeconds();
  toasts_.push_back({text, c, now, now + secs});
  auto is = [&](const Color& k) { return c.r == k.r && c.g == k.g && c.b == k.b; };
  const bool good = is(theme::ok), wrong = is(theme::err) || is(theme::warn);
  if (good || wrong) {  // worth finding again in the inbox; "Welcome back" isn't
    notes_.push_back({text, c, now});
    if (notes_.size() > 30) notes_.erase(notes_.begin());
    if (prefs().uiSounds && sess_.kind == SessionKind::None) sfx_.play(good ? Sfx::Notify : Sfx::Deny, prefs().uiVolume);
  }
  if (toasts_.size() > 3) toasts_.pop_front();
}

// ---- game actions ---------------------------------------------------------------------

App::Primary App::primaryFor(const GameEntry& g) const {
  if (sess_.kind != SessionKind::None && sess_.slug == g.slug) return {Kind::Running, "NOW PLAYING", false};
  if (isAppSlug(g.slug)) {
    const AppModule* app = appFor(g.slug);
    const AppModule::Package* p = app ? app->package() : nullptr;
    if (!p) return {Kind::OpenApp, "Open", true};
    if (auto j = installer_->job(g.slug); j && j->active()) return {Kind::Installing, "INSTALLING", false};
    if (installer_->installed(g.slug)) return {Kind::OpenApp, "Open", true};  // an update never gets in the way: it's in the menu
    if (!p->unsupported.empty() && !opt_.demo) return {Kind::Unavailable, "NOT AVAILABLE HERE", false};
    return {Kind::Install, "INSTALL", !offline_};
  }
  if (auto j = installer_->job(g.slug); j && j->active()) return {Kind::Installing, "INSTALLING", false};
  const Installed* inst = installer_->installed(g.slug);
  if (g.hasBuild) {
    if (!inst) return {Kind::Install, "INSTALL", !offline_};
    if (newer(g, *inst) && !offline_) return {Kind::Update, "UPDATE", true};
    return {Kind::Play, "PLAY", true};
  }
  if (inst) return {Kind::Play, "PLAY", true};
  if (g.isWeb()) return {Kind::PlayWeb, "PLAY IN BROWSER", !offline_};
  return {Kind::Unavailable, "NOT AVAILABLE ON THIS DEVICE", false};
}

void App::doPrimary(const GameEntry& g) {
  if (launching_) return;
  Primary p = primaryFor(g);
  if (!p.enabled) {
    if (const AppModule* app = appFor(g.slug); app && p.kind == Kind::Unavailable) toast(upper(app->package()->unsupported), theme::warn);
    else if (p.kind == Kind::Unavailable) toast("NO BUILD OF " + upper(g.name) + " FOR THIS DEVICE YET", theme::warn);
    else if (offline_) toast("YOU'RE OFFLINE", theme::warn);
    input_.tick(0.15f, 20);
    return;
  }
  if (sess_.kind != SessionKind::None) {
    toast("FINISH YOUR CURRENT SESSION FIRST", theme::warn);
    return;
  }
  switch (p.kind) {
    case Kind::Install:
    case Kind::Update: install(g); break;
    case Kind::Play: launchNative(g); break;
    case Kind::PlayWeb: launchWeb(g); break;
    case Kind::OpenApp: openApp(appFor(g.slug)); break;
    default: break;
  }
}

void App::install(const GameEntry& g) {
  const AppModule* app = appFor(g.slug);
  if (!installer_->start(g.slug, g.name, g.build, app && app->package() ? app->package()->source : InstallSource{})) return;
  if (!appsPageOpen()) toast((installer_->installed(g.slug) ? "UPDATING " : "INSTALLING ") + upper(g.name), theme::ember, 3);
}

void App::launchNative(const GameEntry& g) {
  const Installed* inst = installer_->installed(g.slug);
  if (!inst) return;
  if (proc_.running() || nowSeconds() - lastLaunchAt_ < 5) {  // see launchWeb
    logf("ignoring a second native launch");
    return;
  }
  lastLaunchAt_ = nowSeconds();
  if (opt_.demo && opt_.fakeGame.empty()) {
    toast("DEMO: WOULD LAUNCH " + upper(g.name), theme::ok);
    return;
  }
  // Hand the game a private, loopback-only channel to the overlay.
  bridge_ = std::make_unique<GameBridge>(main_);
  GameProcess::Env env;
  if (bridge_->start([this](GameEvent e) { onGameEvent(e); })) {
    env = {{"ZONTO_LAUNCHER_URL", "http://127.0.0.1:" + std::to_string(bridge_->port())},
           {"ZONTO_LAUNCHER_TOKEN", bridge_->token()},
           {"ZONTO_GAME_SLUG", g.slug}};
  } else {
    bridge_.reset();
  }
  if (auto it = joinEnv_.find(g.slug); it != joinEnv_.end()) {  // see playInvite / joinServer
    if (nowSeconds() < it->second.first) env.insert(env.end(), it->second.second.begin(), it->second.second.end());
    joinEnv_.erase(it);
  }
  // The console image has a libEGL that gets Godot games past a gap in the current driver (packaging/console/egl).
  if (const char* libs = std::getenv("VOS_GAME_LIB_PATH"); libs && *libs) {
    const char* have = std::getenv("LD_LIBRARY_PATH");
    env.push_back({"LD_LIBRARY_PATH", have && *have ? std::string(libs) + ":" + have : std::string(libs)});
  }
  std::string err;
  fs::path log = dataDir() / "logs" / (slugify(g.slug) + ".log");
  fs::path exe = opt_.demo ? fs::path(opt_.fakeGame) : inst->executable();
  fs::path wd = opt_.demo ? dataDir() : inst->versionDir();
  std::string args = opt_.demo ? "" : inst->launchArgs;
#ifdef __linux__
  int sw = 0, sh = 0;
  if (fullscreen_ && SDL_GetRendererOutputSize(ren_, &sw, &sh) == 0) args = withScreenSize(exe, args, sw, sh);
#endif
  if (!proc_.spawn(exe, wd, args, log, err, env)) {
    bridge_.reset();
    toast(upper(err), theme::err, 7);
    return;
  }
  sess_ = Session{SessionKind::Native, g.slug, g.name, nowSeconds(), nowSeconds(), g.selfReportsPlaytime};
  beginSession();
  input_.tick(0.4f, 60);
  if (opt_.demo) return;
  // Record the launch (sets last-played) and present as "now playing". An
  // offline player may still play what's on disk, so failures here are quiet.
  pool_->submit([this, slug = g.slug] {
    api_.recordLaunch(slug);
    api_.presence(slug);
  });
}

// The lobby code goes to web games on their URL (the Hub's convention) and to native ones in the
// environment (docs/GAME-BRIDGE.md). Installing first is fine: the code is kept for an hour.
void App::playInvite(const hub::AcceptedInvite& a) {
  const GameEntry* g = gameBySlug(a.slug);
  const std::string name = upper(a.game.empty() ? a.slug : a.game);
  if (!g) return toast(name + " ISN'T IN YOUR LIBRARY YET", theme::warn, 7);
  if (sess_.kind != SessionKind::None) return toast("FINISH YOUR CURRENT SESSION FIRST", theme::warn);
  if (!a.launchUrl.empty()) return launchWeb(*g, a.launchUrl);
  joinEnv_[a.slug] = {nowSeconds() + 3600, {{"ZONTO_LOBBY", a.code}}};
  if (installer_->installed(a.slug)) return launchNative(*g);
  if (g->hasBuild) {
    doPrimary(*g);
    toast("INSTALLING " + name + ". START IT TO JOIN YOUR FRIEND.", theme::ember, 8);
  } else {
    toast("LOBBY CODE FOR " + name + ": " + a.code, theme::ok, 12);
  }
}

void App::joinServer(const std::string& slug, const hub::ServerAddress& a) {
  const GameEntry* g = gameBySlug(slug);
  if (!g) return toast("THAT GAME ISN'T IN YOUR LIBRARY", theme::warn);
  if (sess_.kind != SessionKind::None) return toast("FINISH YOUR CURRENT SESSION FIRST", theme::warn);
  if (!installer_->installed(slug)) return toast("INSTALL " + upper(g->name) + " TO JOIN ITS SERVERS", theme::warn, 6);
  joinEnv_[slug] = {nowSeconds() + 60, {{"ZONTO_SERVER_ADDRESS", a.address}, {"ZONTO_SERVER_PORT", std::to_string(a.port)}}};
  launchNative(*g);
}

void App::launchWeb(const GameEntry& g, const std::string& ticketedUrl) {
  if (opt_.demo) {
    toast("DEMO: WOULD OPEN " + upper(g.name) + " IN THE BROWSER RENDERER", theme::ok);
    return;
  }
  // One window at a time: a second launch while one is open (or just started) is always a stray press.
  if (web_->isOpen() || nowSeconds() - lastLaunchAt_ < 5) {
    logf("ignoring a second web launch (open=%d)", web_->isOpen() ? 1 : 0);
    return;
  }
  lastLaunchAt_ = nowSeconds();
  launching_ = true;
  pool_->run<Result<LaunchInfo>>(
      main_,
      [this, slug = g.slug, ticketedUrl] {
        if (ticketedUrl.empty()) return api_.recordLaunch(slug);
        Result<LaunchInfo> ready;
        ready.ok = true;
        ready.value.launchUrl = ticketedUrl;
        return ready;
      },
      [this, g](Result<LaunchInfo> r) {
        launching_ = false;
        if (!r.ok) {
          toast(upper(r.error), theme::err, 6);
          return;
        }
        std::string url = r.value.launchUrl.empty() ? g.playUrl : r.value.launchUrl;
        std::string err;
        if (!web_->open(url, g.name, fullscreen_, err)) {
          toast(upper(err), theme::err, 7);
          return;
        }
        sess_ = Session{SessionKind::WebGame, g.slug, g.name, nowSeconds(), nowSeconds(), true};
        beginSession();
        pool_->submit([this, slug = g.slug] { api_.presence(slug); });
      });
}

void App::pollSession(double now) {
  if (sess_.kind == SessionKind::None || panelDemo_) return;
  if (stopAsked_ && proc_.running() && now - stopAskedAt_ > 5) {
    logf("%s ignored the request to close; killing it", sess_.name.c_str());
    proc_.forceKill();
    stopAskedAt_ = now;
  }
  typeIntoSession(now);
  if (sess_.kind == SessionKind::Native || sess_.kind == SessionKind::App) {
    int code = 0;
    if (proc_.poll(code)) {
      endSession(code != 0, code);
      return;
    }
    if (sess_.kind == SessionKind::App) {
      if (sessionApp_) {
        sessionApp_->sessionTick(now);
        gameStatus_ = sessionApp_->sessionStatus();
      }
      return;  // not a game: no presence heartbeat, no invites
    }
  } else if (!web_->isOpen()) {
    const bool early = web_->endedEarly();
    endSession(false, 0);
    if (early) toast("THE BROWSER CLOSED STRAIGHT AWAY. IS ANOTHER BROWSER WINDOW ALREADY OPEN?", theme::warn, 8);
    return;
  }
  if (now - sess_.lastBeat >= 60) {
    sess_.lastBeat = now;
    pool_->submit([this, slug = sess_.slug] { api_.presence(slug); });
  }
}

void App::endSession(bool crashed, int code) {
  Session s = sess_;
  if (login_.pid) login_.close();
  loginResult_.clear();
  leaveLoginBrowser();
  sess_ = Session{};
  ++sessionNo_;
  logf("session ended: %s (crashed=%d code=%d)", s.slug.c_str(), crashed ? 1 : 0, code);
  input_.setGuideReserved(false);
  setPointer(false);
  typeText_.clear();
  if (osk_.isOpen()) osk_.cancel();  // it was for the app that has just gone
  // The presses that closed the game (or were meant for it a moment ago) must not land on the shelf.
  inputGraceUntil_ = nowSeconds() + 1.2;
  sfx_.suspend(false);
  bridge_.reset();
  closePanel();
  gameToasts_.clear();
  gameStatus_.clear();
  if (overlayWin_) overlayWin_->show(false);
  if (SDL_GetWindowFlags(win_) & SDL_WINDOW_MINIMIZED) SDL_RestoreWindow(win_);
  SDL_RaiseWindow(win_);

  int minutes = static_cast<int>((nowSeconds() - s.start) / 60);
  if (s.kind == SessionKind::App) {
    if (sessionApp_) sessionApp_->sessionEnded(code);
    sessionApp_ = nullptr;
    toast(code != 0 && !crashed ? "" : "Welcome back", theme::dim, 2);
    toasts_.erase(std::remove_if(toasts_.begin(), toasts_.end(), [](const Toast& t) { return t.text.empty(); }), toasts_.end());
    input_.tick(0.3f, 50);
    return;
  }
  pool_->submit([this, s, minutes] {
    api_.presence(std::nullopt);  // explicit null: stopped
    // Wall-clock minutes only when the game doesn't report its own.
    if (s.kind == SessionKind::Native && !s.selfReports && minutes >= 1) api_.reportMinutes(s.slug, minutes);
  });
  if (s.kind == SessionKind::Native && minutes >= 1)
    for (auto& g : games_)
      if (g.slug == s.slug && !g.selfReportsPlaytime) g.minutesPlayed += minutes;
  if (crashed && !stopAsked_) toast(upper(s.name) + " EXITED WITH CODE " + std::to_string(code), theme::warn, 6);
  else toast("WELCOME BACK. " + std::to_string(std::max(0, minutes)) + " MIN PLAYED", theme::dim, 3);
  input_.tick(0.3f, 50);
}

// ---- input --------------------------------------------------------------------------

void App::handleAction(Action a) {
  if (!opt_.demo && !opt_.dev) {  // (demo/screenshot runs have no real window focus to speak of)
    // Another window (a game, the browser) has the screen: those presses are for it. The exceptions are Home
    // while a session runs, which is how the player gets back to us, and anything once our menu or keyboard is
    // up: not every overlay takes the keyboard focus.
    const bool ours = sess_.kind != SessionKind::None && (a == Action::Home || panel_ || osk_.isOpen());
    if (!windowFocused_ && sess_.kind != SessionKind::App && !ours) return;
    if (a != Action::Home && nowSeconds() < inputGraceUntil_) return;
  }
  if (saver_) {  // the press that wakes the screen does nothing else
    saver_ = false;
    return;
  }
  if (a == Action::Back && prefs().uiSounds && sess_.kind == SessionKind::None && (menu_.open || cc_.open || osk_.isOpen() || screen_ != Screen::Home))
    sfx_.play(Sfx::Back, prefs().uiVolume);
  // The on-screen keyboard sits above everything else.
  if (osk_.isOpen()) {
    osk_.handle(a);
    if (!osk_.isOpen()) {
      SDL_StopTextInput();
      if (sess_.kind != SessionKind::None && !overlayWin_) SDL_MinimizeWindow(win_);
    }
    return;
  }
  // The control center sits above Home.
  if (cc_.open && !menu_.open) {
    handleControlCenter(a);
    return;
  }
  // Menus own input while open.
  if (menu_.open) {
    int n = static_cast<int>(menu_.items.size());
    if (n == 0) return closeMenu();
    if (a == Action::Up || a == Action::Down) {
      menu_.sel = (menu_.sel + (a == Action::Down ? 1 : n - 1)) % n;
      input_.tick(0.12f, 15);
    } else if (a == Action::Accept) {
      const MenuItem& it = menu_.items[menu_.sel];
      if (it.enabled) {
        int id = it.id;
        auto cb = menu_.onPick;
        closeMenu();
        if (cb) cb(id);
        input_.tick(0.2f, 25);
      } else {
        input_.tick(0.15f, 20);
      }
    } else if (a == Action::Back || a == Action::Start || a == Action::Home) {
      closeMenu();
    }
    return;
  }

  // A game is running: Home opens the Volcano OS menu over it.
  if (sess_.kind != SessionKind::None) {
    if (!panel_) {
      if (login_.pid && a != Action::Home) return;  // see pollLoginBrowser
      if (sess_.kind == SessionKind::App && a != Action::Home) {
        if (pointer_.isOpen() && a == Action::X) startTyping();
        else if (sessionApp_) sessionApp_->sessionAction(a);  // the app drives its player with the controller
        return;
      }
      if (a == Action::Home) {
        logf("Home pressed during a %s session (menu: %s)",
             sess_.kind == SessionKind::WebGame ? "web" : sess_.kind == SessionKind::App ? "app" : "native", overlayWin_ ? overlayWin_->name() : "in the launcher");
        if (!overlayWin_ && sess_.kind == SessionKind::App) {
          toast("Stopping " + sess_.name, theme::dim, 3);  // nothing can be drawn above the player here: Home leaves it
          stopAsked_ = true;  // so its exit code is not reported as a crash
          stopAskedAt_ = nowSeconds();
          stopApp();
        } else if (!overlayWin_ && sess_.kind == SessionKind::WebGame) {
          // Nothing can be drawn above a browser window here (we can't raise a window over another
          // application on Wayland), so a menu would open invisibly behind it. Home simply leaves the
          // game, which is what the README promises for web titles.
          toast("LEAVING " + upper(sess_.name), theme::dim, 3);
          web_->close();
        } else {
          openPanel();
        }
      }
      return;
    }
    const int n = static_cast<int>(panelRows().size());
    panelSel_ = std::min(panelSel_, n - 1);
    if (a == Action::Up || a == Action::Down) {
      panelSel_ = (panelSel_ + (a == Action::Down ? 1 : n - 1)) % n;
      quitArmed_ = false;
      input_.tick(0.1f, 12);
    } else if ((a == Action::Left || a == Action::Right) && panelRows()[panelSel_] == PanelRow::Volume) {
      panelVolume(a == Action::Right ? 5 : -5);
    } else if (a == Action::Accept) {
      panelAction();
    } else if (a == Action::Back || a == Action::Home || a == Action::Start) {
      closePanel();
    }
    return;
  }

  if (screen_ == Screen::SignIn) {
    const auto ds = device_.state();
    const bool phoneBusy = ds == DeviceSignIn::State::Starting || ds == DeviceSignIn::State::Waiting;
    const bool browserBusy = signin_.state() == SignInFlow::State::Waiting || signin_.state() == SignInFlow::State::Exchanging;
    if (a == Action::Accept) {
      if (phoneBusy || browserBusy || signInBusy_) return;
      if (api_.hasToken()) resolveAccount();  // offline retry
      else startSignIn();
    } else if (a == Action::Back) {
      if (phoneBusy) device_.cancel();
      if (signin_.state() == SignInFlow::State::Waiting) signin_.cancel();
    } else if (a == Action::Start || a == Action::Home) {
      openSystemMenu();
    }
    return;
  }
  if (screen_ == Screen::App) {
    if (!activeApp_ || a == Action::Home || activeApp_->handle(a)) leaveApp();
    return;
  }
  if (screen_ == Screen::Pages) {
    if (pages_->handle(a)) {
      screen_ = Screen::Home;
      screenSince_ = nowSeconds();
    }
    return;
  }
  if (screen_ == Screen::Hub) {
    if (hub_->handle(a)) {
      screen_ = Screen::Home;
      screenSince_ = nowSeconds();
    }
    return;
  }
  if (screen_ == Screen::System) {
    if (sys_->handle(a)) closeSystem();
    return;
  }
  if (screen_ != Screen::Home) return;

  int n = static_cast<int>(view_.size());
  auto setFilter = [&](int f) {
    filter_ = static_cast<Filter>(f);
    sel_ = 0;
    cam_ = 0;
    rebuildView();
    input_.tick(0.15f, 20);
  };
  if (n == 0) homeFocus_ = 0;
  switch (a) {
    case Action::Left:
    case Action::Right: {
      const int d = a == Action::Right ? 1 : -1;
      if (homeFocus_ == 1) {
        if (sel_ + d >= 0 && sel_ + d < n) { sel_ += d; input_.tick(0.1f, 12); }
      } else if (homeFocus_ == 0) {
        int f = static_cast<int>(filter_) + d;
        if (f >= 0 && f < kFilters) setFilter(f);
      } else {
        homeAct_ = std::max(0, std::min(1, homeAct_ + d));
      }
      break;
    }
    case Action::Up:
      if (homeFocus_ > 0) { --homeFocus_; input_.tick(0.1f, 12); }
      break;
    case Action::Down:
      if (homeFocus_ < (n ? 2 : 0)) { ++homeFocus_; input_.tick(0.1f, 12); }
      break;
    case Action::LB:
    case Action::RB: {
      int f = static_cast<int>(filter_);
      f = (f + (a == Action::RB ? 1 : kFilters - 1)) % kFilters;
      filter_ = static_cast<Filter>(f);
      sel_ = 0;
      cam_ = 0;
      rebuildView();
      input_.tick(0.15f, 20);
      break;
    }
    case Action::Accept:
      if (homeFocus_ == 0) homeFocus_ = n ? 1 : 0;
      else if (const GameEntry* g = selected()) {
        if (homeFocus_ == 2 && homeAct_ == 1) openGameMenu();
        else doPrimary(*g);
      }
      break;
    case Action::X:
      if (selected()) openGameMenu();
      break;
    case Action::Y: refreshLibrary(false); break;
    case Action::Back:
      if (const GameEntry* g = selected())
        if (auto j = installer_->job(g->slug); j && j->active()) installer_->cancel(g->slug);
      break;
    case Action::Start:
    case Action::Home:
    case Action::Select: openSystemMenu(); break;
    default: break;
  }
}

// ---- apps ------------------------------------------------------------------------------

void App::initApps() {
  AppContext ctx{gfx_, *art_, *pool_, main_, opt_.demo, {}, {}, {}, {}, {}, {}, {}, {}, {}};
  ctx.toast = [this](const std::string& t, Color col) { toast(t, col, 5); };
  ctx.text = [this](const std::string& title, const std::string& init, size_t max, std::function<void(const std::string&)> done) {
    osk_.show(title, init, max, std::move(done));
    SDL_StartTextInput();
    if (sess_.kind != SessionKind::None && !overlayWin_) {  // no overlay to draw it on: come forward for it
      SDL_RestoreWindow(win_);
      SDL_RaiseWindow(win_);
    }
  };
  ctx.launch = [this](const AppLaunch& l) { return launchApp(l); };
  ctx.confirm = [this](const std::string& t, const std::string& m, const std::string& ok, std::function<void()> fn) {
    openConfirm(t, m, ok, std::move(fn));
  };
  ctx.installDir = [this](const std::string& slug) {
    const Installed* in = installer_->installed(slug);
    return in ? in->versionDir() : fs::path();
  };
  ctx.leave = [this] {
    if (screen_ == Screen::App) leaveApp();
  };
  ctx.stop = [this] {
    if (sess_.kind != SessionKind::App) return;
    stopAsked_ = true;
    stopAskedAt_ = nowSeconds();
    stopApp();
  };
  ctx.stopping = [this] { return stopAsked_; };
  ctx.pointer = [this](bool on) {
    if (sess_.kind == SessionKind::App) setPointer(on);
  };
  appCtx_ = std::make_unique<AppContext>(std::move(ctx));
  apps_.push_back(std::make_unique<JellyfinApp>(*appCtx_));
  apps_.push_back(std::make_unique<ChiakiApp>(*appCtx_));
  apps_.push_back(std::make_unique<OrbitApp>(*appCtx_));
  apps_.push_back(std::make_unique<RommApp>(*appCtx_));
  for (auto& s : SiteApp::sites()) apps_.push_back(std::make_unique<SiteApp>(*appCtx_, s));
  if (opt_.demo)
    for (auto& a : apps_) a->loadDemo();
}

AppModule* App::appFor(const std::string& slug) const {
  for (auto& a : apps_)
    if ("app:" + a->info().id == slug) return a.get();
  return nullptr;
}

void App::appendApps(std::vector<GameEntry>& g) const {
  for (auto& a : apps_) {
    AppModule::Info i = a->info();
    GameEntry e;
    e.slug = "app:" + i.id;
    e.name = i.name;
    e.tags = "App";
    if (a->package()) {
      if (auto it = appLatest_.find(e.slug); it != appLatest_.end()) {
        e.hasBuild = true;
        e.build = it->second;
      }
    }
    e.blurb = i.blurb;
    e.logoUrl = i.artUrl;  // tile art only: a full-bleed hero would blow the 16:9 art up
    g.push_back(std::move(e));
  }
}

std::vector<AppCard> App::appCards() const {
  std::vector<AppCard> out;
  for (auto& a : apps_) {
    const AppModule::Info i = a->info();
    AppCard c;
    c.slug = "app:" + i.id;
    c.name = i.name;
    c.tagline = i.tagline;
    c.blurb = i.blurb;
    c.artUrl = i.artUrl;
    c.accent = i.accent;
    if (const AppModule::Package* p = a->package()) {
      const Installed* in = installer_->installed(c.slug);
      const GameEntry* g = gameBySlug(c.slug);
      c.installed = in != nullptr;
      c.update = in && g && newer(*g, *in);
      if (in && p->updates()) c.version = p->versionOf.empty() ? "version " + in->version : p->versionOf + " " + in->version;
      c.credit = p->credit;
      c.approxBytes = p->approxBytes;
      if (!opt_.demo) c.unsupported = p->unsupported;
    } else {
      c.builtIn = true;
    }
    out.push_back(std::move(c));
  }
  return out;
}

void App::showApp(AppModule* app) {
  appReturn_ = screen_ == Screen::Hub ? Screen::Hub : Screen::Home;
  activeApp_ = app;
  screen_ = Screen::App;
  screenSince_ = nowSeconds();
}

void App::leaveApp() {
  screen_ = appReturn_;
  screenSince_ = nowSeconds();
  activeApp_ = nullptr;
}

void App::openApp(AppModule* app) {
  if (!app) return;
  showApp(app);
  app->open();
}

// Orbit runs in a browser, which may be wrapped in a sandbox. Players are asked themselves.
void App::stopApp() {
  if (appProfile_.empty()) proc_.terminate();
  else closeBrowser(proc_, appProfile_);
}

bool App::launchApp(const AppLaunch& l) {
  if (!activeApp_ || sess_.kind != SessionKind::None || proc_.running() || nowSeconds() - lastLaunchAt_ < 2) {
    logf("ignoring a second app launch");
    return false;
  }
  lastLaunchAt_ = nowSeconds();
  std::string err;
  GameProcess::Env env = l.env;
  if (activeApp_->signsInWithBrowser()) {  // for the console's xdg-open, which passes it on to the page
    const PadStyle st = input_.style();
    env.push_back({"VOS_LOGIN_BROWSER", st == PadStyle::PlayStation ? "playstation" : st == PadStyle::Nintendo ? "nintendo" : "xbox"});
  }
  if (!proc_.spawnArgv(l.exe, l.workdir, l.args, dataDir() / "logs" / l.log, err, env)) {
    toast(err, theme::err, 7);
    return false;
  }
  sess_ = Session{SessionKind::App, "app:" + activeApp_->info().id, l.title, nowSeconds(), nowSeconds(), true};
  sessionApp_ = activeApp_;
  appProfile_.clear();
  for (const std::string& arg : l.args)
    if (arg.rfind("--user-data-dir=", 0) == 0) appProfile_ = arg.substr(16);
  input_.setGuideReserved(sessionApp_->ownsGuideButton());
  if (sessionApp_->pointer() == AppModule::PointerUse::On) setPointer(true);
  beginSession();
  input_.tick(0.4f, 60);
  return true;
}

bool App::newer(const GameEntry& g, const Installed& in) const {
  if (!g.hasBuild) return false;
  // The store says which version of a game to run, even an older one. Apps only move forward.
  return isAppSlug(g.slug) ? packages::compareVersions(g.build.version, in.version) > 0 : g.build.version != in.version;
}

void App::pollUpdater(double now) {
  if (opt_.demo || !updater_->supported()) return;
  if (!healthy_ && now - startTime_ > 20) {
    healthy_ = true;
    updater_->markHealthy();
  }
  if (now < updateCheckAt_ || now - startTime_ < 15 || updater_->state() != Updater::State::Idle || sess_.kind != SessionKind::None) return;
  updateCheckAt_ = now + 15 * 60;  // until it works
  updater_->check([this](bool worked) {
    if (!worked) return;
    updateCheckAt_ = nowSeconds() + 12 * 3600;
    const SystemRelease& r = updater_->available();
    if (!r || r.version == updateTold_) return;
    updateTold_ = r.version;
    if (screen_ == Screen::System && sys_->tab() == SysTab::About) return;  // the button there has just changed
    toast("Volcano OS " + r.version + " is available. Install it in Settings > System.", theme::ember, 8);
  });
}

void App::checkAppUpdates(bool asked) {
  if (opt_.demo || offline_ || (!asked && nowSeconds() - appCheckAt_ < 6 * 3600)) return;
  appCheckAt_ = nowSeconds();
  for (auto& a : apps_) {
    const std::string slug = "app:" + a->info().id, name = a->info().name;
    const Installed* in = installer_->installed(slug);
    if (!a->package() || !a->package()->updates() || !in || installer_->job(slug)) continue;  // nobody is asked about apps that aren't here
    pool_->run<Result<BuildDownload>>(main_, a->package()->source.resolve, [this, slug, name, asked](Result<BuildDownload> r) {
      const Installed* now = installer_->installed(slug);
      if (!now) return;
      if (!r.ok) {
        logf("update check for %s: %s", slug.c_str(), r.error.c_str());
        if (asked) toast(r.error, theme::warn, 6);
        return;
      }
      appLatest_[slug] = r.value.info;
      for (auto& g : games_)
        if (g.slug == slug) { g.hasBuild = true; g.build = r.value.info; }
      const GameEntry* g = gameBySlug(slug);
      if (g && newer(*g, *now)) toast(name + " " + g->build.version + " is available", theme::ember, 5);
      else if (asked) toast(name + " is up to date", theme::ok);
    });
  }
}

void App::uninstallApp(const std::string& slug, bool forget) {
  AppModule* app = appFor(slug);
  if (!app || sess_.slug == slug || !installer_->uninstall(slug)) return;
  appLatest_.erase(slug);
  for (auto& g : games_)
    if (g.slug == slug) g.hasBuild = false;
  if (forget) {
    std::error_code ec;
    app->forget();
    fs::remove_all(dataDir() / "app-data" / app->info().id, ec);
  }
  toast(upper(app->info().name) + " UNINSTALLED", theme::dim);
  rebuildView();
}

void App::openAppMenu(const GameEntry& g) {
  AppModule* app = appFor(g.slug);
  if (!app || !app->package()) return doPrimary(g);  // built in: nothing to manage
  const std::string slug = g.slug, name = g.name;
  const Installed* in = installer_->installed(slug);
  const auto job = installer_->job(slug);
  const bool busy = job && job->active();
  menu_ = Menu{};
  menu_.open = true;
  menu_.title = name;
  menu_.openedAt = nowSeconds();
  enum { Primary_ = 1, Guide, Update, Check, Cancel, Remove, Forget };
  if (busy) menu_.items.push_back({"CANCEL INSTALL", "Keeps the download so you can resume", Cancel});
  if (!in && !busy) {
    const Primary p = primaryFor(g);
    menu_.items.push_back({"INSTALL", p.kind == Kind::Unavailable ? app->package()->unsupported : app->package()->approxBytes ? "About " + humanBytes(app->package()->approxBytes) : "", Primary_, p.enabled});
  }
  if (in) menu_.items.push_back({"OPEN", "", Primary_});
  if (in && !busy && app->package()->updates()) {
    const std::string& of = app->package()->versionOf;
    const std::string has = (of.empty() ? "" : of + " ") + in->version;
    if (newer(g, *in)) menu_.items.push_back({"UPDATE TO " + g.build.version, "You have " + has, Update, !offline_});
    else menu_.items.push_back({"CHECK FOR AN UPDATE", "You have " + has, Check, !offline_});
  }
  menu_.items.push_back({"HOW IT WORKS", "Setting it up, and what the buttons do", Guide});
  if (in && !busy) {
    menu_.items.push_back({"UNINSTALL", "Keeps its settings for next time", Remove, true, true});
    menu_.items.push_back({"UNINSTALL AND FORGET", "Also removes sign-ins, pairings and settings", Forget, true, true});
  }
  menu_.onPick = [this, app, slug, name](int id) {
    const GameEntry* e = gameBySlug(slug);
    if (!e) return;
    switch (id) {
      case Primary_: doPrimary(*e); break;
      case Update: install(*e); break;
      case Check: checkAppUpdates(true); break;
      case Cancel: installer_->cancel(slug); break;
      case Guide:
        showApp(app);
        app->openGuide();
        break;
      case Remove: uninstallApp(slug, false); break;
      case Forget:
        openConfirm("Forget " + name + "?", "Its sign-ins, pairings and settings will be removed from this console along with the app.", "UNINSTALL",
                    [this, slug] { uninstallApp(slug, true); });
        break;
    }
  };
}

// ---- menus ---------------------------------------------------------------------------

void App::openConfirm(const std::string& title, const std::string& msg, const std::string& okLabel,
                      std::function<void()> onOk) {
  menu_ = Menu{};
  menu_.open = true;
  menu_.title = title;
  menu_.message = msg;
  menu_.items = {{"CANCEL", "", 0, true, false}, {okLabel, "", 1, true, true}};
  menu_.sel = 0;  // default to the safe choice
  menu_.openedAt = nowSeconds();
  menu_.onPick = [onOk](int id) {
    if (id == 1) onOk();
  };
}

void App::openGameMenu() {
  const GameEntry* g = selected();
  if (!g) return;
  if (isAppSlug(g->slug)) return openAppMenu(*g);
  std::string slug = g->slug, name = g->name;
  const Installed* inst = installer_->installed(slug);
  auto job = installer_->job(slug);
  bool installing = job && job->active();

  menu_ = Menu{};
  menu_.open = true;
  menu_.title = name;
  menu_.openedAt = nowSeconds();
  enum { PlayWebId = 1, Cancel, Reinstall, Uninstall, Folder, Details, Pin };
  const bool pinned = prefs().isPinned(slug);
  menu_.items.push_back({"DETAILS", "Achievements, leaderboards, what's new and servers", Details, !offline_});
  if (g->isWeb() && g->hasBuild) menu_.items.push_back({"PLAY IN BROWSER", "Run the web version instead", PlayWebId, !offline_ && !installing});
  if (installing) menu_.items.push_back({"CANCEL INSTALL", "Keeps the download so you can resume", Cancel});
  if (inst && !installing) {
    if (g->hasBuild) menu_.items.push_back({"REINSTALL", "Fresh copy of v" + g->build.version, Reinstall, !offline_});
    if (!netctl_->canPower()) menu_.items.push_back({"SHOW INSTALL FOLDER", "", Folder});  // pointless on a console
    menu_.items.push_back({"UNINSTALL", "Removes the game files. Saves are kept.", Uninstall, true, true});
  }
  menu_.items.insert(menu_.items.begin() + 1, {pinned ? "UNPIN" : "PIN TO THE FRONT", pinned ? "" : "Keeps it first in your library", Pin});
  menu_.sel = 0;
  menu_.onPick = [this, slug, name](int id) {
    const GameEntry* g = nullptr;
    for (auto& x : games_)
      if (x.slug == slug) g = &x;
    if (!g) return;
    switch (id) {
      case Details:
        hub_->openGame(slug);
        openHub();
        break;
      case Pin:
        prefs().setPinned(slug, !prefs().isPinned(slug));
        saveSettings();
        {
          std::vector<GameEntry> again;
          for (auto& x : games_)
            if (!isAppSlug(x.slug)) again.push_back(x);
          applyLibrary(std::move(again));
        }
        break;
      case PlayWebId:
        if (sess_.kind == SessionKind::None) launchWeb(*g);
        break;
      case Cancel: installer_->cancel(slug); break;
      case Reinstall:
        installer_->uninstall(slug);
        rebuildView();
        install(*g);
        break;
      case Folder: {
        if (const Installed* i = installer_->installed(slug)) {
          std::string url = "file://" + i->root().string();
          SDL_OpenURL(url.c_str());
        }
        break;
      }
      case Uninstall:
        openConfirm("Uninstall " + name + "?", "The game files will be removed from this device. Your saves and progress stay with your account.", "UNINSTALL",
                    [this, slug, name] {
                      if (installer_->uninstall(slug)) {
                        toast(upper(name) + " UNINSTALLED", theme::dim);
                        syncDevice();
                        rebuildView();
                      }
                    });
        break;
    }
  };
}

void App::openHub() {
  if (screen_ == Screen::Hub) return;
  screen_ = Screen::Hub;
  screenSince_ = nowSeconds();
}

ui::ShowMenu App::showMenu() {
  return [this](const std::string& title, const std::vector<ui::MenuChoice>& items, std::function<void(int)> picked) {
    menu_ = Menu{};
    menu_.open = !items.empty();
    menu_.title = title;
    for (size_t i = 0; i < items.size(); ++i)
      menu_.items.push_back({items[i].label, items[i].sub, static_cast<int>(i), items[i].enabled, items[i].danger});
    menu_.openedAt = nowSeconds();
    menu_.onPick = std::move(picked);
  };
}

void App::askSignOut() {
  openConfirm("SIGN OUT?", "Installed games stay on this console. You'll need your phone to sign in again.", "SIGN OUT", [this] { signOut(); });
}

// Everything Volcano OS keeps, item by item: the data folder may be shared with something else.
void App::resetConsole() {
  if (!installer_->jobs().empty() || sess_.kind != SessionKind::None) return toast("WAIT FOR DOWNLOADS AND GAMES TO FINISH FIRST", theme::warn);
  if (opt_.demo) return toast("DEMO: WOULD RESET THE CONSOLE", theme::ok);
  for (auto& [slug, version] : installer_->installs()) installer_->uninstall(slug);
  syncDevice();
  signOut();
  std::error_code ec;
  for (auto& a : apps_) a->forget();
  for (const char* f : {"settings.json", "device.json", "jellyfin.json"}) fs::remove(dataDir() / f, ec);
  for (const char* d : {"art", "web-profile", "logs", "app-data"}) fs::remove_all(dataDir() / d, ec);
  prefs() = Prefs{};
  applyPrefs();
  saveSettings();
  toast("THIS CONSOLE HAS BEEN RESET", theme::ok, 6);
}

void App::openPage(PageTab t) {
  pages_->open(t);
  screen_ = Screen::Pages;
  screenSince_ = nowSeconds();
}

void App::openSystem(SysTab t) {
  if (screen_ != Screen::System) sysReturn_ = screen_;
  sys_->open(t);
  screen_ = Screen::System;
  screenSince_ = nowSeconds();
}

void App::closeSystem() {
  screen_ = sysReturn_;
  screenSince_ = nowSeconds();
  // Came here because we were offline: now that the network may be back, try again.
  if (screen_ == Screen::Home && offline_ && api_.hasToken() && !opt_.demo) refreshLibrary(true);
}

// First boot of a fresh image has no saved Wi-Fi and (usually) no keyboard, so
// jump straight to the Wi-Fi screen instead of a sign-in that cannot work.
void App::checkFirstRunNetwork() {
  if (opt_.demo || std::string(netctl_->name()) == "none") return;
  pool_->run<NetStatus>(
      main_, [this] { return netctl_->status(); },
      [this](NetStatus s) {
        if (screen_ != Screen::SignIn) return;
        // Already online (Ethernet, or saved Wi-Fi): show the code + QR straight away.
        if (s.online) {
          if (!api_.hasToken() && device_.state() == DeviceSignIn::State::Idle) startSignIn();
          return;
        }
        if (!s.supported || !s.wifiPresent || s.knownWifi > 0) return;
        toast("CONNECT TO WI-FI TO SIGN IN", theme::warn, 8);
        openSystem(SysTab::Wifi);
      });
}

void App::openSystemMenu() { openControlCenter(); }

void App::openControlCenter() {
  cc_ = ControlCenter{};
  cc_.open = true;
  cc_.openedAt = nowSeconds();
  cc_.signedIn = screen_ == Screen::Home;
  const bool in = cc_.signedIn;
  const bool online = !offline_ || opt_.demo;
  if (in) {
    const size_t ups = updates().size(), busy = installer_->jobs().size();
    cc_.items.push_back({"Store", CcStore, ui::Icon::Bag, online});
    cc_.items.push_back({"Apps", CcApps, ui::Icon::Apps});
    cc_.items.push_back({busy ? "Downloading" : ups ? "Updates (" + std::to_string(ups) + ")" : "Downloads", CcDownloads, ui::Icon::Download});
    cc_.items.push_back({inboxCount_ ? "Inbox (" + std::to_string(inboxCount_) + ")" : "Inbox", CcInbox, ui::Icon::Bell});
    cc_.items.push_back({"Achievements", CcAchievements, ui::Icon::Trophy, online});
    cc_.items.push_back({"Social", CcSocial, ui::Icon::Users, online});
    cc_.items.push_back({"Refresh library", CcRefresh, ui::Icon::Refresh, !offline_});
  } else {
    // On the sign-in screen, with no network there is nothing else to do.
    cc_.items.push_back({"Network", CcNetwork, ui::Icon::Wifi});
    cc_.items.push_back({"Bluetooth", CcBluetooth, ui::Icon::Bluetooth});
  }
  cc_.items.push_back({"Settings", CcSettings, ui::Icon::Display});
  if (in) cc_.items.push_back({"Sign out", CcSignOut, ui::Icon::SignOut, true, true});
  cc_.items.push_back({"Power", CcPower, ui::Icon::Power});
  cc_.row = 1;
  cc_.sel = 0;
  ccNetLoaded_ = false;
  pool_->run<NetStatus>(
      main_, [this] { return netctl_->status(); },
      [this](NetStatus st) {
        ccNet_ = st;
        ccNetLoaded_ = true;
      });
}

void App::handleControlCenter(Action a) {
  const int nCards = player_.gamertag.empty() ? 2 : 3;
  const int nItems = static_cast<int>(cc_.items.size());
  const bool hasCards = true;
  switch (a) {
    case Action::Left:
    case Action::Right: {
      const int d = a == Action::Right ? 1 : -1;
      if (cc_.row == 0) cc_.card = std::max(0, std::min(nCards - 1, cc_.card + d));
      else cc_.sel = std::max(0, std::min(nItems - 1, cc_.sel + d));
      input_.tick(0.1f, 12);
      break;
    }
    case Action::Up:
      if (cc_.row == 1 && hasCards) { cc_.row = 0; input_.tick(0.1f, 12); }
      break;
    case Action::Down:
      if (cc_.row == 0) { cc_.row = 1; input_.tick(0.1f, 12); }
      break;
    case Action::Accept: {
      if (cc_.row == 0) {
        // Cards: [profile], network, controller.
        int idx = cc_.card + (player_.gamertag.empty() ? 1 : 0);
        cc_.open = false;
        if (idx == 0) openPage(PageTab::Profile);
        else if (idx == 1) openSystem(SysTab::Wifi);
        else openSystem(SysTab::Bluetooth);
        break;
      }
      const CcItem it = cc_.items[cc_.sel];
      if (!it.enabled) { input_.tick(0.15f, 20); break; }
      cc_.open = false;
      switch (it.id) {
        case CcStore: hub_->openStore(); openHub(); break;
        case CcApps: hub_->openApps(); openHub(); break;
        case CcDownloads: hub_->openDownloads(); openHub(); break;
        case CcInbox: hub_->openInbox(); openHub(); break;
        case CcAchievements: openPage(PageTab::Achievements); break;
        case CcSocial: openPage(PageTab::Social); break;
        case CcProfile: openPage(PageTab::Profile); break;
        case CcRefresh: refreshLibrary(false); break;
        case CcNetwork: openSystem(SysTab::Wifi); break;
        case CcBluetooth: openSystem(SysTab::Bluetooth); break;
        case CcSettings: openSystem(SysTab::Sound); break;
        case CcSignOut: askSignOut(); break;
        case CcPower: openSystem(SysTab::About); break;
      }
      input_.tick(0.2f, 25);
      break;
    }
    case Action::Back:
    case Action::Start:
    case Action::Home: cc_.open = false; break;
    default: break;
  }
}

}  // namespace vos

// ---- in-game overlay ------------------------------------------------------------------

namespace vos {

void App::initOverlay() {
  overlayWin_ = createOverlayWindow(win_);
  logSetup();
  if (!overlayWin_) return;
  // Match the display's aspect so the overlay isn't stretched on ultrawides.
  SDL_Rect b{0, 0, 16, 9};
  SDL_GetDisplayBounds(std::max(0, SDL_GetWindowDisplayIndex(win_)), &b);
  int h = 720, w = std::max(960, std::min(2560, h * b.w / std::max(1, b.h)));
  ovSurf_ = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
  if (ovSurf_) ovRen_ = SDL_CreateSoftwareRenderer(ovSurf_);
  if (ovRen_) {
    SDL_SetRenderDrawBlendMode(ovRen_, SDL_BLENDMODE_BLEND);
    ovReady_ = ovGfx_.init(nullptr, ovRen_);
  }
  if (!ovReady_) {
    logf("overlay window unavailable; drawing the overlay inside the launcher instead");
    shutdownOverlay();
  }
}

// What a problem with controllers or the in-game menu on somebody's Steam Deck would come down to.
void App::logSetup() {
  SDL_version v;
  SDL_GetVersion(&v);
  const char* driver = SDL_GetCurrentVideoDriver();
  SDL_RendererInfo ri{};
  if (ren_) SDL_GetRendererInfo(ren_, &ri);
  logf("Volcano OS " VOS_VERSION ", SDL %d.%d.%d, video %s/%s, in-game menu: %s", v.major, v.minor, v.patch, driver ? driver : "?",
       ri.name ? ri.name : "?", overlayWin_ ? overlayWin_->name() : "in the launcher");
#ifdef __linux__
  for (const char* n : {"XDG_CURRENT_DESKTOP", "XDG_SESSION_TYPE", "GAMESCOPE_WAYLAND_DISPLAY", "SteamDeck", "SteamGamepadUI", "SteamGameId", "DISPLAY",
                        "SDL_GAMECONTROLLER_IGNORE_DEVICES", "SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT", "SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD",
                        "SDL_JOYSTICK_HIDAPI", "VOS_OVERLAY_WINDOW"})
    if (const char* s = std::getenv(n)) logf("  %s=%.200s", n, s);
#endif
}

// The menu's window should have the keyboard almost at once. If not it is probably behind the game, so try again.
// (If we never lost the keyboard to the game there isn't one, and this says nothing.)
void App::watchPanel(double now) {
  if (!panel_ || panelSeen_ || panelRetried_ || !overlayWin_ || !overlayWin_->expectsFocus() || !overlayWin_->visible() || mainFocused_ || now - panelOpened_ < 1) return;
  panelRetried_ = true;
  logf("the menu didn't get the keyboard within a second; opening its window again");
  overlayWin_->show(false);  // the next frame makes a new one
}

void App::shutdownOverlay() {
  if (ovReady_) ovGfx_.shutdown();
  ovReady_ = false;
  if (ovRen_) SDL_DestroyRenderer(ovRen_);
  if (ovSurf_) SDL_FreeSurface(ovSurf_);
  ovRen_ = nullptr;
  ovSurf_ = nullptr;
  overlayWin_.reset();
}

void App::beginSession() {
  stopAsked_ = false;
  covered_ = false;
  sfx_.suspend(true);
  gameStatus_.clear();
  panel_ = false;
  quitArmed_ = false;
  gameToasts_.clear();
  double now = nowSeconds();
  gameToasts_.push_back({"info", "VOLCANO OS", "HOLD START + SELECT FOR THE MENU", now, now + 5});
}

void App::onGameEvent(const GameEvent& e) {
  if (sess_.kind == SessionKind::None) return;
  // Token bucket: a game can't flood the screen (burst 5, then 1 per second).
  double now = nowSeconds();
  evTokens_ = std::min(5.0, evTokens_ + (now - evLast_));
  evLast_ = now;
  if (e.kind == "status") {
    gameStatus_ = e.body;
    return;
  }
  if (evTokens_ < 1) return;
  evTokens_ -= 1;
  gameToasts_.push_back({e.kind, e.title.empty() ? upper(sess_.name) : e.title, e.body, now, now + 5.5});
  while (gameToasts_.size() > 3) gameToasts_.pop_front();
  if (e.kind == "achievement") input_.tick(0.35f, 60);
}

void App::openPanel() {
  panel_ = true;
  panelSel_ = 0;
  quitArmed_ = false;
  panelOpened_ = nowSeconds();
  panelSeen_ = panelRetried_ = false;
  panelFriends_.clear();
  panelAudio_ = {};
  pool_->run<AudioState>(main_, [this] { return sysctl_->audio(); }, [this](AudioState a) {
    // The row appears just under Resume: keep the cursor on what it was on.
    if (a.supported && !panelAudio_.supported && panelSel_ > 0) ++panelSel_;
    panelAudio_ = std::move(a);
  });
  input_.setExclusive(overlayWin_ != nullptr);  // now, not when the window is up
  if (!overlayWin_) {  // no native overlay: show it in the launcher window, in front of the game
    SDL_ShowWindow(win_);
    SDL_RestoreWindow(win_);
    SDL_RaiseWindow(win_);
  }
  input_.tick(0.2f, 30);
  if (opt_.demo) {
    panelFriends_ = {{"Marlowe", "Playing Peggy!"}, {"ash_wednesday", "Online"}};
    return;
  }
  pool_->run<Result<std::string>>(
      main_, [this] { return api_.request("GET", "/api/friends"); },
      [this](Result<std::string> r) {
        if (!r.ok) return;
        json j = json::parse(r.value, nullptr, false);
        if (!j.is_array()) return;
        panelFriends_.clear();
        for (auto& f : j)
          if (f.is_object() && f.value("online", false)) panelFriends_.emplace_back(f.value("gamertag", ""), f.value("status", ""));
      });
}

void App::closePanel(bool restoreGame) {
  panel_ = false;
  quitArmed_ = false;
  // No native overlay: the panel was drawn in the launcher window, which we raised over the game.
  // Resuming means getting out of the way again.
  if (restoreGame && !overlayWin_ && sess_.kind != SessionKind::None) SDL_MinimizeWindow(win_);
}

std::vector<App::PanelRow> App::panelRows() const {
  std::vector<PanelRow> r = {PanelRow::Resume};
  if (sess_.kind == SessionKind::App && sessionApp_ && !sessionApp_->typeSteps().empty()) r.push_back(PanelRow::Type);
  if (Pointer::possible() && sess_.kind == SessionKind::App && sessionApp_ && sessionApp_->pointer() != AppModule::PointerUse::None) r.push_back(PanelRow::Mouse);
  if (panelAudio_.supported) r.push_back(PanelRow::Volume);
  if (sess_.kind != SessionKind::WebGame && (!overlayWin_ || overlayWin_->canSwitch())) r.push_back(PanelRow::Switch);
  r.push_back(PanelRow::Quit);
  return r;
}

void App::panelVolume(int d) {
  if (d) {
    panelAudio_.volume = std::max(0, std::min(100, panelAudio_.volume / 5 * 5 + d));
    panelAudio_.muted = false;
  }
  panelVolDirty_ = true;
  if (panelVolBusy_) return;
  panelVolBusy_ = true;
  panelVolDirty_ = false;
  pool_->run<NetOp>(
      main_, [this, v = panelAudio_.volume, m = panelAudio_.muted] {
        NetOp r = sysctl_->setVolume(v);
        return r.ok ? sysctl_->setMuted(m) : r;
      },
      [this](NetOp) {
        panelVolBusy_ = false;
        if (panelVolDirty_) panelVolume(0);  // it moved again meanwhile: send the newest value
      });
}

void App::panelAction() {
  const std::vector<PanelRow> rows = panelRows();
  const bool native = sess_.kind != SessionKind::WebGame;
  switch (rows[std::min<size_t>(panelSel_, rows.size() - 1)]) {
    case PanelRow::Resume:
      closePanel();
#ifdef __linux__
      // After "Switch to Volcano OS" our window is in front of the game.
      if (overlayWin_ && !overlayWin_->expectsFocus() && mainFocused_) SDL_MinimizeWindow(win_);
#endif
      break;
    case PanelRow::Type:
      closePanel(false);  // the keyboard takes its place on the overlay
      startTyping();
      break;
    case PanelRow::Mouse:
      setPointer(!pointer_.isOpen());
      closePanel();
      break;
    case PanelRow::Volume:
      panelAudio_.muted = !panelAudio_.muted;
      panelVolume(0);
      break;
    case PanelRow::Switch:
      closePanel(false);  // staying in the launcher: bring it forward rather than minimising it
      SDL_ShowWindow(win_);
      if (SDL_GetWindowFlags(win_) & SDL_WINDOW_MINIMIZED) SDL_RestoreWindow(win_);  // an earlier Resume put it away
      SDL_RaiseWindow(win_);
      if (overlayWin_) overlayWin_->bringLauncherForward();
      break;
    case PanelRow::Quit:
      if (!native) {
        web_->close();
        closePanel();
      } else if (!quitArmed_ && sess_.kind != SessionKind::App) {  // a game may have something to lose
        quitArmed_ = true;
        input_.tick(0.3f, 40);
      } else {
        stopAsked_ = true;  // so its exit code is not reported as a crash
        stopAskedAt_ = nowSeconds();
        if (sess_.kind == SessionKind::Native) proc_.terminateTree();
        else stopApp();
        closePanel();
      }
      break;
  }
}

// Invites and friend requests, plus a sign of life so friends see this console as online.
void App::pollInbox(double now) {
  if (opt_.demo || !api_.hasToken() || offline_ || player_.gamertag.empty()) return;
  if (sess_.kind == SessionKind::None && !saver_ && now - lastHello_ > 120) {
    lastHello_ = now;
    pool_->run<Result<std::string>>(main_, [this] { return api_.request("POST", "/api/presence", "{}"); }, [this](Result<std::string> r) {
      if (r.unreachable()) unreached();
      else reached();
    });
  }
  const bool playing = sess_.kind != SessionKind::None;
  if (now - lastInvitePoll_ < (playing ? 30 : 60)) return;
  lastInvitePoll_ = now;
  hub_->pollInbox([this](const hub::Invite& i) {
    if (sess_.kind != SessionKind::None) {
      GameEvent e;
      e.kind = "toast";
      e.title = "GAME INVITE";
      e.body = i.from + " invited you to " + i.game;
      onGameEvent(e);
      notes_.push_back({i.from + " invited you to " + i.game, theme::ok, nowSeconds()});
    } else {
      toast(upper(i.from) + " INVITED YOU TO " + upper(i.game), theme::ok, 8);
    }
  });
}

// Says so when the Pi's power is too weak, also over a running game: that is when it draws the most.
void App::pollPower(double now) {
  if (powerNone_ || powerBusy_ || screen_ == Screen::Boot || now - powerAt_ < 1) return;
  powerAt_ = now;
  powerBusy_ = true;
  struct Reading { PowerState power; std::string advice; };
  pool_->run<Reading>(
      main_, [this, first = powerAdvice_.empty()] {
        return Reading{sysctl_->power(), first ? supplyAdvice(sysctl_->stats().model) : std::string()};
      },
      [this](Reading r) {
        powerBusy_ = false;
        powerNone_ = !r.power.pi;
        if (!r.advice.empty()) powerAdvice_ = r.advice;
        const PowerWatch::Alert a = power_.update(r.power, nowSeconds());
        if (a == PowerWatch::Alert::None) return;
        const bool dropped = a == PowerWatch::Alert::Dropped;
        logf("power: %s (supply offers %d mA)", dropped ? "the voltage dropped too low" : "weak supply", r.power.supplyMa);
        const std::string title = dropped ? "LOW POWER" : "WEAK POWER SUPPLY";
        const std::string note = title + ". USE A " + powerAdvice_ + (dropped ? " SUPPLY." : " ONE.");
        if (sess_.kind == SessionKind::None) return toast(note, theme::warn, 10);
        const double t = nowSeconds();
        gameToasts_.push_back({"warning", title, "Use a " + powerAdvice_ + " power supply", t, t + 8});
        notes_.push_back({note, theme::warn, t});
      });
}

void App::setPointer(bool on) {
  if (!on) return pointer_.close();
  if (!sessionApp_ || opt_.demo) return;
  pointerWaits_ = true;
  if (!pointer_.open(sessionApp_->pointerBack())) logf("no mouse from the controller here; %s needs a real one", sess_.name.c_str());
}

void App::startTyping() {
  if (!sessionApp_ || sessionApp_->typeSteps().empty()) return;
  osk_.show("Type into " + sess_.name, "", 256, [this](const std::string& t) {
    typeText_ = t;
    typeAt_ = nowSeconds() + 0.7;  // once the keyboard is off the screen
  });
  SDL_StartTextInput();
}

// chiaki-ng signs in to PlayStation Network in a web browser, and wants the address that ends on pasted back.
// With only a controller that is a dead end, so while that browser is open: left stick = pointer, right stick =
// scroll, A / X = left / right click, B = back, Y = keyboard, Start = close. The page shows the same list
// (assets/login-browser). When the sign-in is done we close the browser and put the address on the clipboard.
void App::pollLoginBrowser(double now) {
  if (sess_.kind != SessionKind::App || !sessionApp_ || !sessionApp_->signsInWithBrowser()) return;
  if (now >= loginCheckAt_) {
    loginCheckAt_ = now + 0.4;
    const LoginBrowser b = LoginBrowser::find();
    if (b.pid != login_.pid) {
      leaveLoginBrowser();
      if (b.pid) {
        login_ = b;
        std::string err;
        if (!mouse_.open(err)) logf("sign-in browser: no pointer (%s)", err.c_str());
        else logf("sign-in browser open: the controller is a mouse");
        loginButtons_ = ~0u;  // whatever is held now was meant for the app
        loginMovedAt_ = now;
        loginAskAt_ = now + 2;
      }
    }
  }
  if (!login_.pid) return;

  uint32_t down = 0;
  PadSticks s;
  for (const Input::PadInfo& p : input_.pads()) {
    down |= p.buttons;
    s.lx += p.lx, s.ly += p.ly, s.rx += p.rx, s.ry += p.ry;
  }
  const double dt = now - loginMovedAt_;
  loginMovedAt_ = now;
  const bool ours = !panel_ && !osk_.isOpen();
  if (!ours) down = 0;
  const auto bit = [](SDL_GameControllerButton b) { return 1u << b; };
  if (loginButtons_ == ~0u) {
    if (down) return;
    loginButtons_ = 0;
  }
  const uint32_t changed = down ^ loginButtons_;
  loginButtons_ = down;
  if (changed & bit(SDL_CONTROLLER_BUTTON_A)) mouse_.button(VirtualMouse::Left, down & bit(SDL_CONTROLLER_BUTTON_A));
  if (changed & bit(SDL_CONTROLLER_BUTTON_X)) mouse_.button(VirtualMouse::Right, down & bit(SDL_CONTROLLER_BUTTON_X));
  if (changed & bit(SDL_CONTROLLER_BUTTON_B)) mouse_.button(VirtualMouse::Back, down & bit(SDL_CONTROLLER_BUTTON_B));
  if (!ours) return padMouse_.reset();
  mouse_.move(padMouse_.step(s, dt));

  const uint32_t up = changed & ~down;  // on release, so that the press is over before anything else gets it
  if (up & bit(SDL_CONTROLLER_BUTTON_Y)) {
    osk_.show("Type into the page (click a box first)", "", 256, [this](const std::string& t) {
      typeText_ = t;
      typeAt_ = nowSeconds() + 0.7;
    });
    SDL_StartTextInput();
  } else if ((up & bit(SDL_CONTROLLER_BUTTON_START)) && !(down & bit(SDL_CONTROLLER_BUTTON_BACK)) && !(up & bit(SDL_CONTROLLER_BUTTON_BACK))) {
    login_.close();
  }

  if (loginAsking_ || now < loginAskAt_ || !loginResult_.empty()) return;
  loginAskAt_ = now + 0.7;
  loginAsking_ = true;
  pool_->run<std::string>(
      main_, [b = login_] {
        const int port = b.devToolsPort();
        if (!port) return std::string();
        HttpRequest r;
        r.url = "http://127.0.0.1:" + std::to_string(port) + "/json/list";
        r.timeoutSec = 3;
        return signInResult(httpRequest(r).body);
      },
      [this, pid = login_.pid](std::string url) {
        loginAsking_ = false;
        if (url.empty() || pid != login_.pid) return;
        logf("sign-in browser: finished");
        loginResult_ = std::move(url);
        login_.close();
      });
}

void App::leaveLoginBrowser() {
  if (!login_.pid) return;
  login_ = LoginBrowser{};
  mouse_.close();
  padMouse_.reset();
  std::error_code ec;
  fs::remove(LoginBrowser::noteFile(), ec);
  logf("sign-in browser closed");
  if (loginResult_.empty()) return;
  pool_->run<CmdResult>(
      main_, [url = std::move(loginResult_), this, mine = sessionNo_.load()] {
        std::this_thread::sleep_for(std::chrono::milliseconds(700));  // the app has the screen again by then
        if (sessionNo_ != mine) return CmdResult{};
        // It stays behind to hand the text over, so it mustn't hold on to our pipe.
        return runCmd({"sh", "-c", "exec wl-copy --type text/plain >/dev/null 2>&1"}, 10, url);
      },
      [](CmdResult r) {
        if (r.code != 0) logf("sign-in browser: couldn't copy the address (%d)", r.code);
      });
  loginResult_.clear();
}

void App::typeIntoSession(double now) {
  if (typeText_.empty() || now < typeAt_ || osk_.isOpen() || !sessionApp_) return;
  // One short helper process per step, and none once the app has gone: if our window gets the keyboard back
  // while the helper's stand-in keyboard still exists, SDL 2 crashes on its key map.
  // In the sign-in browser: replace what the box has.
  using Steps = std::vector<std::vector<std::string>>;
  const Steps page = {{"wtype", "-s", "250", "-M", "ctrl", "-k", "a", "-m", "ctrl", "-d", "12", "-", "-s", "100"}};
  pool_->run<CmdResult>(
      main_, [this, steps = login_.pid ? page : sessionApp_->typeSteps(), text = std::move(typeText_), mine = sessionNo_.load()] {
        CmdResult r;
        for (auto& cmd : steps) {
          if (sessionNo_ != mine) break;
          r = runCmd(cmd, 30, std::find(cmd.begin(), cmd.end(), "-") != cmd.end() ? text : "");
          if (r.code != 0) break;
          std::this_thread::sleep_for(std::chrono::milliseconds(900));  // long enough to see that it closed the app
        }
        return r;
      },
      [this](CmdResult r) {
        if (r.code == 0) return;
        logf("typing failed (%d): %s", r.code, firstLine(r.out).c_str());
        toast("COULDN'T TYPE THAT. A USB KEYBOARD WILL WORK.", theme::warn, 6);
      });
  typeText_.clear();
}

void App::renderOverlay(double now) {
  while (!gameToasts_.empty() && gameToasts_.front().until < now) gameToasts_.pop_front();
  if (!overlayWin_ || !ovReady_ || panelDemo_) return;  // fallback path draws inside the launcher
  const bool keys = sess_.kind != SessionKind::None && osk_.isOpen();
  bool want = sess_.kind != SessionKind::None && (panel_ || keys || (!gameToasts_.empty() && !overlayWin_->coversGame()));
  if (!want) {
    if (overlayWin_->visible()) {
      overlayWin_->show(false);
      // A destroyed window sends no focus-lost event.
      overlayFocused_ = false;
      windowFocused_ = mainFocused_;
    }
    return;
  }
  ovGfx_.begin(Color(0, 0, 0, 0));
  drawGameToasts(ovGfx_, now);
  if (panel_) drawPanel(ovGfx_, now);
  if (keys) osk_.draw(ovGfx_, input_.style(), now);
  SDL_RenderFlush(ovRen_);
  if (const char* dump = std::getenv("VOS_DUMP_OVERLAY")) IMG_SavePNG(ovSurf_, dump);  // debugging aid
  overlayWin_->present(ovSurf_->pixels, ovSurf_->w, ovSurf_->h, ovSurf_->pitch);
  overlayWin_->show(true);
}

}  // namespace vos
