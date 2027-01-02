// RomM: the player's own game collection, from a RomM server at home, played in the browser. This adds what the
// website can't do for itself on a console: asking for the server's address and account with a controller, and
// signing in with them each time.
#pragma once

#include <string>
#include <vector>

#include "bridge.hpp"
#include "web_apps.hpp"

namespace vos {

class RommApp : public BrowserApp {
 public:
  explicit RommApp(AppContext& c);
  Info info() const override;
  std::string status() const override;
  void open() override;
  void openGuide() override;
  bool handle(Action a) override;
  void draw(double now, float dt, PadStyle style) override;
  void demoScreen(const std::string& variant) override;
  // RomM reads the controller itself. Its sign-in page wants a mouse and a keyboard, so the controller is those while
  // that page is up (see page()). The menu has the mouse for games that want one.
  PointerUse pointer() const override { return PointerUse::Offered; }
  std::vector<std::vector<std::string>> typeSteps() const override { return SiteApp::typeIntoPage(); }

 protected:
  std::vector<Step> steps() const override;
  std::vector<Control> controls() const override;
  std::vector<Button> extras() override;
  bool start(std::string& err) override;
  void ended() override;

 private:
  struct Server {
    std::string origin, version, user, password;
  };
  struct Reply {
    Server server;
    std::string error;  // for the player; empty = connected
  };
  static Reply connect(std::string address, std::string user, std::string password);  // blocking

  fs::path file() const { return data() / "server.json"; }
  fs::path extension() const { return data() / "extension"; }
  void page(const std::string& what);  // from the extension: which kind of page RomM is showing
  void load();
  void save();
  void edit();
  void submit();

  Server server_;
  std::string address_, user_, pass_, error_;  // what is in the form
  bool form_ = false, busy_ = false;
  int row_ = 0;
  uint64_t ask_ = 0;  // a reply to a form that was left is dropped
  GameBridge bridge_;
  bool signingIn_ = false;
};

}  // namespace vos
