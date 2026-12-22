# frontend-dashboard-game-sdk — module index

## What this module is

Ansekai is a game backend: accounts, data, rooms, plugins and files that a game developer uses instead of writing a server. The **dashboard** is the Next.js website where the developer manages a game. This module is one tab of that dashboard: the **SDK tab** of a game, at the route `/dashboard/games/[gameId]/sdk`.

An SDK is a client library a game links in to talk to Ansekai (Web, Native C/C++, Unity, Godot). The tab does two things:

1. It shows the game key (`game.apiKey`) and copy-paste code snippets with the real key filled in.
2. It lets the developer switch each SDK on or off for the game. A switched-off SDK gets the error `sdk_off` from the server.

It is two files: `page.tsx` (server component, builds the page) and `sdk-picker.tsx` (client component, the switches). It has no CSS file; it uses `../game.module.css`.

## Where it sits

```
developer's browser
   |  GET /dashboard/games/<id>/sdk
   v
Next.js (frontend)  --- page.tsx --- getGame() in lib/auth.ts ---> backend (main) reads the game
   |
   |  click on a switch: sdk-picker.tsx
   v
POST /api/game/sdks {gameId, sdks}  --(next.config.ts rewrite /api/:path*)--> backend change_sdks (games/routes.cpp)
```

- Who calls it: the game menu (`game-menu.tsx`, entry "SDK") links to the route. Nothing else imports these files.
- What it calls: `getGame` from `@/lib/auth`, the shared `../game.module.css`, and the backend route `POST /api/game/sdks`. The backend route checks the signed-in user, that `sdks` is an array of known SDK names, and that `gameId` is a uuid owned by the user.

## Files

| File | What it holds | Where to read |
|---|---|---|
| `page.tsx` | `metadata`, async `Sdk` (loads the game, builds snippet strings, renders the cards), default export `SdkPage` (Suspense wrapper) | [part-1](part-1.md#files), [Sdk](part-1.md#sdk-params--async-private), [SdkPage](part-1.md#sdkpage-params--default-export) |
| `sdk-picker.tsx` | constants `engines` and `kinds`, client component `SdkPicker`, inner `toggle` | [engines](part-1.md#engines-constant), [kinds](part-1.md#kinds-constant), [SdkPicker](part-1.md#sdkpicker-gameid-sdks--exported), [toggle](part-1.md#toggleid-async-inner-function) |
| (no CSS of its own) | styles come from `../game.module.css` | [part-1](part-1.md#files) |
| settings and limits | routes, URLs, SDK ids, flags | [Settings](part-1.md#settings-constants-and-limits) |
| pitfalls and recipes | hard-coded hosts, Unity version, id matching | [Things that bite](part-1.md#things-that-bite), [How to change it](part-1.md#how-to-change-it) |

Source files: [page.tsx](../../../frontend/src/app/dashboard/games/%5BgameId%5D/sdk/page.tsx), [sdk-picker.tsx](../../../frontend/src/app/dashboard/games/%5BgameId%5D/sdk/sdk-picker.tsx). Architecture: [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/sdk/ARCHITECTURE.md).

## Key concepts

- **Game key**: `game.apiKey`, the string a client sends (header `X-Ansekai-Key`) to say which game it is. It is printed in the page HTML, so only the signed-in owner may see this page.
- **SDK id**: one of `web`, `native`, `godot`, `unity`, `unity-webgl`. The list of enabled ids is `game.sdks`.
- **`sdk_off`**: the error the server gives when an SDK that is off calls in.
- **Module and mode**: a module is a feature area (e.g. auth). `game.modules.auth.mode` says how its connection runs: `http`, `websocket`, or a sealed link on TCP, UDP or WebTransport.
- **`overTls`**: mode is `http` or `websocket`, so a plain HTTPS `curl` is enough. Otherwise the page shows the "open a session" call.
- **`quantum`**: `keyExchange !== "tls"`, meaning the post-quantum key exchange (ML-KEM); the session body then carries a public key.
- **Optimistic update**: `toggle` changes the switch first, saves after, and rolls back on failure.

## Reading order for a newcomer

1. This README, then "What this part is" and "How it works" in [part-1](part-1.md).
2. `page.tsx`: `Sdk`, then the snippets, then the cards.
3. `sdk-picker.tsx`: `kinds`, then `toggle`.
4. [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/sdk/ARCHITECTURE.md) for flows, failures and security.
5. "Things that bite" and "How to change it" before editing.
