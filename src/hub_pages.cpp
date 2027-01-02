#include "hub_pages.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "json.hpp"
#include "netctl.hpp"

namespace vos {

using nlohmann::json;
using ui::label;

namespace {

constexpr float kX = 72.f;       // side margin
constexpr float kMainX = 532.f;  // content beside a rail
constexpr float kTop = 140.f, kBottom = 970.f;
constexpr int kCols = 4;

void card(Gfx& g, float x, float y, float w, float h, float r, bool focus = false) {
  g.rrect(x, y, w, h, r, Color(255, 244, 236, focus ? 26 : 12));
  if (focus) ui::focusRing(g, x, y, w, h, r);
  else g.rrectLine(x, y, w, h, r, 1.2f, theme::line);
}

void pillButton(Gfx& g, const std::string& s, float x, float y, float w, float h, bool enabled, bool focus) {
  g.rrect(x, y, w, h, h / 2, enabled ? theme::magma : theme::panelHi);
  if (focus) ui::focusRing(g, x, y, w, h, h / 2);
  TextStyle t = label(23, enabled ? Color(26, 14, 8) : theme::faint, true, Align::Center);
  const std::string v = g.ellipsize(s, t, w - 40);
  g.text(v, x + w / 2, y + (h - g.measure(v, t).y) / 2, t);
}

std::string sentenceCase(std::string s) {
  for (size_t i = 0; i < s.size(); ++i) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    s[i] = static_cast<char>(i ? std::tolower(c) : std::toupper(c));
  }
  return s;
}

std::string agoText(double secs) {
  if (secs < 60) return "Just now";
  if (secs < 3600) return std::to_string(static_cast<int>(secs / 60)) + " min ago";
  return std::to_string(static_cast<int>(secs / 3600)) + "h ago";
}

const char* kFilters[] = {"Everything", "Free", "On sale", "Play in browser", "Coming soon"};
constexpr int kNFilters = 5, kSearchChip = 5, kChips = 6;

}  // namespace

const char* HubPages::title() const {
  switch (view()) {
    case View::Game: return "Game";
    case View::Store:
    case View::Product: return "Store";
    case View::Apps: return "Apps";
    case View::Inbox: return "Inbox";
    default: return "Downloads";
  }
}

bool HubPages::step(int& sel, int d, int n) {
  const int s = std::max(0, std::min(n - 1, sel + d));
  if (s == sel) return false;
  sel = s;
  return true;
}

void HubPages::get(const std::string& path, std::function<void(const std::string&)> ok, std::function<void(int)> failed) {
  pool_.run<Result<std::string>>(
      main_, [this, path] { return api_.request("GET", path); },
      [this, ok = std::move(ok), failed = std::move(failed)](Result<std::string> r) {
        if (r.ok) return ok(r.value);
        if (failed) failed(r.status);
        if (r.unauthorized()) h_.unauthorized();
        else if (!failed) h_.toast(upper(r.error), theme::err);
      });
}

void HubPages::push(View v) {
  if (stack_.empty() || stack_.back() != v) stack_.push_back(v);
}

void HubPages::reset() {
  stack_.clear();
  products_.clear();
  shown_.clear();
  storeLoaded_ = false;
  storeAt_ = 0;
  invites_.clear();
  requests_.clear();
  known_.clear();
  inboxPrimed_ = false;
  slug_.clear();
  ++loadId_;
  h_.inboxCount(0);
}

void HubPages::empty(const std::string& t, const std::string& sub, float x, float y, float w) {
  g_.text(t, x + w / 2, y + 150, label(32, theme::dim, true, Align::Center));
  if (sub.empty()) return;
  TextStyle s = label(20, theme::faint, false, Align::Center);
  s.wrap = std::min(w - 80, 900.f);
  g_.text(sub, x + w / 2, y + 206, s);
}

void HubPages::artOrPlaceholder(const std::string& url, const std::string& name, float x, float y, float w, float h, float r, double now, int dim) {
  if (const ArtImage* a = art_.get(url, dim)) {
    g_.rrect(x, y, w, h, r, Color(30, 23, 19));
    g_.imageRound(a->tex, a->w, a->h, x, y, w, h, r, art_.fade(a, now));
  } else {
    ui::placeholder(g_, x, y, w, h, name);
  }
}

// ---- game page ------------------------------------------------------------------------------------

void HubPages::openGame(const std::string& slug) {
  push(View::Game);
  gRail_ = 0;
  gContent_ = false;
  gTab_ = Overview;
  if (slug == slug_ && game_.ok && demo_) return;
  slug_ = slug;
  const uint64_t id = ++loadId_;
  game_ = {};
  gameFailed_ = false;
  scores_ = {};
  releases_.clear();
  notes_.clear();
  servers_ = {};
  relLoaded_ = serversLoaded_ = scoresBusy_ = notesBusy_ = false;
  board_ = boardRow_ = boardTop_ = achSel_ = rel_ = noteTop_ = serverSel_ = 0;
  if (demo_) return;
  get("/api/games/" + urlEncode(slug), [this, id](const std::string& b) {
    if (id != loadId_) return;
    game_ = hub::parseGame(b);
    gameFailed_ = !game_.ok;
  }, [this, id](int) { if (id == loadId_) gameFailed_ = true; });
}

void HubPages::enterTab(int t) {
  gTab_ = t;
  if (demo_) return;
  if (t == Boards && !scores_.ok && !scoresBusy_) loadBoard();
  if (t == Notes && !relLoaded_) {
    const uint64_t id = loadId_;
    get("/api/games/" + urlEncode(slug_) + "/releases", [this, id](const std::string& b) {
      if (id != loadId_) return;
      relLoaded_ = true;
      releases_ = hub::parseReleases(b);
      rel_ = 0;
      loadNotes();
    }, [this, id](int) { if (id == loadId_) relLoaded_ = true; });
  }
  if (t == Servers) loadServers();
}

void HubPages::loadBoard() {
  if (game_.boards.empty()) return;
  const uint64_t id = loadId_;
  const int b = board_;
  const bool f = friendsOnly_;
  scores_ = {};
  scoresBusy_ = true;
  boardTop_ = 0;
  if (demo_) { scoresBusy_ = false; return; }
  auto current = [this, id, b, f] { return id == loadId_ && b == board_ && f == friendsOnly_; };
  get("/api/games/" + urlEncode(slug_) + "/leaderboards/" + urlEncode(game_.boards[b].slug) + "?limit=50&scope=" + (f ? "friends" : "global"),
      [this, current](const std::string& body) {
        if (!current()) return;
        scoresBusy_ = false;
        scores_ = hub::parseScores(body);
      },
      [this, current](int) { if (current()) scoresBusy_ = false; });
}

void HubPages::loadNotes() {
  notes_.clear();
  noteTop_ = 0;
  notesBusy_ = false;
  if (releases_.empty() || !releases_[rel_].hasNotes || demo_) return;
  notesBusy_ = true;
  const uint64_t id = loadId_;
  const int r = rel_;
  get("/api/games/" + urlEncode(slug_) + "/releases/" + urlEncode(releases_[r].version),
      [this, id, r](const std::string& b) {
        if (id != loadId_ || r != rel_) return;
        notesBusy_ = false;
        notes_ = hub::parseNotes(b);
      },
      [this, id, r](int) { if (id == loadId_ && r == rel_) notesBusy_ = false; });
}

void HubPages::loadServers() {
  if (serversBusy_ || demo_) return;
  serversBusy_ = true;
  const uint64_t id = loadId_;
  get("/api/games/" + urlEncode(slug_) + "/servers", [this, id](const std::string& b) {
    serversBusy_ = false;
    if (id != loadId_) return;
    serversLoaded_ = true;
    servers_ = hub::parseServers(b);
    serverSel_ = std::max(0, std::min(serverSel_, static_cast<int>(servers_.servers.size()) - 1));
  }, [this, id](int) {
    serversBusy_ = false;
    if (id == loadId_) serversLoaded_ = true;
  });
}

