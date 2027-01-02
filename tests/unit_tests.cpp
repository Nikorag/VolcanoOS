// Unit tests for everything that can be checked without a window or a server:
// parsers (against responses recorded from a real Zonto-Hub), the installer's
// archive safety, and the nmcli/bluetoothctl/wpctl back ends (against tests/fake-bin).
#include <archive.h>
#include <archive_entry.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>

#include "api.hpp"
#include "extract.hpp"
#include "hub_data.hpp"
#include "netctl.hpp"
#include "prefs.hpp"
#include "qr.hpp"
#include "runner.hpp"
#include "cmd.hpp"
#include "ini.hpp"
#include "json.hpp"
#include "packages.hpp"
#include "pointer.hpp"
#include "updater.hpp"
#include "web_util.hpp"
#include "padmouse.hpp"
#include "sfx.hpp"
#include "http.hpp"
#include "webhost.hpp"
#include "webview_util.hpp"
#include "bridge.hpp"
#include "chord.hpp"
#include "runner.hpp"
#include "sha256.hpp"
#include "sysctl.hpp"

using namespace vos;

static int failures = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
#define EQ(a, b) do { ++checks; auto va = (a); decltype(va) vb = (b); if (!(va == vb)) { ++failures; std::ostringstream o; o << va << " != " << vb; std::printf("FAIL %s:%d  %s: %s\n", __FILE__, __LINE__, #a, o.str().c_str()); } } while (0)

static std::string slurp(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), {}};
}
static std::string fixture(const std::string& n) {
  std::string s = slurp(fs::path(VOS_TEST_DIR) / "fixtures" / n);
  if (s.empty()) { ++failures; std::printf("FAIL missing fixture %s\n", n.c_str()); }
  return s;
}

// ---- Hub responses ----------------------------------------------------------------
static void hubData() {
  using namespace hub;
  GameDetail g = parseGame(fixture("game.json"));
  CHECK(g.ok); EQ(g.slug, "signal-decay"); EQ(g.name, "Signal Decay"); EQ(g.chapters, 6);
  CHECK(!g.achievements.empty()); CHECK(!g.boards.empty());
  Scores s = parseScores(fixture("board.json"));
  CHECK(s.ok); EQ(s.myRank, 1); EQ(s.entries.size(), 3); EQ(s.entries[1].gamertag, "kellan.v");
  EQ(scoreText(27400, false), "27,400"); EQ(scoreText(999, false), "999"); EQ(scoreText(62345, true), "1:02.345");
  auto rel = parseReleases(fixture("rel.json"));
  CHECK(!rel.empty() && rel[0].latest && rel[0].version == "1.4.2" && rel[0].hasNotes);
  auto notes = parseNotes(fixture("rel1.json"));
  CHECK(!notes.empty() && notes[0].kind == NoteLine::Heading); 
  for (auto& n : notes) CHECK(n.text.find("**") == std::string::npos);
  auto srv = parseServers(fixture("servers.json"));
  CHECK(srv.ok); EQ(srv.servers.size(), 1); EQ(srv.servers[0].maxPlayers, 16); CHECK(!srv.servers[0].full);
  auto inv = parseInvites(fixture("invites.json"));
  EQ(inv.size(), 2); EQ(inv[1].slug, "signal-decay"); EQ(inv[1].from, "mor.tide");
  auto prods = parseProducts(fixture("products.json"), "https://hub.test");
  EQ(prods.size(), 9);
  int claimable = 0;
  for (auto& p : prods) claimable += p.claimable();
  CHECK(claimable >= 1);
  auto page = parseProduct(fixture("product.json"), "https://hub.test");
  CHECK(page.ok); EQ(page.product.salePct, 20); CHECK(std::fabs(page.product.now - 7.99) < 1e-6); CHECK(!page.product.claimable());
  EQ(dateText("2026-10-28T20:11:00.000Z"), "28 Oct 2026"); EQ(dateText("soon"), "");
  auto join = parseJoin(R"({"address":"10.0.0.5","port":7777})");
  CHECK(join.ok); EQ(join.port, 7777); 
  CHECK(!parseJoin(R"({"address":"","port":7777})").ok); CHECK(!parseJoin(R"({"address":"h","port":70000})").ok);
  auto acc = parseAccepted(R"({"ok":true,"code":"ABC123","game":{"slug":"x","name":"X"},"launchUrl":null})");
  CHECK(acc.ok && acc.code == "ABC123" && acc.slug == "x" && acc.launchUrl.empty());

  // Whatever a proxy, an old Hub or a captive portal sends back must not throw.
  for (const char* bad : {"", "null", "[]", "{}", "42", "<html>", "[null,1,\"x\",{}]", R"({"game":[],"entries":{},"servers":[1],"products":[{"slug":5}],"release":7,"releases":"x"})",
                          R"({"game":{"slug":null,"achievements":[1],"minutesPlayed":"many"}})"}) {
    parseGame(bad); parseScores(bad); parseReleases(bad); parseNotes(bad); parseServers(bad); parseJoin(bad);
    parseInvites(bad); parseAccepted(bad); parseRequests(bad); parseProducts(bad, ""); parseProduct(bad, ""); Api::parseLibrary(bad);
    ++checks;
  }
  auto lib = Api::parseLibrary(fixture("lib.json"));
  CHECK(lib.size() >= 2); EQ(lib[0].slug, "signal-decay"); 
}

static void credentials() {
  Credentials c{"acc", "ref", 1234567890};
  Credentials d = Credentials::parse(c.serialize());
  EQ(d.access, "acc"); EQ(d.refresh, "ref"); EQ(d.expiresAt, int64_t{1234567890});
  EQ(Credentials::parse("legacytoken").access, "legacytoken");
  CHECK(Credentials::parse("").empty());
}

