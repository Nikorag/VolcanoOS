#include "updater.hpp"

#include <cstdio>
#include <cstdlib>
#include <vector>

#include "api.hpp"
#include "cmd.hpp"
#include "extract.hpp"
#include "http.hpp"
#include "json.hpp"
#include "packages.hpp"
#include "sha256.hpp"

#ifndef _WIN32
#include <unistd.h>
#endif

namespace vos {

using nlohmann::json;

namespace {

constexpr const char* kRepo = "Nikorag/VolcanoOS";

fs::path systemDir() { return dataDir() / "system"; }

std::string line(const fs::path& p) {
  std::string t;
  readFile(p, t);
  return trim(t.substr(0, t.find('\n')));
}

std::set<std::string> failedVersions() {
  std::string t;
  readFile(systemDir() / "failed", t);
  std::set<std::string> out;
  for (size_t i = 0; i < t.size();) {
    const size_t j = std::min(t.find('\n', i), t.size());
    if (const std::string v = trim(t.substr(i, j - i)); !v.empty()) out.insert(v);
    i = j + 1;
  }
  return out;
}

std::string sha256Of(const fs::path& file) {
  std::FILE* f = std::fopen(file.string().c_str(), "rb");
  if (!f) return {};
  Sha256 h;
  std::vector<char> buf(1 << 20);
  for (size_t n; (n = std::fread(buf.data(), 1, buf.size(), f)) > 0;) h.update(buf.data(), n);
  std::fclose(f);
  return Sha256::hex(h.finish());
}

}  // namespace

// "volcano-os-0.3.0-aarch64-image1.tar.gz"
bool Updater::parseAsset(const std::string& name, const std::string& version, const std::string& arch, int& image) {
  const std::string head = "volcano-os-" + version + "-" + arch + "-image", tail = ".tar.gz";
  if (name.size() <= head.size() + tail.size() || name.rfind(head, 0) != 0 || name.substr(name.size() - tail.size()) != tail) return false;
  const std::string n = name.substr(head.size(), name.size() - head.size() - tail.size());
  if (n.size() > 4 || n.find_first_not_of("0123456789") != std::string::npos) return false;
  image = std::atoi(n.c_str());
  return image > 0;
}

Updater::Choice Updater::choose(const std::string& releases, const std::string& have, int level, const std::string& arch, const std::set<std::string>& failed) {
  Choice out;
  const json j = json::parse(releases, nullptr, false);
  if (!j.is_array()) return out;
  auto text = [](const json& o, const char* k) {
    auto it = o.find(k);
    return it != o.end() && it->is_string() ? it->get<std::string>() : std::string();
  };
  auto yes = [](const json& o, const char* k) {
    auto it = o.find(k);
    return it != o.end() && it->is_boolean() && it->get<bool>();
  };
  for (auto& r : j) {
    if (!r.is_object() || yes(r, "draft") || yes(r, "prerelease")) continue;
    SystemRelease s;
    s.version = text(r, "tag_name");
    if (!s.version.empty() && s.version[0] == 'v') s.version.erase(0, 1);
    if (packages::newestTag({s.version}).empty() || packages::compareVersions(s.version, have) <= 0 || failed.count(s.version)) continue;
    auto assets = r.find("assets");
    if (assets == r.end() || !assets->is_array()) continue;
    for (auto& a : *assets) {
      if (!a.is_object() || !parseAsset(text(a, "name"), s.version, arch, s.image)) continue;
      auto size = a.find("size");
      s.size = size != a.end() && size->is_number_unsigned() ? size->get<uint64_t>() : 0;
      s.sha256 = packages::sha256Digest(text(a, "digest"));
      s.url = text(a, "browser_download_url");
      s.notes = trim(text(r, "body"));
      if (!s.size || s.sha256.empty() || s.url.empty()) break;  // nothing to check the download against
      SystemRelease& best = s.image <= level ? out.available : out.needsImage;
      if (!best || packages::compareVersions(s.version, best.version) > 0) best = s;
      break;
    }
  }
  // Only worth a mention if it is newer than what can be had without one.
  if (out.needsImage && out.available && packages::compareVersions(out.available.version, out.needsImage.version) >= 0) out.needsImage = {};
  return out;
}

Updater::Updater(Pool& pool, MainQueue& main, bool demo) : pool_(pool), main_(main), demo_(demo) {
  if (demo_) {
    level_ = 1;
    return;
  }
#ifdef __linux__
  const char* file = std::getenv("VOS_IMAGE_LEVEL_FILE");  // tests
  level_ = std::atoi(line(file && *file ? file : "/etc/volcano-image").c_str());
#endif
  // Downloaded in an earlier run, and waiting for a restart.
  const std::string next = line(systemDir() / "current");
  if (supported() && !next.empty() && packages::compareVersions(next, VOS_VERSION) > 0) {
    available_.version = next;
    state_ = State::Ready;
  }
}

Updater::~Updater() {
  cancel_ = true;
  if (worker_.joinable()) worker_.join();
}

float Updater::progress() const {
  const uint64_t t = total_;
  return t ? static_cast<float>(done_.load()) / static_cast<float>(t) : 0.f;
}

bool Updater::fromUpdate() const {
  std::error_code ec;
  const char* root = std::getenv("VOS_ROOT");
  return root && *root && fs::equivalent(fs::path(root).parent_path(), systemDir(), ec) && !ec;
}

void Updater::check(std::function<void(bool)> done) {
  if (!supported() || state_ != State::Idle) return;
  if (demo_) {
    available_ = {"9.9.9", "Apps have a page of their own, and the console can update itself.", "", "", 21ull << 20, 1};
    return done(true);
  }
  state_ = State::Checking;
  struct Reply { bool ok = false; std::string error; Choice choice; };
  pool_.run<Reply>(
      main_, [level = level_] {
        const char* api = std::getenv("VOS_GITHUB_API");
        HttpRequest rq;
        rq.url = std::string(api && *api ? api : "https://api.github.com") + "/repos/" + kRepo + "/releases?per_page=30";
        rq.headers = {"Accept: application/vnd.github+json"};
        const HttpResponse r = httpRequest(rq);
        Reply out;
        out.ok = r.ok();
        if (r.ok()) out.choice = choose(r.body, VOS_VERSION, level, buildTarget().second, failedVersions());
        else out.error = r.status ? "GitHub answered with an error (HTTP " + std::to_string(r.status) + ")" : "Could not reach GitHub: " + r.error;
        return out;
      },
      [this, done = std::move(done)](Reply r) {
        state_ = State::Idle;
        error_ = r.error;
        if (r.ok) {
          available_ = r.choice.available;
          needsImage_ = r.choice.needsImage;
        } else {
          logf("update check: %s", r.error.c_str());
        }
        done(r.ok);
      });
}

void Updater::download(std::function<void(bool)> done) {
  if (!supported() || state_ != State::Idle || !available_) return;
  if (demo_) {
    state_ = State::Ready;
    return done(true);
  }
  if (worker_.joinable()) worker_.join();
  state_ = State::Downloading;
  error_.clear();
  cancel_ = false;
  done_ = 0;
  total_ = available_.size;
  worker_ = std::thread([this, r = available_, done = std::move(done)] {
    const std::string err = install(r);
    main_.post([this, err, done] {
      state_ = err.empty() ? State::Ready : State::Idle;
      error_ = cancel_ ? "" : err;
      if (!err.empty()) logf("update: %s", err.c_str());
      done(err.empty());
    });
  });
}

void Updater::demoScreen(const std::string& which) {
  if (!demo_) return;
  if (which == "flash") needsImage_.version = "9.9.9";
  else check([](bool) {});
  if (which == "ready") download([](bool) {});
}

std::string Updater::install(const SystemRelease& r) {
  const fs::path dir = systemDir(), file = dir / (r.version + ".tar.gz"), incoming = dir / (r.version + ".incoming"), target = dir / r.version;
  std::error_code ec;
  fs::create_directories(dir, ec);
  fs::remove_all(incoming, ec);
  for (auto& f : fs::directory_iterator(dir, ec))  // parts of a release that has been replaced since
    if (f.path().extension() == ".gz" && f.path() != file) fs::remove(f.path(), ec);
  if (const fs::space_info sp = fs::space(dir, ec); !ec && sp.available < r.size * 5) return "Not enough space. Free up about " + humanBytes(r.size * 5) + ".";

  DownloadRequest rq;
  rq.url = r.url;
  rq.file = file;
  rq.cancel = &cancel_;
  rq.progress = [this](uint64_t now, uint64_t) { done_ = now; };
  DownloadResult d;
  for (int attempt = 0; attempt < 4 && !d.completed; ++attempt) {
    uint64_t have = fs::exists(file, ec) ? static_cast<uint64_t>(fs::file_size(file, ec)) : 0;
    if (have >= r.size) {  // whole, or not ours: the checksum knows
      d.completed = have == r.size;
      if (d.completed) break;
      fs::remove(file, ec);
      have = 0;
    }
    if (attempt) std::this_thread::sleep_for(std::chrono::seconds(2));
    rq.resumeFrom = have;
    d = httpDownload(rq);
    if (d.cancelled) return "Cancelled";
    if (d.status == 416) fs::remove(file, ec);
  }
  if (!d.completed) return "The download failed: " + (d.error.empty() ? "no answer" : d.error);
  if (sha256Of(file) != r.sha256) {
    fs::remove(file, ec);
    return "The download was damaged. Try again.";
  }

  const ExtractResult x = extractArchive(file, incoming, {}, &cancel_);
  if (!x.ok) {
    fs::remove_all(incoming, ec);
    return x.cancelled ? "Cancelled" : "The update could not be unpacked: " + x.error;
  }
  // It has to be what it says it is, and start here: --version needs no screen but does need every library.
  const CmdResult v = runCmd({(incoming / "bin" / "ZontoVolcano").string(), "--version"}, 20);
  if (v.code != 0 || trim(v.out) != r.version || !fs::exists(incoming / "libexec" / "session", ec)) {
    logf("update %s does not run here (%d): %s", r.version.c_str(), v.code, firstLine(v.out).c_str());
    fs::remove_all(incoming, ec);
    fs::remove(file, ec);
    return "The update doesn't run on this console.";
  }
  fs::remove_all(target, ec);
  fs::rename(incoming, target, ec);
  if (ec) return "The update could not be put in place: " + ec.message();
  fs::remove(file, ec);
  fs::remove(dir / "attempts", ec);
#ifndef _WIN32
  sync();  // all of it on the card before anything points at it
#endif
  if (!writeFileAtomic(dir / "current", r.version + "\n")) return "The update could not be recorded.";
#ifndef _WIN32
  sync();
#endif
  return {};
}

bool Updater::useBuiltIn() {
  std::error_code ec;
  if (!demo_) fs::remove(systemDir() / "current", ec);
  return !ec;
}

void Updater::markHealthy() {
  if (demo_ || !fromUpdate()) return;
  const fs::path dir = systemDir();
  const std::string now = fs::path(std::getenv("VOS_ROOT")).filename().string();
  std::error_code ec;
  fs::remove(dir / "attempts", ec);
  if (line(dir / "good") != now) {
    writeFileAtomic(dir / "good", now + "\n");
    logf("version %s runs well", now.c_str());
  }
  // Left from earlier updates. Not one that is waiting for a restart, nor one being downloaded.
  const std::string next = line(dir / "current");
  for (auto& d : fs::directory_iterator(dir, ec)) {
    const std::string n = d.path().filename().string();
    if (d.is_directory(ec) && n != now && n != next && state_ != State::Downloading) fs::remove_all(d.path(), ec);
  }
}

}  // namespace vos