bool HubPages::handleGame(Action a) {
  if (!gContent_) {
    if (a == Action::Up || a == Action::Down) {
      if (step(gRail_, a == Action::Down ? 1 : -1, 1 + kGameTabs)) {
        h_.tick();
        if (gRail_ > 0) enterTab(gRail_ - 1);
      }
    } else if (a == Action::Accept && gRail_ == 0) {
      h_.runPrimary(slug_);
    } else if ((a == Action::Accept || a == Action::Right) && gRail_ > 0 && gTab_ != Overview && game_.ok) {
      gContent_ = true;
      h_.tick();
    }
    return false;
  }
  const int d = (a == Action::Down || a == Action::Right) ? 1 : -1;
  const bool vert = a == Action::Up || a == Action::Down, horiz = a == Action::Left || a == Action::Right;
  auto leave = [&] { gContent_ = false; h_.tick(); };
  switch (gTab_) {
    case Achievements:
      if (vert) { if (step(achSel_, d, static_cast<int>(game_.achievements.size()))) h_.tick(); }
      else if (a == Action::Left) leave();
      break;
    case Boards: {
      if (vert) {
        if (boardRow_ < 2) { if (step(boardRow_, d, 3)) h_.tick(); }
        else if (d < 0 && boardTop_ == 0) { boardRow_ = 1; h_.tick(); }
        else if (step(boardTop_, d, std::max(1, static_cast<int>(scores_.entries.size()) - 7))) h_.tick();
      } else if (horiz) {
        bool moved = false;
        if (boardRow_ == 0 && step(board_, d, static_cast<int>(game_.boards.size()))) moved = true;
        else if (boardRow_ == 1 && friendsOnly_ != (d > 0)) { friendsOnly_ = d > 0; moved = true; }
        if (moved) { loadBoard(); h_.tick(); }
        else if (d < 0) leave();
      }
      break;
    }
    case Notes:
      if (vert) { if ((d < 0 && noteTop_ > 0) || (d > 0 && noteMore_)) { noteTop_ += d; h_.tick(); } }
      else if (horiz) {
        if (step(rel_, d, static_cast<int>(releases_.size()))) { loadNotes(); h_.tick(); }
        else if (d < 0) leave();
      }
      break;
    case Servers:
      if (vert) { if (step(serverSel_, d, static_cast<int>(servers_.servers.size()))) h_.tick(); }
      else if (a == Action::Left) leave();
      else if (a == Action::Y) loadServers();
      else if (a == Action::Accept && serverSel_ < static_cast<int>(servers_.servers.size())) {
        const hub::Server s = servers_.servers[serverSel_];
        if (s.full) { h_.toast("THAT SERVER IS FULL", theme::warn); break; }
        if (demo_) { h_.toast("DEMO: WOULD JOIN " + upper(s.name), theme::ok); break; }
        pool_.run<Result<std::string>>(
            main_, [this, slug = slug_, s] { return api_.request("POST", "/api/games/" + urlEncode(slug) + "/servers/" + urlEncode(s.id) + "/join", "{}"); },
            [this, slug = slug_](Result<std::string> r) {
              if (!r.ok) {
                h_.toast(r.status == 404 ? "THAT SERVER HAS GONE" : r.status == 409 ? "THAT SERVER IS FULL" : upper(r.error), theme::err);
                return loadServers();
              }
              const hub::ServerAddress addr = hub::parseJoin(r.value);
              if (!addr.ok) return h_.toast("THE SERVER DIDN'T GIVE AN ADDRESS", theme::err);
              h_.joinServer(slug, addr);
            });
      }
      break;
    default: leave();
  }
  return false;
}

void HubPages::drawGame(double now) {
  const float W = g_.W(), w = W - kX - kMainX;
  const GameEntry* e = h_.game(slug_);
  const std::string name = e ? e->name : game_.name;
  const std::string hero = e ? (e->heroUrl.empty() ? e->logoUrl : e->heroUrl) : "";

  // Rail: artwork, main button, sections.
  float y = kTop;
  artOrPlaceholder(hero, name.empty() ? slug_ : name, kX, y, 400, 200, 28, now, 400);
  y += 214;
  TextStyle ts = label(30, theme::text);
  g_.text(g_.ellipsize(name, ts, 390), kX + 4, y, ts);
  y += 56;
  const auto [plabel, pon] = h_.primary(slug_);
  if (auto j = inst_.job(slug_); j && j->active()) {
    card(g_, kX, y, 400, 68, 34, !gContent_ && gRail_ == 0);
    g_.text(sentenceCase(j->phaseLabel()), kX + 28, y + 12, label(19, theme::ember));
    ui::progressBar(g_, kX + 28, y + 46, 344, 7, j->fraction(), theme::magma);
  } else {
    pillButton(g_, sentenceCase(plabel), kX, y, 400, 68, pon, !gContent_ && gRail_ == 0);
  }
  y += 68 + 18;
  static const char* names[kGameTabs] = {"Overview", "Achievements", "Leaderboards", "What's new", "Servers"};
  static const ui::Icon icons[kGameTabs] = {ui::Icon::Gamepad, ui::Icon::Trophy, ui::Icon::Star, ui::Icon::Bell, ui::Icon::Server};
  for (int i = 0; i < kGameTabs; ++i) {
    const bool active = gTab_ == i, cursor = !gContent_ && gRail_ == i + 1;
    if (active) g_.rrect(kX, y, 400, 62, 22, theme::text);
    if (cursor) ui::focusRing(g_, kX, y, 400, 62, 22);
    const Color ink = active ? Color(22, 15, 11) : Color(212, 200, 191);
    ui::icon(g_, icons[i], kX + 40, y + 31, 26, ink);
    g_.text(names[i], kX + 72, y + 31 - g_.measure("A", label(22, ink)).y / 2, label(22, ink));
    y += 68;
  }

  if (!game_.ok) {
    if (gameFailed_) empty("This page isn't available", "Zonto couldn't be reached, or has no page for this game. You can still play what's installed.", kMainX, kTop, w);
    else ui::spinner(g_, kMainX + w / 2, kTop + 200, 20, now);
    return;
  }
  switch (gTab_) {
    case Overview: drawOverview(kMainX, kTop, w, now); break;
    case Achievements: drawAchievements(kMainX, kTop, w); break;
    case Boards: drawBoards(kMainX, kTop, w, now); break;
    case Notes: drawNotes(kMainX, kTop, w, now); break;
    default: drawServers(kMainX, kTop, w, now); break;
  }
}

void HubPages::drawOverview(float x, float y, float w, double now) {
  (void)now;
  const GameEntry* e = h_.game(slug_);
  const int mins = e ? std::max(e->minutesPlayed, game_.minutesPlayed) : game_.minutesPlayed;
  const float gap = 16, cw = (w - 3 * gap) / 4;
  int k = 0;
  auto stat = [&](const char* n, const std::string& v) {
    const float cx = x + k++ * (cw + gap);
    card(g_, cx, y, cw, 112, 26);
    g_.text(n, cx + 24, y + 22, label(17, theme::faint, false));
    g_.text(g_.ellipsize(v, label(27, theme::text), cw - 48), cx + 24, y + 54, label(27, theme::text));
  };
  int got = 0;
  for (auto& a : game_.achievements) got += !a.unlockedAt.empty();
  stat("Time played", humanPlaytime(mins));
  stat("Progress", game_.chapters > 0 && game_.chapter > 0 ? "Chapter " + std::to_string(game_.chapter) + " of " + std::to_string(game_.chapters) : std::to_string(game_.progressPct) + "%");
  stat("Achievements", game_.achievements.empty() ? "None" : std::to_string(got) + " of " + std::to_string(game_.achievements.size()));
  stat("Version", game_.version.empty() ? "-" : game_.version);
  y += 112 + 24;

  const float ph = kBottom - y, pw = game_.friends.empty() ? w : w * 0.62f;
  card(g_, x, y, pw, ph, 32);
  g_.text("About", x + 36, y + 30, label(24, theme::text));
  TextStyle b = label(22, Color(217, 206, 198), false);
  b.wrap = pw - 72;
  b.lineHeight = 1.4f;
  std::string about = game_.about.empty() ? game_.blurb : game_.about;
  if (about.empty()) about = "No description yet.";
  // Whole words, as many as fit the card.
  while (about.size() > 40 && g_.measure(about, b).y > ph - 170) {
    size_t cut = about.rfind(' ', about.size() - 24);
    about = about.substr(0, cut == std::string::npos ? about.size() / 2 : cut) + "\xE2\x80\xA6";
  }
  g_.text(about, x + 36, y + 76, b);
  std::string foot = hub::dateText(game_.releasedAt);
  if (!foot.empty()) foot = "Released " + foot;
  if (!game_.sizeGb.empty() && game_.sizeGb != "0") foot += (foot.empty() ? "" : "  \xC2\xB7  ") + game_.sizeGb + " GB";
  g_.text(g_.ellipsize(foot, label(18, theme::faint, false), pw - 72), x + 36, y + ph - 52, label(18, theme::faint, false));

  if (game_.friends.empty()) return;
  const float fx = x + pw + 20, fw = w - pw - 20;
  card(g_, fx, y, fw, ph, 32);
  g_.text("Friends who play", fx + 30, y + 30, label(24, theme::text));
  float fy = y + 84;
  for (auto& f : game_.friends) {
    if (fy + 64 > y + ph - 16) break;
    ui::avatar(g_, fx + 54, fy + 26, 24, f.gamertag, theme::magma);
    g_.text(g_.ellipsize(f.gamertag, label(21, theme::text), fw - 130), fx + 92, fy, label(21, theme::text));
    g_.text(humanPlaytime(f.minutes), fx + 92, fy + 28, label(17, theme::faint, false));
    fy += 68;
  }
}

