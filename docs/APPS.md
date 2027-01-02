# Apps

Apps are self-contained programs that live next to games on Home (the **Apps** tab, and at the end of **All**). The ones that aren't installed are only on the **Apps** page, which is in the menu (Start). They draw their own screens with the same toolkit as the rest of the launcher, keep their own account, and can hand the screen to an external player.

## The framework (`src/apps.hpp`)

An app derives from `AppModule` and is registered in `App::initApps()` (`src/app.cpp`).

| You implement | What it is for |
| --- | --- |
| `info()` | id, name, tagline, blurb, tile art (`file://` URL), accent colour |
| `open()` | the player opened it from Home |
| `handle(Action)` | controller input; return `true` to close the app (Back at the top level) |
| `draw(now, dt, style)` | one frame |
| `tick(now)` | once per frame while the app is on screen |
| `status()` | the "Account" line on Home's info card |
| `pointer()` | the app needs a mouse: the controller becomes one (below) |
| `loadDemo()` / `demoScreen(name)` | fixtures for `--demo` and screenshots |
| `sessionAction / sessionTick / sessionEnded / sessionStatus` | while a player process runs (below) |

The `AppContext` it receives gives it the `Gfx`, `Art` (cached remote images), the worker `Pool` + `MainQueue`, toasts, the on-screen keyboard (`text`), a confirm dialog and `launch`.

### Playback sessions

`ctx.launch(AppLaunch{exe, args, env, title})` starts the player as a normal session. While it runs:

- The launcher keeps reading the controller and relays presses to `sessionAction`, so an app can drive its player (the player does not need gamepad support).
- `sessionTick` runs every frame; `sessionEnded(exitCode)` when the process exits.
- **Home** (Guide, or Start + Select) opens the Volcano OS menu over the player where an overlay window exists; elsewhere it stops playback and returns to the launcher.
- **Quit** in that menu ends any app with one press and returns to the launcher.
- Apps are not games: no Zonto presence, no playtime, no game invites.

### The controller as a mouse (`src/pointer.*`)

For websites made for a mouse. On the console it is a real input device (`/dev/uinput`), so a USB mouse works beside it. `PointerUse::On` starts with it, `Offered` puts *Mouse* in the in-app menu, and `ctx.pointer(on)` switches it while the app runs.

Left stick moves, right stick scrolls, A clicks, B goes back (or Esc), Y is the space bar, the d-pad is the arrow keys and X opens the on-screen keyboard. The app doesn't see the controller itself meanwhile, so no press counts twice.

Apps appear on Home as `GameEntry`s with slug `app:<id>`; `App::primaryFor` turns that into an **Open** button.

## Jellyfin (`src/jellyfin*.{hpp,cpp}`, `src/mpv_ipc.*`)

- `Jellyfin` is the blocking REST client (run it on the Pool): LAN discovery (UDP 7359), probe, Quick Connect, password sign-in, views / resume / next up / latest / children / search / seasons / episodes, mark played, and playback reports.
- `JellyfinApp` is the UI: setup (server list or address, Quick Connect code, password), Home rows, library grid, show/movie/episode pages, search.
- `MpvIpc` talks to mpv's `--input-ipc-server` socket: it observes `time-pos`, `duration` and `pause`, and sends commands.

**Playback.** The launcher runs `mpv` fullscreen on the direct-play stream (`/Videos/<id>/stream?static=true`), with the access token in an `X-Emby-Token` header (never in the URL or `ps`), `--start=` for resume. Start, progress (every 10 s) and stop are reported to `/Sessions/Playing*`, so resume points and watched state follow you to other devices.

**Controller during playback:** A play/pause, ◀ ▶ seek 10 s, LB / RB seek 60 s, ▲ ▼ volume, X subtitles, Y audio track, Start/Select show progress, B stop.

**State.** `jellyfin.json` in the data directory (mode 0600) holds the device id and the session. Signing out forgets the token.

**mpv.** Found on `PATH` (plus the usual Homebrew/`/usr/bin` locations); set `VOS_MPV` to override. The SD-card image installs it.

### Not built yet

Transcoding fallback (everything is direct play, so a file the device cannot decode will not play), sidecar subtitle files, music and live TV, multiple users per server, and Windows remote control (`MpvIpc` is a no-op there; playback still starts).

### Testing without a server

```sh
python3 tools/mock-jellyfin.py --port 18096 --log /tmp/reports.log &   # user jamie / pw; Quick Connect approves on the 2nd poll
VOS_MPV=tools/fake-mpv.py FAKE_MPV_LOG=/tmp/mpv.log \
  ZontoVolcano --app jellyfin --windowed          # --app skips Zonto sign-in
```

`--demo --screen jellyfin | jellyfin-detail | jellyfin-movie | jellyfin-grid | jellyfin-setup | jellyfin-code | jellyfin-password` render fixture screens (they are part of `tools/ui-lint.sh`).

## Apps the player installs (`src/ext_apps.*`)

Volcano OS does not include these. Each is on the **Apps** page until the player chooses **Install**, and is then downloaded from its own project's official release. After that it is on Home too.

