#include "webhost.hpp"

#include <algorithm>
#include <cstring>

#include "json.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using sock_t = SOCKET;
static void closeSock(sock_t s) { closesocket(s); }
static const sock_t kBad = INVALID_SOCKET;
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
using sock_t = int;
static void closeSock(sock_t s) { close(s); }
static const sock_t kBad = -1;
#endif

namespace vos {

using nlohmann::json;

namespace {

// Added to the app's page. Plain key events are all the app needs: it was built for a TV remote.
const char* kBridge = R"JS((function () {
  var asking = 0, field = null, n = 0;
  var css = document.createElement('style');
  css.textContent = '*{cursor:none!important}';
  document.head.appendChild(css);

  function press(key) {
    var t = document.activeElement || document.body;
    // Text fields keep key presses to themselves, which would leave the player stuck in one: moving and Back
    // go to the page instead. (Enter is still for the field: it means "done".)
    if (isField(t) && key !== 'Enter') t = document.body;
    var init = { key: key, code: key, bubbles: true, cancelable: true };
    var go = t.dispatchEvent(new KeyboardEvent('keydown', init));
    (t.isConnected ? t : document.body).dispatchEvent(new KeyboardEvent('keyup', init));
    // Browsers turn a real Enter on a button or link into a click, but not one made by a script.
    if (go && key === 'Enter' && t.isConnected && /^(BUTTON|A)$/.test(t.tagName)) t.click();
    if (key === 'Enter' || key === 'Escape') reselect();
  }
  function isField(e) {
    return !!e && !e.readOnly && !e.disabled && (e.tagName === 'TEXTAREA' ||
      (e.tagName === 'INPUT' && !/^(button|checkbox|radio|range|submit|reset|file|color|hidden)$/.test(e.type)));
  }
  // When a dialog closes, the browser leaves nothing selected. Go back to what was selected before it.
  var trail = [];
  document.addEventListener('focusin', function (ev) {
    if (isField(ev.target)) return;
    trail.push(ev.target);
    if (trail.length > 12) trail.shift();
  });
  function reselect() {
    setTimeout(function () {
      var at = document.activeElement;
      if (at && at !== document.body) return;
      while (trail.length && !trail[trail.length - 1].isConnected) trail.pop();
      if (trail.length) trail[trail.length - 1].focus({ preventScroll: true });
    }, 150);
  }
  function nameOf(e) {
    var own = e.getAttribute('aria-label') || e.placeholder || '';
    var box = e.parentElement, head = box && box.firstElementChild !== e ? (box.firstElementChild.textContent || '').trim() : '';
    return (head && head.length < 60 ? head : own) || 'Type';
  }
  function post(what, body) {
    return fetch('/__volcano/' + what, { method: 'POST', headers: { 'X-Volcano': '1' }, body: JSON.stringify(body || {}) });
  }
  function ask(e) {
    field = e; asking = ++n;
    post('ask', { id: asking, title: nameOf(e), value: e.value });
  }
  function fill(text) {
    var e = field;
    if (!e || !e.isConnected) return;
    var proto = e.tagName === 'TEXTAREA' ? HTMLTextAreaElement.prototype : HTMLInputElement.prototype;
    Object.getOwnPropertyDescriptor(proto, 'value').set.call(e, text);
    e.dispatchEvent(new Event('input', { bubbles: true }));
    setTimeout(function () { if (e.isConnected) { e.focus(); press('Enter'); } }, 60);
  }
  // On a TV the keyboard opens as soon as a field has focus.
  document.addEventListener('focusin', function (ev) { if (isField(ev.target) && ev.target !== field) ask(ev.target); });
  document.addEventListener('focusout', function (ev) { if (ev.target === field && !asking) field = null; });

