#include "romm_app.hpp"

#include <algorithm>

#include "http.hpp"
#include "json.hpp"
#include "web_util.hpp"
#include "webview.hpp"
#include "widgets.hpp"

namespace vos {

using nlohmann::json;

namespace {
enum Row { Address, User, Password, Connect, kRows };
}

RommApp::RommApp(AppContext& c) : BrowserApp(c), bridge_(c.main) {
  pkg_.credit = "RomM is open source (AGPL-3.0) and runs on a server of your own. It comes with no games. Volcano OS only opens it.";
  pkg_.source.format = InstallSource::Local;
#ifdef _WIN32
  pkg_.unsupported = "Runs on the console, not on this computer";
#endif
  load();
}

AppModule::Info RommApp::info() const {
  return {"romm", "RomM", "Your own game collection",
          "Browse and play the retro games on your RomM server. Enter the server's address and your account once, and it opens signed in.",
          "file://" + (assetDir() / "apps" / "romm.png").string(), Color(126, 87, 255)};
}

std::string RommApp::status() const {
  if (server_.origin.empty()) return {};
  return server_.user.empty() ? server_.origin.substr(server_.origin.find("://") + 3) : server_.user;
}

// ---- the server --------------------------------------------------------------------------------------

void RommApp::load() {
  std::string t;
  if (!readFile(file(), t)) return;
  const json j = json::parse(t, nullptr, false);
  if (!j.is_object()) return;
  auto text = [&](const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); };
  server_ = {web::serverOrigin(text("origin")), text("version"), text("user"), text("password")};
  if (server_.origin.find("://") == std::string::npos) server_ = {};
}

void RommApp::save() {
  setFlag("opened", flag("opened"));  // makes the folder, readable by nobody else
  const json j = {{"origin", server_.origin}, {"version", server_.version}, {"user", server_.user}, {"password", server_.password}};
  writeFileAtomic(file(), j.dump());
  std::error_code ec;
  fs::permissions(file(), fs::perms::owner_read | fs::perms::owner_write, ec);
}

RommApp::Reply RommApp::connect(std::string address, std::string user, std::string password) {
  Reply out;
  const std::string typed = web::serverOrigin(address);
  if (typed.empty()) return {{}, "That doesn't look like an address. Try something like 192.168.1.20:8080."};
  std::vector<std::string> tries = {typed};
  if (typed.find("://") == std::string::npos) tries = {"https://" + typed, "http://" + typed};
  HttpResponse last;
  for (auto& origin : tries) {
    HttpRequest rq;
    rq.url = origin + "/api/heartbeat";
    rq.timeoutSec = 8;
    last = httpRequest(rq);
    if (!last.ok()) continue;
    out.server.version = web::rommVersion(last.body);
    if (out.server.version.empty()) continue;
    out.server.origin = origin;
    break;
  }
  if (out.server.origin.empty()) {
    if (last.ok()) return {{}, "Something answers there, but it isn't RomM."};
    if (last.status) return {{}, "That server answered with an error (HTTP " + std::to_string(last.status) + "). Is it RomM's address?"};
    return {{}, "No answer from that address. Check it, and that the server is on. (" + last.error + ")"};
  }
  if (user.empty()) return out;
  HttpRequest rq;
  rq.url = out.server.origin + "/api/users/me";
  rq.headers = {"Authorization: Basic " + web::basicAuth(user, password)};
  rq.timeoutSec = 15;
  const HttpResponse r = httpRequest(rq);
  if (r.status == 401 || r.status == 403 || (r.ok() && !json::parse(r.body, nullptr, false).is_object()))
    return {{}, "RomM is there, but it doesn't know that username and password."};
  if (!r.ok()) return {{}, "RomM is there, but signing in didn't work (" + (r.status ? "HTTP " + std::to_string(r.status) : r.error) + ")."};
  out.server.user = user;
  out.server.password = password;
  return out;
}

// ---- the form ----------------------------------------------------------------------------------------

void RommApp::edit() {
  form_ = true;
  busy_ = false;
  error_.clear();
  address_ = server_.origin;
  user_ = server_.user;
  pass_ = server_.password;
  row_ = server_.origin.empty() ? Address : Connect;
}

void RommApp::open() {
  ++ask_;
  form_ = false;
  if (server_.origin.empty()) edit();
  else BrowserApp::open();
}

