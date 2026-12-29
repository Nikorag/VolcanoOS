// Serves an installed web app to the browser on this machine, and connects it to the controller.
//
// A small script is added to the app's page. It listens on an event stream for what the player pressed
// and turns it into the key presses the app already understands, and when a text field is chosen it asks
// the launcher for the on-screen keyboard. Loopback only; the port is fixed because the browser keeps the
// app's settings per address, port included.
//
// PhonePage is the one thing the rest of the home network can reach: a page the app asks for so its settings can be
// typed on a phone. It has its own port, address and handler, so nothing above is reachable through it.
#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <list>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "util.hpp"

namespace vos {

struct TextAsk {
  int id = 0;
  std::string title, value;
};

// One page on the home network, for as long as the app shows its QR code: GET / gives the page and POST /save hands its
// body to onSaved, both only with the one-time token in the address. What passes through is sealed by the app with a
// key that is in the QR code but never sent, so this class (and anyone listening in) sees neither key nor contents.
class PhonePage {
 public:
  ~PhonePage() { stop(); }
  // The address to open, or empty with `err` set. `onSaved` is called on another thread.
  std::string start(const std::string& page, std::function<void(const std::string&)> onSaved, std::string& err, int lifetimeMs = 10 * 60 * 1000);
  void stop();

 private:
  struct Conn {
    std::thread t;
    std::atomic<bool> done{false};
  };
  void serve(int lifetimeMs);
  void handle(int fd);

  std::mutex life_;  // start and stop come from different connections
  void stopLocked();
  std::string page_, token_;
  std::function<void(const std::string&)> onSaved_;
  int listenFd_ = -1;
  std::thread thread_;
  std::list<Conn> conns_;  // only the accept thread touches the list
  std::atomic<bool> stop_{false};
};

class WebHost {
 public:
  explicit WebHost(MainQueue& main) : main_(main) {}
  ~WebHost() { stop(); }

  // Both are called on the main thread.
  std::function<void(const TextAsk&)> onText;  // the player chose a text field
  std::function<void()> onQuit;                // the player chose the app's own Quit

  bool start(const fs::path& root, int port, std::string& err);
  void stop();
  bool running() const { return listenFd_ >= 0; }
  std::string url() const { return "http://localhost:" + std::to_string(port_) + "/"; }

  void key(const std::string& domKey);  // "ArrowUp", "Enter", ...
  void answer(int id, const std::string& text);
  bool connected() const { return streams_.load() > 0; }

  // Pure helpers, unit tested.
  // The file a request path means, or empty if it isn't one of the app's.
  static fs::path resolve(const fs::path& root, const std::string& target);
  static std::string withBridge(const std::string& html);  // the page with the script added
  static const char* contentType(const std::string& path);

 private:
  struct Conn {
    std::thread t;
    std::atomic<bool> done{false};
  };
  void serve();
  void handle(int fd);
  void stream(int fd);
  void send(const std::string& json);

  MainQueue& main_;
  PhonePage phone_;
  fs::path root_;
  int port_ = 0;
  int listenFd_ = -1;
  std::thread thread_;
  std::list<Conn> conns_;  // only the accept thread touches the list
  std::atomic<bool> stop_{false};
  std::atomic<int> streams_{0};
  std::mutex m_;
  std::condition_variable cv_;
  std::vector<std::string> events_;  // everything sent since start(); each stream follows from where it joined
};

}  // namespace vos
