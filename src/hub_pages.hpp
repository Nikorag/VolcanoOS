// Zonto Hub screens beyond the library: a game's own page (overview, achievements, leaderboards,
// release notes, servers), the store, the apps page, the inbox (invites, friend requests, notifications)
// and the download queue. Data comes from hub_data.hpp; the launcher supplies the actions.
#pragma once

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "api.hpp"
#include "art.hpp"
#include "gfx.hpp"
#include "hub_data.hpp"
#include "input.hpp"
#include "installer.hpp"
#include "util.hpp"
#include "widgets.hpp"

namespace vos {

struct Notification {
  std::string text;
  Color color;
  double at = 0;  // nowSeconds()
};

// One app on the Apps page (see apps.hpp).
struct AppCard {
  std::string slug, name, tagline, blurb, artUrl, credit;
  std::string version;      // what is installed ("version 1.2"), when it has versions
  std::string unsupported;  // why it can't run here
  uint64_t approxBytes = 0;  // 0 = nothing to download
  Color accent;
  bool builtIn = false, installed = false, update = false;
};

class HubPages {
 public:
  enum class View { Game, Store, Product, Apps, Inbox, Downloads };

  struct Hooks {
    std::function<void(const std::string&, Color)> toast;
    std::function<void(const std::string& title, const std::string& initial, size_t maxLen, std::function<void(const std::string&)> done)> text;
    std::function<void(const std::string& title, const std::string& msg, const std::string& okLabel, std::function<void()> onOk)> confirm;
    ui::ShowMenu menu;
    std::function<void()> unauthorized;
    std::function<void()> tick;
    std::function<const GameEntry*(const std::string& slug)> game;  // in the library, or null
    // The library's main button for a game: its label, and what it does.
    std::function<std::pair<std::string, bool>(const std::string& slug)> primary;
    std::function<void(const std::string& slug)> runPrimary;
    std::function<void()> refreshLibrary;
    std::function<void(const hub::AcceptedInvite&)> playInvite;
    std::function<void(const std::string& slug, const hub::ServerAddress&)> joinServer;
    std::function<void(int count)> inboxCount;  // invites + friend requests waiting
    std::function<const std::vector<Notification>&()> notifications;
    std::function<std::vector<const GameEntry*>()> updates;  // installed games with a newer build
    std::function<void(const std::string& slug)> update;  // fetch the newer version
    std::function<std::vector<AppCard>()> apps;
    std::function<void(const std::string& slug)> appMenu;  // everything else there is to do with an app
  };

  HubPages(Gfx& g, Api& api, Art& art, Installer& inst, Pool& pool, MainQueue& main, Hooks h)
      : g_(g), api_(api), art_(art), inst_(inst), pool_(pool), main_(main), h_(std::move(h)) {}

  void openGame(const std::string& slug);
  void openStore();
  void openApps(const std::string& slug = {});  // with the cursor on `slug`
  void openInbox();
  void openDownloads();
  View view() const { return stack_.empty() ? View::Store : stack_.back(); }
  const char* title() const;

  void reset();  // sign-out
  void loadDemo();
  // "game" | "game-boards" | "game-notes" | "game-servers" | "game-achievements" | "product" | "product-paid"
  void demoScreen(const std::string& name);

  // Invites and friend requests, for the badge and the inbox. New invites come back through `onNew`.
  void pollInbox(std::function<void(const hub::Invite&)> onNew);

  bool handle(Action a);  // true = close
  void draw(double now);

 private:
  enum GameTab { Overview, Achievements, Boards, Notes, Servers, kGameTabs };

  void get(const std::string& path, std::function<void(const std::string&)> ok, std::function<void(int status)> failed = {});
  void push(View v);

  // ---- game page ----
  void loadBoard();
  void loadNotes();
  void loadServers();
  void enterTab(int t);
  bool handleGame(Action a);
  void drawGame(double now);
  void drawOverview(float x, float y, float w, double now);
  void drawAchievements(float x, float y, float w);
  void drawBoards(float x, float y, float w, double now);
  void drawNotes(float x, float y, float w, double now);
  void drawServers(float x, float y, float w, double now);

  // ---- store ----
  void loadStore();
  void filterStore();
  bool owned(const hub::Product& p) const;
  bool handleStore(Action a);
  void drawStore(double now);
  void openProduct(const hub::Product& p);
  bool handleProduct(Action a);
  void drawProduct(double now);
  void drawBuy(double now);
  std::string productUrl(const std::string& slug) const { return api_.base() + "/store" + (slug.empty() ? "" : "/" + urlEncode(slug)); }

  // ---- apps ----
  bool handleApps(Action a);
  void drawApps(double now);

  // ---- inbox, downloads ----
  struct InRow { enum Kind { Header, Invite, Request, Note } kind; int idx; };
  std::vector<InRow> inboxRows() const;
  bool handleInbox(Action a);
  void drawInbox(double now);
  void acceptInvite(const hub::Invite& i);
  void answerRequest(const hub::FriendRequest& r, bool accept);
  struct DlRow { enum Kind { Header, Job, UpdateAll, Update } kind; std::string slug, name; };
  std::vector<DlRow> downloadRows() const;
  bool handleDownloads(Action a);
  void drawDownloads(double now);

  void empty(const std::string& title, const std::string& sub, float x, float y, float w);
  static bool step(int& sel, int d, int n);  // move a cursor; true if it moved
  void artOrPlaceholder(const std::string& url, const std::string& name, float x, float y, float w, float h, float r, double now, int dim);

  Gfx& g_;
  Api& api_;
  Art& art_;
  Installer& inst_;
  Pool& pool_;
  MainQueue& main_;
  Hooks h_;
  bool demo_ = false;
  std::vector<View> stack_;

  // Game page
  std::string slug_;
  hub::GameDetail game_;
  bool gameFailed_ = false;
  int gRail_ = 0;        // 0 = main button, 1.. = tabs
  bool gContent_ = false;
  int gTab_ = Overview;
  int achSel_ = 0;
  int board_ = 0, boardRow_ = 0, boardTop_ = 0;  // row: 0 board, 1 scope, 2 scores
  bool friendsOnly_ = false;
  hub::Scores scores_;
  bool scoresBusy_ = false;
  std::vector<hub::Release> releases_;
  bool relLoaded_ = false;
  int rel_ = 0;
  std::vector<hub::NoteLine> notes_;
  bool notesBusy_ = false;
  int noteTop_ = 0;
  bool noteMore_ = false;
  hub::ServerList servers_;
  bool serversBusy_ = false, serversLoaded_ = false;
  int serverSel_ = 0;
  uint64_t loadId_ = 0;  // replies to an earlier page or selection are dropped

  // Store
  std::vector<hub::Product> products_;
  std::vector<int> shown_;
  bool storeLoaded_ = false, storeBusy_ = false, storeMissing_ = false;  // missing: this Hub has no catalogue API
  double storeAt_ = 0;
  int chip_ = 0;
  bool chipFocus_ = true;
  std::string search_;
  int cell_ = 0;
  hub::ProductPage page_;
  hub::Product prod_;
  bool pageBusy_ = false, buying_ = false, claiming_ = false;
  double buyPoll_ = 0;

  // Apps
  int appSel_ = 0;
  int appBtn_ = -1;  // -1 = the list, 0 = main button, 1 = options

  // Inbox / downloads
  std::vector<hub::Invite> invites_;
  std::vector<hub::FriendRequest> requests_;
  std::set<int64_t> known_;
  bool inboxPrimed_ = false, inboxBusy_ = false;
  int inSel_ = 0, dlSel_ = 0;
};

}  // namespace vos