  var es = new EventSource('/__volcano/events');
  es.onmessage = function (ev) {
    var m = JSON.parse(ev.data), at = document.activeElement;
    if (m.key === 'Enter' && isField(at)) return ask(at);
    if (m.key === 'Enter' && at && (at.textContent || '').trim() === 'Quit') return post('quit');
    if (m.key) return press(m.key);
    if (m.answer === asking) { asking = 0; if (typeof m.text === 'string') fill(m.text); }
  };
})();
)JS";

bool sendAll(int fd, const char* p, size_t n) {
#ifdef MSG_NOSIGNAL
  const int flags = MSG_NOSIGNAL;
#else
  const int flags = 0;
#endif
  while (n) {
    const auto k = ::send(static_cast<sock_t>(fd), p, static_cast<int>(std::min<size_t>(n, 1 << 20)), flags);
    if (k <= 0) return false;
    p += k;
    n -= static_cast<size_t>(k);
  }
  return true;
}

void reply(int fd, const char* status, const std::string& type, const std::string& body, const std::string& extra = {}, bool head = false) {
  const std::string h = std::string("HTTP/1.1 ") + status + "\r\nContent-Type: " + type + "\r\nContent-Length: " + std::to_string(body.size()) +
                        "\r\nX-Content-Type-Options: nosniff\r\n" + extra + "Connection: close\r\n\r\n";
  if (sendAll(fd, h.data(), h.size()) && !head) sendAll(fd, body.data(), body.size());
}

std::string header(const std::string& head, const char* name) {
  const std::string h = upper(head), key = "\r\n" + upper(name) + ":";
  const size_t p = h.find(key);
  if (p == std::string::npos) return {};
  const size_t a = p + key.size(), e = head.find("\r\n", a);
  return trim(head.substr(a, e == std::string::npos ? std::string::npos : e - a));
}

int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

}  // namespace

const char* WebHost::contentType(const std::string& p) {
  static const std::pair<const char*, const char*> kTypes[] = {
      {".html", "text/html; charset=utf-8"}, {".js", "text/javascript; charset=utf-8"}, {".css", "text/css; charset=utf-8"},
      {".json", "application/json"}, {".webmanifest", "application/manifest+json"}, {".png", "image/png"}, {".jpg", "image/jpeg"},
      {".jpeg", "image/jpeg"}, {".svg", "image/svg+xml"}, {".ico", "image/x-icon"}, {".webp", "image/webp"}, {".ttf", "font/ttf"},
      {".otf", "font/otf"}, {".woff", "font/woff"}, {".woff2", "font/woff2"}, {".wasm", "application/wasm"}, {".map", "application/json"}};
  for (auto& t : kTypes)
    if (endsWith(p, t.first)) return t.second;
  return "application/octet-stream";
}

fs::path WebHost::resolve(const fs::path& root, const std::string& target) {
  std::string path;
  for (size_t i = 0; i < target.size() && target[i] != '?' && target[i] != '#'; ++i) {
    if (target[i] != '%') { path += target[i]; continue; }
    const int a = i + 2 < target.size() ? hexVal(target[i + 1]) : -1, b = a >= 0 ? hexVal(target[i + 2]) : -1;
    if (b < 0) return {};
    path += static_cast<char>(a * 16 + b);
    i += 2;
  }
  if (path.empty() || path[0] != '/' || path.find('\\') != std::string::npos || path.find('\0') != std::string::npos) return {};
  std::error_code ec;
  const fs::path base = fs::canonical(root, ec);
  if (ec) return {};
  fs::path f = fs::weakly_canonical(base / path.substr(1), ec);
  // Links are resolved by now, so this also catches one that points out of the folder.
  const auto m = std::mismatch(base.begin(), base.end(), f.begin(), f.end());
  if (ec || m.first != base.end()) return {};
  if (fs::is_directory(f, ec)) f /= "index.html";
  if (fs::is_regular_file(f, ec)) return f;
  // Addresses the app makes up for its own pages have no extension; a missing file stays missing.
  return f.extension().empty() && fs::is_regular_file(base / "index.html", ec) ? base / "index.html" : fs::path();
}