static void prefsRoundTrip() {
  Prefs p;
  p.uiVolume = 35; p.clock24 = false; p.idleMinutes = 0; p.setPinned("a", true); p.setPinned("b", true); p.setPinned("a", true);
  Prefs q = Prefs::parse(p.serialize());
  EQ(q.uiVolume, 35); CHECK(!q.clock24); EQ(q.idleMinutes, 0); EQ(q.pinned.size(), 2); CHECK(q.isPinned("a"));
  q.setPinned("a", false); CHECK(!q.isPinned("a") && q.isPinned("b"));
  Prefs bad = Prefs::parse(R"({"uiVolume":9000,"clock24":"yes","pinned":[1,null,"ok"],"idleMinutes":-4})");
  CHECK(bad.uiVolume >= 0 && bad.uiVolume <= 100); CHECK(bad.clock24); EQ(bad.pinned.size(), 1); CHECK(bad.idleMinutes >= 0);
  EQ(Prefs::parse("rubbish").uiVolume, 60);
  EQ(Prefs::parse(R"({"fullscreen":false})").fullscreen, false);  // the only key older versions wrote
}

static void hashing() {
  EQ(Sha256::hex(Sha256::of("abc")), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  EQ(Sha256::hex(Sha256::of("")), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  Sha256 h;
  const std::string million(1000, 'a');
  for (int i = 0; i < 1000; ++i) h.update(million.data(), million.size());
  EQ(Sha256::hex(h.finish()), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

static void qr() {
  QrCode q = encodeQr("https://zonto.example/device?code=ABCD-EFGH");
  CHECK(q.size >= 21 && (q.size - 17) % 4 == 0);
  EQ(q.modules.size(), static_cast<size_t>(q.size) * q.size);
  for (int i = 0; i < 7; ++i) CHECK(q.dark(i, 0) && q.dark(0, i) && q.dark(q.size - 1 - i, 0) && q.dark(0, q.size - 1 - i));  // finders
  EQ(encodeQr(std::string(4000, 'x')).size, 0);
}

static void sounds() {
  for (int i = 0; i < Sfx::kCount; ++i) {
    auto w = Sfx::render(static_cast<Sfx::Id>(i));
    CHECK(w.size() > 200 && w.size() < Sfx::kRate * 2u);
    float peak = 0;
    for (float v : w) peak = std::max(peak, std::isfinite(v) ? std::fabs(v) : 99.f);
    CHECK(peak > 0.02f && peak <= 1.f);
    CHECK(std::fabs(w.front()) < 0.05f && std::fabs(w.back()) < 0.05f);  // no click at either end
  }
}

// ---- archives ------------------------------------------------------------------------
struct Item { std::string path, data, link; bool hard = false; };
static void makeTar(const fs::path& out, const std::vector<Item>& items) {
  archive* a = archive_write_new();
  archive_write_add_filter_gzip(a);
  archive_write_set_format_pax_restricted(a);
  archive_write_open_filename(a, out.string().c_str());
  for (auto& i : items) {
    archive_entry* e = archive_entry_new();
    archive_entry_set_pathname(e, i.path.c_str());
    archive_entry_set_perm(e, 0755);
    if (!i.link.empty() && i.hard) { archive_entry_set_filetype(e, AE_IFREG); archive_entry_set_hardlink(e, i.link.c_str()); }
    else if (!i.link.empty()) { archive_entry_set_filetype(e, AE_IFLNK); archive_entry_set_symlink(e, i.link.c_str()); }
    else { archive_entry_set_filetype(e, AE_IFREG); archive_entry_set_size(e, static_cast<int64_t>(i.data.size())); }
    archive_write_header(a, e);
    if (i.link.empty()) archive_write_data(a, i.data.data(), i.data.size());
    archive_entry_free(e);
  }
  archive_write_close(a);
  archive_write_free(a);
}

static void archives(const fs::path& tmp) {
  auto tryOne = [&](const std::string& name, const std::vector<Item>& items) {
    const fs::path t = tmp / (name + ".tar.gz"), d = tmp / name / "game";
    fs::create_directories(d);
    makeTar(t, items);
    return std::make_pair(extractArchive(t, d, [](uint64_t) {}, nullptr), d);
  };
  auto [good, dir] = tryOne("good", {{"bin/run.sh", "#!/bin/sh\n", ""}, {"data/a.txt", "hello", ""}, {"data/b.txt", "", "a.txt"}});
  CHECK(good.ok); EQ(slurp(dir / "data/a.txt"), "hello"); EQ(slurp(dir / "data/b.txt"), "hello");
#ifndef _WIN32
  CHECK((fs::status(dir / "bin/run.sh").permissions() & fs::perms::owner_exec) != fs::perms::none);
#endif
  // Nothing may be written outside the game's folder, whatever the result says.
  const fs::path secret = tmp / "secret.txt";
  std::ofstream(secret) << "untouched";
  tryOne("dotdot", {{"../../pwned.txt", "x", ""}});
  tryOne("nested", {{"a/../../../pwned.txt", "x", ""}});
  tryOne("absolute", {{(tmp / "pwned.txt").string(), "x", ""}});
  tryOne("symlink", {{"out", "", "../.."}, {"out/pwned.txt", "x", ""}});
  tryOne("abslink", {{"out", "", tmp.string()}, {"out/pwned.txt", "x", ""}});
  tryOne("hardlink", {{"s", "", secret.string(), true}, {"s", "overwritten", ""}});
  CHECK(!fs::exists(tmp / "pwned.txt"));
  EQ(slurp(secret), "untouched");
  std::ofstream(tmp / "junk.zip") << "this is not an archive";
  CHECK(!extractArchive(tmp / "junk.zip", tmp / "good", [](uint64_t) {}, nullptr).ok);
}

// ---- system back ends ---------------------------------------------------------------------
static void systemTools(const fs::path& tmp) {
  auto t = splitTerse("a\\:b:c\\\\d::");
  EQ(t.size(), 4); EQ(t[0], "a:b"); EQ(t[1], "c\\d"); EQ(t[2], "");
  int v = 0; bool m = false;
  CHECK(parseWpctlVolume("Volume: 0.45 [MUTED]\n", v, m)); EQ(v, 45); CHECK(m);
  CHECK(parseWpctlVolume("Volume: 1.00\n", v, m)); EQ(v, 100); CHECK(!m);
  CHECK(!parseWpctlVolume("Could not connect to PipeWire", v, m));
  auto sinks = parseWpctlSinks(fixture("wpctl-status.txt"));
  EQ(sinks.size(), 2);
  if (sinks.size() == 2) { EQ(sinks[0].id, 50); CHECK(sinks[0].active && !sinks[1].active); EQ(sinks[1].name, "USB Headset Analog Stereo"); }

#ifndef _WIN32
  const fs::path log = tmp / "calls.log";
  setenv("PATH", (std::string(VOS_TEST_DIR) + "/fake-bin:" + std::getenv("PATH")).c_str(), 1);
  setenv("FAKE_LOG", log.string().c_str(), 1);
  setenv("VOS_NETCTL", "system", 1);
  auto called = [&](const std::string& s) { return slurp(log).find(s) != std::string::npos; };
  auto net = createNetCtl(false);
  NetStatus st = net->status();
  CHECK(st.supported && st.wifiPresent && st.wifiEnabled && !st.wiredConnected); EQ(st.ssid, "Lava: Lounge");
  EQ(st.wifiIp, "192.168.1.42"); EQ(st.knownWifi, 1);
  auto nets = net->wifiList(false);
  EQ(nets.size(), 3);  // duplicates merged, hidden ones dropped
  CHECK(!nets.empty() && nets[0].ssid == "Lava: Lounge");
  CHECK(net->wifiConnect("Neighbour", "hunter22", false).ok); CHECK(called("hunter22"));
  CHECK(!net->wifiConnect("Neighbour", "wrong-password", false).ok);
  net->wifiConnect("$(touch " + (tmp / "injected").string() + ")", "x; y `z`", false);
  CHECK(!fs::exists(tmp / "injected"));
  CHECK(net->btStatus().powered);
  auto bt = net->btDevices();
  bool pad = false;
  for (auto& d : bt) pad = pad || (d.name == "Xbox Wireless Controller" && d.connected && d.battery == 70);
  CHECK(pad);
  CHECK(!net->btRemove("--help").ok);
  CHECK(net->btPair("11:22:33:44:55:66").ok); CHECK(called("bluetoothctl connect 11:22:33:44:55:66"));
  // Paired without a key being kept: undone and reported, not shown as working.
  CHECK(!net->btPair("22:22:22:22:22:22").ok); CHECK(called("bluetoothctl remove 22:22:22:22:22:22"));
  CHECK(!net->btConnect("22:22:22:22:22:22").ok); CHECK(!called("bluetoothctl connect 22:22:22:22:22:22"));
  auto sys = createSysCtl(false);
  AudioState a = sys->audio();
  CHECK(a.supported && a.muted); EQ(a.volume, 45); EQ(a.sinks.size(), 2);
  CHECK(sys->setVolume(70).ok); CHECK(called("wpctl set-volume @DEFAULT_AUDIO_SINK@ 70%"));
  sys->setVolume(500); CHECK(!called("500%"));
  CHECK(!sys->setSink(999).ok);
  EQ(sys->timezone(), "Europe/London"); EQ(sys->timezones().size(), 3);
  CHECK(sys->setTimezone("Europe/Paris").ok); CHECK(called("set-timezone Europe/Paris"));
#endif
}

// ---- installable apps -------------------------------------------------------------------------
static void installableApps(const fs::path& tmp) {
  using namespace packages;
  CHECK(compareVersions("1.10.0", "1.9.9") > 0); CHECK(compareVersions("1.8", "1.8.0") == 0); CHECK(compareVersions("1.8.0", "1.8.1") < 0);
  CHECK(compareVersions("latest", "0.0.1") < 0);
  EQ(newestTag({"latest", "1.9.0", "1.10.1", "1.10", "2.0.0-rc1", "sha-abc"}), "1.10.1"); EQ(newestTag({"latest"}), "");
  EQ(sha256Digest("sha256:" + std::string(64, 'a')), std::string(64, 'a')); EQ(sha256Digest("sha256:abc"), ""); EQ(sha256Digest("md5:" + std::string(64, 'a')), "");

  const std::string rel = fixture("github-release.json");
  auto r = parseGithubRelease(rel, "chiaki-ng.AppImage_arm64");
  CHECK(r.ok); EQ(r.value.info.version, "1.10.1"); EQ(r.value.info.sizeBytes, 157522440); EQ(r.value.info.sha256.substr(0, 8), "e5d50f61");
  CHECK(r.value.url.rfind("https://github.com/", 0) == 0);
  CHECK(!parseGithubRelease(rel, "chiaki-ng.AppImage").ok);  // whole name only
  CHECK(!parseGithubRelease("<html>", "x").ok); CHECK(!parseGithubRelease("[]", "x").ok); CHECK(!parseGithubRelease("{\"tag_name\":7}", "x").ok);
  CHECK(!parseGithubRelease(R"({"tag_name":"v1","assets":[{"name":"x","size":5,"browser_download_url":"https://e/x"}]})", "x").ok);  // no checksum

  EQ(layerForStep(fixture("image-config.json"), "COPY /app/dist-web"), 9);
  EQ(layerForStep("{}", "COPY"), -1); EQ(layerForStep("nonsense", "COPY"), -1);

  const std::string ini = "[General]\nrender_backend=x\n\n[settings]\nfoo=1\nrender_backend=vulkan\n\n[registered_hosts]\n1\\name=a=b\nsize=2\n";
  EQ(iniGet(ini, "settings", "render_backend"), "vulkan"); EQ(iniGet(ini, "registered_hosts", "size"), "2"); EQ(iniGet(ini, "nope", "size"), "");
  const std::string set = iniSet(ini, "settings", "render_backend", "opengl");
  EQ(iniGet(set, "settings", "render_backend"), "opengl"); EQ(iniGet(set, "General", "render_backend"), "x"); EQ(iniGet(set, "registered_hosts", "1\\name"), "a=b");
  EQ(iniSet(set, "settings", "render_backend", "vulkan"), ini);
  CHECK(iniHas(iniSet("", "settings", "a", "b"), "settings", "a")); CHECK(!iniHas(ini, "settings", "size"));

  const fs::path root = tmp / "site";
  fs::create_directories(root / "assets"); fs::create_directories(tmp / "site-private");
  for (auto& f : {root / "index.html", root / "assets" / "a b.js", tmp / "secret.txt", tmp / "site-private" / "x"}) std::ofstream(f) << "<head></head>";
  auto ok = [&](const char* t) { return !WebHost::resolve(root, t).empty(); };
  CHECK(ok("/")); CHECK(ok("/index.html?x=1")); CHECK(ok("/assets/a%20b.js"));
  for (const char* bad : {"/../secret.txt", "/%2e%2e/secret.txt", "/assets/../../secret.txt", "/..%2fsecret.txt", "/../site-private/x", "//etc/passwd", "/%00", "/%zz", "/%2", "..", "/assets/..%5c..%5csecret.txt"})
    if (ok(bad)) { ++failures; std::printf("FAIL %s escapes the app's folder\n", bad); }
#ifndef _WIN32
  std::error_code ec;
  fs::create_symlink(tmp / "secret.txt", root / "link.txt", ec);
  CHECK(!ok("/link.txt"));
  const CmdResult c = runCmd({"cat"}, 5, "it's \"$HOME\" & caf\u00e9");  // typed text goes in untouched
  EQ(c.code, 0); CHECK(c.out.find("it's \"$HOME\" & caf\u00e9") != std::string::npos);
  EQ(runCmd({"true"}, 5, std::string(300000, 'x')).code, 0);  // nobody reads it: no crash, no hang
#endif
  const std::string page = WebHost::withBridge("<html><head><title>x</title></head><body></body></html>");
  CHECK(page.find("/__volcano/bridge.js") != std::string::npos); CHECK(page.find("bridge.js") > page.find("<body>") && page.find("bridge.js") < page.find("</body>"));
  CHECK(WebHost::withBridge("<p>no head").find("bridge.js") != std::string::npos);
  EQ(std::string(WebHost::contentType("a/b.js")), "text/javascript; charset=utf-8");
}

static void webApps() {
  using namespace web;
  using nlohmann::json;
  const json p = json::parse(preferences("", "https://arcade.genkithings.com"));
  const json& ex = p["profile"]["content_settings"]["exceptions"];
  CHECK(ex["media_stream_camera"].size() == 1 && ex["media_stream_mic"].size() == 1);
  CHECK(ex["media_stream_camera"].begin().key().rfind("https://arcade.genkithings.com:443", 0) == 0);
  // Nothing of the browser's own is lost, a broken file is replaced, and no site gets the camera unless it is asked for.
  const json kept = json::parse(preferences(R"({"a":{"b":1},"profile":{"name":"x"}})", ""));
  CHECK(kept["a"]["b"] == 1 && kept["profile"]["name"] == "x");
  CHECK(preferences("", "").find("media_stream") == std::string::npos); CHECK(preferences("", "").find("zoom") == std::string::npos);
  CHECK(std::abs(json::parse(preferences("", "", 1.2))["partition"]["default_zoom_level"]["x"].get<double>() - 1) < 1e-9);
  CHECK(json::parse(preferences("{broken", "")).is_object()); CHECK(json::parse(preferences("[1]", "")).is_object());

  EQ(serverOrigin("HTTP://192.168.1.20:8080/login"), "http://192.168.1.20:8080"); EQ(serverOrigin(" romm.local "), "romm.local");
  EQ(serverOrigin("https://games.example.com/?a=b"), "https://games.example.com");
  for (const char* bad : {"", "   ", "http://", "two words", "http://a b", "javascript:alert(1)", "file:///etc/passwd", "http://x\"y"}) EQ(serverOrigin(bad), "");
  EQ(rommVersion(R"({"SYSTEM":{"VERSION":"5.5.2"}})"), "5.5.2"); EQ(rommVersion("<html>"), ""); EQ(rommVersion("[]"), ""); EQ(rommVersion(R"({"SYSTEM":{"VERSION":7}})"), "");
  EQ(rommStart("4.1.0"), "/"); EQ(rommStart("4.2.0"), "/console"); EQ(rommStart("5.4.1"), "/console"); EQ(rommStart("5.5.2"), "/");
  EQ(basicAuth("Aladdin", "open sesame"), "QWxhZGRpbjpvcGVuIHNlc2FtZQ==");
  const json m = json::parse(rommManifest("http://192.168.1.20:8080"));
  CHECK(m["manifest_version"] == 3); EQ(m["content_scripts"][0]["matches"].size(), 1);
  // A name or address can't break out of the script it is put into.
  EQ(m["content_scripts"][0]["matches"][0].get<std::string>(), "http://192.168.1.20:8080/*");
  const std::string js = rommPageScript("http://x", "/", basicAuth("a\"</script>", "b"), {4321, "secret"});
  CHECK(js.find("</script>") == std::string::npos); CHECK(js.find(R"(/^\/(login|)") != std::string::npos);
  CHECK(js.find("http://127.0.0.1:4321/v1/status") != std::string::npos);

  EQ(Pointer::curve(0), 0.f); EQ(Pointer::curve(1), 1.f); CHECK(Pointer::curve(0.5f) > 0 && Pointer::curve(0.5f) < 0.5f); CHECK(Pointer::curve(0.05f) == 0.f);
  Input::PadInfo a, b;
  a.lx = 0.2f; a.buttons = 1; b.lx = -0.9f; b.buttons = 4;
  const Input::PadInfo both = Pointer::merge({a, b});
  EQ(both.lx, -0.9f); EQ(both.buttons, 5u); EQ(Pointer::merge({}).buttons, 0u);

  const std::string sum(64, 'c'), idx = "Package: libwidevinecdm0\nVersion: 1:4.10\nFilename: pool/w_1.deb\nSize: 10\nSHA256: " + std::string(64, 'b') +
      "\n\nPackage: widevine\nVersion: 1:4.11-2\nFilename: pool/w_2.deb\nSize: 20\nSHA256: " + sum + "\n";
  auto r = packages::parsePackageIndex(idx, "widevine", "https://e");
  CHECK(r.ok); EQ(r.value.url, "https://e/pool/w_2.deb"); EQ(r.value.info.sha256, sum); EQ(r.value.info.sizeBytes, 20);
  CHECK(!packages::parsePackageIndex(idx, "wide", "https://e").ok); CHECK(!packages::parsePackageIndex("", "widevine", "https://e").ok);
}

// Which release a console offers, and what the card's start script does with it.
static void systemUpdates(const fs::path& tmp) {
  using U = Updater;
  int level = 0;
  CHECK(U::parseAsset("volcano-os-0.3.0-aarch64-image12.tar.gz", "0.3.0", "aarch64", level)); EQ(level, 12);
  for (const char* bad : {"volcano-os-0.3.0-x86_64-image1.tar.gz", "volcano-os-0.3.1-aarch64-image1.tar.gz", "volcano-os-0.3.0-aarch64-image.tar.gz", "volcano-os-0.3.0-aarch64-image0.tar.gz",
                          "volcano-os-0.3.0-aarch64-image1x.tar.gz", "volcano-os-0.3.0-aarch64-image1.tar.gz.sig", "volcano-os-0.3.0-aarch64-image99999999999.tar.gz", ""})
    if (U::parseAsset(bad, "0.3.0", "aarch64", level)) { ++failures; std::printf("FAIL took %s for an update\n", bad); }
  auto rel = [](const std::string& v, int image, const std::string& more = "", const std::string& sum = std::string(64, 'a')) {
    return R"({"tag_name":"v)" + v + R"(","body":"Notes",)" + more + R"("assets":[{"name":"card.img.xz","size":9},{"name":"volcano-os-)" + v + "-aarch64-image" + std::to_string(image) +
           R"(.tar.gz","size":5,"digest":"sha256:)" + sum + R"(","browser_download_url":"https://e/)" + v + R"("}]})";
  };
  auto pick = [&](const std::string& list, int lvl = 1, const std::set<std::string>& failed = {}) { return U::choose("[" + list + "]", "0.2.0", lvl, "aarch64", failed); };
  U::Choice c = pick(rel("0.3.0", 1) + "," + rel("0.10.0", 1) + "," + rel("0.9.0", 1));
  EQ(c.available.version, "0.10.0"); EQ(c.available.url, "https://e/0.10.0"); EQ(c.available.size, 5); CHECK(!c.needsImage);
  CHECK(!pick(rel("0.2.0", 1)).available); CHECK(!pick(rel("0.1.9", 1)).available);  // never the same or older
  c = pick(rel("0.4.0", 2) + "," + rel("0.3.0", 1)); EQ(c.available.version, "0.3.0"); EQ(c.needsImage.version, "0.4.0");
  c = pick(rel("0.4.0", 2)); CHECK(!c.available); EQ(c.needsImage.version, "0.4.0"); EQ(pick(rel("0.4.0", 2), 2).available.version, "0.4.0");
  CHECK(!pick(rel("0.4.0", 1) + "," + rel("0.3.0", 2)).needsImage);  // the newer one doesn't need flashing
  EQ(pick(rel("0.4.0", 1) + "," + rel("0.3.0", 1), 1, {"0.4.0"}).available.version, "0.3.0");
  CHECK(!pick(rel("0.3.0", 1, R"("draft":true,)")).available); CHECK(!pick(rel("0.3.0", 1, R"("prerelease":true,)")).available);
  CHECK(!pick(rel("0.3.0", 1, "", "abc")).available); CHECK(!pick(rel("0.3.0-rc1", 1)).available); CHECK(!pick(rel("../../x", 1)).available);
  for (const char* junk : {"", "{}", "<html>", "[7,null,{}]", R"([{"tag_name":7,"assets":{}}])"}) CHECK(!U::choose(junk, "0.2.0", 1, "aarch64", {}).available);

#ifndef _WIN32
  const fs::path card = tmp / "card", data = tmp / "sysdata", sys = data / "system";
  auto put = [](const fs::path& p, const std::string& s, bool exe = false) {
    fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << s;
    if (exe) fs::permissions(p, fs::perms::owner_all);
  };
  auto version = [&](const fs::path& root, const std::string& v) {
    put(root / "VERSION", v + "\n"); put(root / "bin/ZontoVolcano", "#!/bin/sh\n", true); put(root / "libexec/session", "#!/bin/sh\necho \"ran $VOS_ROOT\"\n", true);
  };
  auto start = [&] {
    const CmdResult r = runCmd({"env", "VOLCANO_BUILTIN=" + card.string(), "VOS_DATA_DIR=" + data.string(), (fs::path(VOS_TEST_DIR) / "../image/stage-volcano/01-volcano/files/volcano-session").string()}, 10);
    const size_t at = r.out.find("ran ");
    return at == std::string::npos ? "nothing: " + r.out : fs::path(trim(r.out.substr(at + 4))).filename().string();
  };
  auto is = [&](const char* f) { return trim(slurp(sys / f)); };
  version(card, "0.2.0");
  EQ(start(), "card");  // no updates yet
  version(sys / "0.3.0", "0.3.0"); put(sys / "current", "0.3.0\n");
  EQ(start(), "0.3.0"); EQ(is("attempts"), "1");
  fs::remove(sys / "attempts"); put(sys / "good", "0.3.0\n");  // what markHealthy does
  version(sys / "0.4.0", "0.4.0"); put(sys / "current", "0.4.0\n");
  EQ(start(), "0.4.0"); EQ(start(), "0.4.0"); EQ(start(), "0.4.0");
  EQ(start(), "0.3.0"); EQ(is("failed"), "0.4.0"); EQ(is("current"), "0.3.0");  // three tries, then the last good one
  for (int i = 0; i < 7; ++i) EQ(start(), "0.3.0");  // that one is trusted for longer
  EQ(start(), "card"); CHECK(!fs::exists(sys / "current")); EQ(is("failed"), "0.4.0");
  put(sys / "current", "0.3.0\n"); fs::remove(sys / "0.3.0/bin/ZontoVolcano"); EQ(start(), "card");  // half gone
  put(sys / "current", "../../etc\n"); EQ(start(), "card"); put(sys / "current", ""); EQ(start(), "card");
  version(sys / "0.3.0", "0.3.0"); put(sys / "current", "0.3.0\n"); version(card, "0.10.0"); EQ(start(), "card");  // a newer card wins
#endif
}

static void phonePage() {
  PhonePage pp;
  std::string err;
  std::vector<std::string> got;  // written before the reply is sent, read after it arrives
  const std::string url = pp.start("<p>form</p>", [&](const std::string& b) { got.push_back(b); }, err, 1500);
  if (url.empty()) { CHECK(!err.empty()); return; }  // no home network on this machine
  auto ask = [](const std::string& method, const std::string& u, const std::string& body = {}) {
    HttpRequest r;
    r.method = method; r.url = u; r.body = body; r.timeoutSec = 3;
    return httpRequest(r);
  };
  const std::string base = url.substr(0, url.find("/?t=")), t = url.substr(url.find("?t="));
  EQ(ask("GET", url).body, "<p>form</p>");
  for (const std::string& bad : {base + "/", base + "/?t=", url + "x", base + "/index.html" + t, base + "/__volcano/events" + t}) EQ(ask("GET", bad).status, 403);
  EQ(ask("POST", base + "/save?t=nope", "x").status, 403); CHECK(got.empty());
  CHECK(ask("POST", base + "/save" + t, std::string(70000, 'x')).status != 200); CHECK(got.empty());  // refused before it is all read
  EQ(ask("POST", base + "/save" + t, "sealed").status, 200);
  EQ(got.size(), size_t{1}); EQ(got.at(0), "sealed");
  const std::string next = pp.start("two", [](const std::string&) {}, err, 1500);  // a new code ends the old one
  EQ(ask("GET", url).status == 200, false); EQ(ask("GET", next).body, "two");
  std::this_thread::sleep_for(std::chrono::milliseconds(1800));
  EQ(ask("GET", next).status, 0);  // out of time by itself
  pp.stop(); pp.stop();

  // Codes replaced and closed while phones are saving: whatever was answered "ok" was handed over, and nothing hangs.
  std::atomic<int> saved{0}, ok{0};
  std::atomic<bool> over{false};
  std::mutex m;
  std::string now;
  std::vector<std::thread> phones;
  for (int i = 0; i < 3; ++i)
    phones.emplace_back([&] {
      while (!over) {
        std::string u;
        { std::lock_guard<std::mutex> l(m); u = now; }
        if (u.empty()) continue;
        if (ask("POST", u.substr(0, u.find("/?t=")) + "/save" + u.substr(u.find("?t=")), "sealed").status == 200) ++ok;
      }
    });
  for (int i = 0; i < 12; ++i) {
    const std::string u = pp.start("p", [&](const std::string&) { ++saved; }, err, 5000);
    { std::lock_guard<std::mutex> l(m); now = u; }
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    if (i % 3 == 2) pp.stop();
  }
  over = true;
  for (auto& t2 : phones) t2.join();
  pp.stop();
  CHECK(ok > 0); CHECK(saved >= ok);
}

static void homeChord() {
  using B = HomeChord::Button;
  using R = HomeChord::Result;
  const double hold = HomeChord::kHold;
  auto is = [](R a, R b) { return a == b; };
  {  // held: fires once, and neither release counts as a press
    HomeChord c;
    CHECK(is(c.button(1, B::Start, true, 10), R::None)); CHECK(!c.poll(20));
    CHECK(is(c.button(1, B::Select, true, 20), R::None));
    CHECK(!c.poll(20 + hold - 0.01)); CHECK(c.poll(20 + hold)); CHECK(!c.poll(25));
    CHECK(is(c.button(1, B::Start, false, 26), R::None)); CHECK(is(c.button(1, B::Select, false, 26), R::None));
    c.button(1, B::Start, true, 30); c.button(1, B::Select, true, 30); CHECK(c.poll(31));  // and again
  }
  {  // taps
    HomeChord c;
    c.button(1, B::Start, true, 1); CHECK(is(c.button(1, B::Start, false, 9), R::StartTap));
    c.button(1, B::Select, true, 10); CHECK(is(c.button(1, B::Select, false, 10.1), R::SelectTap));
    c.button(1, B::Start, true, 11); c.button(1, B::Select, true, 11);  // too short for the menu, and not a tap of either
    CHECK(is(c.button(1, B::Start, false, 11.2), R::None)); CHECK(is(c.button(1, B::Select, false, 11.3), R::None)); CHECK(!c.poll(15));
  }
  {  // nobody looked until it was all over
    HomeChord c;
    c.button(1, B::Start, true, 1); c.button(1, B::Select, true, 1.05);
    CHECK(is(c.button(1, B::Select, false, 1.06 + hold), R::Home)); CHECK(is(c.button(1, B::Start, false, 1.8), R::None)); CHECK(!c.poll(3));
  }
  {  // the same pad seen as two devices opens the menu once, not open and shut
    HomeChord c;
    for (int p : {1, 2}) { c.button(p, B::Start, true, 1); c.button(p, B::Select, true, 1); }
    CHECK(c.poll(1 + hold)); CHECK(!c.poll(1 + hold + 0.5));
    for (int p : {1, 2}) { CHECK(is(c.button(p, B::Start, false, 3), R::None)); CHECK(is(c.button(p, B::Select, false, 3), R::None)); }
  }
  {  // two players with a finger on one button each, and a pad pulled out mid-hold
    HomeChord c;
    c.button(1, B::Start, true, 1); c.button(2, B::Select, true, 1); CHECK(!c.poll(5));
    c.button(1, B::Select, true, 6); c.forget(1); CHECK(!c.poll(9));
  }
}

static void leavingGames() {
  CHECK(GameBridge::isExit("{\"kind\":\"exit\"}"));
  for (const char* no : {"", "exit", "{}", "{\"kind\":5}", "{\"kind\":\"toast\",\"title\":\"exit\"}", "[\"exit\"]"}) CHECK(!GameBridge::isExit(no));
  GameEvent ev; CHECK(!GameBridge::parse("{\"kind\":\"exit\",\"title\":\"x\"}", ev));  // a native game's toast channel can't do it

  // flatpak run: bwrap > bwrap > browser > its helpers. And the player's own browser beside it.
  const std::string dir = "--user-data-dir=/d/web";
  const std::vector<ProcInfo> ps = {
      {1, 0, {"init"}}, {50, 1, {"volcano"}}, {100, 50, {"bwrap", "--args", "3", "--", "chrome", dir}}, {101, 100, {"/usr/bin/bwrap", dir}},
      {102, 101, {"/app/chrome", "--app=x", dir}}, {103, 102, {"/app/chrome", "--type=zygote", dir}}, {104, 103, {"/app/chrome", "--type=renderer", dir}},
      {200, 1, {"/app/chrome"}}, {201, 1, {"/app/chrome", dir}}, {105, 102, {}}};
  EQ(descendants(ps, 100).size(), size_t{5}); EQ(descendants(ps, 104).size(), size_t{0});
  const std::vector<int> b = browserProcesses(ps, 100, "/d/web");
  EQ(b.size(), size_t{1}); EQ(b.at(0), 102);
  EQ(browserProcesses(ps, 201, "/d/web").at(0), 201);  // no wrapper: the one we started
  CHECK(browserProcesses(ps, 100, "/d/we").empty());
  const std::vector<ProcInfo> wrapped = {{2, 1, {"bwrap", dir}}, {3, 2, {"bwrap", dir}}, {4, 3, {"/app/bin/some-launcher", dir}}, {5, 4, {"/app/chrome", dir}}, {6, 5, {"/app/chrome", "--type=gpu", dir}}};
  EQ(browserProcesses(wrapped, 2, "/d/web").size(), size_t{1}); EQ(browserProcesses(wrapped, 2, "/d/web").at(0), 5);
  const std::vector<ProcInfo> title = {{7, 6, {"/usr/lib/chromium/chromium --kiosk --app=x " + dir + " --lang=en"}}, {8, 7, {"/usr/lib/chromium/chromium --type=gpu " + dir}}, {6, 5, {"bwrap"}}};
  EQ(browserProcesses(title, 6, "/d/web").size(), size_t{1}); EQ(browserProcesses(title, 6, "/d/web").at(0), 7);  // rewritten as one string

  CHECK(handedOver("x\nOpening in existing browser session.\n")); CHECK(!handedOver("[1:1] ERROR: bus\n"));
  for (bool l : {true, false}) CHECK(blinkSettings(l).find("allowScriptsToCloseWindows=true") != std::string::npos);
  CHECK(blinkSettings(true).find(' ') == std::string::npos);  // one switch: a second would replace the first
#ifdef __linux__
  std::string err;
  GameProcess p;
  CHECK(p.spawnArgv("/bin/sh", "/tmp", {"-c", "sleep 61; true"}, fs::temp_directory_path() / "vos-tree.log", err));
  std::vector<int> below;
  for (int i = 0; i < 100 && below.empty(); ++i) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); below = descendants(processList(), p.pid()); }
  EQ(below.size(), size_t{1});
  p.terminateTree();
  int code = 0;
  bool gone = false;
  for (int i = 0; i < 100 && !gone; ++i) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); gone = p.poll(code); }
  CHECK(gone);
  std::string stat;  // the script's child went too (or is waiting for init to collect it)
  CHECK(below.empty() || !readFile("/proc/" + std::to_string(below[0]) + "/stat", stat) || stat.find(") Z") != std::string::npos);
