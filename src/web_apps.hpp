// Websites as apps: Genki Arcade (the picture from a ShadowCast capture card), Netflix, Prime Video and Disney+.
// They are made for a mouse, so the controller works one while they run (pointer.hpp). See romm_app.hpp for RomM.
#pragma once

#include <string>
#include <vector>

#include "ext_apps.hpp"

namespace vos {

struct Site {
  std::string id, name, tagline, blurb;
  std::string url;
  Color accent;
  std::string credit;
  bool capture = false;  // uses the camera and microphone: allowed beforehand, for this site only
  bool drm = false;      // plays protected video: needs Widevine
};

class SiteApp : public BrowserApp {
 public:
  SiteApp(AppContext& c, Site s);
  Info info() const override;
  std::string status() const override;
  PointerUse pointer() const override { return PointerUse::On; }
  Pointer::Back pointerBack() const override { return site_.capture ? Pointer::Back::Escape : Pointer::Back::Browser; }
  std::vector<std::vector<std::string>> typeSteps() const override;

  static std::vector<Site> sites();
  // Types into whatever box has the cursor, in place of what is in it. "-" is the text, from stdin.
  static std::vector<std::vector<std::string>> typeIntoPage();
  // Puts our settings into the browser profile (web::preferences). Not while the browser runs: it would undo them.
  static void prepareProfile(const fs::path& profile, const std::string& captureOrigin, double zoom = 1);

 protected:
  std::vector<Step> steps() const override;
  std::vector<Control> controls() const override;
  bool start(std::string& err) override;

 private:
  Site site_;
};

}  // namespace vos
