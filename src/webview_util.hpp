// The parts of running a browser that need no browser to test.
#pragma once

#include <string>
#include <vector>

#include "runner.hpp"

namespace vos {

// Which of `all` is the browser itself, for one started as `root` with this profile. A Flatpak browser sits below
// two bwrap processes, and perhaps a launcher of its own: asking the one we started to stop leaves the browser
// running, and on screen, so this is the innermost one that isn't a helper.
std::vector<int> browserProcesses(const std::vector<ProcInfo>& all, int root, const std::string& profile);

// Asks that browser to close: it saves what pages stored first. Falls back to everything `proc` started.
void closeBrowser(GameProcess& proc, const std::string& profile);

// The browser's output says it passed the page to one that was already running.
bool handedOver(const std::string& browserLog);

// A --blink-settings value for web games. `linux`: also say there is a mouse (see the .cpp).
std::string blinkSettings(bool linux);

}  // namespace vos
