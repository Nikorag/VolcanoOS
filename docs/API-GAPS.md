# API gaps for Volcano OS

Volcano OS draws every non-game page natively from JSON. Web views are used for
**games only**. These are the endpoints it still needs. All are bearer-authenticated
like the rest of `/api`, JSON in/out, errors as `{ "error": string }`.

## 1. Store

**Browsing: patch ready.** The Store page reads `GET /api/store/products` and
`GET /api/store/products/[slug]`. The Hub doesn't have them yet; they are in
[../patches/zonto-hub-store-catalogue.patch](../patches/zonto-hub-store-catalogue.patch). While they are missing (404)
the page shows a QR code to the website's store instead.

**Free games** are added from the console with the existing `POST /api/store/claim`.

**Paid games** finish on a phone: the console shows a QR code to `/store/<slug>` and checks the library every
8 seconds until the game appears. This needs no server work, but the player has to sign in to the same account on the
phone. A nicer hand-over would be a pre-signed link:
  - `POST /api/store/checkout/link { slugs: string[] }` -> `{ orderId, approveUrl, expiresAt }`
  - `GET /api/store/orders/[orderId]` -> `{ status: "pending" | "paid" | "failed" | "expired" }`

The catalogue can't say what the caller owns (`/api/store/viewer` reads the website's cookie, not the bearer token), so
the console matches it against `/api/library`.

## 1b. Controller-only sign-in (done)

Built on the server and used by the launcher: OAuth 2.0 device authorization grant
(RFC 8628). `POST /api/oauth/device` returns `{ deviceCode, userCode, verificationUrl,
verificationUrlComplete, expiresIn, interval }`; the launcher shows the code and a QR of
`verificationUrlComplete`, polls `POST /api/oauth/token` with the device-code grant, and
receives `{ access_token, refresh_token, expires_in, player }`. Access tokens last 1 hour;
refresh tokens rotate on every use (`grant_type: "refresh_token"`) and last 60 days.

Still open on the server: signing out or deleting a device does not revoke refresh tokens.

## 2. Nice to have

- **Player search / profiles:** `GET /api/players/[gamertag]` (public stats, level, mutual games)
  and `GET /api/players?q=` so "Add friend" can autocomplete instead of blind-typing a gamertag.
- **Chat unread counts:** `GET /api/messages/unread` -> `[{ userId, count }]` for badges on the friends list.
  Today the launcher has to open each conversation to know. (The `/api/ws` socket would also work.)
- **Server tickets:** `POST /api/servers/[id]/join` returns only an address and port, so a game server can't tell which
  player is knocking.
- **Friend removal:** there's accept/decline for requests but no `DELETE /api/friends/[id]` to unfriend.
- **Achievements per game with game art:** `/api/achievements` returns `game {slug, name}` only;
  adding `logoUrl` would let the page show artwork without cross-referencing the library.

## Already covered natively (no server work)
Library, install, update, launch, presence and playtime; game pages (`/api/games/[slug]`: achievements, leaderboards,
release notes, friends who play, servers); invites (`/api/invites`); friends, requests, blocks, reports, activity and
chat; profile, gamertag, privacy settings and devices; free store claims.
