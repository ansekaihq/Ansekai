# ARCHITECTURE: the SDK tab of a game

Detailed per-symbol notes: [part-1](../../../../../../../guide/en/frontend-dashboard-game-sdk/part-1.md). Index: [README](../../../../../../../guide/en/frontend-dashboard-game-sdk/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## What it is

One tab of the Ansekai dashboard (Next.js). It shows a game's key and client-library snippets, and lets the owner switch SDKs (`web`, `native`, `godot`, `unity`, `unity-webgl`) on or off. Words: **game key** = `game.apiKey`, sent by clients to name their game; **main** = the Ansekai backend the dashboard talks to; **module** = a feature area of a game (auth, data...).

## Parts and how they talk

```
 page.tsx (server)                         sdk-picker.tsx (browser)
 SdkPage -> Suspense -> Sdk  --props-->    SdkPicker(gameId, sdks)
   |  getGame()  (lib/auth.ts)               |  toggle(id)
   v                                         v
 backend (main) read game            fetch POST /api/game/sdks
                                             |  rewrite in next.config.ts
                                             v
                                     backend change_sdks -> games::set_sdks
```

- `SdkPage` is sync and wraps the async `Sdk` in `<Suspense fallback={null}>`.
- `Sdk` awaits `params` (a Promise in this Next.js version), calls `getGame`, redirects to `/dashboard` if no game, derives `mode`, `keyExchange`, `quantum`, `overTls`, builds the snippet strings, renders cards.
- `SdkPicker` gets `game.id` and `game.sdks` as props. No other component is involved; styles come from `../game.module.css`.

## Main data flows

Page load:

```
browser GET /dashboard/games/<id>/sdk
  -> Sdk: await params -> getGame(id)
       none -> redirect("/dashboard")
       game -> snippets (web, native, unity, godot, login, link) with game.apiKey
            -> HTML (server rendered)
```

Toggle:

```
click -> toggle(id): before = chosen; next = chosen +/- id
      -> setChosen(next); setFailed(false)        (optimistic)
      -> POST /api/game/sdks {gameId, sdks: next}
           ok     -> router.refresh()  (server page re-renders, Unity/Godot hints follow)
           !ok or network error -> setChosen(before); setFailed(true)
```

The whole list is sent each time, not one change.

## State and where it lives

- Browser memory: `chosen` and `failed` in `SdkPicker` (React `useState`). `chosen` starts from the `sdks` prop and is not re-synced from props later.
- Database: `game.sdks` is stored by the backend (`games::set_sdks`, route in `backend/src/games/routes.cpp`). This module never writes it directly.
- Files: none. No browser storage.

## Threads and locks

None in this module. The page is server rendered, the picker is single-threaded browser code. The only concurrency: two quick clicks. Each `toggle` builds `next` from the `chosen` it sees; the later request overwrites on the server; a failure rolls back to its own `before`. (unclear: whether the final screen is always the same as the server after a mixed success/failure; `router.refresh()` does not reset `chosen`.)

## How it fails and recovers

- Game missing or not the user's: `getGame` returns nothing, redirect to `/dashboard`.
- Save fails (non-ok status or network error): state rolls back, the text "Couldn't save that. Try again." shows. The status code is not shown.
- Backend answers 400 `invalid_request` / `invalid_sdks`, 401 `not_signed_in`, or a failure from `set_sdks` (seen in `change_sdks`; the exact last error line was not read).
- Suspense fallback is `null`: a blank page while loading.

## Security boundaries

- Trusts: `getGame` to return only a game the signed-in user may see. The page prints `game.apiKey` into the HTML, so it must stay behind sign-in.
- The browser does not check anything; it sends `sdks` as typed. The backend `change_sdks` checks: JSON content, signed-in user, `sdks` is an array of strings that pass `games::known_sdk`, duplicates dropped, `gameId` is a uuid and the game belongs to the user (via `set_sdks` with the user id).
- `sdk_off` is a mistake guard, not security: SDKs name themselves in each call, the game key is what lets a client in.
- Hard-coded hosts (`ansekai.dev`, port `4443`) are not read from settings.

## Performance limits

One data fetch per page view (`getGame`). Snippets are small template strings built on each render. One small POST per toggle, then a server re-render. No limits are set in this module.

## How it is tested

No test file exists for this module (none found next to the two files). (unclear: whether other test folders cover the tab, for example browser end-to-end tests.)

## How to add / change

1. Add an SDK switch: in `sdk-picker.tsx` move the entry from `engines` into `kinds` (`id`, `label`, `on`, `off`); add the id to the backend's known SDK list (`known_sdk`); in `page.tsx` add a snippet and a card, gated on `game.sdks.includes("<id>")`.
2. Change a snippet: edit the template string in `Sdk` (`web`, `native`, `unity`, `godot`, `login`, `link`). Keep `${game.apiKey}`, the guest/login ternary, and the escapes (`\\` for curl line breaks, `\\n` and `\\"` in the C code).
3. Bump the Unity package version: edit `upm/v1.4.2` in the Unity hint in `page.tsx`.
4. Change on/off explanations: edit `on` / `off` in `kinds`.
5. New connection mode in the last card: adjust `overTls`, `quantum` and the hint, add a snippet, choose it in the last `<pre>`.

Always `await params`. SDK ids must match exactly in `kinds`, in `page.tsx` and in the backend.
