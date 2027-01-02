// Volcano OS: the software for the Zonto Volcano, a standalone console for Zonto Games.
#include <cstdio>
#include <cstring>
#include <string>

#include "app.hpp"

#ifdef _WIN32
#include <SDL_main.h>
#endif

using namespace vos;

static void usage() {
  std::puts(
      "Zonto Volcano - Volcano OS " VOS_VERSION " (standalone console for Zonto Games)\n\n"
      "  --version             print the version and exit\n"
      "  --windowed            start in a window instead of fullscreen\n"
      "  --fullscreen          force fullscreen\n"
      "  --size WxH            window size when windowed (default 1600x900)\n"
      "  --demo                offline fixture library (no network, fake installs)\n"
      "  --screen NAME         with --demo: signin | signin-phone | system | wifi | bluetooth | sound | display |\n"
      "                        storage | controllers | about[-update | -ready | -flash] | achievements | social | profile | store |\n"
      "                        product | product-buy | game | game-achievements | game-boards |\n"
      "                        game-notes | game-servers | inbox | downloads | saver | jellyfin[-...] |\n"
      "                        apps | NAME[-problem | -tile | -menu | -panel] for any other app below |\n"
      "                        romm-setup | romm-error | low-power[-about | -game]\n"
      "  --press a,b,x,right   scripted inputs, with --demo or --dev: up down left right a b x y lb rb start home,\n"
      "                        wait:SECS, settle (loading, installs and games are done),\n"
      "                        type:TEXT (into the on-screen keyboard), shot:FILE.png,\n"
      "                        pad:+a pad:-a pad:lefttrigger=1 pad:unplug (a pretend controller)\n"
      "  --dev                 let --press drive a real (non-demo) run, then quit\n"
      "  --app NAME            open an app straight away (installing it first), skipping Zonto sign-in, for\n"
      "                        development: jellyfin | chiaki | orbit | romm | genki | netflix | prime-video |\n"
      "                        disney-plus\n"
      "  --fake-game PATH      with --demo: really run this executable for native launches (overlay testing)\n"
      "  --ui-lint             exit 3 if a key prompt overlaps text, a button or another prompt\n"
      "  --shot FILE.png       render a few frames, save a screenshot, exit\n"
      "  --shot-frame N        frame number to capture (default 150)\n\n"
      "Environment: ZONTO_API (server), ZONTO_PLATFORM / ZONTO_ARCH (build target),\n"
      "             VOS_DATA_DIR (data directory)");
}

static bool parseAction(const std::string& s, Action& a) {
  static const struct { const char* n; Action a; } k[] = {
      {"up", Action::Up}, {"down", Action::Down}, {"left", Action::Left}, {"right", Action::Right},
      {"a", Action::Accept}, {"b", Action::Back}, {"x", Action::X}, {"y", Action::Y},
      {"lb", Action::LB}, {"rb", Action::RB}, {"start", Action::Start}, {"home", Action::Home}};
  for (auto& e : k)
    if (s == e.n) {
      a = e.a;
      return true;
    }
  return false;
}

int main(int argc, char** argv) {
  Options o;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "--help" || a == "-h") { usage(); return 0; }
    else if (a == "--version") { std::puts(VOS_VERSION); return 0; }
    else if (a == "--windowed") o.windowed = true;
    else if (a == "--fullscreen") o.fullscreen = true;
    else if (a == "--demo") o.demo = true;
    else if (a == "--dev") o.dev = true;
    else if (a == "--ui-lint") o.lint = true;
    else if (a == "--screen") o.screen = next();
    else if (a == "--app") o.app = next();
    else if (a == "--fake-game") o.fakeGame = next();
    else if (a == "--shot") o.shotPath = next();
    else if (a == "--shot-frame") o.shotFrame = std::atoi(next().c_str());
    else if (a == "--size") {
      std::string v = next();
      std::sscanf(v.c_str(), "%dx%d", &o.width, &o.height);
    } else if (a == "--press") {
      std::string v = next();
      size_t p = 0;
      while (p <= v.size()) {
        size_t c = v.find(',', p);
        std::string tok = v.substr(p, c == std::string::npos ? std::string::npos : c - p);
        Action act;
        ScriptStep st;
        const size_t colon = tok.find(':');
        const std::string arg = colon == std::string::npos ? "" : tok.substr(colon + 1);
        const std::string word = tok.substr(0, colon);
        if (parseAction(tok, act)) st.action = act;
        else if (word == "wait") { st.kind = ScriptStep::Wait; st.secs = std::atof(arg.c_str()); }
        else if (word == "settle") st.kind = ScriptStep::Settle;
        else if (word == "type") { st.kind = ScriptStep::Type; st.text = arg; }
        else if (word == "pad") { st.kind = ScriptStep::Pad; st.text = arg; }
        else if (word == "shot") { st.kind = ScriptStep::Shot; st.text = arg; }
        else {
          std::fprintf(stderr, "--press: unknown step '%s'\n", tok.c_str());
          return 2;
        }
        o.script.push_back(st);
        if (c == std::string::npos) break;
        p = c + 1;
      }
    } else {
      std::fprintf(stderr, "unknown option: %s\n", a.c_str());
      usage();
      return 2;
    }
  }
  App app(std::move(o));
  return app.run();
}