#endif
}

static void godotLaunch(const fs::path& tmp) {
  const fs::path d = tmp / "godot";
  fs::create_directories(d);
  auto put = [&](const char* n, const std::string& s) { std::ofstream(d / n, std::ios::binary) << s; return d / n; };
  const fs::path embedded = put("a.arm64", "ELF....12345678GDPC"), beside = put("b.arm64", "ELF"), other = put("c", "ELF GDPC no"), empty = put("d", "");
  put("b.pck", "GDPC");
  CHECK(isGodotGame(embedded)); CHECK(isGodotGame(beside)); CHECK(!isGodotGame(other)); CHECK(!isGodotGame(empty));
  CHECK(!isGodotGame(d)); CHECK(!isGodotGame(d / "missing"));
  EQ(withScreenSize(embedded, "--fullscreen", 1920, 1080), "--resolution 1920x1080 --fullscreen");
  EQ(withScreenSize(beside, "--fullscreen -- --x", 3840, 2160), "--resolution 3840x2160 --fullscreen -- --x");
  for (const char* same : {"", "--windowed", "--fullscreen --resolution 800x600", "-- --fullscreen"}) EQ(withScreenSize(embedded, same, 1920, 1080), same);
  EQ(withScreenSize(other, "--fullscreen", 1920, 1080), "--fullscreen"); EQ(withScreenSize(embedded, "--fullscreen", 0, 0), "--fullscreen");
}

