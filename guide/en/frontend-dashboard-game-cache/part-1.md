# frontend-dashboard-game-cache — part 1: the Cache page of a game

## What this part is

Ansekai is the game backend platform. Its panel (the "dashboard") is a Next.js web app in `Ansekai/frontend`. A **game** in the panel has several **modules** (features such as cache, storage, rooms). This part is the page of one such module: **Cache**, at the URL `/dashboard/games/<gameId>/cache`.

The cache is a place where a game keeps fast values that do not have to last. A restart of the server empties it. It has two tiers: memory, and disk (the disk part lives inside the account's cloud saves). The page shows how much of each a game uses, lets the owner empty the cache, and lets the owner set a smaller disk limit for this one game.

There are two files. `page.tsx` is a server component: it checks the game exists and draws the title and the settings button. `cache-panel.tsx` is a client component: it polls usage every 5 seconds and talks to the backend through three routes.

## How it works from start to finish

```
browser opens /dashboard/games/<id>/cache
   |
   v
page.tsx  CachePage -> Suspense -> Cache (server)
   |  getGame(gameId)  -> no game? redirect("/dashboard")
   |  draws title, ModuleSettings, subtitle
   v
CachePanel (client, "use client")
   |  GET  /api/game/cache?id=<gameId>      every 5 s  -> CacheUsage
   |  POST /api/game/cache/settings {gameId, maxDisk}  (Save / Use the whole plan)
   |  POST /api/game/cache/clear    {gameId}           (Empty the cache)
   v
backend/src/cache/routes.cpp  panel_usage, panel_settings, panel_clear
   (registered in add_routes, all RouteMode::Blocking)
```

1. The server component reads `gameId` from `params` (a Promise in this Next version), loads the game and renders the page.
2. `CachePanel` mounts, calls `load()` at once and then every 5 seconds. Until the first answer arrives it renders nothing (or an error text if the first load failed).
3. Once it has data it shows two cards: "Now" (memory, disk, keys, empty button) and "Disk of this game" (slider, number box, save).
4. A successful save bumps `version`, which restarts the polling effect and so reloads usage right away.

## Files

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/cache/cache-panel.tsx` — the interactive cache card pair

A client component (first line `"use client"`). It imports `ConfirmDialog` (a modal that asks before something cannot be undone), `bytes` (turns a number into text like "1.5 MB"), and the shared `game.module.css` styles from the parent folder (`../game.module.css`).

#### `type CacheUsage`
The shape of the JSON the backend returns from `GET /api/game/cache`. Fields: `memory` (bytes in memory used by this game), `disk` (bytes on disk used by this game), `keys` (number of keys of this game), `accountDisk` (bytes on disk used by the whole account), `memoryLimit` (what the plan keeps in memory for the owner), `diskLimit` (what the plan allows for the cache on disk of the whole account), `gameDiskLimit` (what this game allows itself; it equals the plan value when the game set nothing), `ownDiskLimit` (true when the game set its own limit). All sizes are in bytes. Only used in this file.

#### `refreshMs` (constant = 5000)
Polling interval in milliseconds.

#### `megabyte` (constant = 1000 * 1000)
One megabyte in bytes. It is decimal (1,000,000), not 1,048,576, on purpose: `bytes()` in `lib/format.ts` also uses 1e6, and its comment says plans are sold in thousands.

#### `CachePanel({ gameId })` — exported component
Parameter: `gameId` string. Returns JSX (two `<section>` cards inside a fragment), or `null`, or an error paragraph. Called only by `Cache` in `page.tsx`.

State it holds:
- `usage`: last data from the server, `null` before the first answer.
- `failed`: true when the last load (or a clear) failed.
- `asking`: whether the "Empty the cache?" dialog is open.
- `clearing`: true while the clear request runs.
- `limit`: megabytes while the slider is moved; `null` means "follow the server value".
- `saving`: true while a save runs.
- `saved`: `"saved"`, `"failed"` or `null`, shows the small status text.
- `version`: a counter. Its only job is to be a dependency of the effect so that changing it forces a reload.

**The effect (polling).** Creates an `AbortController`. Inner `load()` does `fetch("/api/game/cache?id=...")` with the abort signal. If the response is not ok it throws; otherwise it stores the JSON in `usage` and sets `failed` false. Errors named `AbortError` are ignored (they happen on cleanup); any other error sets `failed` true. It calls `load()` once, then starts `window.setInterval(load, refreshMs)`. The cleanup clears the timer and aborts the in-flight request. It re-runs when `gameId` or `version` changes. Edge case: on a failed poll, old `usage` stays on screen and `failed` is true, but the error text only shows when `usage` is still null.

**`saveLimit(maxDisk)`** (inner async function). `maxDisk` is bytes, or `null` for "use the whole plan". Sets `saving`, clears `saved`, POSTs JSON `{ gameId, maxDisk }` to `/api/game/cache/settings`. Sets `saved` to `"saved"` or `"failed"` by `response.ok`. On success it sets `limit` back to `null` (so the slider follows the server again) and increments `version` (reload). A network exception also gives `"failed"`. Finally `saving` is false. Side effect on the backend: a smaller limit drops the oldest keys of this game on disk at once (said in the source comment). Called by the "Save the limit" and "Use the whole plan" buttons.

**`clear()`** (inner async function). Sets `clearing`, POSTs `{ gameId }` to `/api/game/cache/clear`. On success it updates `usage` locally without waiting for the next poll: memory, disk and keys become 0, and `accountDisk` drops by the old `disk` (never below 0). On a not-ok response it sets `failed`. In `finally` it resets `clearing` and closes the dialog. A thrown network error is not caught here (only `finally` runs), so it becomes an unhandled promise rejection since the caller uses `void clear()` (unclear: whether anything else handles it).

**Render logic.**
- No `usage`: show "Couldn't load the cache. Try again." when `failed`, otherwise nothing. (There is no retry button; the 5 second poll retries by itself.)
- `planMegabytes = floor(diskLimit / megabyte)`: the top of the slider.
- `chosen = limit ?? round(gameDiskLimit / megabyte)`: the value shown by slider and number box.
- `dropping = chosen * megabyte < usage.disk`: true when the chosen limit is below what the game already uses on disk. Then the hint warns that saving drops the oldest keys until it fits.

**Card "Now".** A `<dl>` with three blocks: In memory (with "Your plan keeps X for you"), On disk (with "X of Y in your account"), Keys (formatted with `toLocaleString("en-US")`, "Of this game"). A hint explains: memory above the plan share is lent while the server has room and the oldest lent keys go first when it does not; the disk is part of the cloud saves and its oldest keys make room when Player Data needs it; the game picks the tier of every key. The red "Empty the cache" button opens the dialog and is disabled while clearing or when `keys === 0`. The `ConfirmDialog` shows the key count (singular "key" for 1) and the total bytes (memory + disk), with the text that every key of this game goes now and the game fills it again as it runs.

**Card "Disk of this game".** Header shows `chosen` MB of the plan total. A range input (0 to `planMegabytes`, step 1) and a number input share the same value. The slider gets two CSS variables: `--fill` (chosen share of the plan, 0 when the plan is 0) and `--used` (share of the plan the game's disk use already takes, capped at 100). The number input clamps to 0..planMegabytes and rounds, and a non-number becomes 0. Both set `limit` and clear `saved`. "Save the limit" is disabled while saving or while `limit === null` (nothing changed) and sends `chosen * megabyte`. "Use the whole plan" only shows when `ownDiskLimit` is true and sends `null`. A `role="status"` span shows "Saved." or "Couldn't save that. Try again.".

Edge cases: a polling refresh does not overwrite the slider while the user drags, because `limit` takes priority over the server value. If the plan limit is 0 the slider has no range.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/cache/page.tsx` — the server page

#### `metadata`
Sets the browser title to "Cache · Ansekai".

#### `Cache({ params })` (async server component, private)
Awaits `params` to get `gameId`, calls `getGame(gameId)` from `@/lib/auth`. If the game is missing (or the user may not see it), it calls `redirect("/dashboard")`. Otherwise it renders: a title row with `<h1>Cache</h1>` and `ModuleSettings` (from `../module-settings`; props `gameId`, `module="cache"`, `config={game.modules.cache}`, `webSdk` true when `game.sdks` includes "web"), a subtitle ("Fast values of <game name> that don't have to last, a restart of the server empties it."), and `<CachePanel gameId={game.id} />`.

#### `CachePage` (default export)
The Next.js page. Takes `PageProps<"/dashboard/games/[gameId]/cache">` and wraps `Cache` in `<Suspense fallback={null}>` so the page shows nothing while the game loads. Called by the Next router.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `refreshMs` | 5000 | usage polling interval in ms |
| `megabyte` | 1,000,000 | bytes per MB for the slider (decimal) |
| slider min / max / step | 0 / plan MB / 1 | per-game disk limit range |
| `maxDisk` | bytes or `null` | sent to the backend; `null` = use the whole plan |
| `ModuleSettings module` | `"cache"` | which module config the settings drawer edits |

Backend routes used (in `backend/src/cache/routes.cpp`, function `add_routes`): `GET /api/game/cache` (`panel_usage`), `POST /api/game/cache/clear` (`panel_clear`), `POST /api/game/cache/settings` (`panel_settings`), all `RouteMode::Blocking`. Their code is not part of this chunk.

## Things that bite

- Units: the panel uses 1,000,000 per MB. If the backend limit is not a whole number of MB, the slider rounds it.
- The slider value is `limit ?? server`. After a save `limit` must go back to `null`, or the panel stops following the server.
- `version` must stay in the effect dependencies, or a save will not trigger a reload.
- Saving a smaller limit deletes data at once (oldest keys of the game on disk). Only the empty button asks for confirmation; the save does not, it only warns in the hint.
- `clear()` updates numbers locally; the next poll may then show real values.
- The first failed load shows an error with no retry button.
- `page.tsx` redirects instead of showing a 404 when the game is missing.

## How to change it

- **Add a new number to the card (for example a hit count):** add the field to `CacheUsage` in `cache-panel.tsx`, return it from `panel_usage` in `backend/src/cache/routes.cpp`, then add a `<div><dt>..</dt><dd>..</dd></div>` inside the `<dl className={styles.traffic}>`.
- **Change the refresh speed:** edit `refreshMs`.
- **Add another cache setting (for example a memory limit):** add a state and input like the disk slider, extend the body of the POST to `/api/game/cache/settings`, and handle the new field in `panel_settings` in the backend.
- **Ask before saving a smaller limit:** use `dropping` to open a second `ConfirmDialog` before calling `saveLimit`.
- **Change the title or text of the page:** edit `metadata` and the `Cache` component in `page.tsx`.