void HubPages::drawAchievements(float x, float y, float w) {
  const int n = static_cast<int>(game_.achievements.size());
  if (!n) return empty("No achievements", "This game doesn't have any yet.", x, y, w);
  const float rh = 92;
  const int fit = static_cast<int>((kBottom - y) / rh);
  const int first = std::max(0, std::min(achSel_ - fit / 2, n - fit));
  for (int i = first; i < n && i < first + fit; ++i) {
    const hub::Achievement& a = game_.achievements[i];
    const bool got = !a.unlockedAt.empty();
    const float ry = y + (i - first) * rh, h = rh - 10;
    card(g_, x, ry, w, h, 24, gContent_ && i == achSel_);
    g_.circle(x + 50, ry + h / 2, 27, got ? Color(255, 154, 102, 41) : Color(247, 241, 236, 15));
    ui::icon(g_, got ? ui::Icon::Trophy : ui::Icon::Lock, x + 50, ry + h / 2, 26, got ? theme::ember : theme::faint);
    g_.text(g_.ellipsize(a.name, label(22, theme::text), w - 420), x + 96, ry + 13, label(22, got ? theme::text : theme::dim));
    g_.text(g_.ellipsize(a.desc, label(18, theme::dim, false), w - 420), x + 96, ry + 44, label(18, theme::dim, false));
    char b[40];
    std::snprintf(b, sizeof b, "%.0f%% of players", a.rarity);
    g_.text(b, x + w - 28, ry + 15, label(18, theme::text, true, Align::Right));
    g_.text(got ? hub::dateText(a.unlockedAt) : "Locked", x + w - 28, ry + 45, label(17, theme::faint, false, Align::Right));
  }
}

void HubPages::drawBoards(float x, float y, float w, double now) {
  if (game_.boards.empty()) return empty("No leaderboards", "This game doesn't keep score yet.", x, y, w);
  const hub::BoardInfo& b = game_.boards[board_];
  ui::Option o;
  o.kind = ui::Option::Choice;
  o.label = "Leaderboard";
  o.text = b.name;
  o.atStart = board_ == 0;
  o.atEnd = board_ + 1 >= static_cast<int>(game_.boards.size());
  ui::option(g_, o, x, y, w, gContent_ && boardRow_ == 0);
  y += o.height();
  o.label = "Show";
  o.text = friendsOnly_ ? "Friends" : "Everyone";
  o.atStart = !friendsOnly_;
  o.atEnd = friendsOnly_;
  ui::option(g_, o, x, y, w, gContent_ && boardRow_ == 1);
  y += o.height() + 6;
  if (scoresBusy_) return ui::spinner(g_, x + w / 2, y + 140, 18, now);
  if (scores_.entries.empty()) return empty("No scores yet", friendsOnly_ ? "None of your friends are on this board." : "Be the first.", x, y, w);
  if (b.hasMine || scores_.myRank) {
    std::string me = scores_.myRank ? "You are number " + std::to_string(scores_.myRank) : "Your best";
    if (b.hasMine) me += ", with " + hub::scoreText(b.mine, b.timeMs);
    g_.text(g_.ellipsize(me, label(20, theme::ember), w - 16), x + 8, y + 2, label(20, theme::ember));
    y += 40;
  }
  const float rh = 66;
  const int n = static_cast<int>(scores_.entries.size()), fit = std::max(1, static_cast<int>((kBottom - y) / rh));
  const int first = std::max(0, std::min(boardTop_, n - fit));
  const int shown = std::min(fit, n - first);
  card(g_, x, y, w, shown * rh, 28, gContent_ && boardRow_ == 2);
  for (int i = 0; i < shown; ++i) {
    const hub::Score& s = scores_.entries[first + i];
    const float ry = y + i * rh, ty = ry + (rh - g_.measure("A", label(22, theme::text)).y) / 2;
    const bool mine = scores_.myRank && s.rank == scores_.myRank;
    if (mine) g_.rrect(x + 8, ry + 5, w - 16, rh - 10, 20, theme::magma.alpha(0.16f));
    if (i) g_.rect(x + 28, ry, w - 56, 1, theme::line.alpha(0.6f));
    g_.text(std::to_string(s.rank), x + 84, ty, label(22, s.rank <= 3 ? theme::ember : theme::faint, true, Align::Right));
    g_.text(g_.ellipsize(s.gamertag, label(22, theme::text), w - 420), x + 120, ty, label(22, theme::text, mine));
    g_.text(hub::scoreText(s.value, b.timeMs), x + w - 34, ty, label(22, theme::text, true, Align::Right));
  }
}

void HubPages::drawNotes(float x, float y, float w, double now) {
  if (!relLoaded_) return ui::spinner(g_, x + w / 2, y + 200, 18, now);
  if (releases_.empty()) return empty("No release notes", "The developer hasn't published any yet.", x, y, w);
  const hub::Release& r = releases_[rel_];
  ui::Option o;
  o.kind = ui::Option::Choice;
  o.label = "Version " + r.version + (r.latest ? ", latest" : "");
  o.sub = hub::dateText(r.releasedAt);
  o.text = std::to_string(rel_ + 1) + " of " + std::to_string(releases_.size());
  o.atStart = rel_ == 0;
  o.atEnd = rel_ + 1 >= static_cast<int>(releases_.size());
  ui::option(g_, o, x, y, w, gContent_);
  y += o.height() + 6;
  const float ph = kBottom - y;
  card(g_, x, y, w, ph, 32);
  float ty = y + 30;
  const float bottom = y + ph - 28;
  if (!r.title.empty()) {
    g_.text(g_.ellipsize(r.title, label(30, theme::text), w - 72), x + 36, ty, label(30, theme::text));
    ty += 56;
  }
  noteMore_ = false;
  if (notesBusy_) return ui::spinner(g_, x + w / 2, ty + 120, 16, now);
  if (notes_.empty()) {
    g_.text("No notes for this version.", x + 36, ty, label(21, theme::dim, false));
    return;
  }
  for (int i = noteTop_; i < static_cast<int>(notes_.size()); ++i) {
    const hub::NoteLine& l = notes_[i];
    const bool h = l.kind == hub::NoteLine::Heading, bl = l.kind == hub::NoteLine::Bullet;
    TextStyle t = h ? label(23, theme::ember) : label(21, Color(217, 206, 198), false);
    t.wrap = w - 72 - (bl ? 30 : 0);
    t.lineHeight = 1.3f;
    const float hh = g_.measure(l.text, t).y;
    if (h && i > noteTop_) ty += 12;
    if (ty + hh > bottom) { noteMore_ = true; break; }
    if (bl) g_.circle(x + 44, ty + 14, 4, theme::magma);
    g_.text(l.text, x + 36 + (bl ? 30 : 0), ty, t);
    ty += hh + 10;
  }
  if (noteMore_) g_.vgrad(x + 4, y + ph - 60, w - 8, 30, Color(26, 20, 17, 0), Color(26, 20, 17, 200));
}

