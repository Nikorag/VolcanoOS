#include "ext_apps.hpp"

#include <algorithm>
#include <cstdlib>

#include "cmd.hpp"
#include "ini.hpp"
#include "packages.hpp"
#include "webview.hpp"
#include "widgets.hpp"

namespace vos {

namespace {

constexpr float kM = 96;  // page margin
// Fixed, because the browser files Orbit's settings under this address (see webhost.hpp).
constexpr int kOrbitPort = 47831;

}  // namespace

// ---- the parts both share -----------------------------------------------------------------------

bool ExternalApp::flag(const char* name) const {
  std::error_code ec;
  return fs::exists(data() / name, ec);
}

void ExternalApp::setFlag(const char* name, bool on) {
  std::error_code ec;
  fs::create_directories(data(), ec);
  fs::permissions(data(), fs::perms::owner_all, ec);  // pairing keys and sign-ins live in here
  if (on) writeFileAtomic(data() / name, "");
  else fs::remove(data() / name, ec);
}

void ExternalApp::open() {
  problem_.clear();
  retryAt_ = 0;
  guide_ = !flag("opened");
  sel_ = 0;
  if (!guide_) run();
}

void ExternalApp::openGuide() {
  problem_.clear();
  retryAt_ = 0;
  guide_ = true;
  sel_ = 0;
}

void ExternalApp::run() {
  std::string err;
  if (c_.demo) return c_.toast("Demo: would open " + info().name, theme::ok);
  setFlag("opened", true);
  startedAt_ = nowSeconds();
  if (start(err)) return;
  problem_ = err;
  guide_ = true;
}

void ExternalApp::tick(double now) {
  if (retryAt_ > 0 && now >= retryAt_) {
    retryAt_ = 0;
    run();
  }
}

void ExternalApp::sessionEnded(int code) {
  ended();
  const bool early = code != 0 && !c_.stopping() && nowSeconds() - startedAt_ < 15;
  if (early) {
    std::string say;
    if (recover(code, say)) {
      retryAt_ = nowSeconds() + 2.2;  // a second launch is ignored for the first two seconds
      return;
    }
    problem_ = say.empty() ? info().name + " stopped straight away (code " + std::to_string(code) + ")." : say;
    guide_ = true;
    sel_ = 0;
    return;
  }
  c_.leave();
}

bool ExternalApp::handle(Action a) {
  if (retryAt_ > 0) {
    if (a == Action::Back) retryAt_ = 0;
    return a == Action::Back;
  }
  auto b = extras();
  const int n = 1 + static_cast<int>(b.size());
  switch (a) {
    case Action::Left: sel_ = std::max(0, sel_ - 1); break;
    case Action::Right: sel_ = std::min(n - 1, sel_ + 1); break;
    case Action::Accept:
      if (sel_ == 0) {
        problem_.clear();
        run();
      } else if (b[static_cast<size_t>(sel_ - 1)].act) {
        b[static_cast<size_t>(sel_ - 1)].act();
      }
      break;
    case Action::Back: return true;
    default: break;
  }
  return false;
}

void ExternalApp::demoScreen(const std::string& variant) {
  openGuide();
  if (variant == "problem") problem_ = info().name + " stopped straight away (code 134). Try the other graphics mode.";
}

void ExternalApp::draw(double now, float, PadStyle style) {
  Gfx& g = c_.gfx;
  const float W = g.W(), H = g.H();
  const Info in = info();
  g.rect(0, 0, W, H, theme::bg);
  g.lintOcclude();
  g.glow(W - 420, 200, 700, 460, in.accent.alpha(0.16f));

  if (const ArtImage* art = c_.art.get(in.artUrl)) g.imageRound(art->tex, art->w, art->h, kM, 72, 104, 104, 22, c_.art.fade(art, now));
  g.text(in.name, kM + 132, 76, ui::label(48, theme::text));
  g.text(in.tagline, kM + 132, 138, ui::label(22, theme::dim, false));

  if (!guide_ || retryAt_ > 0) {
    TextStyle s = ui::label(28, theme::dim, false, Align::Center);
    ui::spinner(g, W / 2, H * 0.48f, 26, now);
    g.text(retryAt_ > 0 ? "Trying again" : "Opening", W / 2, H * 0.48f + 56, s);
    return;
  }

  // What to do, on the left.
  const float colW = 1010;
  float y = 232;
  if (!problem_.empty()) {
    TextStyle p = ui::label(21, theme::text, false);
    p.wrap = colW - 56;
    const float h = g.measure(problem_, p).y + 36;
    g.rrect(kM, y, colW, h, 18, Color(74, 28, 18, 235));
    g.text(problem_, kM + 28, y + 18, p);
    y += h + 22;
  }
  int i = 1;
  for (auto& s : steps()) {
    g.circle(kM + 22, y + 22, 22, in.accent.alpha(0.24f));
    TextStyle num = ui::label(20, theme::text, true, Align::Center);
    g.text(std::to_string(i), kM + 22, y + 22 - g.measure("1", num).y / 2, num);
    g.text(s.title, kM + 66, y, ui::label(25, theme::text));
    TextStyle t = ui::label(20, theme::dim, false);
    t.wrap = colW - 66;
    t.lineHeight = 1.3f;
    g.text(s.text, kM + 66, y + 35, t);
    y += 35 + g.measure(s.text, t).y + 24;
    ++i;
  }

  // The controller, on the right.
  const auto keys = controls();
  const float px = kM + colW + 72, pw = W - kM - px, ph = 92 + static_cast<float>(keys.size() + (ownsGuideButton() ? 1 : 0)) * 52;
  ui::glass(g, px, 232, pw, ph, 26);
  g.text("Controller", px + 32, 258, ui::label(24, theme::text));
  float ky = 312;
  for (auto& k : keys) {
    g.lintMute(1);
    if (k.name.empty()) ui::buttonGlyph(g, style, k.button, px + 32, ky, 26);
    else g.text(k.name, px + 32, ky + 2, ui::label(21, theme::text));
    g.lintMute(-1);
    g.text(k.does, px + 200, ky + 2, ui::label(21, theme::dim, false));
    ky += 52;
  }
  if (ownsGuideButton()) {  // Home is taken, so say how to get back out
    g.lintMute(1);
    const float w = ui::buttonGlyph(g, style, Action::Start, px + 32, ky, 26);
    ui::buttonGlyph(g, style, Action::Select, px + 32 + w + 10, ky, 26);
    g.lintMute(-1);
    g.text("Hold: menu and quit", px + 200, ky + 2, ui::label(21, theme::text));
  }

  // Buttons.
  float bx = kM;
  const float by = H - 176, bh = 72;
  std::vector<std::string> labels = {"Open " + in.name};
  for (auto& b : extras()) labels.push_back(b.label);
  for (size_t k = 0; k < labels.size(); ++k) {
    const TextStyle s = ui::label(24, k == 0 ? Color(26, 14, 8) : theme::text);
    const float bw = g.measure(labels[k], s).x + 80;
    if (k == 0) g.rrect(bx, by, bw, bh, bh / 2, theme::magma);
    else ui::glass(g, bx, by, bw, bh, bh / 2);
    if (static_cast<int>(k) == sel_) ui::focusRing(g, bx, by, bw, bh, bh / 2);
    g.lintMute(1);
    g.text(labels[k], bx + 40, by + (bh - g.measure(labels[k], s).y) / 2, s);
    g.lintMute(-1);
    g.lintBox(Gfx::Box::Button, bx, by, bw, bh, labels[k]);
    bx += bw + 22;
  }
  g.text(pkg_.credit, kM, H - 66, ui::label(17, theme::faint, false));
}

// ---- apps in the browser ------------------------------------------------------------------------

fs::path BrowserApp::profile(const fs::path& browser) const {
  // A Flatpak browser can only see its own folder.
  if (const char* home = std::getenv("HOME"); home && browser.string().find("/flatpak/exports/") != std::string::npos)
    return fs::path(home) / ".var" / "app" / browser.filename() / "data" / ("volcano-" + info().id);
  return data() / "browser";
}

bool BrowserApp::prepare(const std::string& url, AppLaunch& l, std::string& err) {
  const fs::path browser = findBrowser();
  if (browser.empty()) {
    err = info().name + " needs the Chromium browser, which isn't installed here.";
    return false;
  }
  const fs::path p = profile(browser);
  std::error_code ec;
  fs::create_directories(p, ec);
  l.title = info().name;
  l.exe = browser;
  l.workdir = data();
  l.log = info().id + ".log";
  l.args = {"--app=" + url, "--user-data-dir=" + p.string(), "--no-first-run", "--no-default-browser-check",
            "--autoplay-policy=no-user-gesture-required", "--hide-crash-restore-bubble"};
#ifdef __linux__
  l.args.push_back("--password-store=basic");  // no desktop keyring to ask
  // Full screen, as web games are. Without it the browser opens as an ordinary window (see webview.cpp).
  if (kiosk_) l.args.push_back("--kiosk");
#else
  l.args.push_back("--start-fullscreen");
#endif
  if (noGpu_) l.args.push_back("--disable-gpu");
  return true;
}

bool BrowserApp::recover(int code, std::string& say) {
  // The browser aborts at once on machines that can't give it a full-screen window (a VM under cage), but nearly
  // always because of its GPU process (same as for web games, see webview.cpp). Try without each in turn.
#ifdef __linux__
  if (code > 128 && kiosk_ && !noGpu_) {
    kiosk_ = false;
    return true;
  }
#endif
  if (code > 128 && !noGpu_) {
    noGpu_ = true;
    kiosk_ = true;
    return true;
  }
  say = "The browser " + info().name + " runs in stopped straight away. Restart the console and try again.";
  return false;
}

void BrowserApp::forget() {
  const fs::path p = profile(findBrowser());
  std::error_code ec;
  if (p != data() / "browser") fs::remove_all(p, ec);
}

// ---- chiaki-ng ----------------------------------------------------------------------------------

ChiakiApp::ChiakiApp(AppContext& c) : ExternalApp(c) {
  const auto [platform, arch] = buildTarget();
  pkg_.approxBytes = 158ull << 20;
  pkg_.credit = "chiaki-ng is made by Street Pea and contributors (AGPL-3.0) and is downloaded from its own releases. Not affiliated with Sony.";
  if (platform != "linux") pkg_.unsupported = "Runs on the console, not on this computer";
  pkg_.source.format = InstallSource::AppImage;
  pkg_.source.unpackedBytes = 450ull << 20;
  pkg_.source.resolve = [arch = arch] {
    return packages::githubRelease("chiaki-ng/chiaki-ng", arch == "aarch64" ? "chiaki-ng.AppImage_arm64" : "chiaki-ng.AppImage_x86_64", "usr/bin/chiaki");
  };
  pkg_.source.check = [](const fs::path& dir) -> std::string {
    // Asks the program for its help text: that needs no screen, but does need every library it is linked to.
    const CmdResult r = runCmd({(dir / "usr" / "bin" / "chiaki").string(), "--help", "-platform", "offscreen"}, 20);
    if (r.code == 127 || r.out.find("error while loading shared libraries") != std::string::npos || r.out.find("' not found (required by") != std::string::npos) {
      logf("chiaki-ng can't run here: %s", firstLine(r.out).c_str());
      return "This release needs a newer version of Volcano OS.";
    }
    return {};
  };
}

AppModule::Info ChiakiApp::info() const {
  return {"chiaki", "chiaki-ng", "PlayStation Remote Play",
          "Play your PS5 or PS4 on this screen over your home network, with the controller you already have connected.",
          "file://" + (assetDir() / "apps" / "chiaki.png").string(), Color(64, 132, 236)};
}

std::string ChiakiApp::status() const {
  std::string t;
  if (!readFile(conf(), t)) return {};
  const int n = std::atoi(iniGet(t, "registered_hosts", "size").c_str());
  if (n > 0) return n == 1 ? "1 console paired" : std::to_string(n) + " consoles paired";
  return {};
}

std::vector<ExternalApp::Step> ChiakiApp::steps() const {
  return {{"Turn on Remote Play on your PlayStation", "PS5: Settings, System, Remote Play. PS4: Settings, Remote Play Connection Settings. Keep it on the same network as this console."},
          {"Choose \"Link Device\" there", "It shows an 8-digit code that works for a few minutes."},
          {"Open chiaki-ng and pick your PlayStation", "It appears by itself when it's switched on. chiaki-ng asks for your account ID (\"Public Lookup\" finds it from your PSN name) and the code."},
          {"To quit, or to type", "Hold Start and Select for the Volcano OS menu. Choose \"Quit chiaki-ng\" to leave. In a text box, \"Type text\" opens the on-screen keyboard. \"PSN Login\" opens a web page: the left stick moves the pointer there, and when it closes, choose \"Click to Paste URL\"."}};
}

std::vector<ExternalApp::Control> ChiakiApp::controls() const {
  return {{Action::Accept, "Select"}, {Action::Back, "Back"}, {Action::Home, "PlayStation button"}, {Action::Start, "Options"}, {Action::Select, "Create / Share"}};
}

bool ChiakiApp::opengl() const {
  std::string t;
  readFile(conf(), t);
  return iniGet(t, "settings", "render_backend") == "opengl";
}

void ChiakiApp::setOpengl(bool on) {
  std::string t;
  readFile(conf(), t);
  std::error_code ec;
  fs::create_directories(conf().parent_path(), ec);
  writeFileAtomic(conf(), iniSet(t, "settings", "render_backend", on ? "opengl" : "vulkan"));
}

std::vector<ExternalApp::Button> ChiakiApp::extras() {
  if (c_.demo) return {{"Graphics: Vulkan", {}}};
  const bool gl = opengl();
  return {{gl ? "Graphics: OpenGL" : "Graphics: Vulkan", [this, gl] {
             setOpengl(!gl);
             c_.toast(gl ? "Using Vulkan" : "Using OpenGL. Slower, but works on more hardware.", theme::text);
           }}};
}

bool ChiakiApp::start(std::string& err) {
  std::error_code ec;
  fs::create_directories(conf().parent_path(), ec);
  fs::permissions(data(), fs::perms::owner_all, ec);
  std::string t;
  readFile(conf(), t);
  // It offers to add itself to Steam on first start. There is no Steam here.
  if (!iniHas(t, "settings", "add_steam_shortcut_ask")) writeFileAtomic(conf(), iniSet(t, "settings", "add_steam_shortcut_ask", "false"));
  AppLaunch l;
  l.title = "chiaki-ng";
  l.exe = dir() / "usr" / "bin" / "chiaki";
  l.workdir = dir();
  l.log = "chiaki.log";
  l.env = {{"XDG_CONFIG_HOME", (data() / "config").string()}, {"XDG_DATA_HOME", (data() / "data").string()}, {"XDG_CACHE_HOME", (data() / "cache").string()},
           {"SDL_NO_SIGNAL_HANDLERS", "1"},  // its SDL would catch our request to stop, and nothing acts on it
           {"QT_WAYLAND_DISABLE_WINDOWDECORATION", "1"}};  // under cage its own title bar leaves the rest of the window blank
  if (!fs::exists(l.exe, ec)) {
    err = "chiaki-ng's files are missing. Uninstall it and install it again.";
    return false;
  }
  return c_.launch(l);
}

bool ChiakiApp::recover(int, std::string& say) {
  say = opengl() ? "chiaki-ng stopped straight away. Try Graphics: Vulkan." : "chiaki-ng stopped straight away. Try Graphics: OpenGL below.";
  return false;
}

std::vector<std::vector<std::string>> ChiakiApp::typeSteps() const {
  // Its text boxes only take text after Enter, and drop out of that when another window opens over them.
  // Ctrl+A first, so what is typed replaces what was there. "-" is the text, from stdin.
  return {{"wtype", "-s", "250", "-k", "Return"},
          {"wtype", "-M", "ctrl", "-k", "a", "-m", "ctrl", "-d", "12", "-", "-s", "100"},
          {"wtype", "-k", "Return"}};
}

// ---- Orbit --------------------------------------------------------------------------------------

OrbitApp::OrbitApp(AppContext& c) : BrowserApp(c), host_(c.main) {
  pkg_.approxBytes = 1650000;
  pkg_.credit = "Orbit is open source (MIT) and is downloaded from its own releases. It has no channels of its own: you add yours.";
#ifdef _WIN32
  pkg_.unsupported = "Runs on the console, not on this computer";
#endif
  pkg_.source.subdir = "usr/share/nginx/html";
  pkg_.source.unpackedBytes = 5ull << 20;
  pkg_.source.resolve = [] { return packages::containerLayer("nikorag/orbittv", "COPY /app/dist-web", "index.html"); };
  host_.onText = [this](const TextAsk& a) {
    c_.text(a.title, a.value, 2000, [this, id = a.id](const std::string& t) { host_.answer(id, t); });
  };
  host_.onQuit = [this] { c_.stop(); };
}

AppModule::Info OrbitApp::info() const {
  return {"orbit", "Orbit", "Live TV and your media library",
          "A TV guide, live channels, recordings and your Jellyfin, Emby or Plex library in one place. Bring your own server or playlist.",
          "file://" + (assetDir() / "apps" / "orbit.png").string(), Color(46, 96, 255)};
}

std::string OrbitApp::status() const { return flag("opened") ? "In the app" : ""; }

std::vector<ExternalApp::Step> OrbitApp::steps() const {
  return {{"Have your details ready", "The address of your Jellyfin, Emby or Plex server, or the web address of your M3U playlist and TV guide."},
          {"Open Orbit and go to Settings", "Choose Set up from your phone and scan the code to type them there, or use the on-screen keyboard here."},
          {"Watch", "In the guide, up and down change channel and left and right move through time. Back shrinks the picture into the corner and keeps it playing."},
          {"If a channel has no picture or sound", "This version plays through the web browser, which can't decode every format the Android app can, such as MPEG-2 or AC-3."}};
}

std::vector<ExternalApp::Control> OrbitApp::controls() const {
  return {{Action::Accept, "Select"}, {Action::Back, "Back"}, {Action::X, "Options (hold OK)"}, {Action::Y, "Play / pause"},
          {Action::LB, "Rewind"}, {Action::RB, "Fast forward"}, {Action::Home, "Volcano OS menu"}};
}

bool OrbitApp::start(std::string& err) {
  if (!host_.start(dir(), kOrbitPort, err)) {
    err = "Orbit could not start: " + err + ".";
    return false;
  }
  AppLaunch l;
  if (prepare(host_.url(), l, err)) {
    // Playlists, guides and media servers mostly don't send the headers a browser wants before letting a page read
    // them (the Android app never needed them), so that check is off. Only for this profile, which only ever opens
    // Orbit's own files from this machine; the page is also barred from loading code from anywhere else (webhost.cpp).
    l.args.insert(l.args.end(), {"--disable-web-security", "--test-type"});
    if (c_.launch(l)) return true;
  }
  host_.stop();
  return false;
}

void OrbitApp::ended() { host_.stop(); }

bool OrbitApp::sessionAction(Action a) {
  const char* k = nullptr;
  switch (a) {
    case Action::Up: k = "ArrowUp"; break;
    case Action::Down: k = "ArrowDown"; break;
    case Action::Left: k = "ArrowLeft"; break;
    case Action::Right: k = "ArrowRight"; break;
    case Action::Accept: k = "Enter"; break;
    case Action::Back: k = "Escape"; break;
    case Action::X: k = "o"; break;  // Orbit's key for "hold OK"
    case Action::Y: k = "MediaPlayPause"; break;
    case Action::LB: k = "MediaRewind"; break;
    case Action::RB: k = "MediaFastForward"; break;
    default: return false;
  }
  host_.key(k);
  return true;
}

}  // namespace vos
