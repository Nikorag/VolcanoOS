# Zonto Volcano

**Volcano OS** is the software for the **Zonto Volcano** console: a controller-first standalone games console for [Zonto Games](https://www.nikorag.co.uk), written in C++17 with SDL2.

- **Sign in on your phone:** the launcher shows a code and a QR (OAuth 2.0 device authorization grant, RFC 8628, `zonto-launcher` client); approve it on your phone and the console is signed in, no keyboard needed. Access tokens last an hour and refresh automatically with a rotating refresh token, so a console used at least every two months stays signed in. The browser flow (authorization code + PKCE over a loopback redirect) remains as a fallback (`Y` on the sign-in screen). Credentials go in the macOS Keychain (0600 file elsewhere).
- **Library** from `GET /api/library?platform=&arch=`, cached for offline use.
- **Install / update / uninstall** native builds: resumable download with a re-signed URL per attempt, SHA-256 verify, libarchive extraction (zip + tar.gz, path-traversal guarded), atomic promote, per-device install sync (`PUT /api/devices`).
- **Launch** native games as supervised processes (`.app` via `open -W`), with presence heartbeats and wall-clock playtime reporting when the game doesn't self-report.
- **Web games only** open in a separate renderer (WKWebView on macOS; a Chromium app-mode window elsewhere) using the ticketed URL from `POST /api/library/{slug}/launch`. The web view can't load anything else.
- **Native pages, no web content:** Achievements, Social (friends, requests, activity, chat), and Profile (stats, privacy settings, devices) are drawn with SDL from the JSON APIs, with an on-screen keyboard for typing.
- **Game pages:** achievements with rarity, leaderboards (everyone or friends), release notes, friends who play, and live game servers to join.
- **Store:** browse, search and filter; free games go straight into the library, paid ones finish on your phone by QR and appear by themselves. Needs [a small Hub patch](patches/README.md); until then it shows a QR code to the website.
- **Inbox:** game invites (accepting one starts the game in that lobby), friend requests and recent notifications, with a badge on Home and pop-ups during games.
- **Downloads:** a queue with progress, speed and cancel, plus every update that's waiting. Checks for free space first.
- **Settings:** Wi-Fi, Bluetooth, sound (volume, mute, output device), display (screensaver, reduced motion, clock, time zone), storage per game, a live controller tester, system health, restart / shut down, and factory reset.
- **Console manners:** screensaver, interface sounds, vibration, pinned games, offline mode, volume in the in-game menu.
- **Controller first**: stick + d-pad repeat, haptic ticks, keyboard fallback. Holding `Start+Select` for just over half a second (or Guide) = Home: opens the Volcano OS menu over a web or native game.

- **Updates itself:** the console looks for new releases of Volcano OS twice a day and installs them from Settings > System, without flashing the card. See [Releasing an update](#releasing-an-update).
- **Apps:** a small framework (`src/apps.hpp`) lets self-contained apps sit beside games on Home (the **Apps** tab). The first is a native **Jellyfin** client: Quick Connect or password sign-in, Continue watching / Next up / libraries / search, show and season pages, resume and watched sync, played through `mpv`. See [docs/APPS.md](docs/APPS.md).
- **Apps you can add**, from **Apps** in the menu (Start). Only the ones you add are on Home:
  - **chiaki-ng** (PlayStation Remote Play) and **Orbit** (live TV and media servers), straight from their own projects' releases, checksum verified. Neither is bundled. chiaki-ng's web sign-in works with only a controller (`src/padmouse.hpp`).
  - **Genki Arcade**: another console's picture through a ShadowCast, with the camera and microphone already allowed.
  - **RomM**: your own game collection. Enter the server's address once, and your account if you want to be signed in each time.
  - **Netflix**, **Prime Video** and **Disney+**: their websites, with the controller as a mouse.
- **Leaving an app:** hold Start + Select, then choose *Quit*. It works the same in every app.
- **Low power warning (Raspberry Pi):** a badge and a pop-up, over a running game too, when the voltage drops too low or the supply offers less than 3 A (the Pi 5 reports this). Settings > System shows the details.
- **In-game overlay:** Home (Guide, or hold Start+Select) opens a Volcano OS menu over a running game, and games can send toasts / achievement pop-ups through a loopback bridge. See [docs/GAME-BRIDGE.md](docs/GAME-BRIDGE.md).

## Build (macOS)
    brew install sdl2 sdl2_ttf sdl2_image libarchive cmake
    cmake -S . -B build && cmake --build build -j
    ./build/ZontoVolcano            # fullscreen; F11 toggles
    ./build/ZontoVolcano --demo --windowed   # offline fixture library
    ZONTO_API=http://localhost:3100 ./build/ZontoVolcano   # local server

## Tests
    ctest --test-dir build --output-on-failure

- `unit` (`tests/unit_tests.cpp`): parsers against responses recorded from a real Zonto-Hub, hostile archives, SHA-256, settings, and the `nmcli` / `bluetoothctl` / `wpctl` / `timedatectl` back ends against stand-ins in `tests/fake-bin`.
- `layout` (`tools/ui-lint.sh`): renders every screen at 16:9 and at the Deck's 16:10 and fails if text overlaps, leaves the screen or doesn't fit its button. `SHOTS=dir tools/ui-lint.sh` keeps the pictures.

`--demo --shot out.png --press right,right,a` renders a scripted demo frame. `--dev --press ...` drives a real run against `ZONTO_API`, with `settle`, `type:` and `shot:` steps. See `--help`.
Fonts: Figtree (OFL) in `assets/fonts`.

## The case
[case/](case/README.md) has a 3D-printable volcano case for a Raspberry Pi 5, with the Python that generates it.

## Console image (Raspberry Pi)
`./image/build.sh` builds an SD-card image: stripped Raspberry Pi OS Lite that boots straight into Volcano OS, with controller support, networking, and native **Wi-Fi** and **Bluetooth** pages in the launcher (Start -> Network / Bluetooth). See [image/README.md](image/README.md).

## Releasing an update
Consoles get the launcher, its pictures and its start script from this repository's GitHub releases. To publish one:

1. Raise the version in `CMakeLists.txt` and commit.
2. `git tag v0.3.0 && git push origin v0.3.0`. The *Release Volcano OS* workflow builds it for the Pi and publishes it.

The first lines of the release's description are shown on the console, so a plain sentence there helps.

**When the card does need flashing.** An update can't change the system underneath: packages, drivers, boot and everything else in `image/stage-volcano`. That part has a number, the image level (`image/stage-volcano/01-volcano/files/volcano-image`).

- Changed something in `image/stage-volcano`? Raise that number. The workflow refuses a release that forgets to.
- Does the launcher now *depend* on that change? Put the same number in `packaging/console/needs-image`. Older cards then say that this version needs flashing, and stay on the newest one that works for them.

**If an update is broken.** It is checked (SHA-256, and that it starts) before it is used. If it then crashes three times in a row, the console goes back to the version before it and doesn't offer that one again. The version on the card itself is never touched, and Settings > System can go back to it.

## Steam Deck (AppImage)
A portable build for the Steam Deck (and any x86_64 Linux desktop):

- **Get it:** Actions -> *Build AppImage (Steam Deck)* -> Run workflow, then download the `zonto-volcano-appimage` artifact. Or on a Linux machine: `packaging/appimage/build.sh` (output in `dist/`).
- **Install:** copy `Zonto_Volcano-<version>-x86_64.AppImage` to the Deck, `chmod +x` it, double-click it in Desktop Mode.
- **Gaming Mode:** in Steam, *Add a Non-Steam Game*, browse to the AppImage (set the file filter to "All files"). Steam Input hands the launcher your controller.
- **Web games and sign-in fallback** open in a Chromium-family browser: install *Chromium* from Discover (Flatpak). The launcher finds Flatpak browsers automatically.
- Native games need `linux/x86_64` builds on Zonto (no Proton).
- **Menu from a game with a keyboard (console image):** press F10 while a game is open.
- **Leaving a game:** hold Start + Select (Menu + View on the Deck) for just over half a second. The Volcano OS menu opens in front of the game, web or native, with Resume and Quit. While it is open the game doesn't see the controller. A game's own Exit works too.
- **Desktop Mode:** start Volcano OS from Steam there as well. Outside Steam the Deck's controls act as a mouse and keyboard, so there may be no controller for the launcher to read.
- **How the menu gets on top:** Gaming Mode shows the newest window of a program, so the menu is a new window each time; on a desktop it is one the window manager leaves on top. `VOS_OVERLAY_WINDOW=0` turns this off (see `src/overlay_sdl.cpp`).
- **Troubleshooting:** the launcher keeps a log at `~/.local/share/zonto/volcanoos/logs/volcano.log` (the previous run in `volcano.log.1`), and the browser's output in `web.log` next to it. After a session in which the menu misbehaved, look for `controller connected`, `Home pressed`, `menu window open`, `menu has the screen`, `controllers held` and `held up for`.

It is built on Debian bookworm so it runs against any newer glibc, including SteamOS's. The in-game menu was tested with a virtual controller in containers (arm64, software graphics), under the Deck's own compositor (gamescope, in its Steam mode) and under KDE's, over a small native game and Chromium. This version has not been run on a real Deck yet.

## Status
- **macOS:** developed here; every flow above was run end to end against a local Zonto-Hub.
- **Linux (arm64: Debian 13, what the Pi image uses, and Debian 12):** builds and passes the unit tests. On Debian 13 the installable apps were installed from their real servers and used with a virtual controller under the console's own compositor, with software graphics. Self-updating, and going back from an update that crashes, were run there against a stand-in for GitHub. RomM was checked against real 5.4.1 and 5.5.2 servers. Not tried yet: chiaki-ng with a PlayStation, Genki Arcade with a ShadowCast, and the streaming services with an account.
- **Raspberry Pi image:** see [image/README.md](image/README.md) for exactly what has been checked. It has not been booted on a Pi yet, and no physical controller has been tried with this version (the tests use a virtual one).
- **Windows:** code paths are written but untested.