void HubPages::drawServers(float x, float y, float w, double now) {
  if (!serversLoaded_) return ui::spinner(g_, x + w / 2, y + 200, 18, now);
  const int n = static_cast<int>(servers_.servers.size());
  if (!n) return empty("No servers right now", "Dedicated servers for this game show up here while they're running.", x, y, w);
  g_.text(std::to_string(servers_.total) + (servers_.total == 1 ? " server online" : " servers online"), x + 8, y, label(20, theme::dim));
  y += 42;
  const float rh = 92;
  const int fit = static_cast<int>((kBottom - y) / rh), first = std::max(0, std::min(serverSel_ - fit / 2, n - fit));
  for (int i = first; i < n && i < first + fit; ++i) {
    const hub::Server& s = servers_.servers[i];
    const float ry = y + (i - first) * rh, h = rh - 10;
    card(g_, x, ry, w, h, 24, gContent_ && i == serverSel_);
    ui::icon(g_, ui::Icon::Server, x + 48, ry + h / 2, 30, s.full ? theme::faint : theme::ok);
    g_.text(g_.ellipsize(s.name, label(22, theme::text), w - 420), x + 90, ry + 13, label(22, theme::text));
    g_.text(s.version.empty() ? "" : "Version " + s.version, x + 90, ry + 44, label(17, theme::faint, false));
    g_.text(std::to_string(s.players) + " of " + std::to_string(s.maxPlayers) + " players", x + w - 30, ry + 13, label(20, theme::text, true, Align::Right));
    g_.text(s.full ? "Full" : "Open", x + w - 30, ry + 44, label(17, s.full ? theme::warn : theme::ok, true, Align::Right));
  }
}

// ---- store --------------------------------------------------------------------------------------------

void HubPages::openStore() {
  push(View::Store);
  loadStore();
}

void HubPages::loadStore() {
  if (demo_ || storeBusy_ || (storeLoaded_ && nowSeconds() - storeAt_ < 120)) return;
  storeBusy_ = true;
  get("/api/store/products", [this](const std::string& b) {
    storeBusy_ = false;
    storeLoaded_ = true;
    storeMissing_ = false;
    storeAt_ = nowSeconds();
    products_ = hub::parseProducts(b, api_.base());
    filterStore();
  }, [this](int status) {
    storeBusy_ = false;
    storeMissing_ = status == 404;
    storeLoaded_ = storeMissing_ || !products_.empty();
    if (!storeMissing_ && status != 401) h_.toast("CAN'T REACH THE STORE RIGHT NOW", theme::warn);
  });
}

bool HubPages::owned(const hub::Product& p) const { return h_.game(p.gameSlug.empty() ? p.slug : p.gameSlug) != nullptr; }

void HubPages::filterStore() {
  shown_.clear();
  const std::string q = upper(search_);
  for (size_t i = 0; i < products_.size(); ++i) {
    const hub::Product& p = products_[i];
    bool ok = chip_ == 0 || chip_ == kSearchChip || (chip_ == 1 && p.claimable()) || (chip_ == 2 && p.salePct > 0) || (chip_ == 3 && p.browser) || (chip_ == 4 && p.soon);
    if (ok && !q.empty()) {
      std::string hay = p.title + " " + p.genre + " " + p.dev;
      for (auto& t : p.tags) hay += " " + t;
      ok = upper(hay).find(q) != std::string::npos;
    }
    if (ok) shown_.push_back(static_cast<int>(i));
  }
  cell_ = std::max(0, std::min(cell_, static_cast<int>(shown_.size()) - 1));
}

bool HubPages::handleStore(Action a) {
  const int n = static_cast<int>(shown_.size());
  if (storeMissing_) return false;
  if (!n) chipFocus_ = true;
  if (chipFocus_) {
    if (a == Action::Left || a == Action::Right) {
      if (step(chip_, a == Action::Right ? 1 : -1, kChips)) { cell_ = 0; filterStore(); h_.tick(); }
    } else if (a == Action::Down && n) {
      chipFocus_ = false;
      h_.tick();
    } else if (a == Action::Accept) {
      if (chip_ == kSearchChip)
        h_.text("Search the store", search_, 40, [this](const std::string& s) {
          search_ = trim(s);
          cell_ = 0;
          filterStore();
          chipFocus_ = shown_.empty();
        });
      else if (n) { chipFocus_ = false; h_.tick(); }
    }
    return false;
  }
  if (a == Action::Up && cell_ < kCols) { chipFocus_ = true; h_.tick(); return false; }
  int d = 0;
  if (a == Action::Left && cell_ % kCols) d = -1;
  else if (a == Action::Right && cell_ % kCols != kCols - 1) d = 1;
  else if (a == Action::Up) d = -kCols;
  else if (a == Action::Down && cell_ / kCols < (n - 1) / kCols) d = std::min(kCols, n - 1 - cell_);
  if (d && cell_ + d >= 0 && cell_ + d < n) { cell_ += d; h_.tick(); }
  if (a == Action::Accept && cell_ < n) openProduct(products_[shown_[cell_]]);
  return false;
}

void HubPages::drawStore(double now) {
  const float W = g_.W();
  if (!storeLoaded_) {
    if (storeBusy_) ui::spinner(g_, W / 2, 420, 22, now);
    else empty("The store isn't available", "Check your connection and open it again.", kX, 200, W - 2 * kX);
    return;
  }
  if (storeMissing_) {  // a Hub without the catalogue API: hand over to the player's phone
    g_.text("Visit the store on your phone", W / 2, 220, label(40, theme::text, true, Align::Center));
    ui::qr(g_, productUrl(""), W / 2 - 190, 310, 380);
    g_.text(productUrl(""), W / 2, 720, label(22, theme::ember, false, Align::Center));
    g_.text("Games you add there show up in your library here.", W / 2, 766, label(20, theme::dim, false, Align::Center));
    return;
  }
  float x = kX;
  for (int i = 0; i < kChips; ++i) {
    const bool on = chip_ == i;
    std::string l = i < kNFilters ? kFilters[i] : search_.empty() ? "Search" : "\"" + search_ + "\"";
    TextStyle t = label(20, on ? Color(22, 15, 11) : theme::dim, on);
    l = g_.ellipsize(l, t, 280);
    const float tw = g_.measure(l, t).x, bw = tw + 48 + (i == kSearchChip ? 30 : 0);
    g_.rrect(x, kTop, bw, 50, 25, on ? theme::text : Color(28, 22, 19, 175));
    if (!on) g_.rrectLine(x, kTop, bw, 50, 25, 1.2f, theme::line);
    if (on && chipFocus_) ui::focusRing(g_, x, kTop, bw, 50, 25);
    float tx = x + 24;
    if (i == kSearchChip) { ui::icon(g_, ui::Icon::Search, tx + 8, kTop + 25, 20, t.color); tx += 30; }
    g_.text(l, tx, kTop + 25 - g_.measure(l, t).y / 2, t);
    x += bw + 12;
  }
  const int n = static_cast<int>(shown_.size());
  if (!n) return empty("Nothing here", search_.empty() ? "Try another filter." : "No game matches your search.", kX, 200, W - 2 * kX);
  const float gap = 22, cw = (W - 2 * kX - (kCols - 1) * gap) / kCols, ah = cw * 9 / 16, ch = ah + 104, y0 = kTop + 78;
  const float view = kBottom + 40 - y0;
  const int rows = std::max(1, static_cast<int>((view + gap) / (ch + gap))), total = (n + kCols - 1) / kCols;
  const int first = std::max(0, std::min(cell_ / kCols - (rows - 1), total - rows));
  for (int i = first * kCols; i < n && i < (first + rows) * kCols; ++i) {
    const hub::Product& p = products_[shown_[i]];
    const float cx = kX + (i % kCols) * (cw + gap), cy = y0 + (i / kCols - first) * (ch + gap);
    card(g_, cx, cy, cw, ch, 26, !chipFocus_ && i == cell_);
    artOrPlaceholder(p.art.empty() ? p.hero : p.art, p.title, cx + 8, cy + 8, cw - 16, ah - 8, 20, now, 300);
    g_.text(g_.ellipsize(p.title, label(22, theme::text), cw - 40), cx + 20, cy + ah + 14, label(22, theme::text));
    const bool mine = owned(p);
    const std::string price = mine ? "In your library" : hub::priceText(p);
    g_.text(price, cx + 20, cy + ah + 50, label(20, mine ? theme::ok : p.soon || !p.forSale ? theme::faint : theme::ember));
    if (!mine && p.salePct > 0) {
      const std::string s = "-" + std::to_string(p.salePct) + "%";
      const TextStyle t = label(17, Color(26, 14, 8));
      const float sw = g_.measure(s, t).x + 22;
      g_.rrect(cx + cw - 20 - sw, cy + ah + 48, sw, 30, 15, theme::ok);
      g_.text(s, cx + cw - 20 - sw + 11, cy + ah + 63 - g_.measure(s, t).y / 2, t);
    }
  }
  if (first + rows < total) g_.text(std::to_string(n) + " games", W - kX, kTop + 14, label(18, theme::faint, false, Align::Right));
}

