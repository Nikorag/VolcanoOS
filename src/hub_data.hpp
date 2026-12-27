// The Zonto Hub responses behind the game pages, the store and the inbox, as plain structs.
// Pure parsing, no network and no UI: anything missing or of the wrong type becomes a default.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace vos::hub {

struct Achievement {
  std::string name, desc, unlockedAt;  // unlockedAt "" = locked
  double rarity = 0;                   // percent of players
};
struct BoardInfo {
  std::string slug, name;
  bool timeMs = false;  // values are milliseconds, not points
  bool hasMine = false;
  double mine = 0;
};
struct FriendPlay { std::string gamertag; int minutes = 0; };

struct GameDetail {
  bool ok = false;
  std::string slug, name, blurb, about, version, sizeGb, releasedAt;
  int minutesPlayed = 0, progressPct = 0, chapter = 0, chapters = 0;
  std::vector<Achievement> achievements;
  std::vector<BoardInfo> boards;
  std::vector<FriendPlay> friends;
};
GameDetail parseGame(const std::string& body);

struct Score { int rank = 0; std::string gamertag, updatedAt; double value = 0; };
struct Scores { bool ok = false; int myRank = 0; std::vector<Score> entries; };
Scores parseScores(const std::string& body);
// "27,400", or "1:02.345" for a time board.
std::string scoreText(double value, bool timeMs);

struct Release { std::string version, title, releasedAt; bool latest = false, hasNotes = false; };
std::vector<Release> parseReleases(const std::string& body);
// A release's notes flattened for the screen: headings and list items, Markdown marks removed.
struct NoteLine { enum Kind { Heading, Bullet, Text } kind = Text; std::string text; };
std::vector<NoteLine> parseNotes(const std::string& body);
std::vector<NoteLine> markdownLines(const std::string& md);

struct Server {
  std::string id, name, version;
  int players = 0, maxPlayers = 0;
  bool full = false;
};
struct ServerList { bool ok = false; int total = 0; std::vector<Server> servers; };
ServerList parseServers(const std::string& body);
struct ServerAddress { bool ok = false; std::string address; int port = 0; };
ServerAddress parseJoin(const std::string& body);

struct Invite { int64_t id = 0; std::string from, slug, game, playUrl, expiresAt; };
std::vector<Invite> parseInvites(const std::string& body);
struct AcceptedInvite { bool ok = false; std::string code, slug, game, launchUrl; };
AcceptedInvite parseAccepted(const std::string& body);

struct FriendRequest { int64_t id = 0; std::string gamertag; };
std::vector<FriendRequest> parseRequests(const std::string& body);

struct Product {
  std::string slug, title, genre, dev, release, blurb, art, hero, gameSlug;
  std::vector<std::string> tags;
  double price = 0, now = 0;
  int salePct = 0;
  bool free = false, soon = false, browser = false, forSale = false, purchasable = false, isNew = false, earlyAccess = false;
  // Can be added to the library for nothing, straight from the console.
  bool claimable() const { return !soon && (free || (forSale && now == 0)); }
};
// `base` turns site-relative artwork paths into full URLs.
std::vector<Product> parseProducts(const std::string& body, const std::string& base);
struct ProductPage {
  bool ok = false;
  Product product;
  std::string about, version, pegi, closing;
  std::vector<std::string> bullets, features;
  std::vector<std::pair<std::string, std::string>> sections;  // heading, body
};
ProductPage parseProduct(const std::string& body, const std::string& base);
std::string priceText(const Product& p);

// "2026-10-28T20:11:00.000Z" -> "28 Oct 2026"; "" if it isn't a date.
std::string dateText(const std::string& iso);

}  // namespace vos::hub
