#include "hub_data.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "json.hpp"
#include "util.hpp"

namespace vos::hub {

using nlohmann::json;

namespace {

std::string str(const json& j, const char* k) {
  if (!j.is_object()) return {};
  auto it = j.find(k);
  return (it != j.end() && it->is_string()) ? it->get<std::string>() : std::string();
}
double num(const json& j, const char* k, double d = 0) {
  if (!j.is_object()) return d;
  auto it = j.find(k);
  return (it != j.end() && it->is_number()) ? it->get<double>() : d;
}
int integer(const json& j, const char* k) {
  const double v = num(j, k);
  return v > 2e9 ? 2000000000 : v < -2e9 ? -2000000000 : static_cast<int>(v);
}
int64_t id(const json& j) {
  if (!j.is_object()) return 0;
  auto it = j.find("id");
  return (it != j.end() && it->is_number_integer()) ? it->get<int64_t>() : 0;
}
bool flag(const json& j, const char* k) {
  if (!j.is_object()) return false;
  auto it = j.find(k);
  return it != j.end() && it->is_boolean() && it->get<bool>();
}
const json& arr(const json& j, const char* k) {
  static const json empty = json::array();
  if (!j.is_object()) return empty;
  auto it = j.find(k);
  return (it != j.end() && it->is_array()) ? *it : empty;
}
const json& obj(const json& j, const char* k) {
  static const json empty = json::object();
  if (!j.is_object()) return empty;
  auto it = j.find(k);
  return (it != j.end() && it->is_object()) ? *it : empty;
}
json parse(const std::string& s) { return json::parse(s, nullptr, false); }

std::vector<std::string> strings(const json& a) {
  std::vector<std::string> out;
  for (auto& e : a)
    if (e.is_string() && !e.get<std::string>().empty()) out.push_back(e.get<std::string>());
  return out;
}

Product product(const json& e, const std::string& base) {
  Product p;
  auto url = [&](const char* k) {
    std::string u = str(e, k);
    return !u.empty() && u[0] == '/' ? base + u : u;
  };
  p.slug = str(e, "slug");
  p.title = str(e, "title");
  p.genre = str(e, "genre");
  p.dev = str(e, "dev");
  p.release = str(e, "release");
  p.blurb = str(e, "blurb");
  p.art = url("art");
  p.hero = url("hero");
  p.gameSlug = str(e, "gameSlug");
  p.tags = strings(arr(e, "tags"));
  p.price = num(e, "price");
  p.now = num(e, "now");
  p.salePct = integer(e, "salePct");
  p.free = flag(e, "free");
  p.soon = flag(e, "soon");
  p.browser = flag(e, "browser");
  p.forSale = flag(e, "forSale");
  p.purchasable = flag(e, "purchasable");
  p.isNew = flag(e, "isNew");
  p.earlyAccess = flag(e, "earlyAccess");
  return p;
}

// **bold**, `code`, [text](url) -> their text.
std::string inlineText(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    const char c = s[i];
    if (c == '\\' && i + 1 < s.size()) { out += s[++i]; continue; }
    if (c == '`') continue;
    if (c == '*' || (c == '_' && ((i + 1 < s.size() && s[i + 1] == '_') || (i && s[i - 1] == '_')))) continue;
    if (c == '!' && i + 1 < s.size() && s[i + 1] == '[') continue;
    if (c == '[') {
      size_t m = s.find("](", i);
      size_t e = m == std::string::npos ? m : s.find(')', m);
      if (e != std::string::npos) {
        out += inlineText(s.substr(i + 1, m - i - 1));
        i = e;
        continue;
      }
    }
    out += c;
  }
  return trim(out);
}

}  // namespace

std::string dateText(const std::string& iso) {
  static const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  if (iso.size() < 10 || iso[4] != '-' || iso[7] != '-') return {};
  const int m = std::atoi(iso.substr(5, 2).c_str()), d = std::atoi(iso.substr(8, 2).c_str());
  if (m < 1 || m > 12 || d < 1 || d > 31) return {};
  return std::to_string(d) + " " + months[m - 1] + " " + iso.substr(0, 4);
}

