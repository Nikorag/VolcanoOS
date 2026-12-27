#include "tokenstore.hpp"

#include <sys/stat.h>

#include <cstdlib>

#include "util.hpp"

#ifndef _WIN32
#include <unistd.h>
#endif

namespace vos {

#ifdef __APPLE__
namespace tokenstore {
// Implemented in tokenstore_mac.cpp.
std::optional<std::string> keychainLoad();
bool keychainSave(const std::string& token);
void keychainClear();
}  // namespace tokenstore
#endif

namespace tokenstore {

static fs::path tokenFile() { return dataDir() / "token"; }

#ifdef __APPLE__
// There is one Keychain item per user, not per data directory. A run pointed at its own data
// directory (tests, a second profile, a local server) must never read, replace or clear the
// player's real sign-in, so it keeps its credentials in that directory instead.
static bool useKeychain() {
  const char* o = std::getenv("VOS_DATA_DIR");
  return !(o && *o);
}
#endif

static std::optional<std::string> fileLoad() {
  std::string s;
  if (!readFile(tokenFile(), s)) return std::nullopt;
  s = trim(s);
  if (s.empty()) return std::nullopt;
  return s;
}

static bool fileSave(const std::string& token) {
  if (!writeFileAtomic(tokenFile(), token)) return false;
#ifndef _WIN32
  chmod(tokenFile().string().c_str(), 0600);
#endif
  return true;
}

std::optional<std::string> load() {
#ifdef __APPLE__
  if (useKeychain())
    if (auto t = keychainLoad()) return t;
#endif
  return fileLoad();
}

bool save(const std::string& token) {
#ifdef __APPLE__
  if (useKeychain() && keychainSave(token)) {
    std::error_code ec;
    fs::remove(tokenFile(), ec);
    return true;
  }
#endif
  return fileSave(token);
}

void clear() {
#ifdef __APPLE__
  if (useKeychain()) keychainClear();
#endif
  std::error_code ec;
  fs::remove(tokenFile(), ec);
}

}  // namespace tokenstore
}  // namespace vos
