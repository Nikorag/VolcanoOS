#include "runner.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

extern "C" char** environ;

namespace vos {

static std::vector<std::string> splitArgs(const std::string& s) {
  std::vector<std::string> out;
  std::istringstream is(s);
  std::string t;
  while (is >> t) out.push_back(t);
  return out;
}

bool isGodotGame(const fs::path& exe) {
  std::error_code ec;
  if (!fs::is_regular_file(exe, ec)) return false;
  if (fs::is_regular_file(fs::path(exe).replace_extension(".pck"), ec) || fs::is_regular_file(fs::path(exe) += ".pck", ec)) return true;
  std::ifstream f(exe, std::ios::binary);
  char magic[4] = {};
  return f.seekg(-4, std::ios::end) && f.read(magic, 4) && std::string(magic, 4) == "GDPC";
}

std::string withScreenSize(const fs::path& exe, const std::string& args, int w, int h) {
  bool fullscreen = false;
  for (const std::string& a : splitArgs(args)) {
    if (a == "--" || a == "++") break;  // the rest is for the game's own scripts
    if (a == "--resolution") return args;
    if (a == "--fullscreen" || a == "-f") fullscreen = true;
  }
  if (!fullscreen || w <= 0 || h <= 0 || !isGodotGame(exe)) return args;
  return "--resolution " + std::to_string(w) + "x" + std::to_string(h) + " " + args;
}

std::vector<ProcInfo> processList() {
  std::vector<ProcInfo> out;
#ifdef __linux__
  std::error_code ec;
  for (fs::directory_iterator it("/proc", ec), end; !ec && it != end; it.increment(ec)) {
    ProcInfo p;
    p.pid = std::atoi(it->path().filename().string().c_str());
    std::string stat, cmd;
    if (p.pid <= 0 || !readFile(it->path() / "stat", stat)) continue;
    const size_t name = stat.rfind(") ");  // "pid (name) state parent ...", and the name can hold anything
    if (name == std::string::npos || name + 4 >= stat.size()) continue;
    p.parent = std::atoi(stat.c_str() + name + 4);
    readFile(it->path() / "cmdline", cmd);
    for (size_t i = 0; i < cmd.size();) {
      const size_t j = std::min(cmd.find('\0', i), cmd.size());
      p.args.push_back(cmd.substr(i, j - i));
      i = j + 1;
    }
    out.push_back(std::move(p));
  }
#endif
  return out;
}

std::vector<int> descendants(const std::vector<ProcInfo>& all, int root) {
  std::vector<int> out;
  std::vector<int> todo = {root};
  while (!todo.empty()) {
    const int parent = todo.back();
    todo.pop_back();
    for (const ProcInfo& p : all)
      if (p.parent == parent && p.pid != root && std::find(out.begin(), out.end(), p.pid) == out.end()) {
        out.push_back(p.pid);
        todo.push_back(p.pid);
      }
  }
  return out;
}

GameProcess::~GameProcess() {
  // Deliberately not terminating: closing the launcher must not kill a game.
}

#ifdef _WIN32

bool GameProcess::spawn(const fs::path& exe, const fs::path& workdir, const std::string& args, const fs::path& logFile,
                        std::string& err, const Env& env) {
  return spawnArgv(exe, workdir, splitArgs(args), logFile, err, env);
}

bool GameProcess::spawnArgv(const fs::path& exe, const fs::path& workdir, const std::vector<std::string>& args,
                            const fs::path&, std::string& err, const Env& env) {
  for (auto& [k, v] : env) _putenv_s(k.c_str(), v.c_str());  // inherited by the child
  std::wstring cmd = L"\"" + exe.wstring() + L"\"";
  for (auto& a : args) {
    std::string q = "\"";
    for (char c : a) q += (c == '"') ? std::string("\\\"") : std::string(1, c);
    q += "\"";
    cmd += L" " + std::wstring(q.begin(), q.end());
  }
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, workdir.wstring().c_str(), &si, &pi)) {
    err = "could not start the game (error " + std::to_string(GetLastError()) + ")";
    return false;
  }
  CloseHandle(pi.hThread);
  handle_ = pi.hProcess;
  valid_ = true;
  return true;
}