static void powerWarning(const fs::path& tmp) {
  const fs::path r = tmp / "pi", dt = r / "proc/device-tree", hw = r / "sys/class/hwmon";
  auto put = [](const fs::path& p, const std::string& s) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << s; };
  CHECK(!readPower(r).pi);  // nothing there at all
  put(dt / "model", std::string("Raspberry Pi 5 Model B Rev 1.2\0", 31));
  PowerState p = readPower(r);
  CHECK(p.pi && !p.low && !p.weakSupply()); EQ(p.supplyMa, 0);  // a Pi 4 has no max_current
  put(dt / "chosen/power/max_current", std::string("\0\0\x05\xdc", 4));
  put(hw / "hwmon0/name", "cpu_thermal\n"); put(hw / "hwmon1/name", "rpi_volt\n"); put(hw / "hwmon1/in0_lcrit_alarm", "0\n");
  p = readPower(r); EQ(p.supplyMa, 1500); CHECK(p.weakSupply() && !p.low);
  put(hw / "hwmon1/in0_lcrit_alarm", "1\n"); CHECK(readPower(r).low);
  put(dt / "chosen/power/max_current", std::string("\0\0\x0b\xb8", 4)); p = readPower(r); EQ(p.supplyMa, 3000); CHECK(!p.weakSupply());
  put(dt / "model", "Some other board"); p = readPower(r); CHECK(!p.pi && !p.low);
  EQ(supplyAdvice("Raspberry Pi 5 Model B Rev 1.2"), "5V 5A (27W)"); EQ(supplyAdvice("Raspberry Pi 500 Rev 1.0"), "5V 5A (27W)"); EQ(supplyAdvice("Raspberry Pi 4 Model B"), "5V 3A (15W)");

  using A = PowerWatch::Alert; using L = PowerWatch::Level;
  const PowerState good{true, false, 5000}, weak{true, false, 1500}, low{true, true, 5000}, lowWeak{true, true, 1500};
  PowerWatch w;
  CHECK(w.update(good, 1) == A::None && w.level(1) == L::Fine);
  CHECK(w.update(low, 2) == A::Dropped && w.level(2) == L::Low);
  CHECK(w.update(low, 3) == A::None); CHECK(w.update(good, 20) == A::None && w.level(20) == L::Weak);
  CHECK(w.update(low, 300) == A::None && w.level(300) == L::Low); CHECK(w.update(low, 603) == A::Dropped);
  CHECK(w.update(good, 1300) == A::None && w.level(1300) == L::Fine);
  PowerWatch v;
  CHECK(v.update(weak, 1) == A::WeakSupply && v.level(1) == L::Weak); CHECK(v.update(weak, 5000) == A::None && v.level(5000) == L::Weak);
  CHECK(v.update(lowWeak, 5001) == A::Dropped);
  PowerWatch u; CHECK(u.update(lowWeak, 1) == A::Dropped); CHECK(u.update(weak, 30) == A::None);
}

