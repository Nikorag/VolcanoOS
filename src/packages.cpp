#include "packages.hpp"

#include <algorithm>
#include <cstdlib>

#include "http.hpp"
#include "json.hpp"

namespace vos::packages {

using nlohmann::json;

namespace {

std::string baseUrl(const char* env, const char* official) {
  const char* o = std::getenv(env);
  return o && *o ? o : official;
}

std::string text(const json& j, const char* k) {
  auto it = j.is_object() ? j.find(k) : j.end();
  return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

uint64_t number(const json& j, const char* k) {
  auto it = j.is_object() ? j.find(k) : j.end();
  return it != j.end() && it->is_number_integer() && it->get<int64_t>() > 0 ? it->get<uint64_t>() : 0;
}

Result<BuildDownload> fail(const std::string& why, int status = 0) {
  Result<BuildDownload> r;
  r.status = status;
  r.error = why;
  return r;
}

std::string httpProblem(const HttpResponse& r, const std::string& who) {
  if (r.status == 0) return "Could not reach " + who + ": " + r.error;
  if (r.status == 403 || r.status == 429) return who + " is limiting requests. Try again in an hour.";
  return who + " answered with an error (HTTP " + std::to_string(r.status) + ")";
}

// "1.10.1" -> {1,10,1}; empty when it isn't a plain dotted number.
std::vector<int> parts(const std::string& v) {
  std::vector<int> out;
  size_t i = 0;
  while (i <= v.size()) {
    const size_t j = std::min(v.find('.', i), v.size());
    const std::string s = v.substr(i, j - i);
    if (s.empty() || s.size() > 6 || s.find_first_not_of("0123456789") != std::string::npos) return {};
    out.push_back(std::atoi(s.c_str()));
    i = j + 1;
  }
  return out;
}

}  // namespace

std::string sha256Digest(const std::string& d) {
  if (d.rfind("sha256:", 0) != 0 || d.size() != 7 + 64) return {};
  const std::string hex = d.substr(7);
  return hex.find_first_not_of("0123456789abcdef") == std::string::npos ? hex : std::string();
}

int compareVersions(const std::string& a, const std::string& b) {
  std::vector<int> x = parts(a), y = parts(b);
  if (x.empty() || y.empty()) return x.empty() && y.empty() ? a.compare(b) : x.empty() ? -1 : 1;
  const size_t n = std::max(x.size(), y.size());
  x.resize(n);
  y.resize(n);
  return x < y ? -1 : x > y ? 1 : 0;
}

std::string newestTag(const std::vector<std::string>& tags) {
  std::string best;
  for (auto& t : tags)
    if (parts(t).size() == 3 && (best.empty() || compareVersions(t, best) > 0)) best = t;
  return best;
}

Result<BuildDownload> parseGithubRelease(const std::string& body, const std::string& asset) {
  const json j = json::parse(body, nullptr, false);
  std::string tag = text(j, "tag_name");
  if (tag.empty()) return fail("Unreadable release information");
  if (tag[0] == 'v') tag.erase(0, 1);
  auto assets = j.find("assets");
  if (assets != j.end() && assets->is_array())
    for (auto& a : *assets) {
      if (text(a, "name") != asset) continue;
      Result<BuildDownload> r;
      r.value.info.version = tag;
      r.value.info.sha256 = sha256Digest(text(a, "digest"));
      r.value.info.sizeBytes = number(a, "size");
      r.value.url = text(a, "browser_download_url");
      // Without a checksum there is nothing to check the download against, so it isn't installed.
      if (r.value.info.sha256.empty() || !r.value.info.sizeBytes || r.value.url.empty()) return fail("Release " + tag + " has no checksum to verify it with");
      r.ok = true;
      r.status = 200;
      return r;
    }
  return fail("Release " + tag + " has no download for this device", 404);
}

Result<BuildDownload> parsePackageIndex(const std::string& index, const std::string& name, const std::string& archive) {
  size_t at = index.rfind("Package: " + name + "\n", 0) == 0 ? 0 : index.find("\nPackage: " + name + "\n");
  if (at == std::string::npos) return fail("It isn't in the package archive any more", 404);
  if (index[at] == '\n') ++at;
  const std::string entry = index.substr(at, index.find("\n\n", at) - at) + "\n";
  auto field = [&](const char* k) {
    const std::string key = std::string("\n") + k + ": ";
    const size_t i = entry.find(key);
    return i == std::string::npos ? std::string() : trim(entry.substr(i + key.size(), entry.find('\n', i + 1) - i - key.size()));
  };
  Result<BuildDownload> r;
  const std::string version = field("Version"), file = field("Filename");
  r.value.info.version = version.substr(0, version.find_first_of("+-~"));  // the part that isn't about the packaging
  r.value.info.sha256 = sha256Digest("sha256:" + field("SHA256"));
  r.value.info.sizeBytes = std::strtoull(field("Size").c_str(), nullptr, 10);
  if (r.value.info.version.empty() || r.value.info.sha256.empty() || !r.value.info.sizeBytes || file.empty() || file.find("..") != std::string::npos)
    return fail("Unreadable package information");
  r.value.url = archive + "/" + file;
  r.ok = true;
  r.status = 200;
  return r;
}

Result<BuildDownload> piPackage(const std::string& name, const std::string& exePath) {
  const std::string archive = baseUrl("VOS_PI_ARCHIVE", "https://archive.raspberrypi.com/debian");
  HttpRequest rq;
  rq.url = archive + "/dists/trixie/main/binary-arm64/Packages";
  rq.timeoutSec = 60;
  const HttpResponse r = httpRequest(rq);
  if (!r.ok()) return fail(httpProblem(r, "Raspberry Pi's package archive"));
  Result<BuildDownload> out = parsePackageIndex(r.body, name, archive);
  out.value.info.exePath = exePath;
  return out;
}

int layerForStep(const std::string& configJson, const std::string& step) {
  const json j = json::parse(configJson, nullptr, false);
  auto h = j.is_object() ? j.find("history") : j.end();
  if (h == j.end() || !h->is_array()) return -1;
  int layer = 0;
  for (auto& e : *h) {
    if (e.is_object() && e.value("empty_layer", false)) continue;  // metadata only: no layer for it
    if (text(e, "created_by").find(step) != std::string::npos) return layer;
    ++layer;
  }
  return -1;
}

Result<BuildDownload> githubRelease(const std::string& repo, const std::string& asset, const std::string& exePath) {
  HttpRequest rq;
  rq.url = baseUrl("VOS_GITHUB_API", "https://api.github.com") + "/repos/" + repo + "/releases/latest";
  rq.headers = {"Accept: application/vnd.github+json"};
  const HttpResponse r = httpRequest(rq);
  if (!r.ok()) return fail(httpProblem(r, "GitHub"));  // status stays 0: worth another try
  Result<BuildDownload> out = parseGithubRelease(r.body, asset);
  out.value.info.exePath = exePath;
  return out;
}

Result<BuildDownload> containerLayer(const std::string& repo, const std::string& step, const std::string& exePath) {
  const std::string host = baseUrl("VOS_GHCR", "https://ghcr.io"), v2 = host + "/v2/" + repo + "/";
  HttpRequest rq;
  rq.url = host + "/token?scope=repository:" + repo + ":pull";  // anonymous: the image is public
  HttpResponse r = httpRequest(rq);
  if (!r.ok()) return fail(httpProblem(r, "The download server"));
  const std::string token = text(json::parse(r.body, nullptr, false), "token");
  if (token.empty()) return fail("Unreadable reply from the download server");

  auto get = [&](const std::string& path, const char* accept) {
    HttpRequest q;
    q.url = v2 + path;
    q.bearer = token;
    q.headers = {std::string("Accept: ") + accept};
    return httpRequest(q);
  };
  r = get("tags/list?n=1000", "application/json");
  if (!r.ok()) return fail(httpProblem(r, "The download server"));
  std::vector<std::string> tags;
  json j = json::parse(r.body, nullptr, false);
  if (j.is_object() && j.contains("tags") && j["tags"].is_array())
    for (auto& t : j["tags"])
      if (t.is_string()) tags.push_back(t.get<std::string>());
  const std::string version = newestTag(tags);
  if (version.empty()) return fail("No release has been published yet", 404);

  static const char* kManifest =
      "application/vnd.oci.image.index.v1+json, application/vnd.docker.distribution.manifest.list.v2+json, "
      "application/vnd.oci.image.manifest.v1+json, application/vnd.docker.distribution.manifest.v2+json";
  r = get("manifests/" + version, kManifest);
  if (!r.ok()) return fail(httpProblem(r, "The download server"));
  j = json::parse(r.body, nullptr, false);
  if (j.is_object() && j.contains("manifests") && j["manifests"].is_array()) {
    // One entry per platform (plus attestations, os "unknown"). The files wanted here are the same in all of them.
    std::string digest;
    for (auto& m : j["manifests"])
      if (digest.empty() && m.is_object() && m.contains("platform") && text(m["platform"], "os") == "linux") digest = text(m, "digest");
    if (sha256Digest(digest).empty()) return fail("Unreadable release information");
    r = get("manifests/" + digest, kManifest);
    if (!r.ok()) return fail(httpProblem(r, "The download server"));
    j = json::parse(r.body, nullptr, false);
  }
  if (!j.is_object() || !j.contains("config") || !j.contains("layers") || !j["layers"].is_array()) return fail("Unreadable release information");
  const std::string config = text(j["config"], "digest");
  if (sha256Digest(config).empty()) return fail("Unreadable release information");
  r = get("blobs/" + config, "*/*");
  if (!r.ok()) return fail(httpProblem(r, "The download server"));
  const int at = layerForStep(r.body, step);
  if (at < 0 || at >= static_cast<int>(j["layers"].size())) return fail("Release " + version + " is packaged in a way this version of Volcano OS doesn't know", 404);

  const json& layer = j["layers"][static_cast<size_t>(at)];
  Result<BuildDownload> out;
  out.value.info.version = version;
  out.value.info.sha256 = sha256Digest(text(layer, "digest"));
  out.value.info.sizeBytes = number(layer, "size");
  out.value.info.exePath = exePath;
  if (out.value.info.sha256.empty() || !out.value.info.sizeBytes) return fail("Release " + version + " has no checksum to verify it with");
  out.value.url = v2 + "blobs/sha256:" + out.value.info.sha256;
  out.value.bearer = token;
  out.ok = true;
  out.status = 200;
  return out;
}

}  // namespace vos::packages
