# Game <-> Volcano OS bridge

Games can put toasts, achievement pop-ups and a status line on the Volcano OS
overlay. Players open the overlay's menu with **Home** (Guide, or hold Start+Select for just over half a second).

## What the player sees
- **Toasts / achievements:** top-right, ~5.5s, max 3 on screen. Games are rate limited to a burst of 5 then 1 per second.
- **Menu (Home):** resume, switch to launcher / quit, session timer, your game's status line, friends online.
- **Invites:** the launcher checks `GET /api/invites` (every 30s in a game, every minute otherwise) and shows "X invited you".
  The player accepts from the console's Inbox, which starts the game with the lobby code (below). During a game the
  launcher never accepts one: the game does that itself through the API.

## Native games
The launcher starts a loopback-only HTTP server per session and passes:

| env var | value |
| --- | --- |
| `ZONTO_LAUNCHER_URL` | `http://127.0.0.1:<port>` |
| `ZONTO_LAUNCHER_TOKEN` | random bearer token, valid for this session only |
| `ZONTO_GAME_SLUG` | the game's slug |
| `ZONTO_LOBBY` | only when the player accepted an invite: the lobby code to join |
| `ZONTO_SERVER_ADDRESS`, `ZONTO_SERVER_PORT` | only when the player picked a server on the game's page |

If these are unset the game wasn't started by Volcano OS: do nothing.

```
POST $ZONTO_LAUNCHER_URL/v1/notify
Authorization: Bearer $ZONTO_LAUNCHER_TOKEN
{"kind":"achievement","title":"Forgemaster","body":"Forge a blade with three runes."}
```
- `kind`: `toast` (default) | `achievement` | `status`. Anything else is a 400.
- `title` <= 80 chars, `body` <= 200 chars. Text only; control characters are stripped.
- `POST /v1/status {"text":"Chapter 3"}` sets the status line shown in the menu.
- `GET /v1/ping` -> `{"ok":true,"launcher":"volcano-os","version":"..."}`.
- 401 without the token, 202 when accepted. Responses are fire-and-forget: never block gameplay on them.

## Leaving a game
- **Native games:** quit the process. Exit code 0 means all is well; anything else is shown to the player as a crash.
- **Web games:** call `window.close()`. Under Volcano OS it always ends the session, whatever the page's history (browsers
  normally refuse once a page has navigated, and the launch ticket redirects). `ZontoLauncher.exit()` does the same where it
  exists (macOS). Save first: the page goes away at once. In an ordinary browser tab `window.close()` does nothing, so go
  somewhere sensible if the page is still there:

```js
function exitGame() {
  if (window.ZontoLauncher?.exit) window.ZontoLauncher.exit();
  else window.close();
  setTimeout(() => { location.href = "https://www.nikorag.co.uk"; }, 400);
}
```

## Web games
On macOS Volcano OS injects `window.ZontoLauncher` before the page loads. Elsewhere web games run in Chromium, without it.
Check for each function before calling it: apps such as Orbit get an object with other functions.
```js
if (window.ZontoLauncher) {
  ZontoLauncher.notify({ title: "Round 3", body: "Fight!" });
  ZontoLauncher.achievement("Forgemaster", "Forge a blade with three runes.");
  ZontoLauncher.setStatus("Chapter 3");
  ZontoLauncher.exit();  // ends the session
}
window.addEventListener("zontolauncher", () => { /* injected after the page started */ });
```

An accepted invite reaches a web game as `?zonto_lobby=<code>` on its URL.

## `@zonto/sdk` support (already in the SDK; shown here for reference)
```ts
// sdk/src/launcher.ts
export function launcherNotify(ev: { kind?: "toast"|"achievement"|"status"; title?: string; body?: string }) {
  const w = globalThis as any;
  if (w.ZontoLauncher) return w.ZontoLauncher[ev.kind === "achievement" ? "achievement" : ev.kind === "status" ? "setStatus" : "notify"]?.(
    ...(ev.kind === "achievement" ? [ev.title, ev.body] : ev.kind === "status" ? [ev.body] : [ev]));
  const url = process.env.ZONTO_LAUNCHER_URL, token = process.env.ZONTO_LAUNCHER_TOKEN;  // native/Node hosts
  if (url && token) fetch(url + "/v1/notify", { method: "POST", headers: { Authorization: `Bearer ${token}` }, body: JSON.stringify(ev) }).catch(() => {});
}
// and in unlockAchievement(): after a successful API call, launcherNotify({ kind: "achievement", title: name, body: description })
```
Calling it from `unlockAchievement` gives every integrated game achievement pop-ups with no per-game work.

## Platform notes
- macOS: the overlay is a click-through, always-on-top window that never takes focus. It floats over windowed and
  borderless games and games in their own fullscreen Space. It may not appear over exclusive-fullscreen Metal/OpenGL apps.
- Linux (the console, Steam Deck, desktops): the menu is a window of its own that covers the game. Toasts are not shown over a
  game, because that window would hide it. In the console's and the Deck's Gaming Mode the game loses keyboard focus while the
  menu is open; on a desktop it doesn't.
- Windows: no overlay window yet. The menu is drawn inside the launcher window.
- Linux: the game gets no controller input while the menu is open. It does see Start and Select go down first, so it may pause.
  Elsewhere it still receives the controller.