void HubPages::openProduct(const hub::Product& p) {
  prod_ = p;
  page_ = {};
  buying_ = claiming_ = false;
  push(View::Product);
  h_.tick();
  if (demo_) {
    page_.ok = true;
    page_.product = p;
    page_.about = p.blurb + " Every run is a little different, every ending is a little louder, and the whole thing is best played with the lights down and someone to blame on the sofa next to you.";
    page_.features = {"Controller support", "Cloud saves", "Achievements"};
    page_.version = "1.2.0, 640 MB download";
    return;
  }
  pageBusy_ = true;
  get("/api/store/products/" + urlEncode(p.slug), [this, slug = p.slug](const std::string& b) {
    if (prod_.slug != slug) return;
    pageBusy_ = false;
    page_ = hub::parseProduct(b, api_.base());
  }, [this](int) { pageBusy_ = false; });
}

bool HubPages::handleProduct(Action a) {
  if (a != Action::Accept) return false;
  const std::string slug = prod_.gameSlug.empty() ? prod_.slug : prod_.gameSlug;
  if (owned(prod_)) {
    openGame(slug);
    return false;
  }
  if (prod_.claimable()) {
    if (claiming_) return false;
    if (demo_) { h_.toast("DEMO: WOULD ADD " + upper(prod_.title), theme::ok); return false; }
    claiming_ = true;
    pool_.run<Result<std::string>>(
        main_, [this, s = prod_.slug] { return api_.request("POST", "/api/store/claim", json{{"slug", s}}.dump()); },
        [this, t = prod_.title](Result<std::string> r) {
          claiming_ = false;
          if (r.unauthorized()) return h_.unauthorized();
          if (!r.ok) return h_.toast(upper(r.error), theme::err);
          h_.toast(upper(t) + " IS IN YOUR LIBRARY", theme::ok);
          h_.refreshLibrary();
        });
    return false;
  }
  if (prod_.purchasable || prod_.soon) {
    buying_ = true;
    buyPoll_ = nowSeconds();
    h_.tick();
  }
  return false;
}

// Buying happens on the website, on the player's own phone: the console never sees a card number.
void HubPages::drawBuy(double now) {
  const float W = g_.W(), pw = 1040, ph = 560, px = W / 2 - pw / 2, py = 240;
  g_.rect(0, 0, W, g_.H(), Color(4, 3, 3, 190));
  g_.lintOcclude();
  g_.rrect(px, py, pw, ph, 36, Color(22, 17, 15, 250));
  g_.rrectLine(px, py, pw, ph, 36, 1.5f, theme::line);
  ui::qr(g_, productUrl(prod_.slug), px + 60, py + 90, 380);
  const float tx = px + 500, tw = pw - 560;
  TextStyle h = label(34, theme::text);
  h.wrap = tw;
  g_.text(prod_.soon ? "Follow it on your phone" : "Finish on your phone", tx, py + 90, h);
  TextStyle b = label(21, theme::dim, false);
  b.wrap = tw;
  b.lineHeight = 1.4f;
  g_.text(prod_.soon ? "Scan the code to add " + prod_.title + " to your wishlist." :
                       "Scan the code to buy " + prod_.title + " for " + hub::priceText(prod_) + ". Sign in with the same Zonto account and it appears here by itself.",
          tx, py + 150, b);
  if (!prod_.soon) {
    ui::spinner(g_, tx + 12, py + 420, 10, now);
    g_.text("Waiting for your purchase", tx + 38, py + 408, label(20, theme::ember));
  }
  g_.text("Press Back to return to the store.", tx, py + 452, label(18, theme::faint, false));
  if (!prod_.soon && !demo_) {
    if (owned(prod_)) {
      buying_ = false;
      h_.toast(upper(prod_.title) + " IS IN YOUR LIBRARY", theme::ok);
    } else if (now - buyPoll_ > 8) {
      buyPoll_ = now;
      h_.refreshLibrary();
    }
  }
}

void HubPages::drawProduct(double now) {
  const float W = g_.W(), lw = 760, x = kX;
  const hub::Product& p = prod_;
  float y = kTop;
  artOrPlaceholder(p.hero.empty() ? p.art : p.hero, p.title, x, y, lw, 428, 34, now, 720);
  y += 428 + 26;
  const bool mine = owned(p);
  std::string act = mine ? "View in your library" : claiming_ ? "Adding" : p.claimable() ? "Add to library" : p.purchasable ? "Buy for " + hub::priceText(p) : p.soon ? "Wishlist on your phone" : "Not for sale";
  pillButton(g_, act, x, y, lw, 76, mine || p.claimable() || p.purchasable || p.soon, true);
  y += 76 + 24;
  if (!mine) {
    g_.text(hub::priceText(p), x + 8, y, label(30, theme::ember));
    if (p.salePct > 0) {
      char was[40];
      std::snprintf(was, sizeof was, "%d%% off, was \xC2\xA3%.2f", p.salePct, p.price);
      g_.text(was, x + 8 + g_.measure(hub::priceText(p), label(30, theme::ember)).x + 22, y + 9, label(20, theme::dim, false));
    }
  } else {
    g_.text("In your library", x + 8, y, label(26, theme::ok));
  }

  const float rx = x + lw + 40, rw = W - kX - rx;
  card(g_, rx, kTop, rw, kBottom - kTop, 34);
  float ty = kTop + 38;
  TextStyle ts = label(46, theme::text);
  while (ts.size > 30 && g_.measure(p.title, ts).x > rw - 80) ts.size -= 2;
  g_.text(g_.ellipsize(p.title, ts, rw - 80), rx + 40, ty, ts);
  ty += 68;
  std::string by = p.genre;
  if (!p.dev.empty()) by += (by.empty() ? "" : "  \xC2\xB7  ") + p.dev;
  if (!p.release.empty()) by += (by.empty() ? "" : "  \xC2\xB7  ") + p.release;
  g_.text(g_.ellipsize(by, label(20, theme::dim, false), rw - 80), rx + 40, ty, label(20, theme::dim, false));
  ty += 50;
  if (pageBusy_) return ui::spinner(g_, rx + rw / 2, ty + 120, 16, now);
  const float bottom = kBottom - 34;
  auto para = [&](const std::string& s, const TextStyle& base, float indent, float after) {
    if (s.empty()) return;
    TextStyle t = base;
    t.wrap = rw - 80 - indent;
    t.lineHeight = 1.35f;
    const float h = g_.measure(s, t).y;
    if (ty + h > bottom) { ty = bottom + 1; return; }
    if (indent > 0) g_.circle(rx + 48, ty + 14, 4, theme::magma);
    g_.text(s, rx + 40 + indent, ty, t);
    ty += h + after;
  };
  const TextStyle body = label(21, Color(217, 206, 198), false);
  para(page_.about.empty() ? p.blurb : page_.about, body, 0, 22);
  for (auto& s : page_.sections) {
    para(s.first, label(23, theme::text), 0, 6);
    para(s.second, body, 0, 18);
  }
  for (auto& b : page_.bullets) para(b, body, 30, 8);
  if (!page_.features.empty()) {
    ty += 12;
    para("Features", label(23, theme::text), 0, 8);
    for (auto& f : page_.features) para(f, body, 30, 6);
  }
  if (!page_.version.empty()) { ty += 12; para(page_.version, label(18, theme::faint, false), 0, 6); }
  para(page_.pegi, label(18, theme::faint, false), 0, 0);
}

// ---- apps -----------------------------------------------------------------------------------------

void HubPages::openApps(const std::string& slug) {
  push(View::Apps);
  appBtn_ = -1;
  if (slug.empty()) return;
  const std::vector<AppCard> apps = h_.apps();
  for (size_t i = 0; i < apps.size(); ++i)
    if (apps[i].slug == slug) appSel_ = static_cast<int>(i);
}

bool HubPages::handleApps(Action a) {
  const std::vector<AppCard> apps = h_.apps();
  const int n = static_cast<int>(apps.size());
  if (!n) return false;
  appSel_ = std::min(appSel_, n - 1);
  const AppCard& app = apps[static_cast<size_t>(appSel_)];
  const int buttons = app.builtIn ? 1 : 2;
  appBtn_ = std::min(appBtn_, buttons - 1);
  switch (a) {
    case Action::Up:
    case Action::Down:
      if (appBtn_ < 0 && step(appSel_, a == Action::Down ? 1 : -1, n)) h_.tick();
      break;
    case Action::Right:
      if (appBtn_ + 1 < buttons) { ++appBtn_; h_.tick(); }
      break;
    case Action::Left:
      if (appBtn_ >= 0) { --appBtn_; h_.tick(); }
      break;
    case Action::Accept:
      if (appBtn_ == 1) h_.appMenu(app.slug);
      else h_.runPrimary(app.slug);
      break;
    case Action::X:
      if (!app.builtIn) h_.appMenu(app.slug);
      break;
    default: break;
  }
  return false;
}

