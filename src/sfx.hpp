// Interface sounds, synthesised at start-up (no audio files to ship). Silent, never fatal, when
// there is no audio device.
#pragma once

#include <SDL.h>

#include <array>
#include <vector>

namespace vos {

class Sfx {
 public:
  enum Id { Move, Accept, Back, Deny, Notify, Success, kCount };

  ~Sfx() { shutdown(); }
  void play(Id id, int volumePct);
  // Let go of the audio device while a game or player runs (it may want it exclusively).
  void suspend(bool on);
  void shutdown();

  // Exposed for tests: mono samples in [-1, 1] at kRate.
  static std::vector<float> render(Id id);
  static constexpr int kRate = 48000;

 private:
  bool open();
  static void SDLCALL mix(void* self, Uint8* out, int len);
  struct Voice { int id = -1; size_t pos = 0; float gain = 0; };

  SDL_AudioDeviceID dev_ = 0;
  bool failed_ = false, suspended_ = false;
  std::array<std::vector<float>, kCount> bank_;
  std::array<Voice, 6> voices_;  // guarded by SDL_LockAudioDevice
};

}  // namespace vos