std::string WebHost::withBridge(const std::string& html) {
  static const std::string tag = "<script src=\"/__volcano/bridge.js\"></script>";
  const size_t p = html.rfind("</body>");
  return p == std::string::npos ? html + tag : html.substr(0, p) + tag + html.substr(p);
}

bool WebHost::start(const fs::path& root, int port, std::string& err) {
  stop();
#ifdef _WIN32
  WSADATA wsa;
  WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
  const sock_t ls = socket(AF_INET, SOCK_STREAM, 0);
  if (ls == kBad) {
    err = "no network socket available";
    return false;
  }
#ifndef _WIN32
  int on = 1;  // leaving and reopening the app straight away must not find the port still winding down
  setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
#endif
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  a.sin_port = htons(static_cast<uint16_t>(port));
  if (bind(ls, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || listen(ls, 32) != 0) {
    closeSock(ls);
    err = "port " + std::to_string(port) + " is in use by another program";
    return false;
  }
  root_ = root;
  port_ = port;
  listenFd_ = static_cast<int>(ls);
  stop_ = false;
  {
    std::lock_guard<std::mutex> l(m_);
    events_.clear();
  }
  thread_ = std::thread([this] { serve(); });
  return true;
}

void WebHost::stop() {
  stop_ = true;
  cv_.notify_all();
  if (thread_.joinable()) thread_.join();
  if (listenFd_ >= 0) closeSock(static_cast<sock_t>(listenFd_));
  listenFd_ = -1;
}

void WebHost::send(const std::string& j) {
  {
    std::lock_guard<std::mutex> l(m_);
    events_.push_back(j);
  }
  cv_.notify_all();
}

void WebHost::key(const std::string& k) { send(json{{"key", k}}.dump()); }
void WebHost::answer(int id, const std::string& text) {
  send(json{{"answer", id}, {"text", text}}.dump(-1, ' ', false, json::error_handler_t::replace));
}

void WebHost::serve() {
  const sock_t ls = static_cast<sock_t>(listenFd_);
  while (!stop_) {
    conns_.remove_if([](Conn& c) {
      if (!c.done) return false;
      c.t.join();
      return true;
    });
    fd_set rf;
    FD_ZERO(&rf);
    FD_SET(ls, &rf);
    timeval tv{0, 200000};
    if (select(static_cast<int>(ls) + 1, &rf, nullptr, nullptr, &tv) <= 0) continue;
    const sock_t c = accept(ls, nullptr, nullptr);
    if (c == kBad) continue;
#ifdef SO_NOSIGPIPE
    int on = 1;
    setsockopt(c, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
    timeval rt{3, 0};
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&rt), sizeof rt);
    setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&rt), sizeof rt);
    Conn& conn = conns_.emplace_back();
    conn.t = std::thread([this, c, &conn] {
      handle(static_cast<int>(c));
      closeSock(c);
      conn.done = true;
    });
  }
  for (auto& c : conns_) c.t.join();
  conns_.clear();
}