void HubPages::drawApps(double now) {
  const float W = g_.W(), lw = 640, rowH = 100;
  const std::vector<AppCard> apps = h_.apps();
  const int n = static_cast<int>(apps.size());
  if (!n) return;
  const int sel = std::min(appSel_, n - 1);

  // The list.
  const int rows = static_cast<int>((kBottom + 20 - kTop) / rowH), first = std::max(0, std::min(sel - rows / 2, n - rows));
  float y = kTop;
  for (int i = first; i < n && i < first + rows; ++i, y += rowH) {
    const AppCard& a = apps[static_cast<size_t>(i)];
    const bool on = i == sel;
    const float h = rowH - 10;
    if (on) card(g_, kX, y, lw, h, 24, appBtn_ < 0);
    artOrPlaceholder(a.artUrl, a.name, kX + 14, y + 13, 64, 64, 15, now, 128);
    std::string st = a.tagline;
    Color sc = theme::dim;
    if (auto j = inst_.job(a.slug); j && j->active()) {
      const int pct = static_cast<int>(j->fraction() * 100);
      st = sentenceCase(j->phaseLabel()) + (j->phase.load() == InstallJob::Downloading ? ", " + std::to_string(pct) + "%" : "");
      sc = theme::ember;
    } else if (a.update) { st = "Update ready"; sc = theme::ember; }
    else if (a.builtIn || a.installed) { st = "Installed"; sc = theme::ok; }
    else if (!a.unsupported.empty()) { st = "Not on this device"; sc = theme::faint; }
    const TextStyle name = label(24, theme::text), sub = label(18, sc, false);
    g_.text(g_.ellipsize(a.name, name, lw - 130), kX + 100, y + 17, name);
    g_.text(g_.ellipsize(st, sub, lw - 130), kX + 100, y + 50, sub);
  }

  // The chosen one.
  const AppCard& a = apps[static_cast<size_t>(sel)];
  const float x = kX + lw + 40, w = W - kX - x, in = x + 48, iw = w - 96;
  card(g_, x, kTop, w, kBottom - kTop, 34);
  g_.glow(x + w - 240, kTop + 200, 320, 240, a.accent.alpha(0.12f));
  artOrPlaceholder(a.artUrl, a.name, in, kTop + 48, 176, 176, 38, now, 512);
  TextStyle ts = label(50, theme::text);
  while (ts.size > 30 && g_.measure(a.name, ts).x > iw - 212) ts.size -= 2;
  g_.text(a.name, in + 212, kTop + 74, ts);
  TextStyle tag = label(23, theme::dim, false);
  tag.wrap = iw - 212;
  g_.text(a.tagline, in + 212, kTop + 142, tag);

  float ty = kTop + 262;
  TextStyle body = label(22, Color(217, 206, 198), false);
  body.wrap = iw;
  body.lineHeight = 1.38f;
  g_.text(a.blurb, in, ty, body);
  ty += g_.measure(a.blurb, body).y + 24;
  std::string fact;
  Color fc = theme::faint;
  if (!a.unsupported.empty() && !a.installed) { fact = a.unsupported; fc = theme::warn; }
  else if (a.builtIn) fact = "Part of Volcano OS";
  else if (a.installed) fact = a.version.empty() ? "On Home" : "On Home, " + a.version;
  else fact = a.approxBytes ? "About " + humanBytes(a.approxBytes) + " to download" : "Nothing to download";
  g_.text(fact, in, ty, label(20, fc, false));

  // Buttons, and progress in their place.
  const float by = kBottom - 214, bh = 76;
  const auto job = inst_.job(a.slug);
  const bool busy = job && job->active();
  const float optX = in + 400 + 22;
  if (busy) {
    const bool queued = job->phase.load() == InstallJob::Queued;
    std::string st = queued ? "Waiting its turn" : sentenceCase(job->phaseLabel());
    if (job->phase.load() == InstallJob::Downloading) st += ", " + humanBytes(job->done.load()) + " of " + humanBytes(job->total.load());
    g_.text(g_.ellipsize(st, label(21, theme::ember), 400), in, by + 8, label(21, theme::ember));
    ui::progressBar(g_, in, by + 50, 400, 10, queued ? 0 : job->fraction(), theme::magma, Color(247, 241, 236, 36));
    if (appBtn_ == 0) ui::focusRing(g_, in - 10, by, 420, bh, 22);
  } else {
    const auto p = h_.primary(a.slug);
    pillButton(g_, sentenceCase(p.first), in, by, 400, bh, p.second, appBtn_ == 0);
  }
  if (!a.builtIn) {
    ui::glass(g_, optX, by, bh, bh, bh / 2);
    if (appBtn_ == 1) ui::focusRing(g_, optX, by, bh, bh, bh / 2);
    for (int i = -1; i <= 1; ++i) g_.circle(optX + bh / 2 + i * 11, by + bh / 2, 3, theme::text);
  }
  TextStyle cs = label(17, theme::faint, false);
  cs.wrap = iw;
  cs.lineHeight = 1.3f;
  g_.text(a.credit, in, kBottom - 108, cs);
}

// ---- inbox ------------------------------------------------------------------------------------------------

void HubPages::openInbox() {
  push(View::Inbox);
  inSel_ = 0;
  pollInbox({});
}

void HubPages::pollInbox(std::function<void(const hub::Invite&)> onNew) {
  if (demo_ || inboxBusy_ || !api_.hasToken()) return;
  inboxBusy_ = true;
  struct Both { Result<std::string> inv, req; };
  pool_.run<Both>(
      main_, [this] { return Both{api_.request("GET", "/api/invites"), api_.request("GET", "/api/friends/requests")}; },
      [this, onNew](Both b) {
        inboxBusy_ = false;
        if (!api_.hasToken()) return;  // signed out meanwhile
        if (b.inv.ok) {
          invites_ = hub::parseInvites(b.inv.value);
          for (auto& i : invites_)
            if (known_.insert(i.id).second && inboxPrimed_ && onNew) onNew(i);
          inboxPrimed_ = true;  // what was already waiting at sign-in is a badge, not a pop-up
        }
        if (b.req.ok) requests_ = hub::parseRequests(b.req.value);
        h_.inboxCount(static_cast<int>(invites_.size() + requests_.size()));
      });
}

std::vector<HubPages::InRow> HubPages::inboxRows() const {
  std::vector<InRow> r;
  if (!invites_.empty()) r.push_back({InRow::Header, 0});
  for (size_t i = 0; i < invites_.size(); ++i) r.push_back({InRow::Invite, static_cast<int>(i)});
  if (!requests_.empty()) r.push_back({InRow::Header, 1});
  for (size_t i = 0; i < requests_.size(); ++i) r.push_back({InRow::Request, static_cast<int>(i)});
  const auto& n = h_.notifications();
  if (!n.empty()) r.push_back({InRow::Header, 2});
  for (int i = static_cast<int>(n.size()) - 1; i >= 0; --i) r.push_back({InRow::Note, i});
  return r;
}

void HubPages::acceptInvite(const hub::Invite& i) {
  auto drop = [this, id = i.id] {
    invites_.erase(std::remove_if(invites_.begin(), invites_.end(), [&](const hub::Invite& x) { return x.id == id; }), invites_.end());
    h_.inboxCount(static_cast<int>(invites_.size() + requests_.size()));
  };
  if (demo_) return drop(), h_.toast("DEMO: WOULD JOIN " + upper(i.from), theme::ok);
  pool_.run<Result<std::string>>(
      main_, [this, id = i.id] { return api_.request("POST", "/api/invites/" + std::to_string(id), "{}"); },
      [this, drop, i](Result<std::string> r) {
        if (!r.ok) {
          if (r.status == 404) drop();
          return h_.toast(r.status == 404 ? "THAT INVITE HAS EXPIRED" : upper(r.error), theme::err);
        }
        drop();
        hub::AcceptedInvite acc = hub::parseAccepted(r.value);
        if (acc.slug.empty()) { acc.slug = i.slug; acc.game = i.game; }
        h_.playInvite(acc);
      });
}