| | chiaki-ng (PlayStation Remote Play) | Orbit (live TV and media servers) |
| --- | --- | --- |
| Comes from | the AppImage on its GitHub release | the browser build that its release workflow publishes as a container image; only the layer with the site is downloaded |
| Download / on disk | 158 MB / 425 MB | 1.7 MB / 3.3 MB |
| Runs as | its own program | Chromium, showing files served from this device |
| Needs | Linux, C library 2.38 or newer (Debian 13), Vulkan 1.2 or OpenGL | Chromium |

- **Checked.** A download is only used if it matches the SHA-256 published with the release. A release without one isn't installed. chiaki-ng is also started once, without a screen, before it replaces the previous version.
- **Updates** are looked for when the library refreshes (at most every 6 hours) and never get in the way of opening the app: *Update to ...* is in the app's menu (X).
- **Uninstall** keeps the app's settings. **Uninstall and forget** and a factory reset remove them. They live in `app-data/<id>/` in the data directory, readable only by the console's user.
- **Nothing goes to Zonto** about these apps.

### Using chiaki-ng

The guide page opens the first time, and later from the app's menu (*How it works*).

- **To quit:** hold **Start + Select** for a second, then choose *Quit chiaki-ng*. On chiaki-ng's own main screen, Back offers to quit as well. The Guide button is the PlayStation button here, so it doesn't open the Volcano OS menu.
- **To type:** move to a text box, open the same menu and choose *Type text*. (chiaki-ng has no on-screen keyboard. The text is sent with `wtype`, which the console image includes.)
- Holding Start + Select also reaches the PlayStation as Options + Create, because chiaki-ng reads the controller itself. While the menu or keyboard is open the controller is Volcano's alone.
- If it stops straight away, its guide page offers the other graphics mode (Vulkan or OpenGL).

### Using Orbit

D-pad and A / B as usual, X for "hold OK", Y play / pause, LB / RB rewind and fast forward. The on-screen keyboard opens by itself for text boxes. Quit from its sidebar or from the Volcano OS menu.

Orbit's browser build can't play everything its Android app can: MPEG-2 video and AC-3 sound, common on broadcast TV, are not supported by the browser.

`src/webhost.*` serves the site on `localhost:47831` (this device only) and adds a small script that turns controller presses into the keys Orbit expects. The port is fixed because the browser files Orbit's settings under it. The browser's cross-site check is switched off for Orbit's own profile, because playlists and media servers rarely allow web pages to read them; the page can't load code from anywhere else.

**Set up from your phone.** Orbit's Settings offers a QR code that opens a form on the player's phone (`window.ZontoLauncher.phoneSetup`, added by the same script). While the code is on screen, and for ten minutes at most, `PhonePage` serves that one page on the console's home-network address, on a port and handler of its own: Orbit's files and the controller script stay on `localhost`. The address holds a one-time token, and Orbit seals what is typed with a key that is in the QR code but never sent. Orbit closes the page after the first save.

### Websites: Genki Arcade, Netflix, Prime Video, Disney+ (`src/web_apps.*`)

Each opens in its own Chromium profile, in a window without an address bar, with the controller as a mouse. They are entries in `SiteApp::sites()`, so another site is a few lines there and a picture in `assets/apps`.

- **Genki Arcade** has the camera and microphone allowed beforehand, for `arcade.genkithings.com` only, through the profile's own settings file. B is Esc there, which leaves full screen.
- **The streaming services** need Widevine, Google's copy protection, which may not be shipped with Volcano OS. It is downloaded from Raspberry Pi's package archive when one of them is installed (7.5 MB), checked, and kept per app. On another computer they need Google Chrome. Services send browsers a lower quality than TV boxes.

### RomM (`src/romm_app.*`)

- **Server details:** the address is checked with RomM's `/api/heartbeat`, trying `https` and then `http`, and the account with `/api/users/me`. They are in `app-data/romm/server.json`, readable only by the console's user. The password is kept as it was typed, because RomM needs it again each time.
- **Signing in:** with an account saved, a small browser extension signs in once per visit. Without one, or if that fails, RomM's own sign-in page opens: the controller is a mouse there, X opens the keyboard, and it turns back into a normal controller once you are in. The extension notices which page is showing and tells the launcher. It only runs on that server's address.
- **Where it starts:** RomM 4.2 to 5.4 open in their controller mode (`/console`), later ones on the normal page, which works with a controller.
- **On plain `http`** browsers keep controllers from web pages, so that one address is treated as if it were secure.

### Adding another

Derive from `ExternalApp` (or `BrowserApp` for something that runs in the browser), fill in `pkg_` (where it comes from, its size, a credit line) and `start()`, and register it in `App::initApps()`. `packages::githubRelease` and `packages::containerLayer` cover the two kinds of source. `packages::piPackage` gets a file out of a package in Raspberry Pi's archive, and `InstallSource::Local` is for apps with nothing to download. `VOS_GITHUB_API`, `VOS_GHCR` and `VOS_PI_ARCHIVE` point them at a test server.
