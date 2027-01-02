#include "overlay.hpp"

namespace vos {

#if !defined(__APPLE__) && !defined(__linux__)
std::unique_ptr<OverlayWindow> createOverlayWindow(SDL_Window*) { return nullptr; }
#endif

}  // namespace vos
