#include "webview_util.hpp"

#include <algorithm>

#ifdef __linux__
#include <signal.h>
#endif

namespace vos {

std::vector<int> browserProcesses(const std::vector<ProcInfo>& all, int root, const std::string& profile) {
  std::vector<int> tree = descendants(all, root), out;
  tree.push_back(root);
  for (const ProcInfo& p : all) {
    if (std::find(tree.begin(), tree.end(), p.pid) == tree.end()) continue;
    // Joined up, because some builds rewrite their command line as one string with spaces.
    std::string line;
    for (const std::string& a : p.args) line += a + " ";
    if (line.empty()) continue;
    const std::string exe = line.substr(0, line.find(' ')), prog = exe.substr(exe.find_last_of('/') + 1);
    // Wrappers carry the browser's arguments too; its own helpers have a --type.
    if (prog == "bwrap" || prog == "flatpak" || prog == "sh" || prog == "bash") continue;
    const bool ours = line.find(" --user-data-dir=" + profile + " ") != std::string::npos;
    const bool helper = line.find(" --type=") != std::string::npos;
    if (ours && !helper) out.push_back(p.pid);
  }
  const std::vector<int> found = out;
  out.erase(std::remove_if(out.begin(), out.end(), [&](int p) {
    const std::vector<int> below = descendants(all, p);
    return std::any_of(below.begin(), below.end(), [&](int b) { return std::find(found.begin(), found.end(), b) != found.end(); });
  }), out.end());
  return out;
}

void closeBrowser(GameProcess& proc, const std::string& profile) {
#ifdef __linux__
  const std::vector<int> pids = browserProcesses(processList(), proc.pid(), profile);
  for (int p : pids) kill(p, SIGTERM);
  logf("asked the browser to close (%d process%s)", static_cast<int>(pids.size()), pids.size() == 1 ? "" : "es");
  if (!pids.empty()) return;  // whatever wraps it ends when it does
#endif
  proc.terminateTree();
}

bool handedOver(const std::string& log) { return log.find("existing browser session") != std::string::npos; }

std::string blinkSettings(bool linux) {
  // Without the first, a page that has moved on from the address it was opened at can't close its own window,
  // and every web game has: the launch ticket redirects.
  std::string s = "--blink-settings=allowScriptsToCloseWindows=true";
  // With no mouse plugged in Chromium tells pages there is no pointer at all, and games take the TV for a phone.
  if (linux) s += ",primaryPointerType=4,availablePointerTypes=4,primaryHoverType=2,availableHoverTypes=2";
  return s;
}

}  // namespace vos