void RommApp::openGuide() {
  form_ = false;
  BrowserApp::openGuide();
}

void RommApp::submit() {
  if (busy_) return;
  if (address_.empty()) {
    error_ = "Enter the address of your RomM server first.";
    row_ = Address;
    return;
  }
  if (c_.demo) return c_.toast("Demo: would connect to " + address_, theme::ok);
  error_.clear();
  busy_ = true;
  c_.pool.run<Reply>(
      c_.main, [a = address_, u = trim(user_), p = pass_] { return connect(a, u, p); },
      [this, id = ++ask_](Reply r) {
        if (id != ask_ || !form_) return;
        busy_ = false;
        if (!r.error.empty()) {
          error_ = r.error;
          return;
        }
        server_ = r.server;
        save();
        form_ = false;
        c_.toast("Connected to RomM " + server_.version, theme::ok);
        BrowserApp::open();  // the guide the first time, otherwise straight in
      });
}

bool RommApp::handle(Action a) {
  if (!form_) return BrowserApp::handle(a);
  if (a == Action::Back) {
    ++ask_;
    busy_ = false;
    if (server_.origin.empty()) return true;
    openGuide();
    return false;
  }
  if (busy_) return false;
  if (a == Action::Up) row_ = std::max(0, row_ - 1);
  if (a == Action::Down) row_ = std::min(kRows - 1, row_ + 1);
  if (a != Action::Accept) return false;
  switch (row_) {
    case Address:
      c_.text("RomM server address", address_, 200, [this](const std::string& v) { address_ = trim(v); row_ = User; });
      break;
    case User:
      c_.text("RomM username", user_, 120, [this](const std::string& v) { user_ = trim(v); row_ = user_.empty() ? Connect : Password; });
      break;
    case Password:
      c_.text("RomM password", "", 200, [this](const std::string& v) { pass_ = v; row_ = Connect; });
      break;
    default: submit();
  }
  return false;
}

void RommApp::draw(double now, float dt, PadStyle style) {
  if (!form_) return BrowserApp::draw(now, dt, style);
  Gfx& g = c_.gfx;
  const Info in = info();
  const float W = g.W(), w = 1100, x = (W - w) / 2;
  g.rect(0, 0, W, g.H(), theme::bg);
  g.lintOcclude();
  g.glow(W - 420, 200, 700, 460, in.accent.alpha(0.16f));
  if (const ArtImage* art = c_.art.get(in.artUrl)) g.imageRound(art->tex, art->w, art->h, x, 96, 104, 104, 22, c_.art.fade(art, now));
  g.text("Connect to your RomM server", x + 132, 104, ui::label(44, theme::text));
  g.text("You only have to do this once.", x + 132, 162, ui::label(22, theme::dim, false));

  ui::Option rows[3];
  rows[Address].label = "Server address";
  rows[Address].sub = "The one you open in a browser, like 192.168.1.20:8080";
  rows[Address].text = address_.empty() ? "Not set" : address_;
  rows[User].label = "Username";
  rows[User].sub = "Optional. Without it, you sign in on RomM's own page";
  rows[User].text = user_.empty() ? "Not set" : user_;
  rows[Password].label = "Password";
  rows[Password].sub = "Kept on this console only";
  rows[Password].text = pass_.empty() ? "Not set" : "Saved";
  float y = 260;
  for (int i = 0; i < 3; ++i) {
    const TextStyle value = ui::label(21, theme::text, false);
    rows[i].text = g.ellipsize(rows[i].text, value, 420);
    ui::option(g, rows[i], x, y, w, !busy_ && row_ == i);
    y += 98;
  }
  y += 22;
  const float bw = 320, bh = 76;
  g.rrect(x, y, bw, bh, bh / 2, busy_ ? theme::panelHi : theme::magma);
  if (row_ == Connect && !busy_) ui::focusRing(g, x, y, bw, bh, bh / 2);
  const std::string l = busy_ ? "Connecting" : "Connect";
  const TextStyle ls = ui::label(24, busy_ ? theme::dim : Color(26, 14, 8), true, Align::Center);
  g.lintMute(1);
  g.text(l, x + bw / 2, y + (bh - g.measure(l, ls).y) / 2, ls);
  g.lintMute(-1);
  g.lintBox(Gfx::Box::Button, x, y, bw, bh, l);
  if (busy_) ui::spinner(g, x + bw + 48, y + bh / 2, 18, now);
  if (!error_.empty()) {
    TextStyle e = ui::label(21, theme::text, false);
    e.wrap = w - 56;
    const float h = g.measure(error_, e).y + 36;
    g.rrect(x, y + bh + 30, w, h, 18, Color(74, 28, 18, 235));
    g.text(error_, x + 28, y + bh + 48, e);
  }
}

