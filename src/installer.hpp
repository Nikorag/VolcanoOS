// Native build install/update/uninstall.
//
// Layout (machine-local, never roaming):
//   <data>/games/<slug>/<version>/       the extracted build
//   <data>/games/<slug>/manifest.json    which version is installed + how to run it
//
// An install is download (resumable, URL re-signed per attempt) -> SHA-256
// verify -> extract into <version>.incoming -> confirm the executable ->
// rename into place. An interrupted install therefore never becomes "the"
// installed version. Cancelling keeps the .part so the next try resumes.
// Jobs queue: one downloads and unpacks at a time, so an SD card and a home connection
// aren't split several ways.
// Save data is never touched: games keep it outside this tree.
#pragma once

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "api.hpp"
#include "util.hpp"

namespace vos {

struct Installed {
  std::string slug, version, exePath, launchArgs, sha256;
  fs::path root() const;                 // <games>/<slug>
  fs::path versionDir() const;           // <games>/<slug>/<version>
  fs::path executable() const;           // versionDir / exePath
};

struct InstallJob {
  enum Phase { Queued, Preparing, Downloading, Verifying, Extracting, Finalizing, Done, Failed, Cancelled };
  std::string slug, name;
  uint64_t order = 0;  // place in the queue
  std::atomic<int> phase{Queued};
  std::atomic<uint64_t> done{0}, total{0};
  std::atomic<bool> cancel{false};
  std::thread worker;

  std::string message() const;
  void setMessage(std::string m);
  float fraction() const {
    uint64_t t = total.load();
    return t ? static_cast<float>(done.load()) / static_cast<float>(t) : 0.f;
  }
  const char* phaseLabel() const;
  bool active() const { return phase.load() <= Finalizing; }

 private:
  mutable std::mutex m_;
  std::string message_;
};

// Where a title's build comes from and how it is unpacked. The default is a Zonto game: the store
// signs a URL for an archive. Apps (see apps.hpp) bring their own.
struct InstallSource {
  enum Format {
    Archive,
    AppImage,
    Deb,    // a Debian package: an archive holding another one
    Local,  // nothing to fetch: installing only records that the player wants it (a website as an app)
  };
  Format format = Archive;
  std::function<Result<BuildDownload>()> resolve;  // blocking; empty = ask the Zonto API
  std::string subdir;                              // keep only this folder of an archive, as the top level
  uint64_t unpackedBytes = 0;                      // 0 = guess from the archive's size
  std::function<std::string(const fs::path& dir)> check;  // can it run here? "" = yes, else what to tell the player
};

class Installer {
 public:
  Installer(Api& api, MainQueue& main) : api_(api), main_(main) {}
  ~Installer();

  // Called on the main thread when a job ends (any outcome).
  std::function<void(const std::string& slug, bool ok, bool cancelled, const std::string& msg)> onFinished;

  void scan();
  const Installed* installed(const std::string& slug) const;
  std::vector<std::pair<std::string, std::string>> installs() const;  // (slug, version)
  std::shared_ptr<InstallJob> job(const std::string& slug) const;
  std::vector<std::shared_ptr<InstallJob>> jobs() const;  // oldest first

  bool start(const std::string& slug, const std::string& name, const BuildInfo& expected, InstallSource source = {});
  void cancel(const std::string& slug);
  bool uninstall(const std::string& slug);

  void setDemo(bool d) { demo_ = d; }
  // Demo mode only: pretend a version is on disk.
  void injectInstalled(const Installed& i) {
    std::lock_guard<std::mutex> l(m_);
    installed_[i.slug] = i;
  }

 private:
  bool waitTurn(const std::shared_ptr<InstallJob>& job);
  void runJob(std::shared_ptr<InstallJob> job, BuildInfo expected, const InstallSource& source);
  void runLocal(const std::shared_ptr<InstallJob>& job);
  void runDemo(std::shared_ptr<InstallJob> job, BuildInfo expected);
  // `target`: what is now on disk. Recorded on the main thread, which hands out pointers to it.
  void finish(const std::shared_ptr<InstallJob>& job, InstallJob::Phase p, const std::string& msg, const Installed* target = nullptr);

  Api& api_;
  MainQueue& main_;
  bool demo_ = false;
  mutable std::mutex m_;
  std::map<std::string, Installed> installed_;
  std::map<std::string, std::shared_ptr<InstallJob>> jobs_;
  uint64_t nextOrder_ = 1;
};

}  // namespace vos
