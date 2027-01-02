// Where installable apps come from. They are not part of Volcano OS: each is fetched from its own
// project's official release when the player asks for it, and checked against the SHA-256 published there.
//
//   chiaki-ng   the AppImage on the project's GitHub release
//   Orbit       the browser build, which its release workflow publishes as a container image; the one
//               layer that holds the site is downloaded, not the web server around it
//   Widevine    what the streaming services need to play anything, from Raspberry Pi's own package archive
//
// The lookups are blocking (run them on a worker). VOS_GITHUB_API, VOS_GHCR and VOS_PI_ARCHIVE point them at a
// test server.
#pragma once

#include <string>
#include <vector>

#include "api.hpp"

namespace vos::packages {

// The newest release of `repo` ("owner/name") and its file called `asset`.
Result<BuildDownload> githubRelease(const std::string& repo, const std::string& asset, const std::string& exePath);
// The newest x.y.z tag of the public image `repo`, and the layer made by the build step containing `step`.
Result<BuildDownload> containerLayer(const std::string& repo, const std::string& step, const std::string& exePath);

// The package `name` in Raspberry Pi's archive for this Debian release.
Result<BuildDownload> piPackage(const std::string& name, const std::string& exePath);

// ---- pure parts, unit tested --------------------------------------------------------------------
Result<BuildDownload> parseGithubRelease(const std::string& body, const std::string& asset);
Result<BuildDownload> parsePackageIndex(const std::string& index, const std::string& name, const std::string& archive);
std::string newestTag(const std::vector<std::string>& tags);          // highest plain x.y.z, "" if none
int compareVersions(const std::string& a, const std::string& b);      // <0, 0, >0
std::string sha256Digest(const std::string& digest);                  // "sha256:<64 hex>" -> the hex, else ""
// Index into the manifest's layers for the history entry containing `step`; -1 if it isn't there.
int layerForStep(const std::string& configJson, const std::string& step);

}  // namespace vos::packages
