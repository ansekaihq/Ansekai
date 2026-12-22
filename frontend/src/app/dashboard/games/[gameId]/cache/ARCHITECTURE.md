# Architecture of the game Cache page

Ansekai is the game backend platform; this folder is the panel page that shows and controls the cache of one game. Details per function: `guide/en/frontend-dashboard-game-cache/part-1.md`. Index: `guide/en/frontend-dashboard-game-cache/README.md`.

## Parts and how they talk

```
Next router -> CachePage (page.tsx, server)
                 |-- Suspense (fallback null)
                 '-- Cache: getGame(gameId) -> redirect("/dashboard") if missing
                       |-- ModuleSettings (../module-settings)
                       '-- CachePanel (cache-panel.tsx, client)
                             |-- ConfirmDialog (empty confirmation)
                             '-- fetch -> /api/game/cache*  -> backend/src/cache/routes.cpp
```

`next.config.ts` rewrites `/api/:path*` to the backend, so the browser talks to the backend through the same origin.

## Main data flows

Polling:
```
mount / gameId or version changes
  -> load() now, then every refreshMs (5000 ms)
  -> GET /api/game/cache?id=<gameId>  -> setUsage, failed=false
  -> cleanup: clearInterval + AbortController.abort()
```

Save the limit:
```
slider/number -> setLimit(MB) -> "Save" -> POST /api/game/cache/settings {gameId, maxDisk}
  ok  -> saved="saved", limit=null, version+1 (effect re-runs, reload)
  not ok / network error -> saved="failed"
```

Empty:
```
button -> ConfirmDialog -> clear() -> POST /api/game/cache/clear {gameId}
  ok -> usage set locally: memory 0, disk 0, keys 0, accountDisk -= old disk (min 0)
  not ok -> failed=true
  finally -> clearing=false, dialog closed
```

## State and where it lives

- Browser memory only (React state in `CachePanel`): `usage`, `failed`, `asking`, `clearing`, `limit`, `saving`, `saved`, `version`.
- The real data (keys, per-game disk limit) lives in the backend. The database/files side is in `backend/src/cache/` and is not covered here (unclear: exact storage details).
- No localStorage or cookies in this folder.

## Threads and locks

Browser single thread. The only concurrency is overlapping async requests: the poll interval keeps firing while a save or clear is in flight. The slider is protected from poll refreshes because `limit` wins over the server value. An `AbortController` cancels the in-flight poll on cleanup.

## Failure and recovery

- First load fails: error text "Couldn't load the cache. Try again." and no retry button; the next poll retries by itself.
- Later poll fails: old numbers stay; `failed` is true but the error text only shows when `usage` is null.
- Missing game or no access: `page.tsx` redirects to `/dashboard`.
- Save fails: "Couldn't save that. Try again." and the slider keeps the chosen value.
- `clear()` network exception is not caught (only `finally` runs); it may become an unhandled rejection (unclear: whether anything else handles it).

## Security boundaries

- The page trusts `getGame` (`@/lib/auth`) to decide who may see the game.
- The client sends `gameId` and `maxDisk`; it checks nothing for security. The backend routes must check the session and ownership (not covered by this folder).
- The number box is clamped to 0..plan MB in the UI only; the backend must enforce it too.

## Performance limits

One small GET every 5 seconds per open page. The responses are tiny. Large key counts only change numbers, no lists are rendered.

## Tests

No test file in the frontend covers this folder. Backend e2e files that touch the cache routes: `backend/tests/e2e/harness.py`, `faults.py`, `soak.py`, `latency.py`, `billing.py` (unclear: which of them exercise the panel routes specifically).

## How to add / change

- New number in the card: add the field to `CacheUsage`, return it from `panel_usage` in `backend/src/cache/routes.cpp`, add a `<div><dt>..</dt><dd>..</dd></div>` in the `<dl className={styles.traffic}>`.
- Refresh speed: edit `refreshMs`.
- New setting: add state and input like the disk slider, extend the POST body to `/api/game/cache/settings`, handle it in `panel_settings`.
- Confirm before a smaller limit: use `dropping` to open a second `ConfirmDialog` before `saveLimit`.
- Page text or title: edit `metadata` and `Cache` in `page.tsx`.
- Keep `version` in the effect dependencies, or a save will not reload.
