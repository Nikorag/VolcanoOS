#include "pages.hpp"

#include <algorithm>
#include <cmath>

#include "json.hpp"
#include "widgets.hpp"

namespace vos {

using nlohmann::json;

namespace {

constexpr float kMargin = 96.f;
constexpr float kTop = 132.f;      // below the top bar
constexpr float kBottom = 1000.f;  // above the hint bar

TextStyle mono(float size, Color c, float tracking = 0) {
  TextStyle t;
  t.font = Font::Mono;
  t.size = size;
  t.color = c;
  t.tracking = tracking * 0.3f;  // Figtree reads best nearly unspaced
  return t;
}
TextStyle head(float size, Color c, float tracking = 0, bool bold = true) {
  TextStyle t;
  t.font = Font::Head;
  t.size = size;
  t.color = c;
  t.tracking = tracking * 0.3f;  // Figtree reads best nearly unspaced
  t.bold = bold;
  return t;
}

std::string jstr(const json& j, const char* k) {
  auto it = j.find(k);
  return (it != j.end() && it->is_string()) ? it->get<std::string>() : std::string();
}
double jnum(const json& j, const char* k) {
  auto it = j.find(k);
  return (it != j.end() && it->is_number()) ? it->get<double>() : 0;
}
bool jbool(const json& j, const char* k, bool d) {
  auto it = j.find(k);
  return (it != j.end() && it->is_boolean()) ? it->get<bool>() : d;
}

// "2026-10-28T20:11:00.000Z" -> "28 OCT 2026"
std::string fmtDate(const std::string& iso) {
  if (iso.size() < 10) return "";
  static const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  int m = std::atoi(iso.substr(5, 2).c_str());
  if (m < 1 || m > 12) return "";
  return std::to_string(std::atoi(iso.substr(8, 2).c_str())) + " " + months[m - 1] + " " + iso.substr(0, 4);
}

struct SettingInfo { const char *key, *label, *sub; };
constexpr SettingInfo kSettingInfo[] = {
    {"showActivity", "Show my activity", "Friends can see what you've been playing"},
    {"allowFriendRequests", "Allow friend requests", "Other players can send you friend requests"},
    {"chatNonFriends", "Messages from non-friends", "Anyone can message you, not just friends"},
    {"cloudSaves", "Cloud saves", "Back up game saves to your account"},
    {"patchEmails", "Patch note emails", "Email me when a game I own updates"},
    {"betaChannel", "Try beta builds", "Get early versions of games that offer them"}};

void panel(Gfx& g, float x, float y, float w, float h, bool focus) {
  g.rrect(x, y, w, h, 10, Color(14, 11, 10, 215));
  g.rrectLine(x, y, w, h, 10, focus ? 2.f : 1.2f, focus ? theme::magma.alpha(0.85f) : theme::line);
}

void rowBg(Gfx& g, float x, float y, float w, float h, bool sel, bool focus) {
  if (!sel) return;
  g.hgrad(x, y, w, h, theme::magma.alpha(focus ? 0.30f : 0.14f), theme::magma.alpha(0.02f));
  g.rect(x, y, 4, h, focus ? theme::magma : theme::dim);
}

void toggle(Gfx& g, float x, float y, bool on) {
  float w = 64, h = 32;
  g.rrect(x, y, w, h, h / 2, on ? Color(255, 106, 31, 255) : theme::panelHi);
  g.rrectLine(x, y, w, h, h / 2, 1.4f, on ? Color(255, 178, 71) : theme::line);
  g.circle(x + (on ? w - h / 2 : h / 2), y + h / 2, h / 2 - 5, on ? Color(20, 10, 6) : theme::dim);
}


}  // namespace

const char* Pages::label(int i) {
  static const char* l[kTabs] = {"Achievements", "Social", "Profile"};
  return l[i];
}

// ---- loading --------------------------------------------------------------------

void Pages::fetch(const std::string& path, std::function<void(const std::string&)> ok, bool quiet) {
  if (demo_) return;
  pool_.run<Result<std::string>>(
      main_, [this, path] { return api_.request("GET", path); },
      [this, ok, quiet](Result<std::string> r) {
        if (r.ok) ok(r.value);
        else if (r.unauthorized()) h_.unauthorized();
        else if (!quiet) h_.toast(upper(r.error), theme::err);
      });
}

void Pages::reset() {
  achLoaded_ = socLoaded_ = proLoaded_ = false;
  groups_.clear(); friends_.clear(); reqs_.clear(); acts_.clear(); devices_.clear(); playtime_.clear(); blocked_.clear();
  chat_.clear(); chatFor_ = 0;
  lastLoad_[0] = lastLoad_[1] = lastLoad_[2] = 0;
}

void Pages::open(PageTab t) {
  tab_ = t;
  double now = nowSeconds();
  int i = static_cast<int>(t);
  if (demo_) return;
  // Reload when stale so a page always opens fresh but never blanks.
  if (now - lastLoad_[i] > 20) {
    lastLoad_[i] = now;
    if (t == PageTab::Achievements) loadAchievements();
    else if (t == PageTab::Social) loadSocial();
    else loadProfile();
  }
}

void Pages::loadAchievements() {
  achLoading_ = true;
  pool_.run<Result<std::string>>(
      main_, [this] { return api_.request("GET", "/api/achievements"); },
      [this](Result<std::string> r) {
        achLoading_ = false;
        if (!r.ok) {
          if (r.unauthorized()) h_.unauthorized();
          else h_.toast(upper(r.error), theme::err);
          return;
        }
        json j = json::parse(r.value, nullptr, false);
        if (!j.is_object()) return;
        groups_.clear();
        if (j.contains("stats") && j["stats"].is_object()) {
          achUnlocked_ = static_cast<int>(jnum(j["stats"], "unlockedTotal"));
          achTotal_ = static_cast<int>(jnum(j["stats"], "total"));
          achPerfect_ = static_cast<int>(jnum(j["stats"], "perfect"));
        }
        if (j.contains("groups") && j["groups"].is_array()) {
          for (auto& gr : j["groups"]) {
            AchGroup grp;
            if (gr.contains("game") && gr["game"].is_object()) grp.name = jstr(gr["game"], "name");
            grp.unlocked = static_cast<int>(jnum(gr, "unlocked"));
            grp.total = static_cast<int>(jnum(gr, "total"));
            if (gr.contains("items") && gr["items"].is_array())
              for (auto& it : gr["items"])
                grp.items.push_back({jstr(it, "name"), jstr(it, "description"), jstr(it, "unlockedAt"), jnum(it, "rarityPct")});
            groups_.push_back(std::move(grp));
          }
        }
        achLoaded_ = true;
        gSel_ = std::min(gSel_, std::max(0, static_cast<int>(groups_.size()) - 1));
      });
}

void Pages::loadSocial() {
  socLoading_ = true;
  struct Bundle { Result<std::string> f, r, a; };
  pool_.run<Bundle>(
      main_,
      [this] {
        return Bundle{api_.request("GET", "/api/friends"), api_.request("GET", "/api/friends/requests"),
                      api_.request("GET", "/api/activity?limit=12")};
      },
      [this](Bundle b) {
        socLoading_ = false;
        if (b.f.unauthorized()) return h_.unauthorized();
        if (!b.f.ok) return h_.toast(upper(b.f.error), theme::err);
        friends_.clear(); reqs_.clear(); acts_.clear();
        json f = json::parse(b.f.value, nullptr, false);
        if (f.is_array())
          for (auto& e : f) friends_.push_back({static_cast<int64_t>(jnum(e, "id")), jstr(e, "gamertag"), jstr(e, "status"), jbool(e, "online", false), jstr(e, "avatarUrl")});
        if (b.r.ok) {
          json r = json::parse(b.r.value, nullptr, false);
          if (r.is_array()) for (auto& e : r) reqs_.push_back({static_cast<int64_t>(jnum(e, "id")), jstr(e, "gamertag")});
        }
        if (b.a.ok) {
          json a = json::parse(b.a.value, nullptr, false);
          if (a.is_array()) for (auto& e : a) acts_.push_back({jstr(e, "gamertag"), jstr(e, "detail"), jstr(e, "createdAt")});
        }
        socLoaded_ = true;
        rebuildSocialRows();
      });
}

void Pages::loadChat(int64_t id) {
  chatFor_ = id;
  chatFetched_ = nowSeconds();
  if (demo_) return;
  pool_.run<Result<std::string>>(
      main_, [this, id] { return api_.request("GET", "/api/messages/" + std::to_string(id)); },
      [this, id](Result<std::string> r) {
        if (!r.ok || chatFor_ != id) return;
        json j = json::parse(r.value, nullptr, false);
        if (!j.is_array()) return;
        chat_.clear();
        for (auto& m : j) chat_.push_back({jbool(m, "mine", false), jstr(m, "body")});
      });
}

void Pages::loadProfile() {
  proLoading_ = true;
  struct Bundle { Result<std::string> p, d, s, k; };
  pool_.run<Bundle>(
      main_,
      [this] {
        return Bundle{api_.request("GET", "/api/profile"), api_.request("GET", "/api/devices"), api_.request("GET", "/api/settings"),
                      api_.request("GET", "/api/blocks")};
      },
      [this](Bundle b) {
        proLoading_ = false;
        if (b.p.unauthorized()) return h_.unauthorized();
        if (!b.p.ok) return h_.toast(upper(b.p.error), theme::err);
        json p = json::parse(b.p.value, nullptr, false);
        if (p.is_object()) {
          gamertag_ = jstr(p, "gamertag");
          bio_ = jstr(p, "bio");
          memberSince_ = jstr(p, "memberSince");
          level_ = static_cast<int>(jnum(p, "level"));
          xp_ = static_cast<int>(jnum(p, "xpIntoLevel"));
          if (p.contains("stats") && p["stats"].is_object()) {
            titles_ = static_cast<int>(jnum(p["stats"], "titlesOwned"));
            hours_ = jnum(p["stats"], "hoursPlayed");
            achCount_ = static_cast<int>(jnum(p["stats"], "achievements"));
            friendCount_ = static_cast<int>(jnum(p["stats"], "friends"));
          }
          playtime_.clear();
          if (p.contains("playtime") && p["playtime"].is_array())
            for (auto& e : p["playtime"]) playtime_.emplace_back(jstr(e, "name"), static_cast<int>(jnum(e, "minutes")));
        }
        devices_.clear();
        if (b.d.ok) {
          json d = json::parse(b.d.value, nullptr, false);
          if (d.is_object() && d.contains("devices") && d["devices"].is_array())
            for (auto& e : d["devices"]) {
              Device dv;
              dv.id = static_cast<int64_t>(jnum(e, "id"));
              dv.name = jstr(e, "name");
              dv.platform = jstr(e, "platform") + "/" + jstr(e, "arch");
              dv.lastSeen = jstr(e, "lastSeenAt");
              if (e.contains("installs") && e["installs"].is_array())
                for (auto& i : e["installs"]) dv.installs.push_back(jstr(i, "name"));
              devices_.push_back(std::move(dv));
            }
        }
        if (b.s.ok) {
          json s = json::parse(b.s.value, nullptr, false);
          if (s.is_object()) {
            for (int i = 0; i < kSettings; ++i) settings_[i] = jbool(s, kSettingInfo[i].key, settings_[i]);
          }
        }
        blocked_.clear();
        if (b.k.ok) {
          json k = json::parse(b.k.value, nullptr, false);
          if (k.is_array())
            for (auto& e : k) {
              const int64_t id = static_cast<int64_t>(jnum(e, e.contains("userId") ? "userId" : "id"));
              if (id) blocked_.push_back({id, jstr(e, "gamertag")});
            }
        }
        proLoaded_ = true;
        rebuildProfileRows();
      });
}

void Pages::rebuildSocialRows() {
  srows_.clear();
  srows_.push_back({SocialRow::Add, 0});
  if (!reqs_.empty()) {
    srows_.push_back({SocialRow::Header, 0});
    for (size_t i = 0; i < reqs_.size(); ++i) srows_.push_back({SocialRow::Request, static_cast<int>(i)});
  }
  if (!friends_.empty()) {
    srows_.push_back({SocialRow::Header, 1});
    for (size_t i = 0; i < friends_.size(); ++i) srows_.push_back({SocialRow::Friend, static_cast<int>(i)});
  }
  sSel_ = std::min(sSel_, static_cast<int>(srows_.size()) - 1);
  if (srows_[sSel_].kind == SocialRow::Header) sSel_ = 0;
}

void Pages::rebuildProfileRows() {
  prows_.clear();
  prows_.push_back({ProfileRow::Tag, 0});
  prows_.push_back({ProfileRow::Bio, 0});
  prows_.push_back({ProfileRow::Header, 0});
  for (int i = 0; i < kSettings; ++i) prows_.push_back({ProfileRow::Setting, i});
  if (!devices_.empty()) {
    prows_.push_back({ProfileRow::Header, 1});
    for (size_t i = 0; i < devices_.size(); ++i) prows_.push_back({ProfileRow::Device, static_cast<int>(i)});
  }
  if (!blocked_.empty()) {
    prows_.push_back({ProfileRow::Header, 2});
    for (size_t i = 0; i < blocked_.size(); ++i) prows_.push_back({ProfileRow::Blocked, static_cast<int>(i)});
  }
  pSel_ = std::min(pSel_, static_cast<int>(prows_.size()) - 1);
  if (prows_[pSel_].kind == ProfileRow::Header) pSel_ = 0;
}

void Pages::loadDemo() {
  demo_ = true;
  achLoaded_ = socLoaded_ = proLoaded_ = true;
  achUnlocked_ = 26; achTotal_ = 77; achPerfect_ = 1;
  groups_ = {
      {"PEGGY!", 12, 12, {{"First Bounce", "Launch your first ball.", "2026-09-02T18:00:00Z", 94.2}, {"Button Hoarder", "Collect 500 buttons in a single run.", "2026-09-14T20:10:00Z", 41.0}, {"Hedgehog Hustle", "Clear a board without touching a bumper.", "2026-09-30T09:12:00Z", 12.5}}},
      {"CARVE THE FATE", 7, 24, {{"Dead Air", "Survive the first tide.", "2026-10-02T21:00:00Z", 71.3}, {"Forgemaster", "Forge a blade with three runes.", "2026-10-11T19:40:00Z", 33.8}, {"Tidebreaker", "Defeat the Drowned King.", "", 6.1}, {"Cartographer", "Reveal 90% of the map.", "", 3.4}}},
      {"CYCIC CITIZEN", 2, 18, {{"First Lane", "Build your first bike lane.", "2026-10-20T10:00:00Z", 88.0}, {"Smug Commuter", "Reach 1,000 daily cyclists.", "", 9.9}}},
      {"PINE", 1, 6, {{"Into The Woods", "Take your first step.", "2026-10-01T22:50:00Z", 97.0}}},
  };
  friends_ = {{1, "Marlowe", "Playing Peggy!", true, ""}, {2, "ash_wednesday", "Online", true, ""}, {3, "Quill", "Last seen 3h ago", false, ""}, {4, "dr.dumpling", "Last seen 2d ago", false, ""}};
  reqs_ = {{10, "TheBigCheese"}};
  acts_ = {{"Marlowe", "unlocked Hedgehog Hustle in Peggy!", "2026-10-28T20:11:00Z"}, {"Quill", "reached level 9", "2026-10-28T14:00:00Z"}, {"ash_wednesday", "started playing Fruit Heist", "2026-10-27T22:05:00Z"}};
  chatFor_ = 1;
  chat_ = {{false, "you around for a round of Fruit Heist later?"}, {true, "yeah, after tea. 8ish?"}, {false, "perfect. I'll bring the getaway pears."}};
  rebuildSocialRows();
  gamertag_ = "Nikorag"; bio_ = "Making small games with large feelings."; memberSince_ = "2025-03-14T00:00:00Z";
  level_ = 14; xp_ = 2600; titles_ = 8; hours_ = 43.5; achCount_ = 26; friendCount_ = 4;
  playtime_ = {{"Carve The Fate", 1830}, {"Peggy!", 640}, {"Hungry Birds", 210}, {"Cycic Citizen", 95}, {"Pine", 45}};
  devices_ = {{1, "Nikorag-MBP", "darwin/aarch64", "2026-10-29T12:00:00Z", {"Carve The Fate", "Peggy!", "Pine"}}, {2, "Living room PC", "windows/x86_64", "2026-10-12T09:00:00Z", {"Peggy!"}}};
  blocked_ = {{77, "xX_griefer_Xx"}};
  rebuildProfileRows();
}

// ---- input -------------------------------------------------------------------------

bool Pages::handle(Action a) {
  if (a == Action::LB || a == Action::RB) {
    int t = (static_cast<int>(tab_) + (a == Action::RB ? 1 : kTabs - 1)) % kTabs;
    open(static_cast<PageTab>(t));
    h_.tick();
    return false;
  }
  if (a == Action::Back || a == Action::Home || a == Action::Start) return true;
  switch (tab_) {
    case PageTab::Achievements: return handleAch(a);
    case PageTab::Social: return handleSocial(a);
    case PageTab::Profile: return handleProfile(a);
  }
  return false;
}

bool Pages::handleAch(Action a) {
  int ng = static_cast<int>(groups_.size());
  if (a == Action::Left) inItems_ = false;
  else if (a == Action::Right && ng) inItems_ = true;
  else if (a == Action::Up || a == Action::Down) {
    int d = a == Action::Down ? 1 : -1;
    if (!inItems_) {
      int ns = std::max(0, std::min(ng - 1, gSel_ + d));
      if (ns != gSel_) { gSel_ = ns; aSel_ = 0; h_.tick(); }
    } else if (ng) {
      int n = static_cast<int>(groups_[gSel_].items.size());
      aSel_ = std::max(0, std::min(n - 1, aSel_ + d));
    }
  } else if (a == Action::Y) {
    achLoaded_ ? loadAchievements() : void();
  }
  return false;
}

bool Pages::handleSocial(Action a) {
  int n = static_cast<int>(srows_.size());
  if (a == Action::Up || a == Action::Down) {
    int d = a == Action::Down ? 1 : -1;
    int s = sSel_;
    do { s += d; } while (s >= 0 && s < n && srows_[s].kind == SocialRow::Header);
    if (s >= 0 && s < n) { sSel_ = s; h_.tick(); }
    return false;
  }
  if (a == Action::Y) {
    loadSocial();
    return false;
  }
  if (srows_.empty()) return false;
  const SocialRow row = srows_[sSel_];
  if (row.kind == SocialRow::Add && a == Action::Accept) addFriend();
  else if (row.kind == SocialRow::Request && a == Action::Accept) {
    const Req rq = reqs_[row.idx];
    h_.menu(rq.gamertag + " wants to be friends", {{"Accept", ""}, {"Decline", "", true, true}}, [this, rq](int i) { answerRequest(rq, i == 0); });
  } else if (row.kind == SocialRow::Friend && a == Action::Accept) friendMenu(friends_[row.idx]);
  else if (row.kind == SocialRow::Friend && a == Action::X) messageFriend(friends_[row.idx]);
  return false;
}

void Pages::send(const char* method, const std::string& path, const std::string& body, std::function<void()> done) {
  pool_.run<Result<std::string>>(
      main_, [this, method, path, body] { return api_.request(method, path, body); },
      [this, done = std::move(done)](Result<std::string> r) {
        if (r.ok) return done();
        if (r.unauthorized()) return h_.unauthorized();
        h_.toast(upper(r.error), theme::err);
      });
}

void Pages::addFriend() {
  h_.text("Add a friend by gamertag", "", 24, [this](const std::string& typed) {
    const std::string tag = trim(typed);
    if (tag.empty()) return;
    auto sent = [this, tag] { h_.toast("REQUEST SENT TO " + upper(tag), theme::ok); };
    if (demo_) return sent();
    send("POST", "/api/friends", json{{"gamertag", tag}}.dump(), sent);
  });
}

void Pages::answerRequest(const Req& rq, bool accept) {
  auto drop = [this, id = rq.id] {
    reqs_.erase(std::remove_if(reqs_.begin(), reqs_.end(), [&](const Req& r) { return r.id == id; }), reqs_.end());
    rebuildSocialRows();
  };
  if (demo_) return drop();
  send(accept ? "POST" : "DELETE", "/api/friends/requests/" + std::to_string(rq.id), "", [this, drop, rq, accept] {
    drop();
    h_.toast(accept ? "YOU AND " + upper(rq.gamertag) + " ARE NOW FRIENDS" : "REQUEST DECLINED", accept ? theme::ok : theme::dim);
    loadSocial();
  });
}

void Pages::messageFriend(const Friend& f) {
  h_.text("Message " + f.gamertag, "", 280, [this, f](const std::string& typed) {
    const std::string body = trim(typed);
    if (body.empty()) return;
    if (demo_) return chat_.push_back({true, body});
    send("POST", "/api/messages/" + std::to_string(f.id), json{{"body", body}}.dump(), [this, f] { loadChat(f.id); });
  });
}

void Pages::friendMenu(const Friend& f) {
  h_.menu(f.gamertag, {{"Send a message", ""}, {"Games you both own", ""}, {"Report", "Tell the Zonto team about this player", true, true},
                       {"Block", "Removes them as a friend and stops messages", true, true}},
          [this, f](int i) {
            if (i == 0) return messageFriend(f);
            if (i == 1) return sharedGames(f);
            if (i == 2) return reportPlayer(f);
            h_.confirm("BLOCK " + upper(f.gamertag) + "?", "They stop being your friend and can't message or invite you. You can unblock them from your profile.", "BLOCK", [this, f] {
              auto done = [this, f] {
                friends_.erase(std::remove_if(friends_.begin(), friends_.end(), [&](const Friend& x) { return x.id == f.id; }), friends_.end());
                rebuildSocialRows();
                h_.toast("BLOCKED " + upper(f.gamertag), theme::dim);
                lastLoad_[static_cast<int>(PageTab::Profile)] = 0;  // the block list there is stale
              };
              if (demo_) return done();
              send("POST", "/api/blocks", json{{"userId", f.id}}.dump(), done);
            });
          });
}

void Pages::sharedGames(const Friend& f) {
  auto show = [this, f](const std::vector<std::pair<std::string, std::string>>& g) {
    if (g.empty()) return h_.toast("YOU DON'T OWN ANY OF THE SAME GAMES YET", theme::dim);
    std::vector<ui::MenuChoice> m;
    for (auto& x : g) m.push_back({x.second, ""});
    h_.menu("You and " + f.gamertag + " both own", m, [this, g](int i) { h_.openGame(g[static_cast<size_t>(i)].first); });
  };
  if (demo_) return show({{"carve-the-fate", "Carve The Fate"}, {"peggy", "Peggy!"}});
  fetch("/api/friends/" + std::to_string(f.id) + "/shared", [show](const std::string& b) {
    std::vector<std::pair<std::string, std::string>> g;
    json j = json::parse(b, nullptr, false);
    if (j.is_array())
      for (auto& e : j)
        if (e.is_object() && !jstr(e, "slug").empty()) g.emplace_back(jstr(e, "slug"), jstr(e, "name"));
    show(g);
  });
}

void Pages::reportPlayer(const Friend& f) {
  h_.text("What's wrong with " + f.gamertag + "?", "", 400, [this, f](const std::string& typed) {
    const std::string why = trim(typed);
    if (why.empty()) return;
    auto done = [this] { h_.toast("THANKS. THE ZONTO TEAM WILL TAKE A LOOK.", theme::ok); };
    if (demo_) return done();
    send("POST", "/api/reports", json{{"userId", f.id}, {"reason", why}}.dump(), done);
  });
}

bool Pages::handleProfile(Action a) {
  int n = static_cast<int>(prows_.size());
  if (a == Action::Up || a == Action::Down) {
    int d = a == Action::Down ? 1 : -1;
    int s = pSel_;
    do { s += d; } while (s >= 0 && s < n && prows_[s].kind == ProfileRow::Header);
    if (s >= 0 && s < n) { pSel_ = s; h_.tick(); }
    return false;
  }
  if (a == Action::Y) {
    loadProfile();
    return false;
  }
  if (prows_.empty()) return false;
  const ProfileRow row = prows_[pSel_];
  if (a != Action::Accept && !(a == Action::X && row.kind == ProfileRow::Device)) return false;
  switch (row.kind) {
    case ProfileRow::Tag: editTag(); break;
    case ProfileRow::Bio: editBio(); break;
    case ProfileRow::Setting: {
      const int i = row.idx;
      const bool nv = !settings_[i];
      settings_[i] = nv;  // optimistic
      h_.tick();
      if (demo_) break;
      pool_.run<Result<std::string>>(
          main_, [this, i, nv] { return api_.request("PATCH", "/api/settings", json{{kSettingInfo[i].key, nv}}.dump()); },
          [this, i, nv](Result<std::string> r) {
            if (!r.ok) {
              settings_[i] = !nv;
              h_.toast(upper(r.error), theme::err);
            }
          });
      break;
    }
    case ProfileRow::Device: forgetDevice(devices_[row.idx]); break;
    case ProfileRow::Blocked: {
      const Blocked k = blocked_[row.idx];
      h_.menu(k.gamertag, {{"Unblock", "They can message you and send friend requests again"}}, [this, k](int) {
        auto done = [this, k] {
          blocked_.erase(std::remove_if(blocked_.begin(), blocked_.end(), [&](const Blocked& x) { return x.id == k.id; }), blocked_.end());
          rebuildProfileRows();
          h_.toast("UNBLOCKED " + upper(k.gamertag), theme::dim);
        };
        if (demo_) return done();
        send("DELETE", "/api/blocks/" + std::to_string(k.id), "", done);
      });
      break;
    }
    default: break;
  }
  return false;
}

void Pages::editTag() {
  h_.text("Change your gamertag", gamertag_, 24, [this](const std::string& typed) {
    const std::string tag = trim(typed);
    if (tag.empty() || tag == gamertag_) return;
    auto done = [this, tag] {
      gamertag_ = tag;
      h_.renamed(tag);
      h_.toast("YOU ARE NOW " + upper(tag), theme::ok);
    };
    if (demo_) return done();
    send("PATCH", "/api/profile", json{{"gamertag", tag}}.dump(), done);
  });
}

void Pages::editBio() {
  h_.text("Edit your bio", bio_, 280, [this](const std::string& bio) {
    if (demo_) return void(bio_ = bio);
    send("PATCH", "/api/profile", json{{"bio", bio}}.dump(), [this, bio] { bio_ = bio; });
  });
}

void Pages::forgetDevice(const Device& d) {
  h_.confirm("FORGET " + upper(d.name) + "?", "Removes this device and its install records from your account. It reappears if its launcher is still in use.", "FORGET DEVICE", [this, d] {
    auto done = [this, d] {
      devices_.erase(std::remove_if(devices_.begin(), devices_.end(), [&](const Device& x) { return x.id == d.id; }), devices_.end());
      rebuildProfileRows();
      h_.toast("FORGOT " + upper(d.name), theme::dim);
    };
    if (demo_) return done();
    send("DELETE", "/api/devices/" + std::to_string(d.id), "", done);
  });
}

// ---- drawing -------------------------------------------------------------------------

void Pages::drawEmpty(const std::string& title, const std::string& sub, bool loading, double now) {
  float cx = g_.W() / 2, cy = 480;
  if (loading) g_.arc(cx, cy, 24, 4, static_cast<float>(now) * 4, static_cast<float>(now) * 4 + 4.2f, theme::magma);
  TextStyle t = head(34, theme::dim, 5);
  t.align = Align::Center;
  g_.text(title, cx, cy + 50, t);
  TextStyle s = mono(16, theme::faint, 2);
  s.align = Align::Center;
  g_.text(sub, cx, cy + 108, s);
}

void Pages::draw(double now, float dt, PadStyle st) {
  (void)dt;
  switch (tab_) {
    case PageTab::Achievements: drawAch(now, st); break;
    case PageTab::Social: drawSocial(now, st); break;
    case PageTab::Profile: drawProfile(now, st); break;
  }
}

void Pages::drawAch(double now, PadStyle st) {
  (void)st;
  const float W = g_.W();
  const float left = 72, aw = 540, top = 140, bottom = 970;
  if (!achLoaded_) {
    drawEmpty(achLoading_ ? "Loading achievements" : "Nothing to show", "", achLoading_, now);
    return;
  }
  if (groups_.empty()) {
    drawEmpty("No achievements yet", "Play a game and they will show up here.", false, now);
    return;
  }

  // ---- left: summary + games ----
  const int pct = achTotal_ ? achUnlocked_ * 100 / achTotal_ : 0;
  ui::glass(g_, left, top, aw, 176, 32, 1.f, 0.7f);
  {
    float cx = left + 28 + 60, cy = top + 88;
    g_.circle(cx, cy, 60, Color(247, 241, 236, 36));
    if (pct > 0) g_.arc(cx, cy, 55, 10, -1.5708f, -1.5708f + 6.2832f * pct / 100.f, theme::magma);
    g_.circle(cx, cy, 50, Color(28, 22, 19));
    TextStyle p = head(30, theme::text, 0);
    p.align = Align::Center;
    std::string ps = std::to_string(pct) + "%";
    g_.text(ps, cx, cy - g_.measure(ps, p).y / 2, p);
    float tx = left + 28 + 120 + 28;
    g_.text(std::to_string(achUnlocked_) + " of " + std::to_string(achTotal_), tx, top + 34, head(34, theme::text, 0));
    g_.text("achievements unlocked", tx, top + 80, head(20, theme::dim, 0, false));
    std::string chip = std::to_string(achPerfect_) + (achPerfect_ == 1 ? " game completed" : " games completed");
    TextStyle cs = head(17, theme::ok, 0);
    float cw = g_.measure(chip, cs).x + 28;
    g_.rrect(tx, top + 118, cw, 34, 17, Color(123, 224, 164, 36));
    g_.text(chip, tx + 14, top + 118 + (34 - g_.measure(chip, cs).y) / 2, cs);
  }
  const float lt = top + 176 + 20, rh = 104, rg = 10;
  const int rows = std::max(1, static_cast<int>((bottom - lt + rg) / (rh + rg)));
  int ng = static_cast<int>(groups_.size());
  int first = std::max(0, std::min(gSel_ - rows + 1, ng - rows));
  if (gSel_ < first) first = gSel_;
  for (int i = first; i < ng && i < first + rows; ++i) {
    const AchGroup& gr = groups_[i];
    float ry = lt + (i - first) * (rh + rg);
    bool on = i == gSel_;
    if (on) {
      g_.rrect(left, ry, aw, rh, 26, Color(255, 244, 236, inItems_ ? 18 : 26));
      if (!inItems_) ui::focusRing(g_, left, ry, aw, rh, 26);
    }
    ui::placeholder(g_, left + 14, ry + 14, 76, 76, gr.name);
    bool done = gr.total > 0 && gr.unlocked == gr.total;
    TextStyle n = head(22, theme::text, 0);
    g_.text(g_.ellipsize(gr.name, n, aw - 220), left + 110, ry + 20, n);
    TextStyle c = head(18, done ? theme::ok : theme::dim, 0);
    c.align = Align::Right;
    g_.text(std::to_string(gr.unlocked) + " of " + std::to_string(gr.total), left + aw - 22, ry + 24, c);
    ui::progressBar(g_, left + 110, ry + 66, aw - 110 - 22, 6, gr.total ? static_cast<float>(gr.unlocked) / gr.total : 0,
                    done ? theme::ok : theme::magma, Color(247, 241, 236, 36));
  }

  // ---- right: the selected game's achievements ----
  const float rx = 652, rw = W - 72 - rx;
  const AchGroup& gr = groups_[gSel_];
  g_.text("Achievements", rx + 4, top + 6, head(20, theme::dim, 0, false));
  TextStyle ht = head(60, theme::text, 0);
  g_.text(g_.ellipsize(gr.name, ht, rw - 320), rx + 4, top + 34, ht);
  {
    bool done = gr.total > 0 && gr.unlocked == gr.total;
    TextStyle c = head(22, done ? theme::ok : theme::dim, 0);
    c.align = Align::Right;
    std::string t = std::to_string(gr.unlocked) + " of " + std::to_string(gr.total) + " unlocked";
    g_.text(t, rx + rw - 4, top + 76, c);
  }
  const float it0 = top + 118, ah = 116, ag = 12;
  const int arows = std::max(1, static_cast<int>((bottom - it0 + ag) / (ah + ag)));
  int n = static_cast<int>(gr.items.size());
  aSel_ = std::max(0, std::min(aSel_, n - 1));
  int afirst = std::max(0, std::min(aSel_ - arows + 1, n - arows));
  if (aSel_ < afirst) afirst = aSel_;
  for (int i = afirst; i < n && i < afirst + arows; ++i) {
    const Ach& a = gr.items[i];
    bool got = !a.unlockedAt.empty();
    bool rare = got && a.rarity > 0 && a.rarity < 15;
    float ry = it0 + (i - afirst) * (ah + ag);
    ui::glass(g_, rx, ry, rw, ah, 28, 1.f, 0.72f);
    if (inItems_ && i == aSel_) ui::focusRing(g_, rx, ry, rw, ah, 28);
    float cx = rx + 28 + 36, cy = ry + ah / 2;
    if (rare) {
      g_.glow(cx, cy, 70, 70, theme::magma.alpha(0.35f));
      g_.circle(cx, cy, 36, theme::magma);
      g_.circle(cx, cy, 30, Color(255, 154, 102));
      ui::icon(g_, ui::Icon::Trophy, cx, cy, 34, Color(26, 14, 8));
    } else if (got) {
      g_.circle(cx, cy, 36, Color(255, 154, 102, 41));
      ui::icon(g_, ui::Icon::Trophy, cx, cy, 34, theme::ember);
    } else {
      g_.circle(cx, cy, 36, Color(247, 241, 236, 15));
      ui::icon(g_, ui::Icon::Lock, cx, cy, 30, Color(140, 129, 122));
    }
    float tx = rx + 28 + 72 + 24;
    TextStyle n1 = head(26, got ? theme::text : theme::dim, 0);
    g_.text(g_.ellipsize(a.name, n1, rw - 560), tx, ry + 24, n1);
    if (rare) {
      float nw = g_.measure(g_.ellipsize(a.name, n1, rw - 560), n1).x;
      TextStyle rs = head(15, theme::ember, 0);
      g_.rrect(tx + nw + 12, ry + 26, g_.measure("Rare", rs).x + 24, 28, 14, Color(255, 107, 44, 46));
      g_.text("Rare", tx + nw + 24, ry + 26 + (28 - g_.measure("Rare", rs).y) / 2, rs);
    }
    g_.text(g_.ellipsize(a.desc, head(20, theme::dim, 0, false), rw - 560), tx, ry + 64, head(20, theme::dim, 0, false));
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.1f%% of players", a.rarity);
    TextStyle r1 = head(20, theme::text, 0);
    r1.align = Align::Right;
    g_.text(buf, rx + rw - 28, ry + 30, r1);
    TextStyle u1 = head(18, theme::faint, 0, false);
    u1.align = Align::Right;
    g_.text(got ? "Unlocked " + fmtDate(a.unlockedAt) : "Locked", rx + rw - 28, ry + 66, u1);
  }
  if (n > arows) {
    TextStyle c = head(18, theme::faint, 0, false);
    c.align = Align::Right;
    g_.text(std::to_string(aSel_ + 1) + " / " + std::to_string(n), rx + rw - 4, top + 6, c);
  }
}

void Pages::drawSocial(double now, PadStyle st) {
  const float W = g_.W();
  if (!socLoaded_) {
    drawEmpty(socLoading_ ? "LOADING SOCIAL" : "NOTHING TO SHOW", "", socLoading_, now);
    return;
  }
  float top = kTop + 8, bottom = kBottom, lw = 560, rx = kMargin + lw + 36, rw = W - kMargin - rx;
  panel(g_, kMargin, top, lw, bottom - top, true);
  panel(g_, rx, top, rw, bottom - top, false);

  // Left list with variable-height rows.
  std::vector<float> hs;
  for (auto& r : srows_) hs.push_back(r.kind == SocialRow::Header ? 46.f : 78.f);
  int first = ui::windowStart(hs, sSel_, bottom - top - 24);
  float y = top + 12;
  for (int i = first; i < static_cast<int>(srows_.size()); ++i) {
    if (y + hs[i] > bottom - 8) break;
    const SocialRow& r = srows_[i];
    bool on = i == sSel_;
    if (r.kind == SocialRow::Header) {
      g_.text(r.idx == 0 ? "FRIEND REQUESTS  " + std::to_string(reqs_.size()) : "FRIENDS  " + std::to_string(friends_.size()), kMargin + 36, y + 18, mono(13, theme::faint, 4));
    } else {
      rowBg(g_, kMargin + 10, y, lw - 20, hs[i] - 6, on, true);
      if (r.kind == SocialRow::Add) {
        g_.circle(kMargin + 62, y + 36, 22, theme::panelHi);
        g_.line(kMargin + 62 - 9, y + 36, kMargin + 62 + 9, y + 36, 3, theme::magma);
        g_.line(kMargin + 62, y + 36 - 9, kMargin + 62, y + 36 + 9, 3, theme::magma);
        g_.text("ADD FRIEND", kMargin + 104, y + 24, head(22, on ? theme::text : theme::dim, 3));
      } else {
        const std::string& tag = r.kind == SocialRow::Request ? reqs_[r.idx].gamertag : friends_[r.idx].gamertag;
        bool online = r.kind == SocialRow::Friend && friends_[r.idx].online;
        const ArtImage* av = r.kind == SocialRow::Friend ? art_.get(friends_[r.idx].avatar, 96) : nullptr;
        ui::avatar(g_, kMargin + 62, y + 36, 25, tag, online ? theme::ok : theme::faint, av ? av->tex : nullptr, av ? av->w : 0, av ? av->h : 0);
        g_.text(g_.ellipsize(upper(tag), head(22, theme::text, 2), lw - 190), kMargin + 104, y + 14, head(22, on ? theme::text : theme::dim, 2));
        std::string sub = r.kind == SocialRow::Request ? "WANTS TO BE FRIENDS" : upper(friends_[r.idx].status);
        g_.text(g_.ellipsize(sub, mono(13, theme::faint, 1.5f), lw - 190), kMargin + 104, y + 46, mono(13, online ? theme::ok : theme::faint, 1.5f));
      }
    }
    y += hs[i];
  }

  // Right pane by selection.
  const SocialRow& sel = srows_[sSel_];
  if (sel.kind == SocialRow::Add) {
    g_.text("FRIEND ACTIVITY", rx + 40, top + 30, head(28, theme::text, 5));
    g_.rect(rx + 40, top + 82, rw - 80, 1, theme::line);
    if (acts_.empty()) g_.text("Nothing from your friends yet.", rx + 40, top + 110, mono(16, theme::faint, 1));
    float ay = top + 104;
    for (size_t i = 0; i < acts_.size() && ay < bottom - 80; ++i) {
      g_.circle(rx + 52, ay + 20, 5, theme::magma);
      TextStyle a = head(22, theme::text, 1);
      float w = g_.text(upper(acts_[i].gamertag), rx + 76, ay + 4, a).x;
      g_.text(g_.ellipsize(acts_[i].detail, head(20, theme::dim, 0, false), rw - 140 - w), rx + 76 + w + 14, ay + 6, head(20, theme::dim, 0, false));
      g_.text(fmtDate(acts_[i].createdAt), rx + 76, ay + 36, mono(12, theme::faint, 2));
      ay += 78;
    }
  } else if (sel.kind == SocialRow::Request) {
    const Req& rq = reqs_[sel.idx];
    TextStyle t = head(54, theme::text, 3);
    g_.text(g_.ellipsize(upper(rq.gamertag), t, rw - 80), rx + 40, top + 60, t);
    g_.text("WANTS TO BE FRIENDS WITH YOU", rx + 40, top + 140, mono(16, theme::magma, 4));
    g_.text("Select to accept or decline.", rx + 40, top + 190, head(22, theme::dim, 0, false));
  } else if (sel.kind == SocialRow::Friend) {
    const Friend& f = friends_[sel.idx];
    if (chatFor_ != f.id) {
      chat_.clear();
      loadChat(f.id);
    } else if (!demo_ && now - chatFetched_ > 8) {
      loadChat(f.id);
    }
    g_.circle(rx + 52, top + 50, 8, f.online ? theme::ok : theme::faint);
    g_.text(g_.ellipsize(upper(f.gamertag), head(30, theme::text, 4), rw - 160), rx + 76, top + 30, head(30, theme::text, 4));
    g_.text(upper(f.status), rx + 76, top + 68, mono(13, f.online ? theme::ok : theme::faint, 2));
    g_.rect(rx + 40, top + 100, rw - 80, 1, theme::line);
    // Messages, newest at the bottom; drop the oldest until the thread fits.
    TextStyle mt = head(20, theme::text, 0, false);
    mt.wrap = rw * 0.6f;
    mt.lineHeight = 1.05f;
    float availH = bottom - top - 140 - 24;
    std::vector<float> mh;
    float tot = 0;
    size_t start = chat_.size();
    while (start > 0) {
      float h = g_.measure(chat_[start - 1].body, mt).y + 30;
      if (tot + h + 10 > availH) break;
      tot += h + 10;
      --start;
      mh.insert(mh.begin(), h);
    }
    if (chat_.empty()) g_.text("No messages yet. Say hello.", rx + 40, top + 130, mono(16, theme::faint, 1));
    float my = top + 120;
    for (size_t i = start; i < chat_.size(); ++i) {
      float h = mh[i - start];
      Vec2 m = g_.measure(chat_[i].body, mt);
      float bw = m.x + 36;
      float bx = chat_[i].mine ? rx + rw - 40 - bw : rx + 40;
      g_.rrect(bx, my, bw, h, 12, chat_[i].mine ? Color(120, 52, 20, 255) : theme::panelHi);
      TextStyle c = mt;
      c.color = theme::text;
      g_.text(chat_[i].body, bx + 18, my + 15, c);
      my += h + 10;
    }
  }
}

void Pages::drawProfile(double now, PadStyle st) {
  const float W = g_.W();
  if (!proLoaded_) {
    drawEmpty(proLoading_ ? "LOADING PROFILE" : "NOTHING TO SHOW", "", proLoading_, now);
    return;
  }
  float top = kTop + 8, bottom = kBottom, lw = 620, rx = kMargin + lw + 36, rw = W - kMargin - rx;
  panel(g_, kMargin, top, lw, bottom - top, false);
  panel(g_, rx, top, rw, bottom - top, true);

  // Identity card.
  float cx = kMargin + 100, cy = top + 120;
  g_.glow(cx, cy, 130, 130, theme::magma.alpha(0.25f));
  g_.circle(cx, cy, 62, theme::panelHi);
  g_.ring(cx, cy, 62, 3, theme::magma);
  TextStyle in = head(64, theme::magma, 0);
  in.align = Align::Center;
  std::string ini(1, static_cast<char>(std::toupper(static_cast<unsigned char>(gamertag_.empty() ? '?' : gamertag_[0]))));
  g_.text(ini, cx, cy - g_.measure(ini, in).y / 2, in);
  float tx = cx + 92;
  g_.text(g_.ellipsize(upper(gamertag_), head(38, theme::text, 3), lw - 260), tx, top + 72, head(38, theme::text, 3));
  g_.text("LEVEL " + std::to_string(level_), tx, top + 124, mono(16, theme::ember, 4));
  ui::progressBar(g_, tx, top + 156, lw - 260, 8, xp_ / 4000.f, theme::ember);
  g_.text(std::to_string(xp_) + " / 4000 XP", tx, top + 172, mono(12, theme::faint, 2));
  if (!memberSince_.empty()) g_.text("MEMBER SINCE " + fmtDate(memberSince_), kMargin + 36, top + 228, mono(13, theme::faint, 3));

  // Bio.
  TextStyle bs = head(20, theme::dim, 0, false);
  bs.wrap = lw - 72;
  g_.text(bio_.empty() ? "No bio yet." : bio_, kMargin + 36, top + 260, bs);

  // Stat tiles.
  struct T { std::string l, v; };
  char hb[24];
  std::snprintf(hb, sizeof hb, "%.1f", hours_);
  std::vector<T> tiles = {{"TITLES", std::to_string(titles_)}, {"HOURS PLAYED", hb}, {"ACHIEVEMENTS", std::to_string(achCount_)}, {"FRIENDS", std::to_string(friendCount_)}};
  for (int i = 0; i < 4; ++i) {
    float x = kMargin + 36 + (i % 2) * ((lw - 90) / 2 + 18), y = top + 350 + (i / 2) * 96;
    g_.rrect(x, y, (lw - 90) / 2, 80, 8, theme::panel);
    g_.text(tiles[i].l, x + 18, y + 12, mono(12, theme::faint, 3));
    g_.text(tiles[i].v, x + 18, y + 32, head(34, theme::text, 1));
  }
  // Most played.
  float py = top + 560;
  g_.text("MOST PLAYED", kMargin + 36, py, mono(13, theme::faint, 4));
  int maxMin = playtime_.empty() ? 1 : std::max(1, playtime_[0].second);
  for (size_t i = 0; i < playtime_.size() && i < 4 && py + 40 + i * 62 < bottom - 30; ++i) {
    float y = py + 30 + i * 62;
    g_.text(g_.ellipsize(upper(playtime_[i].first), head(18, theme::text, 2), lw - 250), kMargin + 36, y, head(18, theme::text, 2));
    TextStyle r = mono(14, theme::dim, 2);
    r.align = Align::Right;
    g_.text(humanPlaytime(playtime_[i].second), kMargin + lw - 36, y + 3, r);
    ui::progressBar(g_, kMargin + 36, y + 30, lw - 72, 6, static_cast<float>(playtime_[i].second) / maxMin, theme::magma);
  }

  // Right: bio / settings / devices as one navigable list.
  std::vector<float> hs;
  for (auto& r : prows_) hs.push_back(r.kind == ProfileRow::Header ? 50.f : 80.f);
  int first = ui::windowStart(hs, pSel_, bottom - top - 24);
  float y = top + 12;
  for (int i = first; i < static_cast<int>(prows_.size()); ++i) {
    if (y + hs[i] > bottom - 8) break;
    const ProfileRow& r = prows_[i];
    bool on = i == pSel_;
    if (r.kind == ProfileRow::Header) {
      g_.text(r.idx == 0 ? "Privacy and settings" : r.idx == 1 ? "Your devices" : "Blocked players", rx + 40, y + 22, mono(13, theme::faint, 4));
    } else {
      rowBg(g_, rx + 10, y, rw - 20, hs[i] - 6, on, true);
      if (r.kind == ProfileRow::Tag || r.kind == ProfileRow::Bio || r.kind == ProfileRow::Blocked) {
        const bool tag = r.kind == ProfileRow::Tag, bio = r.kind == ProfileRow::Bio;
        const std::string l = tag ? "Change gamertag" : bio ? "Edit bio" : blocked_[r.idx].gamertag;
        const std::string sub = tag ? gamertag_ : bio ? (bio_.empty() ? "Tell people about yourself" : bio_) : "Select to unblock";
        g_.text(l, rx + 40, y + 12, head(21, on ? theme::text : theme::dim, 1));
        g_.text(g_.ellipsize(sub, mono(15, theme::faint, 1), rw - 100), rx + 40, y + 44, mono(15, theme::faint, 1));
      } else if (r.kind == ProfileRow::Setting) {
        g_.text(kSettingInfo[r.idx].label, rx + 40, y + 12, head(21, on ? theme::text : theme::dim, 1));
        g_.text(kSettingInfo[r.idx].sub, rx + 40, y + 44, mono(15, theme::faint, 1));
        toggle(g_, rx + rw - 40 - 64, y + 20, settings_[r.idx]);
      } else {
        const Device& d = devices_[r.idx];
        g_.text(g_.ellipsize(upper(d.name), head(21, theme::text, 3), rw - 380), rx + 40, y + 12, head(21, on ? theme::text : theme::dim, 3));
        std::string sub = upper(d.platform) + "  ·  " + std::to_string(d.installs.size()) + (d.installs.size() == 1 ? " INSTALL" : " INSTALLS");
        if (!d.lastSeen.empty()) sub += "  ·  SEEN " + fmtDate(d.lastSeen);
        g_.text(g_.ellipsize(sub, mono(13, theme::faint, 1.5f), rw - 100), rx + 40, y + 46, mono(13, theme::faint, 1.5f));
        if (on) {
          TextStyle ft = head(18, theme::err, 0);
          ft.align = Align::Right;
          g_.text("Forget", rx + rw - 40, y + 14, ft);
        }
      }
    }
    y += hs[i];
  }

}

}  // namespace vos
