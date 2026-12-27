// Run a system tool (nmcli, bluetoothctl, wpctl, timedatectl) without a shell and capture its
// output. Blocking: call it from the worker pool.
#pragma once

#include <string>
#include <vector>

namespace vos {

struct CmdResult {
  int code = -1;    // exit status, -1 = could not run, -2 = timed out
  std::string out;  // stdout + stderr, colour codes stripped
};

// LC_ALL=C keeps the tools' output unlocalised so it can be parsed.
// `input` goes to the tool's stdin (keeps secrets out of the process list). At most a pipe's worth, 4 KB.
CmdResult runCmd(const std::vector<std::string>& args, double timeoutSec, const std::string& input = {});
// Kill whatever is still running and make further calls fail fast (used at shutdown).
void cmdCancelAll();

std::vector<std::string> lines(const std::string& s);  // non-empty lines
std::string firstLine(const std::string& s);           // trimmed

}  // namespace vos
