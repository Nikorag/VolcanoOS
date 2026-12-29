#include "chord.hpp"

namespace vos {

bool HomeChord::fire(Pad& p, double at) {
  p.fired = true;
  for (auto& [id, other] : pads_)
    if (&other != &p && other.fired && other.both) return false;  // the same hands, seen twice
  if (at - firedAt_ < 0.25) return false;
  firedAt_ = at;
  return true;
}

HomeChord::Result HomeChord::button(int pad, Button b, bool down, double at) {
  Pad& p = pads_[pad];
  bool& mine = b == Button::Start ? p.start : p.select;
  if (down == mine) return Result::None;
  const bool held = p.start && p.select;
  mine = down;
  if (down) {
    if (p.start && p.select) {
      p.both = true;
      p.fired = false;
      p.since = at;
    }
    return Result::None;
  }
  Result r = Result::None;
  if (held && !p.fired && at - p.since >= kHold) r = fire(p, at) ? Result::Home : Result::None;
  else if (!p.both) r = b == Button::Start ? Result::StartTap : Result::SelectTap;
  if (!p.start && !p.select) p = Pad{};
  return r;
}

bool HomeChord::poll(double now) {
  bool home = false;
  for (auto& [id, p] : pads_)
    if (p.start && p.select && !p.fired && now - p.since >= kHold && fire(p, now)) home = true;
  return home;
}

}  // namespace vos
