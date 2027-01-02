// libEGL.so.1 for native games: the system's own, with one gap filled.
//
// Godot up to 4.7 asks for a graphics configuration without saying which OpenGL ES version it is for.
// EGL takes that to mean ES 1, and the Pi's current driver (Mesa 26.2) no longer has ES 1, so nothing
// matches and the game stops with "Your video card drivers seem not to support the required OpenGL ES
// 3.0 version". Godot 4.8 asks properly. Here, a request that names no version and matches nothing is
// asked again for ES 3. Every other call goes straight to the real library, which this one links to.
//
// Only games started by the launcher see it (VOS_GAME_LIB_PATH in volcano-session).
#define _GNU_SOURCE
#include <dlfcn.h>
#include <string.h>

typedef int EGLint;
typedef unsigned EGLBoolean;
typedef void (*Proc)(void);
typedef EGLBoolean (*ChooseConfig)(void*, const EGLint*, void**, EGLint, EGLint*);

enum { kNone = 0x3038, kRenderableType = 0x3040, kEs3Bit = 0x40, kMaxInts = 128 };

__attribute__((visibility("default")))
EGLBoolean eglChooseConfig(void* dpy, const EGLint* attribs, void** configs, EGLint size, EGLint* count) {
  static ChooseConfig real;
  if (!real) real = (ChooseConfig)dlsym(RTLD_NEXT, "eglChooseConfig");
  if (!real) return 0;
  const EGLBoolean ok = real(dpy, attribs, configs, size, count);
  if (!ok || !count || *count != 0) return ok;

  EGLint with[kMaxInts + 3];
  int n = 0;
  for (; attribs && attribs[n] != kNone; n += 2) {
    if (attribs[n] == kRenderableType || n + 2 > kMaxInts) return ok;
    with[n] = attribs[n];
    with[n + 1] = attribs[n + 1];
  }
  with[n] = kRenderableType;
  with[n + 1] = kEs3Bit;
  with[n + 2] = kNone;
  return real(dpy, with, configs, size, count);
}

__attribute__((visibility("default")))
Proc eglGetProcAddress(const char* name) {
  static Proc (*real)(const char*);
  if (name && !strcmp(name, "eglChooseConfig")) return (Proc)eglChooseConfig;
  if (!real) real = (Proc (*)(const char*))dlsym(RTLD_NEXT, "eglGetProcAddress");
  return real ? real(name) : 0;
}
