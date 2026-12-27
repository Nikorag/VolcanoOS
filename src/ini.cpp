#include "ini.hpp"

#include <algorithm>
#include <vector>

#include "util.hpp"

namespace vos {

namespace {

std::string iniLineKey(const std::string& line) {
  const size_t e = line.find('=');
  return e == std::string::npos ? std::string() : trim(line.substr(0, e));
}

// [first, last) lines of a section's body; first == npos if there is no such section.
std::pair<size_t, size_t> iniSection(const std::vector<std::string>& l, const std::string& section) {
  size_t a = std::string::npos;
  for (size_t i = 0; i < l.size(); ++i) {
    const std::string t = trim(l[i]);
    if (t.empty() || t[0] != '[') continue;
    if (a != std::string::npos) return {a, i};
    if (t == "[" + section + "]") a = i + 1;
  }
  return {a, l.size()};
}

std::vector<std::string> splitLines(const std::string& s) {
  std::vector<std::string> out;
  size_t i = 0;
  while (i < s.size()) {
    const size_t j = std::min(s.find('\n', i), s.size());
    out.push_back(s.substr(i, j - i));
    i = j + 1;
  }
  return out;
}

}  // namespace

bool iniHas(const std::string& text, const std::string& section, const std::string& key) {
  const auto l = splitLines(text);
  const auto [a, b] = iniSection(l, section);
  for (size_t i = a; a != std::string::npos && i < b; ++i)
    if (iniLineKey(l[i]) == key) return true;
  return false;
}

std::string iniGet(const std::string& text, const std::string& section, const std::string& key) {
  const auto l = splitLines(text);
  const auto [a, b] = iniSection(l, section);
  for (size_t i = a; a != std::string::npos && i < b; ++i)
    if (iniLineKey(l[i]) == key) return trim(l[i].substr(l[i].find('=') + 1));
  return {};
}

std::string iniSet(const std::string& text, const std::string& section, const std::string& key, const std::string& value) {
  auto l = splitLines(text);
  auto [a, b] = iniSection(l, section);
  const std::string line = key + "=" + value;
  if (a == std::string::npos) {
    if (!l.empty() && !trim(l.back()).empty()) l.push_back("");
    l.push_back("[" + section + "]");
    l.push_back(line);
  } else {
    bool done = false;
    for (size_t i = a; i < b && !done; ++i)
      if (iniLineKey(l[i]) == key) { l[i] = line; done = true; }
    if (!done) l.insert(l.begin() + static_cast<long>(a), line);
  }
  std::string out;
  for (auto& x : l) out += x + "\n";
  return out;
}

}  // namespace vos
