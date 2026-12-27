#include "sfx.hpp"

#include <algorithm>
#include <cmath>

#include "util.hpp"

namespace vos {

namespace {
struct Note { float at, len, f0, f1, gain; };  // seconds, seconds, Hz glide, level
}

std::vector<float> Sfx::render(Id id) {
  std::vector<Note> n;
  switch (id) {
    case Move: n = {{0, 0.045f, 520, 470, 0.22f}}; break;
    case Accept: n = {{0, 0.09f, 440, 450, 0.30f}, {0.045f, 0.13f, 660, 665, 0.30f}}; break;
    case Back: n = {{0, 0.09f, 420, 400, 0.28f}, {0.045f, 0.12f, 300, 290, 0.28f}}; break;
    case Deny: n = {{0, 0.10f, 190, 170, 0.36f}}; break;
    case Notify: n = {{0, 0.22f, 587, 587, 0.28f}, {0.11f, 0.32f, 880, 880, 0.26f}}; break;
    case Success: n = {{0, 0.20f, 523, 523, 0.24f}, {0.09f, 0.22f, 659, 659, 0.24f}, {0.18f, 0.40f, 784, 784, 0.26f}}; break;
    default: return {};
  }
  float end = 0;
  for (auto& x : n) end = std::max(end, x.at + x.len);
  std::vector<float> out(static_cast<size_t>(end * kRate) + 1, 0.f);
  for (auto& x : n) {
    const size_t a = static_cast<size_t>(x.at * kRate), len = static_cast<size_t>(x.len * kRate);
    double ph = 0;
    for (size_t i = 0; i < len && a + i < out.size(); ++i) {
      const float t = static_cast<float>(i) / len;
      ph += 6.283185307 * (x.f0 + (x.f1 - x.f0) * t) / kRate;
      const float attack = std::min(1.f, i / (0.004f * kRate));  // no click at the start...
      const float env = attack * (1 - t) * (1 - t);              // ...or at the end
      out[a + i] += x.gain * env * static_cast<float>(std::sin(ph) + 0.22 * std::sin(2 * ph) + 0.08 * std::sin(3 * ph));
    }
  }
  for (float& s : out) s = std::max(-1.f, std::min(1.f, s));
  return out;
}

bool Sfx::open() {
  if (dev_) return true;
  if (failed_) return false;
  if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
    logf("interface sounds off: %s", SDL_GetError());
    failed_ = true;
    return false;
  }
  if (bank_[0].empty())
    for (int i = 0; i < kCount; ++i) bank_[i] = render(static_cast<Id>(i));
  SDL_AudioSpec want{}, got{};
  want.freq = kRate;
  want.format = AUDIO_F32SYS;
  want.channels = 1;
  want.samples = 512;
  want.callback = &Sfx::mix;
  want.userdata = this;
  dev_ = SDL_OpenAudioDevice(nullptr, 0, &want, &got, 0);
  if (!dev_) {
    logf("interface sounds off: %s", SDL_GetError());
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    failed_ = true;
    return false;
  }
  SDL_PauseAudioDevice(dev_, 0);
  return true;
}

void SDLCALL Sfx::mix(void* self, Uint8* out, int len) {
  Sfx* s = static_cast<Sfx*>(self);
  float* o = reinterpret_cast<float*>(out);
  const int n = len / static_cast<int>(sizeof(float));
  std::fill(o, o + n, 0.f);
  for (Voice& v : s->voices_) {
    if (v.id < 0) continue;
    const std::vector<float>& b = s->bank_[v.id];
    for (int i = 0; i < n && v.pos < b.size(); ++i) o[i] += b[v.pos++] * v.gain;
    if (v.pos >= b.size()) v.id = -1;
  }
  for (int i = 0; i < n; ++i) o[i] = std::max(-1.f, std::min(1.f, o[i]));
}

void Sfx::play(Id id, int volumePct) {
  if (suspended_ || volumePct <= 0 || id >= kCount || !open()) return;
  SDL_LockAudioDevice(dev_);
  Voice* pick = &voices_[0];
  for (Voice& v : voices_) {
    if (v.id == id && v.pos < kRate / 50) { pick = nullptr; break; }  // the same sound just started
    if (v.id < 0) pick = &v;
  }
  if (pick) *pick = Voice{id, 0, volumePct / 100.f};
  SDL_UnlockAudioDevice(dev_);
}

void Sfx::suspend(bool on) {
  suspended_ = on;
  if (on) shutdown();
  else failed_ = false;  // the device may be back
}

void Sfx::shutdown() {
  if (!dev_) return;
  SDL_CloseAudioDevice(dev_);
  dev_ = 0;
  for (Voice& v : voices_) v = Voice{};
  SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

}  // namespace vos