static void padAsMouse(const fs::path& tmp) {
  // A second of full stick crosses more than half the screen; a gentle push creeps; a resting stick is still.
  auto travel = [](PadSticks s, double seconds, double dt) {
    PadMouse m;
    PadMouse::Move sum;
    for (double t = 0; t < seconds - 1e-9; t += dt) { const auto d = m.step(s, dt); sum.dx += d.dx; sum.dy += d.dy; sum.wheel += d.wheel; }
    return sum;
  };
  const auto full = travel({1, 0, 0, 0}, 1, 0.008), slow = travel({0.3f, 0, 0, 0}, 1, 0.008), rest = travel({0.1f, -0.1f, 0, 0.1f}, 5, 0.008);
  CHECK(full.dx > 1150 && full.dx <= 1300); EQ(full.dy, 0); EQ(full.wheel, 0);
  CHECK(slow.dx > 20 && slow.dx < 120);
  EQ(rest.dx, 0); EQ(rest.dy, 0); EQ(rest.wheel, 0);
  CHECK(std::abs(travel({1, 0, 0, 0}, 1, 0.03).dx - full.dx) < 40);  // the same at any frame rate
  const auto diag = travel({-0.8f, 0.8f, 0, 0}, 1, 0.008);
  CHECK(diag.dx < 0 && diag.dy > 0 && std::abs(diag.dx + diag.dy) <= 1);
  CHECK(travel({0, 0, 0, 1}, 1, 0.008).wheel < -1000); CHECK(travel({0, 0, 0, -1}, 1, 0.008).wheel > 1000);
  PadMouse hitch; CHECK(hitch.step({1, 0, 0, 0}, 3).dx < 100);  // a stall doesn't throw the pointer across the screen

  const LoginBrowser b = LoginBrowser::parse("4321\n/home/v/login-profile\n");
  EQ(b.pid, 4321); EQ(b.profile.string(), "/home/v/login-profile");
  for (const char* bad : {"", "12", "\n/x", "1\n/x", "-5\n/x", "12\n", "12\nrelative"}) EQ(LoginBrowser::parse(bad).pid, 0);
  LoginBrowser p; p.pid = 99; p.profile = tmp;
  EQ(p.devToolsPort(), 0);
  std::ofstream(tmp / "DevToolsActivePort") << "38211\n/devtools/browser/x\n";
  EQ(p.devToolsPort(), 38211);

  const std::string done = "https://remoteplay.dl.playstation.net/remoteplay/redirect?code=v3.AbC&cid=1";
  EQ(signInResult("[{\"url\":\"chrome://x\"},{\"url\":\"" + done + "\"}]"), done);
  EQ(signInResult("[{\"url\":\"https://ca.account.sony.com/?redirect_uri=https://remoteplay.dl.playstation.net/remoteplay/redirect?code=1\"}]"), "");
  EQ(signInResult("[{\"url\":\"https://remoteplay.dl.playstation.net/remoteplay/redirect?error=denied\"}]"), "");
  for (const char* bad : {"", "{}", "[1]", "[{\"url\":5}]", "not json"}) EQ(signInResult(bad), "");
}

int main() {
  const fs::path tmp = fs::temp_directory_path() / ("vos-tests-" + std::to_string(std::time(nullptr)) + "-" + std::to_string(std::rand()));
  fs::create_directories(tmp);
  hubData(); credentials(); prefsRoundTrip(); hashing(); qr(); sounds(); archives(tmp); installableApps(tmp); webApps(); systemUpdates(tmp); systemTools(tmp); godotLaunch(tmp); powerWarning(tmp); padAsMouse(tmp); phonePage(); homeChord(); leavingGames();
  std::error_code ec;
  fs::remove_all(tmp, ec);
  std::printf("%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
