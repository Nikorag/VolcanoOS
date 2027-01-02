#include "web_util.hpp"

#include <cctype>
#include <cmath>

#include "json.hpp"
#include "packages.hpp"
#include "util.hpp"

namespace vos::web {

using nlohmann::json;

std::string preferences(const std::string& existing, const std::string& captureOrigin, double zoom) {
  json j = json::parse(existing, nullptr, false);
  if (!j.is_object()) j = json::object();
  // operator[] throws on a value of another type; a file that odd is replaced there.
  auto at = [](json& parent, const char* key) -> json& {
    json& v = parent[key];
    if (!v.is_object()) v = json::object();
    return v;
  };
  json& profile = at(j, "profile");
  j["credentials_enable_service"] = false;
  profile["password_manager_enabled"] = false;
  json& defaults = at(profile, "default_content_setting_values");
  defaults["notifications"] = 2;  // 1 = allow, 2 = block
  defaults["geolocation"] = 2;
  // Chromium counts zoom in steps of 20%, per storage partition; "x" is the one everything here uses.
  if (zoom != 1) at(at(j, "partition"), "default_zoom_level")["x"] = std::log(zoom) / std::log(1.2);
  if (!captureOrigin.empty()) {
    const bool tls = captureOrigin.rfind("https://", 0) == 0;
    const size_t host = captureOrigin.find("://") + 3;
    const bool port = captureOrigin.find(':', host) != std::string::npos;
    const std::string pattern = captureOrigin + (port ? "" : tls ? ":443" : ":80") + ",*";
    json& ex = at(at(profile, "content_settings"), "exceptions");
    for (const char* k : {"media_stream_camera", "media_stream_mic"}) at(ex, k)[pattern] = {{"setting", 1}};
  }
  return j.dump();
}

std::string serverOrigin(const std::string& typed) {
  std::string s = trim(typed), scheme;
  for (const char* p : {"http://", "https://"})
    if (s.size() > std::string(p).size() && upper(s.substr(0, std::string(p).size())) == upper(p)) {
      scheme = p;
      s = s.substr(scheme.size());
      break;
    }
  s = s.substr(0, s.find_first_of("/?#"));
  if (s.empty() || s.size() > 260) return {};
  std::string host = s, port;
  if (s[0] == '[') {  // IPv6
    const size_t end = s.find(']');
    if (end == std::string::npos) return {};
    host = s.substr(0, end + 1);
    if (host.find_first_not_of("[]0123456789abcdefABCDEF:.") != std::string::npos) return {};
    if (end + 1 < s.size()) {
      if (s[end + 1] != ':') return {};
      port = s.substr(end + 2);
      if (port.empty()) return {};
    }
  } else if (const size_t colon = s.find(':'); colon != std::string::npos) {
    host = s.substr(0, colon);
    port = s.substr(colon + 1);
    if (port.empty()) return {};
  }
  if (host.empty() || port.size() > 5 || port.find_first_not_of("0123456789") != std::string::npos) return {};
  if (!port.empty() && (std::stoi(port) < 1 || std::stoi(port) > 65535)) return {};
  if (host[0] != '[')
    for (char& c : host) {
      if (!std::isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-' && c != '_') return {};
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
  // The browser leaves the usual port out of an address, and the two are compared.
  if ((scheme == "http://" && port == "80") || (scheme == "https://" && port == "443")) port.clear();
  return scheme + host + (port.empty() ? "" : ":" + port);
}

std::string rommVersion(const std::string& heartbeat) {
  const json j = json::parse(heartbeat, nullptr, false);
  if (!j.is_object() || !j.contains("SYSTEM") || !j["SYSTEM"].is_object()) return {};
  const json& v = j["SYSTEM"].contains("VERSION") ? j["SYSTEM"]["VERSION"] : json();
  return v.is_string() ? v.get<std::string>() : std::string();
}

std::string rommStart(const std::string& version) {
  const std::string v = version.substr(0, version.find('-'));  // 5.5.0-beta.1
  const bool console = v.find('.') != std::string::npos && packages::compareVersions(v, "4.2.0") >= 0 && packages::compareVersions(v, "5.5.0") < 0;
  return console ? "/console" : "/";
}

std::string rommManifest(const std::string& origin) {
  return json{{"manifest_version", 3},
              {"name", "Volcano OS for RomM"},
              {"version", "1"},
              {"host_permissions", {"http://127.0.0.1/*"}},
              {"background", {{"service_worker", "relay.js"}}},
              {"content_scripts", {{{"matches", {origin + "/*"}}, {"js", {"page.js"}}, {"run_at", "document_start"}}}}}
      .dump(2);
}

std::string rommPageScript(const std::string& origin, const std::string& start, const std::string& basic, const Launcher& launcher) {
  const json cfg = {{"origin", origin}, {"start", start}, {"basic", basic},
                    {"url", "http://127.0.0.1:" + std::to_string(launcher.port) + "/v1/status"}, {"auth", "Bearer " + launcher.token}};
  return "const cfg = " + cfg.dump() + R"js(;
if (window === window.top && location.origin === cfg.origin) {
  // RomM changes pages without loading them, so look at the address.
  const asks = () => /^\/(login|setup|register|reset-password)(\/|$)/.test(location.pathname);
  let was = null, since = 0, told = null, tip = null;
  setInterval(() => {
    const now = asks() ? 'sign-in' : 'app';
    if (now !== was) { was = now; since = Date.now(); }
    // Signing in by itself passes through that page too: only speak up if it stays.
    if (now === told || (now === 'sign-in' && Date.now() - since < 1500)) return;
    told = now;
    chrome.runtime.sendMessage({url: cfg.url, auth: cfg.auth, text: now});
    if (tip) tip.remove();
    tip = null;
    if (now !== 'sign-in' || !document.body) return;
    tip = document.createElement('div');
    tip.textContent = 'Left stick: pointer     A: click     X: keyboard     Hold Start + Select: menu and quit';
    tip.style.cssText = 'position:fixed;left:50%;bottom:32px;transform:translateX(-50%);z-index:2147483647;padding:14px 28px;' +
      'border-radius:99px;background:#16110ff2;color:#f7f1ec;font:600 20px sans-serif;white-space:pre;pointer-events:none';
    document.body.append(tip);
  }, 300);

  const done = 'volcano-sign-in';
  (async () => {
    if (!cfg.basic || sessionStorage.getItem(done)) return;
    sessionStorage.setItem(done, '1');  // one try a visit: a changed password mustn't lock the account
    const me = await fetch('/api/users/me');
    if (me.ok && (await me.json().catch(() => null))) return;
    const r = await fetch('/api/login', {method: 'POST', headers: {Authorization: 'Basic ' + cfg.basic}});
    if (r.ok) location.replace(cfg.start);
  })();
}
)js";
}

// The page itself may not talk to this console's own addresses; the extension's background part may.
std::string rommRelayScript() {
  return R"js(chrome.runtime.onMessage.addListener(({url, auth, text}) => {
  fetch(url, {method: 'POST', headers: {Authorization: auth, 'Content-Type': 'application/json'}, body: JSON.stringify({text})}).catch(() => {});
});
)js";
}

std::string basicAuth(const std::string& user, const std::string& password) {
  static const char* k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  const std::string in = user + ":" + password;
  std::string out;
  for (size_t i = 0; i < in.size(); i += 3) {
    uint32_t v = static_cast<uint8_t>(in[i]) << 16;
    if (i + 1 < in.size()) v |= static_cast<uint8_t>(in[i + 1]) << 8;
    if (i + 2 < in.size()) v |= static_cast<uint8_t>(in[i + 2]);
    out += k[v >> 18];
    out += k[v >> 12 & 63];
    out += i + 1 < in.size() ? k[v >> 6 & 63] : '=';
    out += i + 2 < in.size() ? k[v & 63] : '=';
  }
  return out;
}

}  // namespace vos::web