void HubPages::answerRequest(const hub::FriendRequest& q, bool accept) {
  auto drop = [this, id = q.id] {
    requests_.erase(std::remove_if(requests_.begin(), requests_.end(), [&](const hub::FriendRequest& x) { return x.id == id; }), requests_.end());
    h_.inboxCount(static_cast<int>(invites_.size() + requests_.size()));
  };
  if (demo_) return drop();
  pool_.run<Result<std::string>>(
      main_, [this, id = q.id, accept] { return api_.request(accept ? "POST" : "DELETE", "/api/friends/requests/" + std::to_string(id)); },
      [this, drop, q, accept](Result<std::string> r) {
        if (!r.ok) return h_.toast(upper(r.error), theme::err);
        drop();
        h_.toast(accept ? "YOU AND " + upper(q.gamertag) + " ARE NOW FRIENDS" : "REQUEST DECLINED", accept ? theme::ok : theme::dim);
      });
}

bool HubPages::handleInbox(Action a) {
  const std::vector<InRow> rows = inboxRows();
  const int n = static_cast<int>(rows.size());
  auto ok = [&](int i) { return i >= 0 && i < n && rows[i].kind != InRow::Header; };
  if (!n) return false;
  inSel_ = std::min(inSel_, n - 1);
  while (inSel_ < n - 1 && !ok(inSel_)) ++inSel_;
  if (a == Action::Up || a == Action::Down) {
    const int d = a == Action::Down ? 1 : -1;
    int s = inSel_ + d;
    while (s >= 0 && s < n && !ok(s)) s += d;
    if (ok(s)) { inSel_ = s; h_.tick(); }
  } else if (a == Action::Accept && ok(inSel_)) {
    const InRow r = rows[inSel_];
    if (r.kind == InRow::Invite) {
      const hub::Invite i = invites_[r.idx];
      h_.menu(i.from + " invited you to " + i.game, {{"Join", "Starts the game and takes you to them"}, {"Decline", "", true, true}}, [this, i](int c) {
        if (c == 0) return acceptInvite(i);
        invites_.erase(std::remove_if(invites_.begin(), invites_.end(), [&](const hub::Invite& x) { return x.id == i.id; }), invites_.end());
        h_.inboxCount(static_cast<int>(invites_.size() + requests_.size()));
        if (!demo_) pool_.submit([this, id = i.id] { api_.request("DELETE", "/api/invites/" + std::to_string(id)); });
      });
    } else if (r.kind == InRow::Request) {
      const hub::FriendRequest q = requests_[r.idx];
      h_.menu(q.gamertag + " wants to be friends", {{"Accept", ""}, {"Decline", "", true, true}}, [this, q](int c) { answerRequest(q, c == 0); });
    }
  }
  return false;
}

void HubPages::drawInbox(double now) {
  const float W = g_.W(), w = std::min(1300.f, W - 2 * kX), x = (W - w) / 2;
  const std::vector<InRow> rows = inboxRows();
  const int n = static_cast<int>(rows.size());
  if (!n) return empty("Nothing waiting for you", "Game invites, friend requests and messages from the console land here.", x, 200, w);
  int sel = std::min(inSel_, n - 1);
  while (sel < n - 1 && rows[sel].kind == InRow::Header) ++sel;
  std::vector<float> hs;
  for (auto& r : rows) hs.push_back(r.kind == InRow::Header ? 48.f : r.kind == InRow::Note ? 62.f : 92.f);
  int first = ui::windowStart(hs, sel, kBottom - kTop);
  if (first == 1) first = 0;
  float y = kTop;
  static const char* heads[] = {"Game invites", "Friend requests", "Earlier"};
  for (int i = first; i < n && y + hs[i] <= kBottom + 50; ++i) {
    const InRow& r = rows[i];
    const bool on = i == sel;
    if (r.kind == InRow::Header) {
      g_.text(heads[r.idx], x + 8, y + 12, label(20, theme::dim));
    } else if (r.kind == InRow::Note) {
      const Notification& nt = h_.notifications()[r.idx];
      if (on) card(g_, x, y, w, hs[i] - 6, 20, true);
      g_.circle(x + 34, y + 28, 6, nt.color);
      const float ty = y + 28 - g_.measure("A", label(19, theme::text, false)).y / 2;
      g_.text(g_.ellipsize(nt.text, label(19, theme::text, false), w - 260), x + 58, ty, label(19, theme::text, false));
      g_.text(agoText(now - nt.at), x + w - 24, ty, label(17, theme::faint, false, Align::Right));
    } else {
      const bool inv = r.kind == InRow::Invite;
      const std::string who = inv ? invites_[r.idx].from : requests_[r.idx].gamertag;
      const float h = hs[i] - 10;
      card(g_, x, y, w, h, 24, on);
      ui::avatar(g_, x + 52, y + h / 2, 28, who, inv ? theme::magma : theme::ok);
      g_.text(g_.ellipsize(who, label(23, theme::text), w - 420), x + 100, y + 12, label(23, theme::text));
      g_.text(g_.ellipsize(inv ? "Invited you to play " + invites_[r.idx].game : "Wants to be friends", label(18, theme::dim, false), w - 420), x + 100, y + 45, label(18, theme::dim, false));
      g_.text(inv ? "Join or decline" : "Accept or decline", x + w - 30, y + h / 2 - 12, label(19, on ? theme::ember : theme::faint, true, Align::Right));
    }
    y += hs[i];
  }
}

// ---- downloads -----------------------------------------------------------------------------------------------

void HubPages::openDownloads() {
  push(View::Downloads);
  dlSel_ = 0;
}

std::vector<HubPages::DlRow> HubPages::downloadRows() const {
  std::vector<DlRow> r;
  const auto jobs = inst_.jobs();
  if (!jobs.empty()) r.push_back({DlRow::Header, "", "Downloading"});
  for (auto& j : jobs) r.push_back({DlRow::Job, j->slug, j->name});
  std::vector<const GameEntry*> ups = h_.updates();
  ups.erase(std::remove_if(ups.begin(), ups.end(), [&](const GameEntry* g) { return inst_.job(g->slug) != nullptr; }), ups.end());
  if (!ups.empty()) r.push_back({DlRow::Header, "", "Updates ready"});
  if (ups.size() > 1) r.push_back({DlRow::UpdateAll, "", "Update all"});
  for (auto* g : ups) r.push_back({DlRow::Update, g->slug, g->name});
  return r;
}

bool HubPages::handleDownloads(Action a) {
  const std::vector<DlRow> rows = downloadRows();
  const int n = static_cast<int>(rows.size());
  if (!n) return false;
  auto ok = [&](int i) { return i >= 0 && i < n && rows[i].kind != DlRow::Header; };
  dlSel_ = std::min(dlSel_, n - 1);
  while (dlSel_ < n - 1 && !ok(dlSel_)) ++dlSel_;
  if (a == Action::Up || a == Action::Down) {
    const int d = a == Action::Down ? 1 : -1;
    int s = dlSel_ + d;
    while (s >= 0 && s < n && !ok(s)) s += d;
    if (ok(s)) { dlSel_ = s; h_.tick(); }
  } else if (a == Action::Accept && ok(dlSel_)) {
    const DlRow r = rows[dlSel_];
    if (r.kind == DlRow::Job)
      h_.menu(r.name, {{"Cancel download", "What's downloaded so far is kept, so it can pick up again", true, true}}, [this, s = r.slug](int) { inst_.cancel(s); });
    else if (r.kind == DlRow::Update) h_.update(r.slug);
    else
      for (auto* g : h_.updates()) h_.update(g->slug);
  }
  return false;
}

