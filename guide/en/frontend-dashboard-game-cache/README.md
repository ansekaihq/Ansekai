# frontend-dashboard-game-cache

## What this module is

Ansekai is the game backend platform. Its web panel (the "dashboard") is a Next.js app in `Ansekai/frontend`. In the panel, every game has modules (features such as cache, storage, rooms). This module is the panel page for the **Cache** feature of one game, at the URL `/dashboard/games/<gameId>/cache`.

The cache keeps fast values for a game that do not have to last. A server restart empties it. It has two tiers: memory, and disk (the disk part lives inside the account's cloud saves). The page shows how much of each the game uses, lets the owner empty the cache, and lets the owner set a smaller disk limit for this one game.

It is only two files. It holds no data itself: all numbers come from the backend.

## Where it sits

```
browser
  |  opens the page
  v
Next.js (frontend)  page.tsx  ->  cache-panel.tsx (client)
  |  fetch /api/game/cache ...   (Next rewrites /api/* to the backend, see frontend/next.config.ts)
  v
backend (C++)  backend/src/cache/routes.cpp
  panel_usage / panel_settings / panel_clear
```

- Called by: the Next.js router (page) and a signed-in game owner (the panel).
- Calls: `getGame` from `@/lib/auth`, `ModuleSettings` from `../module-settings`, `ConfirmDialog` from `@/components/ui/confirm-dialog`, `bytes` from `@/lib/format`, styles from `../game.module.css`, and three backend routes.

## Files

| File | What it holds | Details |
|---|---|---|
| `frontend/src/app/dashboard/games/[gameId]/cache/page.tsx` | Server page: `metadata`, `Cache`, `CachePage`. Checks the game exists, draws title and settings button. | [part-1.md](part-1.md#files) |
| `frontend/src/app/dashboard/games/[gameId]/cache/cache-panel.tsx` | Client component `CachePanel`, `type CacheUsage`, constants `refreshMs`, `megabyte`. Polling, empty button, disk limit slider. | [part-1.md](part-1.md#files) |
| `frontend/src/app/dashboard/games/[gameId]/cache/ARCHITECTURE.md` | How the pieces fit, failure and test notes. | [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/[gameId]/cache/ARCHITECTURE.md) |

Everything is in one part file: [part-1.md](part-1.md).

## Key concepts

- **Module**: one feature of a game in the panel (here `cache`).
- **Server component / client component**: `page.tsx` runs on the server; `cache-panel.tsx` (`"use client"`) runs in the browser and polls.
- **Polling**: the panel asks the backend for usage every `refreshMs` = 5000 ms.
- **Two tiers**: memory and disk. The game picks the tier of each key.
- **Per-game disk limit**: a smaller limit than the plan. Saving a smaller one drops the oldest keys of the game on disk at once.
- **`maxDisk`**: bytes sent to the backend; `null` means use the whole plan.
- **`limit` state**: megabytes while the slider moves; `null` follows the server.
- **MB is decimal**: `megabyte` = 1,000,000.

## Reading order for a newcomer

1. This README, to see the picture.
2. [part-1.md](part-1.md), section "How it works from start to finish".
3. `page.tsx` (short), then `cache-panel.tsx`.
4. [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/[gameId]/cache/ARCHITECTURE.md) for failure modes and change recipes.
5. The backend side: `backend/src/cache/routes.cpp` (not covered by this module).
