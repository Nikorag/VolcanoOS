// The parts of the web apps (web_apps.hpp, romm_app.hpp) that are plain text in, text out. Unit tested.
#pragma once

#include <string>

namespace vos::web {

// Chromium's per-profile settings file with ours put in and the rest kept: no password, notification or location
// pop-ups, and the camera and microphone already allowed for `captureOrigin` ("https://host", or "" for none).
// Chromium would otherwise ask each time in a bubble that is awkward to reach from a sofa.
// `zoom` makes every page that much larger (1 = leave it).
std::string preferences(const std::string& existing, const std::string& captureOrigin, double zoom = 1);

// What someone types for a server, tidied: "HTTP://192.168.1.20:8080/login" -> "http://192.168.1.20:8080". Typed
// without http or https it comes back without, and the caller has to try both. "" if it can't be an address.
std::string serverOrigin(const std::string& typed);

// The version in the reply to RomM's /api/heartbeat; "" if that isn't what it is.
std::string rommVersion(const std::string& heartbeat);
// Where to start: RomM 4.2 to 5.4 have a full-screen mode made for a controller, later ones work with one everywhere.
std::string rommStart(const std::string& version);

// A browser extension for RomM's pages, and only those (`origin`). It signs in once per visit if nobody is signed in
// and there is an account (`basic`) to do it with. And it tells the launcher whether RomM is asking someone to sign
// in ("sign-in") or not ("app"), through the launcher's local server (bridge.hpp).
std::string rommManifest(const std::string& origin);
struct Launcher {
  int port = 0;
  std::string token;
};
std::string rommPageScript(const std::string& origin, const std::string& start, const std::string& basic, const Launcher& launcher);
// The same every time: Chromium may go on using the one from an earlier visit.
std::string rommRelayScript();
std::string basicAuth(const std::string& user, const std::string& password);  // base64 of user:password

}  // namespace vos::web