void RommApp::demoScreen(const std::string& variant) {
  server_ = {"http://192.168.1.20:8080", "5.4.1", "nikorag", "secret"};
  if (variant != "setup" && variant != "error") return BrowserApp::demoScreen(variant);
  if (variant == "setup") server_ = {};
  edit();
  if (variant == "error") error_ = "No answer from that address. Check it, and that the server is on. (Connection refused)";
}

// ---- running it --------------------------------------------------------------------------------------

std::vector<ExternalApp::Step> RommApp::steps() const {
  return {{"Have a RomM server", "RomM runs on a computer or NAS of yours and keeps your game collection. romm.app explains how to set one up."},
          {"Tell Volcano OS where it is", server_.origin.empty() ? "Its address, and your username and password if you want to be signed in each time."
                                                                 : "Connected to " + server_.origin + (server_.user.empty() ? "." : " as " + server_.user + ".")},
          {"Play", "Choose a game, then Play. It runs in the browser with your controller. Games from older consoles run best on a Raspberry Pi."},
          {"To quit, or to use a mouse", "Hold Start and Select for the Volcano OS menu, then choose \"Quit RomM\". \"Mouse\" there is for games that want one. On RomM's sign-in page it comes on by itself: left stick to move, A to click, X to type."}};
}

std::vector<ExternalApp::Control> RommApp::controls() const {
  return {{Action::Up, "Move around", "D-pad"}, {Action::Accept, "Select"}, {Action::Back, "Back"}, {Action::Home, "Volcano OS menu"}};
}

std::vector<ExternalApp::Button> RommApp::extras() {
  return {{server_.origin.empty() ? "Enter server details" : "Change server", [this] { edit(); }}};
}

bool RommApp::start(std::string& err) {
  if (server_.origin.empty()) {
    edit();
    return false;
  }
  const std::string home = web::rommStart(server_.version);
  AppLaunch l;
  if (!prepare(server_.origin + home, l, err)) return false;
  const fs::path p = profile(l.exe);
  SiteApp::prepareProfile(p, "");
  // A browser keeps controllers, and the fast way to run emulators, from pages that aren't on https. At home RomM
  // mostly isn't, so this one address counts as if it were.
  if (server_.origin.rfind("http://", 0) == 0) l.args.insert(l.args.end(), {"--unsafely-treat-insecure-origin-as-secure=" + server_.origin, "--test-type"});
  ended();
  if (bridge_.start([this](GameEvent e) { page(e.body); })) {
    std::error_code ec;
    const fs::path ext = p == data() / "browser" ? extension() : p / "volcano-extension";  // a Flatpak browser only sees its own folder
    fs::create_directories(ext, ec);
    fs::permissions(ext, fs::perms::owner_all, ec);
    const std::string basic = server_.user.empty() ? "" : web::basicAuth(server_.user, server_.password);
    if (writeFileAtomic(ext / "manifest.json", web::rommManifest(server_.origin)) &&
        writeFileAtomic(ext / "page.js", web::rommPageScript(server_.origin, home, basic, {bridge_.port(), bridge_.token()})) &&
        writeFileAtomic(ext / "relay.js", web::rommRelayScript()))
      l.args.push_back("--load-extension=" + ext.string());
  }
  if (c_.launch(l)) return true;
  ended();
  return false;
}

void RommApp::page(const std::string& what) {
  const bool asks = what == "sign-in";
  if (!bridge_.port() || asks == signingIn_) return;  // only when it changes: the player may have chosen otherwise since
  signingIn_ = asks;
  c_.pointer(asks);
}

void RommApp::ended() {
  bridge_.stop();
  signingIn_ = false;
  std::error_code ec;
  fs::remove_all(extension(), ec);
  fs::remove_all(profile(findBrowser()) / "volcano-extension", ec);
}

}  // namespace vos