GameDetail parseGame(const std::string& body) {
  GameDetail g;
  const json j = parse(body);
  const json& x = obj(j, "game");
  g.slug = str(x, "slug");
  if (g.slug.empty()) return g;
  g.ok = true;
  g.name = str(x, "name");
  g.blurb = str(x, "blurb");
  g.about = str(x, "about");
  g.version = str(x, "version");
  g.sizeGb = str(x, "sizeGb");
  g.releasedAt = str(x, "releasedAt");
  g.chapters = integer(x, "chaptersTotal");
  const json& p = obj(j, "progress");
  g.minutesPlayed = integer(p, "minutesPlayed");
  g.progressPct = integer(p, "progressPct");
  g.chapter = integer(p, "currentChapter");
  for (auto& a : arr(j, "achievements")) g.achievements.push_back({str(a, "name"), str(a, "description"), str(a, "unlockedAt"), num(a, "rarityPct")});
  for (auto& f : arr(j, "friendsWhoPlay")) g.friends.push_back({str(f, "gamertag"), integer(f, "minutesPlayed")});
  for (auto& b : arr(j, "leaderboards")) {
    BoardInfo i;
    i.slug = str(b, "slug");
    if (i.slug.empty()) continue;
    i.name = str(b, "name");
    i.timeMs = str(b, "format") == "time";
    if (auto m = b.find("myValue"); m != b.end() && m->is_number()) { i.hasMine = true; i.mine = m->get<double>(); }
    g.boards.push_back(std::move(i));
  }
  return g;
}

Scores parseScores(const std::string& body) {
  Scores s;
  const json j = parse(body);
  if (!j.is_object() || !j.contains("entries")) return s;
  s.ok = true;
  s.myRank = integer(j, "myRank");
  for (auto& e : arr(j, "entries")) s.entries.push_back({integer(e, "rank"), str(e, "gamertag"), str(e, "updatedAt"), num(e, "value")});
  return s;
}

std::string scoreText(double v, bool timeMs) {
  char buf[48];
  if (timeMs) {
    const long long ms = std::llround(std::max(0.0, v));
    const long long h = ms / 3600000, m = ms / 60000 % 60, s = ms / 1000 % 60, f = ms % 1000;
    if (h) std::snprintf(buf, sizeof buf, "%lld:%02lld:%02lld.%03lld", h, m, s, f);
    else std::snprintf(buf, sizeof buf, "%lld:%02lld.%03lld", m, s, f);
    return buf;
  }
  if (std::fabs(v - std::round(v)) > 1e-9) {
    std::snprintf(buf, sizeof buf, "%.2f", v);
    return buf;
  }
  std::string d = std::to_string(std::llround(std::fabs(v)));
  for (int i = static_cast<int>(d.size()) - 3; i > 0; i -= 3) d.insert(static_cast<size_t>(i), ",");
  return v < 0 ? "-" + d : d;
}

std::vector<Release> parseReleases(const std::string& body) {
  std::vector<Release> out;
  const json j = parse(body);
  for (auto& r : arr(j, "releases")) {
    Release x{str(r, "version"), str(r, "title"), str(r, "releasedAt"), flag(r, "latest"), flag(r, "hasNotes")};
    if (!x.version.empty()) out.push_back(std::move(x));
  }
  return out;
}

std::vector<NoteLine> markdownLines(const std::string& md) {
  std::vector<NoteLine> out;
  bool para = false;  // the previous line can be continued by this one
  size_t p = 0;
  while (p <= md.size()) {
    size_t n = md.find('\n', p);
    std::string l = trim(md.substr(p, n == std::string::npos ? std::string::npos : n - p));
    p = n == std::string::npos ? md.size() + 1 : n + 1;
    if (l.empty() || l == "---" || l == "***" || l.rfind("```", 0) == 0) { para = false; continue; }
    size_t h = l.find_first_not_of('#');
    if (h != std::string::npos && h > 0 && h <= 6 && l[h] == ' ') {
      out.push_back({NoteLine::Heading, inlineText(l.substr(h))});
      para = false;
      continue;
    }
    size_t d = l.find_first_not_of("0123456789");
    const bool ordered = d != std::string::npos && d > 0 && d <= 3 && l[d] == '.' && d + 1 < l.size() && l[d + 1] == ' ';
    if (ordered || ((l[0] == '-' || l[0] == '*' || l[0] == '+') && l.size() > 1 && l[1] == ' ')) {
      out.push_back({NoteLine::Bullet, inlineText(l.substr(ordered ? d + 2 : 2))});
      para = true;
      continue;
    }
    while (!l.empty() && (l[0] == '>' || l[0] == ' ')) l.erase(0, 1);
    const std::string t = inlineText(l);
    if (t.empty()) continue;
    if (para && !out.empty()) out.back().text += " " + t;
    else out.push_back({NoteLine::Text, t});
    para = true;
  }
  return out;
}

