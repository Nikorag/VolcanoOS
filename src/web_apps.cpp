#include "web_apps.hpp"

#include "api.hpp"
#include "json.hpp"
#include "packages.hpp"
#include "web_util.hpp"
#include "webview.hpp"

namespace vos {

namespace {

constexpr const char* kCdm = "gmp-widevinecdm/latest/libwidevinecdm.so";

// Chrome and Edge come with Widevine. Debian's Chromium can use it but hasn't got it.
bool bringsWidevine(const fs::path& browser) {
#ifdef __linux__
  const std::string b = browser.filename().string();
  return b.rfind("google-chrome", 0) == 0 || b.rfind("microsoft-edge", 0) == 0 || b == "com.google.Chrome" || b == "com.microsoft.Edge";
#else
  return true;
#endif
}

}  // namespace

std::vector<Site> SiteApp::sites() {
  const auto service = [](const char* id, const char* name, const char* blurb, const char* url, Color accent, const char* owner) {
    Site s;
    s.id = id;
    s.name = name;
    s.tagline = "Films and series";
    s.blurb = blurb;
    s.url = url;
    s.accent = accent;
    s.drm = true;
    s.credit = std::string("Opens ") + name + "'s own website. Needs your own subscription. Not affiliated with " + owner + ".";
    return s;
  };
  Site genki;
  genki.id = "genki";
  genki.name = "Genki Arcade";
  genki.tagline = "Another console's picture, through a ShadowCast";
  genki.blurb = "Plug any HDMI console into a Genki ShadowCast, and the ShadowCast into this one, to play it on this screen. The camera and microphone are already allowed.";
  genki.url = "https://arcade.genkithings.com/";
  genki.accent = Color(248, 100, 97);
  genki.capture = true;
  genki.credit = "Opens Genki's own website, arcade.genkithings.com. The picture stays on this console. Not affiliated with Genki.";
  return {genki,
          service("netflix", "Netflix", "Watch Netflix in the browser, with the controller as a mouse.", "https://www.netflix.com/", Color(229, 9, 20), "Netflix"),
          service("prime-video", "Prime Video", "Watch Prime Video in the browser, with the controller as a mouse.", "https://www.primevideo.com/", Color(26, 152, 255), "Amazon"),
          service("disney-plus", "Disney+", "Watch Disney+ in the browser, with the controller as a mouse.", "https://www.disneyplus.com/", Color(40, 120, 220), "Disney")};
}

SiteApp::SiteApp(AppContext& c, Site s) : BrowserApp(c), site_(std::move(s)) {
  pkg_.credit = site_.credit;
  pkg_.source.format = InstallSource::Local;
  if (!site_.drm || bringsWidevine(findBrowser())) return;
  // Widevine is Google's and may not be passed on with Volcano OS, so each console gets it from Raspberry Pi's
  // archive, which is allowed to.
  const auto [platform, arch] = buildTarget();
  if (platform != "linux" || arch != "aarch64") {
    pkg_.unsupported = "Needs Google Chrome on this computer";
    return;
  }
  pkg_.credit += " Widevine is Google's, and is downloaded from Raspberry Pi's package archive.";
  pkg_.approxBytes = 7500512;
  pkg_.versionOf = "Widevine";
  pkg_.source.format = InstallSource::Deb;
  pkg_.source.subdir = "opt/WidevineCdm";
  pkg_.source.unpackedBytes = 20ull << 20;
  pkg_.source.resolve = [] { return packages::piPackage("libwidevinecdm0", kCdm); };
}

AppModule::Info SiteApp::info() const {
  return {site_.id, site_.name, site_.tagline, site_.blurb, "file://" + (assetDir() / "apps" / (site_.id + ".png")).string(), site_.accent};
}

std::string SiteApp::status() const { return site_.capture ? "None needed" : flag("opened") ? "In the app" : ""; }

std::vector<ExternalApp::Step> SiteApp::steps() const {
  const Step quit = {"To quit", "Hold Start and Select for the Volcano OS menu, then choose \"Quit " + site_.name + "\". The menu also turns the controller's mouse off and on."};
  if (site_.capture)
    return {{"Connect the ShadowCast", "HDMI from the other console into the ShadowCast, then the ShadowCast into one of the blue USB ports here."},
            {"Open Genki Arcade and choose Start", "Move the pointer with the left stick and press A to click. The page finds the ShadowCast by itself. Its settings have the picture size and the sound."},
            {"Play", "Use the other console's own controller. The one for this console only moves the pointer. A USB mouse works too."},
            quit};
  return {{"Open " + site_.name + " and sign in", "Move the pointer with the left stick and press A to click. Click a box, then press X for the on-screen keyboard. A USB keyboard or mouse works too."},
          {"Choose something to watch", "The right stick scrolls. While it plays, Y pauses, and left and right on the d-pad skip back and forward."},
          {"About the picture", "Streaming services send web browsers a lower quality than TV boxes, so don't expect 4K."},
          quit};
}

std::vector<ExternalApp::Control> SiteApp::controls() const {
  std::vector<Control> c = {{Action::Up, "Move the pointer", "Left stick"}, {Action::Up, "Scroll", "Right stick"}, {Action::Accept, "Click, hold to drag"}};
  if (site_.capture) {
    c.push_back({Action::Back, "Leave full screen"});
  } else {
    c.push_back({Action::Back, "Back a page"});
    c.push_back({Action::X, "On-screen keyboard"});
    c.push_back({Action::Y, "Play / pause"});
    c.push_back({Action::Left, "Arrow keys", "D-pad"});
  }
  c.push_back({Action::Home, "Volcano OS menu"});
  return c;
}

std::vector<std::vector<std::string>> SiteApp::typeIntoPage() {
#ifdef __linux__
  return {{"wtype", "-M", "ctrl", "-k", "a", "-m", "ctrl", "-d", "12", "-"}};
#else
  return {};
#endif
}

std::vector<std::vector<std::string>> SiteApp::typeSteps() const { return typeIntoPage(); }

void SiteApp::prepareProfile(const fs::path& profile, const std::string& captureOrigin, double zoom) {
  const fs::path file = profile / "Default" / "Preferences";
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  std::string was;
  readFile(file, was);
  if (!writeFileAtomic(file, web::preferences(was, captureOrigin, zoom))) logf("could not write %s", file.string().c_str());
}

bool SiteApp::start(std::string& err) {
  AppLaunch l;
  if (!prepare(site_.url, l, err)) return false;
  const fs::path p = profile(l.exe);
  prepareProfile(p, site_.capture ? site_.url.substr(0, site_.url.find('/', 8)) : "", site_.drm ? 1.25 : 1);  // films and series: laid out for a desk, not a sofa
  std::error_code ec;
  if (site_.drm && fs::exists(dir() / kCdm, ec)) {  // how Chromium's own updater says where it put Widevine
    fs::create_directories(p / "WidevineCdm", ec);
    writeFileAtomic(p / "WidevineCdm" / "latest-component-updated-widevine-cdm", nlohmann::json{{"Path", dir().string()}}.dump());
  }
  return c_.launch(l);
}

}  // namespace vos