void WebHost::handle(int fd) {
  std::string req;
  char buf[4096];
  size_t end = std::string::npos;
  while (req.size() < 65536) {
    const auto n = recv(static_cast<sock_t>(fd), buf, sizeof buf, 0);
    if (n <= 0) return;
    req.append(buf, static_cast<size_t>(n));
    if (end == std::string::npos) end = req.find("\r\n\r\n");
    if (end == std::string::npos) continue;
    const size_t len = static_cast<size_t>(std::max(0, std::atoi(header(req.substr(0, end), "content-length").c_str())));
    if (len > 32768) return reply(fd, "413 Content Too Large", "text/plain", "");
    if (req.size() >= end + 4 + len) break;
  }
  if (end == std::string::npos) return;
  const std::string head = req.substr(0, end), body = req.substr(end + 4);
  const size_t s1 = head.find(' '), s2 = s1 == std::string::npos ? s1 : head.find(' ', s1 + 1);
  if (s2 == std::string::npos) return reply(fd, "400 Bad Request", "text/plain", "");
  const std::string method = head.substr(0, s1), target = head.substr(s1 + 1, s2 - s1 - 1);

  // Another site can make its own name resolve here; only our own address is answered.
  if (header(head, "host") != "localhost:" + std::to_string(port_)) return reply(fd, "403 Forbidden", "text/plain", "");

  if (method == "POST" && target.rfind("/__volcano/", 0) == 0) {
    // A page from elsewhere can't add this header without asking first, and that is never granted.
    if (header(head, "x-volcano") != "1") return reply(fd, "403 Forbidden", "text/plain", "");
    if (target == "/__volcano/ask") {
      const json j = json::parse(body, nullptr, false);
      if (!j.is_object() || !j.contains("id") || !j["id"].is_number_integer()) return reply(fd, "400 Bad Request", "text/plain", "");
      TextAsk a;
      a.id = j["id"].get<int>();
      if (j.contains("title") && j["title"].is_string()) a.title = j["title"].get<std::string>().substr(0, 80);
      if (j.contains("value") && j["value"].is_string()) a.value = j["value"].get<std::string>().substr(0, 2000);
      main_.post([this, a] { if (onText) onText(a); });
    } else if (target == "/__volcano/quit") {
      main_.post([this] { if (onQuit) onQuit(); });
    } else {
      return reply(fd, "404 Not Found", "text/plain", "");
    }
    return reply(fd, "204 No Content", "text/plain", "");
  }
  if (method != "GET" && method != "HEAD") return reply(fd, "405 Method Not Allowed", "text/plain", "");
  const bool headOnly = method == "HEAD";
  if (target == "/__volcano/events") return stream(fd);
  if (target == "/__volcano/bridge.js") return reply(fd, "200 OK", contentType(".js"), kBridge, "Cache-Control: no-cache\r\n", headOnly);

  const fs::path file = target.rfind("/__volcano", 0) == 0 ? fs::path() : resolve(root_, target);
  std::string data;
  if (file.empty() || !readFile(file, data)) return reply(fd, "404 Not Found", "text/plain", "");
  if (file.extension() == ".html") {
    // The browser runs this page without cross-site checks (see OrbitApp), so make sure the only code in it is the app's.
    return reply(fd, "200 OK", contentType(".html"), withBridge(data),
                 "Cache-Control: no-cache\r\nContent-Security-Policy: script-src 'self' 'unsafe-inline'; worker-src 'self' blob:; "
                 "object-src 'none'; frame-src 'none'; base-uri 'self'; form-action 'none'\r\n",
                 headOnly);
  }
  reply(fd, "200 OK", contentType(file.string()), data,
        target.rfind("/_expo/", 0) == 0 ? "Cache-Control: public, max-age=31536000, immutable\r\n" : "Cache-Control: no-cache\r\n", headOnly);
}

void WebHost::stream(int fd) {
  static const std::string h = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\nConnection: close\r\n\r\nretry: 500\n\n";
  size_t at;
  {
    std::lock_guard<std::mutex> l(m_);
    at = events_.size();
  }
  if (!sendAll(fd, h.data(), h.size())) return;
  ++streams_;
  while (!stop_) {
    std::string out;
    {
      std::unique_lock<std::mutex> l(m_);
      cv_.wait_for(l, std::chrono::seconds(5), [&] { return stop_ || at < events_.size(); });
      for (; at < events_.size(); ++at) out += "data: " + events_[at] + "\n\n";
    }
    if (out.empty()) out = ": still here\n\n";  // finds out when the page has gone
    if (!sendAll(fd, out.data(), out.size())) break;
  }
  --streams_;
}

}  // namespace vos
