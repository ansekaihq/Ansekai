# frontend-dashboard-game-stats

## What this module is
Ansekai is the game backend platform. Its web panel (the "dashboard") is a Next.js app in `Ansekai/frontend`. When a developer opens one of their games, a side menu shows tabs. This module is the page of the "Stats" tab: `/dashboard/games/<gameId>/stats`.

The module is one file, `page.tsx`. It loads the game, prints a title and a subtitle, and puts one component, `ActivityPanel`, on screen. `ActivityPanel` is not part of this module. It lives in `../activity-panel.tsx`, is a client component, and draws the player activity charts.

## Where it sits
```
browser -> Next.js (frontend, server side)
             -> StatsPage / Stats  (this module)
                  -> getGame() in src/lib/auth.ts -> GET {backendUrl}/api/game?id=...  (main backend)
                  -> <ActivityPanel>  (browser) -> GET /api/game/metrics?id=&range=
```
- Who calls it: Next.js routing, when the URL matches. The only link to it is the `Stats` entry in `game-menu.tsx`.
- What it calls: `getGame` (backend request with the user's cookie headers, `cache: "no-store"`), `redirect` from `next/navigation`, `ActivityPanel`, and the shared CSS module `../game.module.css`.
- The admin panel has a different page, `/[admin]/stats`. It is another module.

## Files
| file | what it holds | where in the part |
|---|---|---|
| `page.tsx` | `metadata` constant | [part-1](part-1.md#metadata-exported-constant) |
| `page.tsx` | `Stats`, the async server component that loads the game and renders | [part-1](part-1.md#stats-params--private-async-server-component) |
| `page.tsx` | `StatsPage`, the default export, wraps `Stats` in `Suspense` | [part-1](part-1.md#statspage-params--default-export) |

There are no CSS files and no test files in this module.

## Key concepts
- Dashboard: the Next.js web panel for game developers.
- Server component: React code that runs on the server and sends HTML. `Stats` is one.
- Dynamic segment: the folder `[gameId]`; the URL part there becomes the game id. In this Next.js version `params` is a Promise.
- `redirect()`: throws a special exception that Next.js turns into an HTTP redirect. Never catch it.
- `Suspense`: lets Next.js send the layout first and the content when the data is ready. Here the fallback is `null` (blank).
- `getGame`: returns the game, or `null` for 404/401, redirects to `/dashboard/games/<id>/down` for 503, throws on other errors.

## Reading order
1. This README.
2. [part-1](part-1.md), the full walkthrough (the page is short).
3. `ARCHITECTURE.md` next to `page.tsx` (flows, failures, security, how to change).
4. `getGame` in `frontend/src/lib/auth.ts` and `../activity-panel.tsx`, the two things the page depends on.

Turkish version: [../../tr/frontend-dashboard-game-stats/README.md](../../tr/frontend-dashboard-game-stats/README.md)
