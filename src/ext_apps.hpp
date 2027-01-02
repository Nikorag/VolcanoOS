// Apps made by other projects that the player can install: chiaki-ng (PlayStation Remote Play) and Orbit
// (live TV and media servers) here, websites in web_apps.hpp. Volcano OS ships none of them. Each has a guide
// page, shown the first time and from the app's menu; after that, opening the app goes straight into it.
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "apps.hpp"
#include "webhost.hpp"

namespace vos {

class ExternalApp : public AppModule {
 public:
  explicit ExternalApp(AppContext& c) : AppModule(c) {}
  void open() override;
  void openGuide() override;
  bool handle(Action a) override;
  void draw(double now, float dt, PadStyle style) override;
  void tick(double now) override;
  void sessionEnded(int exitCode) override;
  void demoScreen(const std::string& variant) override;
  const Package* package() const override { return &pkg_; }

 protected:
  struct Step {
    std::string title, text;
  };
  struct Button {
    std::string label;
    std::function<void()> act;
  };
  virtual std::vector<Step> steps() const = 0;
  struct Control {
    Action button;
    std::string does;
    std::string name = {};  // a stick or the d-pad, which have no Action: this, instead of the button
  };
  virtual std::vector<Control> controls() const = 0;
  virtual std::vector<Button> extras() { return {}; }
  virtual bool start(std::string& err) = 0;  // run it; an empty err on failure = already reported
  virtual void ended() {}
  // It stopped by itself within seconds of starting: what to try, and whether to start again now.
  virtual bool recover(int exitCode, std::string& say) { return false; }

  void run();
  fs::path dir() const { return c_.installDir("app:" + info().id); }
  fs::path data() const { return dataDir() / "app-data" / info().id; }  // survives an update or reinstall
  bool flag(const char* name) const;
  void setFlag(const char* name, bool on);

  Package pkg_;

 private:
  bool guide_ = false;
  int sel_ = 0;
  std::string problem_;
  double startedAt_ = 0, retryAt_ = 0;
};

// One that runs in the Chromium browser, in a window without an address bar and with a profile of its own.
class BrowserApp : public ExternalApp {
 public:
  using ExternalApp::ExternalApp;
  void forget() override;

 protected:
  // Fills in everything to open `url`. False if there is no browser here (err says so).
  bool prepare(const std::string& url, AppLaunch& l, std::string& err);
  bool recover(int exitCode, std::string& say) override;
  fs::path profile(const fs::path& browser) const;

 private:
  bool noGpu_ = false, kiosk_ = true;
};

class ChiakiApp : public ExternalApp {
 public:
  explicit ChiakiApp(AppContext& c);
  Info info() const override;
  std::string status() const override;
  bool ownsGuideButton() const override { return true; }  // it's the PlayStation button
  bool signsInWithBrowser() const override { return true; }
  std::vector<std::vector<std::string>> typeSteps() const override;

 protected:
  std::vector<Step> steps() const override;
  std::vector<Control> controls() const override;
  std::vector<Button> extras() override;
  bool start(std::string& err) override;
  bool recover(int exitCode, std::string& say) override;

 private:
  fs::path conf() const { return data() / "config" / "Chiaki" / "Chiaki.conf"; }
  bool opengl() const;
  void setOpengl(bool on);
};

class OrbitApp : public BrowserApp {
 public:
  explicit OrbitApp(AppContext& c);
  Info info() const override;
  std::string status() const override;
  bool sessionAction(Action a) override;

 protected:
  std::vector<Step> steps() const override;
  std::vector<Control> controls() const override;
  bool start(std::string& err) override;
  void ended() override;

 private:
  WebHost host_;
};

}  // namespace vos
