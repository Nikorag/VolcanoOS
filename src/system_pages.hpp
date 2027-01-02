// Native system settings: networks, sound, display, storage, controllers and power. Drawn with
// SDL like the Zonto pages, driven entirely by a controller, and backed by NetCtl and SysCtl.
#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "gfx.hpp"
#include "input.hpp"
#include "netctl.hpp"
#include "sysctl.hpp"
#include "updater.hpp"
#include "util.hpp"
#include "widgets.hpp"

namespace vos {

enum class SysTab { Wifi = 0, Bluetooth, Sound, Display, Storage, Controllers, About };

// An installed game as the Storage tab lists it.
struct StoredGame {
  std::string slug, name, version;
  fs::path dir;
};

class SystemPages {
 public:
  struct Hooks {
    std::function<void(const std::string&, Color)> toast;
    std::function<void(const std::string& title, const std::string& initial, size_t maxLen,
                       std::function<void(const std::string&)> done)> text;
    std::function<void(const std::string& title, const std::string& msg, const std::string& okLabel,
                       std::function<void()> onOk)> confirm;
    std::function<void()> tick;
    std::function<void()> wifiConnected;  // a join just succeeded
    ui::ShowMenu menu;
    std::function<std::vector<Input::PadInfo>()> pads;  // controllers SDL can currently see
    std::function<void()> prefsChanged;                 // apply and save prefs()
    std::function<void()> soundTest;                    // play an interface sound at the current volume
    std::function<std::vector<StoredGame>()> storedGames;
    std::function<void(const std::string& slug)> uninstall;  // confirmed already
    std::function<void()> resetConsole;                      // confirmed already
    std::function<void()> quit;                              // leave Volcano OS; empty = there is nowhere to go
    std::function<bool()> reachable;                         // Zonto answered when last asked
    Updater* updater = nullptr;
    std::function<void()> restartUpdated;                    // start again as the version that was downloaded
  };

  SystemPages(Gfx& g, NetCtl& net, SysCtl& sys, Pool& pool, MainQueue& main, Hooks hooks)
      : g_(g), net_(net), sys_(sys), pool_(pool), main_(main), h_(std::move(hooks)) {}

  static constexpr int kTabs = 7;
  static const char* label(int i);

  void open(SysTab t);
  SysTab tab() const { return tab_; }
  // Returns true when the screen wants to close (Back).
  bool handle(Action a);
  void update(double now);  // background refresh; call every frame while open
  void draw(double now, PadStyle style);

 private:
  struct WRow { enum Kind { Radio, Net, Hidden } kind; int idx; };
  struct BRow { enum Kind { Radio, Header, Dev } kind; int idx; };

  // ---- Wi-Fi ----
  void refreshWifi(bool rescan);
  void applyWifi(const NetStatus& s, const std::vector<WifiNet>* nets);
  std::string wifiKey() const;
  void rebuildWifiRows(const std::string& key);
  bool handleWifi(Action a);
  void drawWifi(double now, PadStyle st);
  void connectWifi(const WifiNet& n);
  void connectHidden();
  void runConnect(const std::string& ssid, const std::string& pw, bool hidden);

  // ---- Bluetooth ----
  void refreshBt(bool scan);
  void startBtScan();
  std::string btKey() const;
  void rebuildBtRows(const std::string& key);
  bool handleBt(Action a);
  void drawBt(double now, PadStyle st);

  // ---- option lists: Sound, Display, Storage (settings_tabs.cpp) ----
  std::vector<ui::Option> options();
  std::vector<ui::Option> soundOptions();
  std::vector<ui::Option> displayOptions();
  std::vector<ui::Option> storageOptions();
  bool handleOptions(Action a);
  void drawOptions(double now);
  void refreshAudio();
  void applyVolume();
  void refreshStorage();
  float drawStorageHead(float y);
  void pickTimezone();
  void pickCity(const std::string& region);

  bool handlePads(Action a);
  void drawPads(double now);

  // ---- About ----
  void forgetWifi(const WifiNet& n);
  void forgetBt(const BtDevice& d);
  void btAction(const BtDevice& d);
  void refreshStatus();
  bool handleAbout(Action a);
  std::vector<int> powerButtons() const;
  void drawAbout(double now, PadStyle st);
  bool canUpdate() const { return h_.updater && h_.updater->supported(); }
  void updateButton();
  void drawUpdateButton(float x, float y, float w, float h, double now);

  void drawRail();
  void drawBusy(float x, float y, float w, const std::string& text, double now);
  void ok(const std::string& s) { h_.toast(s, theme::ok); }
  void bad(const std::string& s) { h_.toast(s, theme::err); }

  Gfx& g_;
  NetCtl& net_;
  SysCtl& sys_;
  Pool& pool_;
  MainQueue& main_;
  Hooks h_;
  SysTab tab_ = SysTab::Wifi;
  bool railFocus_ = false;  // cursor is on the section list, not the content

  // Wi-Fi state
  NetStatus st_;
  bool stLoaded_ = false;
  std::vector<WifiNet> nets_;
  std::vector<WRow> wrows_;
  int wSel_ = 0;
  bool wifiPoll_ = false, wifiScanning_ = false;
  double lastWifiPoll_ = 0, lastWifiScan_ = 0;
  std::string busy_;  // non-empty while a connect/pair/toggle is running

  // Bluetooth state
  BtStatus bt_;
  bool btLoaded_ = false;
  std::vector<BtDevice> devs_;
  std::vector<BRow> brows_;
  int bSel_ = 0;
  bool btPoll_ = false, btScanning_ = false;
  double lastBtPoll_ = 0, lastBtScan_ = 0;

  // Option lists
  int oSel_ = 0;
  AudioState audio_;
  bool audioLoaded_ = false, audioPoll_ = false;
  double lastAudio_ = 0;
  bool volBusy_ = false, volDirty_ = false;
  std::string tz_;
  std::vector<std::string> zones_;
  std::vector<std::pair<StoredGame, uint64_t>> stored_;
  bool storageLoaded_ = false, storageBusy_ = false;
  uint64_t diskFree_ = 0, diskTotal_ = 0;

  // Controller test: every press is shown instead of acted on until Back is held.
  bool padTest_ = false;
  double padExit_ = 0;

  // About state
  SysStats stats_;
  static constexpr int kUpdate = -1;  // the software update button, above the row of power buttons
  int aSel_ = 0;
  double lastStatus_ = 0;
};

}  // namespace vos