bool GameProcess::poll(int& exitCode) {
  if (!valid_) return false;
  if (WaitForSingleObject(static_cast<HANDLE>(handle_), 0) == WAIT_OBJECT_0) {
    DWORD code = 0;
    GetExitCodeProcess(static_cast<HANDLE>(handle_), &code);
    CloseHandle(static_cast<HANDLE>(handle_));
    handle_ = nullptr;
    valid_ = false;
    exitCode = static_cast<int>(code);
    return true;
  }
  return false;
}

void GameProcess::terminate() {
  if (valid_) TerminateProcess(static_cast<HANDLE>(handle_), 1);
}

void GameProcess::terminateTree() { terminate(); }
void GameProcess::forceKill() { terminate(); }  // already unconditional on Windows

#else

bool GameProcess::spawn(const fs::path& exe, const fs::path& workdir, const std::string& args, const fs::path& logFile,
                        std::string& err, const Env& env) {
  return spawnArgv(exe, workdir, splitArgs(args), logFile, err, env);
}

bool GameProcess::spawnArgv(const fs::path& exe, const fs::path& workdir, const std::vector<std::string>& extra,
                            const fs::path& logFile, std::string& err, const Env& env) {
  std::vector<std::string> argv;
#ifdef __APPLE__
  if (exe.extension() == ".app") {
    argv = {"/usr/bin/open", "-W", "-a", exe.string()};
    for (auto& [k, v] : env) {  // LaunchServices doesn't inherit our environment
      argv.push_back("--env");
      argv.push_back(k + "=" + v);
    }
    if (!extra.empty()) {
      argv.push_back("--args");
      argv.insert(argv.end(), extra.begin(), extra.end());
    }
  } else
#endif
  {
    argv.push_back(exe.string());
    argv.insert(argv.end(), extra.begin(), extra.end());
  }
  std::vector<char*> cargv;
  for (auto& a : argv) cargv.push_back(a.data());
  cargv.push_back(nullptr);
  // Build the child's environment before fork(): allocating after fork in a
  // multithreaded process is unsafe.
  std::vector<std::string> envStore;
  for (char** e = environ; e && *e; ++e) {
    const std::string kv = *e;
    // The first entry of a name wins, so one we are about to set must not be there already.
    const bool replaced = std::any_of(env.begin(), env.end(), [&](const auto& x) { return kv.compare(0, x.first.size() + 1, x.first + "=") == 0; });
    if (!replaced) envStore.push_back(kv);
  }
  for (auto& [k, v] : env) envStore.push_back(k + "=" + v);
  std::vector<char*> cenv;
  for (auto& s : envStore) cenv.push_back(s.data());
  cenv.push_back(nullptr);

  std::error_code ec;
  fs::create_directories(logFile.parent_path(), ec);
  int logfd = ::open(logFile.string().c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  std::string wd = workdir.string();

  pid_t pid = fork();
  if (pid < 0) {
    if (logfd >= 0) ::close(logfd);
    err = "could not start the game (fork failed)";
    return false;
  }
  if (pid == 0) {
    // Child: only async-signal-safe calls from here to exec.
    if (logfd >= 0) {
      dup2(logfd, STDOUT_FILENO);
      dup2(logfd, STDERR_FILENO);
      ::close(logfd);
    }
    if (chdir(wd.c_str()) != 0) _exit(126);
    execve(cargv[0], cargv.data(), cenv.data());
    _exit(127);
  }
  if (logfd >= 0) ::close(logfd);
  pid_ = pid;
  valid_ = true;
  return true;
}

bool GameProcess::poll(int& exitCode) {
  if (!valid_) return false;
  int status = 0;
  pid_t r = waitpid(pid_, &status, WNOHANG);
  if (r == 0) return false;
  valid_ = false;
  if (r < 0) exitCode = -1;
  else if (WIFEXITED(status)) exitCode = WEXITSTATUS(status);
  else if (WIFSIGNALED(status)) exitCode = 128 + WTERMSIG(status);
  else exitCode = -1;
  return true;
}

void GameProcess::terminate() {
  if (valid_) kill(pid_, SIGTERM);
}

void GameProcess::terminateTree() {
  if (!valid_) return;
  const std::vector<int> below = descendants(processList(), pid_);  // before the parent goes and they are orphans
  for (int p : below) kill(p, SIGTERM);
  kill(pid_, SIGTERM);
}

void GameProcess::forceKill() {
  if (!valid_) return;
  const std::vector<int> below = descendants(processList(), pid_);
  for (int p : below) kill(p, SIGKILL);
  kill(pid_, SIGKILL);
}

#endif

}  // namespace vos