std::vector<NoteLine> parseNotes(const std::string& body) {
  const json j = parse(body);
  const json& r = obj(j, "release");
  std::vector<NoteLine> out;
  std::string last;
  // Structured changes first, grouped as the site groups them.
  for (const char* cat : {"added", "changed", "fixed", "removed", "security", ""}) {
    for (auto& c : arr(r, "changes")) {
      std::string k = str(c, "category");
      const bool known = k == "added" || k == "changed" || k == "fixed" || k == "removed" || k == "security";
      if (*cat ? k != cat : known) continue;
      const std::string t = inlineText(str(c, "text"));
      if (t.empty()) continue;
      std::string title = *cat ? k : "other";
      title[0] = static_cast<char>(title[0] - 32);
      if (title != last) out.push_back({NoteLine::Heading, last = title});
      out.push_back({NoteLine::Bullet, t});
    }
  }
  std::vector<NoteLine> md = markdownLines(str(r, "body"));
  // The written notes read first; the change list follows.
  md.insert(md.end(), out.begin(), out.end());
  return md;
}

ServerList parseServers(const std::string& body) {
  ServerList l;
  const json j = parse(body);
  if (!j.is_object()) return l;
  l.ok = true;
  l.total = integer(j, "total");
  for (auto& s : arr(j, "servers")) {
    Server x;
    x.id = str(s, "id");
    if (x.id.empty()) continue;
    x.name = str(s, "name");
    x.version = str(s, "version");
    x.players = integer(s, "players");
    x.maxPlayers = integer(s, "maxPlayers");
    x.full = flag(s, "full");
    l.servers.push_back(std::move(x));
  }
  return l;
}

ServerAddress parseJoin(const std::string& body) {
  ServerAddress a;
  const json j = parse(body);
  a.address = str(j, "address");
  a.port = integer(j, "port");
  a.ok = !a.address.empty() && a.port > 0 && a.port < 65536;
  return a;
}

std::vector<Invite> parseInvites(const std::string& body) {
  std::vector<Invite> out;
  const json j = parse(body);
  if (!j.is_array()) return out;
  for (auto& e : j) {
    Invite i{id(e), str(e, "from"), str(e, "gameSlug"), str(e, "gameName"), str(e, "playUrl"), str(e, "expiresAt")};
    if (i.id) out.push_back(std::move(i));
  }
  return out;
}

AcceptedInvite parseAccepted(const std::string& body) {
  AcceptedInvite a;
  const json j = parse(body);
  if (!j.is_object() || !flag(j, "ok")) return a;
  a.ok = true;
  a.code = str(j, "code");
  a.launchUrl = str(j, "launchUrl");
  const json& g = obj(j, "game");
  a.slug = str(g, "slug");
  a.game = str(g, "name");
  return a;
}

std::vector<FriendRequest> parseRequests(const std::string& body) {
  std::vector<FriendRequest> out;
  const json j = parse(body);
  if (!j.is_array()) return out;
  for (auto& e : j)
    if (int64_t i = id(e)) out.push_back({i, str(e, "gamertag")});
  return out;
}

std::vector<Product> parseProducts(const std::string& body, const std::string& base) {
  std::vector<Product> out;
  const json j = parse(body);
  for (auto& e : arr(j, "products")) {
    Product p = product(e, base);
    if (!p.slug.empty()) out.push_back(std::move(p));
  }
  return out;
}

ProductPage parseProduct(const std::string& body, const std::string& base) {
  ProductPage p;
  const json j = parse(body);
  p.product = product(obj(j, "product"), base);
  if (p.product.slug.empty()) return p;
  p.ok = true;
  const json& d = obj(j, "detail");
  p.about = str(d, "aboutIntro");
  p.version = str(d, "version");
  p.pegi = str(d, "pegi");
  p.closing = str(d, "closing");
  p.bullets = strings(arr(d, "bullets"));
  p.features = strings(arr(d, "features"));
  for (auto& s : arr(d, "sections")) p.sections.emplace_back(str(s, "heading"), str(s, "body"));
  return p;
}

std::string priceText(const Product& p) {
  if (p.soon) return "Coming soon";
  if (p.free) return "Free to play";
  if (!p.forSale) return "Not for sale";
  if (p.now == 0) return "Free";
  char b[32];
  std::snprintf(b, sizeof b, "\xC2\xA3%.2f", p.now);
  return b;
}

}  // namespace vos::hub
