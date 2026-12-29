// Supervised child process for native titles.
//
// A macOS .app is a directory, so it can't be exec'd: it goes through `open`,
// whose -W makes it wait for the app to quit — which is what lets the launcher
// keep presence and playtime accurate.
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "util.hpp"

namespace vos {

// Godot draws its splash once, at the project's own window size, and does not redraw until the first scene
// has loaded: under a compositor that sizes windows itself (cage) it sits in a corner of the TV until then.
// Starting the game at the screen's size avoids that. The project's own stretch settings still apply.
bool isGodotGame(const fs::path& exe);  // the game's data is beside the program, or on the end of it
// `args` with the screen size added, if this is a Godot game started with --fullscreen and no size of its own.
std::string withScreenSize(const fs::path& exe, const std::string& args, int w, int h);

struct ProcInfo {
  int pid = 0, parent = 0;
  std::vector<std::string> args;
};
std::vector<ProcInfo> processList();  // Linux: everything running. Empty elsewhere.
std::vector<int> descendants(const std::vector<ProcInfo>& all, int root);  // not root itself

class GameProcess {
 public:
  GameProcess() = default;
  GameProcess(const GameProcess&) = delete;
  GameProcess& operator=(const GameProcess&) = delete;
  ~GameProcess();

  using Env = std::vector<std::pair<std::string, std::string>>;
  // `env` is added to the launcher's environment (used to hand the game its overlay-bridge port + token).
  bool spawn(const fs::path& exe, const fs::path& workdir, const std::string& args, const fs::path& logFile,
             std::string& err, const Env& env = {});
  // Same, with the argument vector given explicitly (no whitespace splitting: titles and URLs survive intact).
  bool spawnArgv(const fs::path& exe, const fs::path& workdir, const std::vector<std::string>& args,
                 const fs::path& logFile, std::string& err, const Env& env = {});
  bool running() const { return valid_; }
  // Non-blocking. Returns true once the process has ended and fills exitCode.
  bool poll(int& exitCode);
  void terminate();
  // The same, and also for what it started: a game run by a script, or a sandbox around it (Linux; elsewhere just
  // the process).
  void terminateTree();
  void forceKill();  // SIGKILL, for a process that ignored terminate(), and on Linux for all it started
#ifndef _WIN32
  int pid() const { return valid_ ? pid_ : 0; }
#endif

 private:
  bool valid_ = false;
#ifdef _WIN32
  void* handle_ = nullptr;
#else
  int pid_ = 0;
#endif
};

}  // namespace vos