void HubPages::drawDownloads(double now) {
  const float W = g_.W(), w = std::min(1300.f, W - 2 * kX), x = (W - w) / 2;
  const std::vector<DlRow> rows = downloadRows();
  const int n = static_cast<int>(rows.size());
  if (!n) return empty("Everything is up to date", "Installs and updates show their progress here.", x, 200, w);
  int sel = std::min(dlSel_, n - 1);
  while (sel < n - 1 && rows[sel].kind == DlRow::Header) ++sel;
  std::vector<float> hs;
  for (auto& r : rows) hs.push_back(r.kind == DlRow::Header ? 48.f : r.kind == DlRow::Job ? 128.f : 88.f);
  int first = ui::windowStart(hs, sel, kBottom - kTop);
  if (first == 1) first = 0;
  float y = kTop;
  for (int i = first; i < n && y + hs[i] <= kBottom + 50; ++i) {
    const DlRow& r = rows[i];
    const bool on = i == sel;
    if (r.kind == DlRow::Header) {
      g_.text(r.name, x + 8, y + 12, label(20, theme::dim));
    } else if (r.kind == DlRow::Job) {
      const float h = hs[i] - 10;
      card(g_, x, y, w, h, 26, on);
      if (auto j = inst_.job(r.slug)) {
        const bool queued = j->phase.load() == InstallJob::Queued;
        g_.text(g_.ellipsize(r.name, label(24, theme::text), w - 460), x + 34, y + 20, label(24, theme::text));
        std::string st = queued ? "Waiting its turn" : sentenceCase(j->phaseLabel());
        if (j->phase.load() == InstallJob::Downloading) st += ", " + humanBytes(j->done.load()) + " of " + humanBytes(j->total.load());
        g_.text(st, x + w - 34, y + 24, label(20, queued ? theme::faint : theme::ember, true, Align::Right));
        ui::progressBar(g_, x + 34, y + 78, w - 68, 10, queued ? 0 : j->fraction(), theme::magma, Color(247, 241, 236, 36));
      }
    } else {
      ui::Option o;
      o.label = r.name;
      if (r.kind == DlRow::Update)
        if (const GameEntry* g = h_.game(r.slug)) {
          const Installed* in = inst_.installed(r.slug);
          o.sub = "Version " + (in ? in->version + " to " : std::string()) + g->build.version;
          o.text = humanBytes(g->build.sizeBytes);
        }
      ui::option(g_, o, x, y, w, on);
    }
    y += hs[i];
  }
  (void)now;
}

// ---- shared ------------------------------------------------------------------------------------------------------

bool HubPages::handle(Action a) {
  if (a == Action::Home || a == Action::Start) {
    stack_.clear();
    buying_ = false;
    return true;
  }
  if (a == Action::Back) {
    if (buying_) { buying_ = false; h_.tick(); return false; }
    if (view() == View::Game && gContent_) { gContent_ = false; h_.tick(); return false; }
    if (view() == View::Store && !search_.empty()) { search_.clear(); filterStore(); chipFocus_ = true; h_.tick(); return false; }
    if (!stack_.empty()) stack_.pop_back();
    return stack_.empty();
  }
  if (buying_) return false;
  switch (view()) {
    case View::Game: return handleGame(a);
    case View::Store: return handleStore(a);
    case View::Product: return handleProduct(a);
    case View::Apps: return handleApps(a);
    case View::Inbox: return handleInbox(a);
    case View::Downloads: return handleDownloads(a);
  }
  return false;
}

void HubPages::draw(double now) {
  switch (view()) {
    case View::Game: drawGame(now); break;
    case View::Store: drawStore(now); break;
    case View::Product: drawProduct(now); break;
    case View::Apps: drawApps(now); break;
    case View::Inbox: drawInbox(now); break;
    case View::Downloads: drawDownloads(now); break;
  }
  if (buying_ && view() == View::Product) drawBuy(now);
}

void HubPages::loadDemo() {
  demo_ = true;
  slug_ = "carve-the-fate";
  game_.ok = true;
  game_.slug = slug_;
  game_.name = "Carve The Fate";
  game_.about = "A kingdom sank and nobody agreed whose fault it was. Hack down through its drowned streets one decision at a time, forge blades from whatever the tide leaves behind, and carve a little more of the map with every death.";
  game_.version = "1.4.0";
  game_.sizeGb = "1.2";
  game_.releasedAt = "2026-06-12T09:00:00Z";
  game_.minutesPlayed = 1830;
  game_.progressPct = 48;
  game_.chapter = 3;
  game_.chapters = 6;
  game_.achievements = {{"Dead Air", "Survive the first tide.", "2026-10-02T21:00:00Z", 71}, {"Forgemaster", "Forge a blade with three runes.", "2026-10-11T19:40:00Z", 34},
                        {"Tidebreaker", "Defeat the Drowned King.", "", 6}, {"Cartographer", "Reveal 90% of the map.", "", 3}, {"Dry Feet", "Clear a floor without touching the water.", "", 12}};
  game_.friends = {{"Marlowe", 2210}, {"ash_wednesday", 640}, {"Quill", 95}};
  game_.boards = {{"depth", "Deepest floor", false, true, 27400}, {"speed", "Fastest escape", true, true, 754321}};
  scores_.ok = true;
  scores_.myRank = 2;
  const char* names[] = {"Marlowe", "Nikorag", "ash_wednesday", "Quill", "dr.dumpling", "TheBigCheese", "saltmother", "op.wren", "nine_lanterns", "Vesper"};
  for (int i = 0; i < 10; ++i) scores_.entries.push_back({i + 1, names[i], "", 28770.0 - i * 1370});
  releases_ = {{"1.4.0", "Static and silence", "2026-12-20T10:00:00Z", true, true}, {"1.3.0", "Low tide", "2026-11-17T10:00:00Z", false, true}};
  relLoaded_ = true;
  notes_ = {{hub::NoteLine::Heading, "Highlights"}, {hub::NoteLine::Bullet, "The relay tower now remembers where you left the dial."}, {hub::NoteLine::Bullet, "New night cycle in chapter four."},
            {hub::NoteLine::Text, "Thanks for all the reports. Keep them coming."}, {hub::NoteLine::Heading, "Fixed"}, {hub::NoteLine::Bullet, "The radio no longer drops out after sleep."}};
  servers_.ok = true;
  servers_.servers = {{"a", "EU Rookies #1", "1.4.0", 5, 16, false}, {"b", "Late Night Divers", "1.4.0", 8, 8, true}, {"c", "Sunday Dads", "1.4.0", 2, 12, false}};
  servers_.total = 3;
  serversLoaded_ = true;
  auto mk = [](const char* slug, const char* title, const char* genre, double price, int sale, bool free, bool soon, bool web, const char* blurb) {
    hub::Product p;
    p.slug = p.gameSlug = slug;
    p.title = title;
    p.genre = genre;
    p.dev = "Zonto";
    p.price = price;
    p.salePct = sale;
    p.now = price * (100 - sale) / 100;
    p.free = free;
    p.soon = soon;
    p.browser = web;
    p.forSale = !soon;
    p.purchasable = !soon && price > 0;
    p.release = soon ? "2027" : "2026";
    p.blurb = blurb;
    return p;
  };
  products_ = {mk("ash-and-iron", "Ash & Iron", "Strategy", 9.99, 20, false, false, false, "Forge an army in the shadow of the mountain."),
               mk("ember-run", "Ember Run", "Arcade", 0, 0, true, false, true, "Outrun the eruption."),
               mk("carve-the-fate", "Carve The Fate", "Action", 14.99, 0, false, false, false, "Hack through a drowned kingdom."),
               mk("glass-orchard", "Glass Orchard", "Puzzle", 4.99, 50, false, false, false, "Grow a garden you can see through."),
               mk("peggy", "Peggy!", "Puzzle", 0, 0, true, false, true, "A very determined hedgehog."),
               mk("night-ferry", "Night Ferry", "Adventure", 7.99, 0, false, false, false, "One crossing, eleven passengers."),
               mk("hollow-choir", "Hollow Choir", "Horror", 0, 0, false, true, false, "They are nearly in tune."),
               mk("tiny-signals", "Tiny Signals", "Sim", 5.99, 0, false, false, true, "Run the smallest railway in the world.")};
  storeLoaded_ = true;
  filterStore();
  invites_ = {{1, "Marlowe", "fruit-heist", "Fruit Heist", "", ""}};
  requests_ = {{10, "TheBigCheese"}};
  h_.inboxCount(2);
}

void HubPages::demoScreen(const std::string& s) {
  if (s.rfind("game", 0) == 0) {
    openGame("carve-the-fate");
    const int t = s == "game-achievements" ? Achievements : s == "game-boards" ? Boards : s == "game-notes" ? Notes : s == "game-servers" ? Servers : Overview;
    gTab_ = t;
    gRail_ = t == Overview ? 0 : t + 1;
    gContent_ = t != Overview;
  } else if (s == "store") openStore();
  else if (s == "product" || s == "product-buy") {
    openStore();
    chipFocus_ = false;
    openProduct(products_[s == "product" ? 1 : 0]);
    buying_ = s == "product-buy";
  } else if (s == "inbox") openInbox();
  else if (s == "downloads") openDownloads();
}

}  // namespace vos
