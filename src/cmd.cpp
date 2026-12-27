#include "cmd.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>

#include "util.hpp"

#ifndef _WIN32
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern "C" char** environ;
#endif

namespace vos {

namespace {
std::atomic<bool> g_cancel{false};
}

void cmdCancelAll() { g_cancel = true; }

std::vector<std::string> lines(const std::string& s) {
  std::vector<std::string> out;
  size_t p = 0;
  while (p <= s.size()) {
    size_t n = s.find('\n', p);
    std::string l = s.substr(p, n == std::string::npos ? std::string::npos : n - p);
    if (!l.empty() && l.back() == '\r') l.pop_back();
    if (!l.empty()) out.push_back(l);
    if (n == std::string::npos) break;
    p = n + 1;
  }
  return out;
}

std::string firstLine(const std::string& s) {
  auto l = lines(s);
  return l.empty() ? std::string() : trim(l[0]);
}

#ifdef _WIN32

CmdResult runCmd(const std::vector<std::string>&, double, const std::string&) { return {}; }

#else

CmdResult runCmd(const std::vector<std::string>& args, double timeoutSec, const std::string& input) {
  CmdResult r;
  if (g_cancel) return r;
  int pipefd[2];
  if (pipe(pipefd) != 0) return r;
  // Written before the child starts: it fits in the pipe's buffer, so nothing has to pump it.
  int inFd = -1;
  if (!input.empty() && input.size() <= 4096) {
    int in[2];
    if (pipe(in) != 0) {
      ::close(pipefd[0]);
      ::close(pipefd[1]);
      return r;
    }
    const bool wrote = ::write(in[1], input.data(), input.size()) == static_cast<ssize_t>(input.size());
    ::close(in[1]);
    if (wrote) inFd = in[0];
    else ::close(in[0]);
  }

  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  if (inFd >= 0) {
    posix_spawn_file_actions_adddup2(&fa, inFd, STDIN_FILENO);
    posix_spawn_file_actions_addclose(&fa, inFd);
  } else {
    posix_spawn_file_actions_addopen(&fa, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
  }
  posix_spawn_file_actions_adddup2(&fa, pipefd[1], STDOUT_FILENO);
  posix_spawn_file_actions_adddup2(&fa, pipefd[1], STDERR_FILENO);
  posix_spawn_file_actions_addclose(&fa, pipefd[0]);
  posix_spawn_file_actions_addclose(&fa, pipefd[1]);

  std::vector<std::string> envStore;
  for (char** e = environ; e && *e; ++e)
    if (std::strncmp(*e, "LC_ALL=", 7) != 0 && std::strncmp(*e, "LANG=", 5) != 0) envStore.push_back(*e);
  envStore.push_back("LC_ALL=C");
  std::vector<char*> cenv;
  for (auto& s : envStore) cenv.push_back(s.data());
  cenv.push_back(nullptr);
  std::vector<std::string> a = args;
  std::vector<char*> cargv;
  for (auto& s : a) cargv.push_back(s.data());
  cargv.push_back(nullptr);

  pid_t pid = 0;
  int rc = posix_spawnp(&pid, cargv[0], &fa, nullptr, cargv.data(), cenv.data());
  posix_spawn_file_actions_destroy(&fa);
  ::close(pipefd[1]);
  if (inFd >= 0) ::close(inFd);
  if (rc != 0) {
    ::close(pipefd[0]);
    return r;
  }

  double deadline = nowSeconds() + timeoutSec;
  bool timedOut = false;
  char buf[4096];
  for (;;) {
    double left = deadline - nowSeconds();
    if (left <= 0 || g_cancel) {
      timedOut = true;
      break;
    }
    pollfd p{pipefd[0], POLLIN, 0};
    int n = poll(&p, 1, static_cast<int>(std::min(left, 1.0) * 1000) + 1);
    if (n < 0 && errno == EINTR) continue;
    if (n > 0) {
      ssize_t k = ::read(pipefd[0], buf, sizeof buf);
      if (k > 0) {
        if (r.out.size() < (1u << 20)) r.out.append(buf, static_cast<size_t>(k));
        continue;
      }
      break;  // EOF (or error): the child closed its end
    }
  }
  ::close(pipefd[0]);
  if (timedOut) kill(pid, SIGKILL);
  int status = 0;
  waitpid(pid, &status, 0);
  if (timedOut) r.code = -2;
  else if (WIFEXITED(status)) r.code = WEXITSTATUS(status);
  else r.code = -1;

  // bluetoothctl decorates output with ANSI colour and readline markers.
  std::string clean;
  for (size_t i = 0; i < r.out.size(); ++i) {
    unsigned char c = static_cast<unsigned char>(r.out[i]);
    if (c == 0x1b && i + 1 < r.out.size() && r.out[i + 1] == '[') {
      i += 2;
      while (i < r.out.size() && !(r.out[i] >= '@' && r.out[i] <= '~')) ++i;
    } else if (c == 0x01 || c == 0x02 || c == '\r') {
      continue;
    } else {
      clean += static_cast<char>(c);
    }
  }
  r.out = std::move(clean);
  return r;
}

#endif

}  // namespace vos
