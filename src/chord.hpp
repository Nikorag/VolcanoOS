// Start + Select held together = Home. Kept apart from SDL so that it can be tested, and fed with the time each
// press happened, not the time somebody got round to looking at it: with a slow loop both presses and both
// releases can arrive in one go.
#pragma once

#include <map>

namespace vos {

class HomeChord {
 public:
  static constexpr double kHold = 0.6;  // seconds with both down. Long enough that a fumbled pause doesn't count

  enum class Button { Start, Select };
  enum class Result { None, StartTap, SelectTap, Home };

  // A press or release on one controller. The same pad can turn up twice (the real one and Steam's virtual
  // one), so each is followed on its own.
  Result button(int pad, Button b, bool down, double at);
  // True once for each hold, as soon as it has lasted long enough.
  bool poll(double now);
  void forget(int pad) { pads_.erase(pad); }

 private:
  struct Pad {
    bool start = false, select = false;
    bool both = false;   // were down together: neither release is a tap any more
    bool fired = false;
    double since = 0;    // when the second one went down
  };
  std::map<int, Pad> pads_;
  // One Home per hold, even if two devices report the same hands.
  double firedAt_ = -10;
  bool fire(Pad& p, double at);
};

}  // namespace vos
