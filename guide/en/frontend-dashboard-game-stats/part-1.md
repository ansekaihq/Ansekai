# frontend-dashboard-game-stats — part 1: the Stats page of a game

## What this part is
Ansekai is the game backend platform. Its web panel (the "dashboard") is a Next.js app in `Ansekai/frontend`. A developer opens one of their games in the panel and sees a side menu with tabs. One tab is "Stats".

This module is only one file: the page for that tab. The page itself does almost nothing. It loads the game, shows a title and a subtitle, and puts one component, `ActivityPanel`, on screen. `ActivityPanel` (in the parent folder, file `activity-panel.tsx`, not part of this module) draws the player activity charts.

The route is `/dashboard/games/<gameId>/stats`. The folder name `[gameId]` is a Next.js dynamic segment: whatever is in the URL at that place becomes the game id.

## How it works from start to finish
```
browser opens /dashboard/games/<id>/stats
   -> Next.js renders StatsPage (sync)
        -> <Suspense fallback={null}>
             -> Stats (async server component)
                  await params           -> gameId
                  getGame(gameId)        -> GET {backendUrl}/api/game?id=...
                    null?  -> redirect("/dashboard")
                    503?   -> getGame itself redirects to /dashboard/games/<id>/down
                  render h1 + subtitle + <ActivityPanel gameId=...>
```
The menu link comes from `game-menu.tsx`, which has the entry `{ href: `${root}/stats`, icon: "stats", label: "Stats" }`. That is the only caller that links here (grep checked). The admin panel has its own separate `/[admin]/stats` page; it is a different module.

## Files
### `Ansekai/frontend/src/app/dashboard/games/[gameId]/stats/page.tsx` — the Stats tab of a game
This is a Next.js App Router page. It runs on the server. It imports `getGame` from `@/lib/auth`, `ActivityPanel` from `../activity-panel`, and the shared CSS module `../game.module.css` (used for the `title` and `subtitle` classes, shared with the other game tabs).

#### `metadata` (exported constant)
A Next.js `Metadata` object with `title: "Stats · Ansekai"`. Next.js puts it in the browser tab title. No side effects.

#### `Stats({ params })` (private async server component)
- Parameter: `params`, a `Promise<{ gameId: string }>`. In this Next.js version route params arrive as a promise, so it is awaited first.
- Calls `getGame(gameId)`. This does a `fetch` to the backend `/api/game?id=<id>` with the user's request headers and `cache: "no-store"` (never cached). Network side effect only; nothing is written.
- If `getGame` returns `null` (backend said 404 or 401: no such game, or not yours / not logged in), it calls `redirect("/dashboard")`. `redirect` throws a special Next.js exception, so code after it does not run.
- If the backend answers 503 (the game's server is down or has not taken the game yet), `getGame` itself redirects to `/dashboard/games/<id>/down`, so this page never sees it.
- Other non-OK backend statuses: `getGame` throws `Error("Loading the game failed with <status>")`, which Next.js shows as an error page.
- Returns a fragment: an `<h1>` "Stats", a `<p>` subtitle "What the players of {game.name} did, a point a minute for two days and a point an hour for three months." and `<ActivityPanel gameId={game.id} />`. The subtitle describes the data resolution: one point per minute for the last two days, one point per hour for three months. The page itself does not compute this; it only describes what `ActivityPanel` shows (unclear: where the resolution is enforced, it is not in this file).
- Edge case: `game.name` is inserted as a React text node, so it is escaped automatically.

#### `StatsPage({ params })` (default export)
- The page component Next.js calls. Type `PageProps<"/dashboard/games/[gameId]/stats">` is a Next.js generated helper type that knows the route params.
- It is synchronous and only wraps `<Stats params={params} />` in `<Suspense fallback={null}>`. Because `Stats` awaits data, Suspense lets Next.js stream the layout first. The fallback is `null`, so the user sees nothing in the content area until the data is ready.

## Settings, constants and limits
| name | value | meaning |
|---|---|---|
| `metadata.title` | `"Stats · Ansekai"` | browser tab title |
| route | `/dashboard/games/[gameId]/stats` | where the page lives |
| fetch cache | `no-store` (inside `getGame`) | game data is always fresh |
| redirect on missing game | `/dashboard` | where a bad or foreign game id goes |
| subtitle resolution text | 1 point/minute for 2 days, 1 point/hour for 3 months | text only, not enforced here |

## Things that bite
- `params` is a Promise. Forgetting `await` gives a Promise object instead of the id.
- `redirect()` throws. Do not wrap it in try/catch or it will be swallowed.
- The subtitle numbers are hard-coded text. If the data retention changes in the backend, this sentence must be edited by hand.
- `fallback={null}` means a blank area while loading, no spinner.
- Every game tab repeats the same pattern (load game, redirect if null). The game is fetched again on each tab; there is no shared cache (`cache: "no-store"`).

## How to change it
1. To change the title or tab name: edit `metadata.title` here and the `label: "Stats"` entry in `game-menu.tsx`.
2. To add another panel on this page: add the component after `<ActivityPanel ... />` inside the fragment in `Stats`; pass it `game.id`.
3. To change the retention sentence: edit the `<p className={styles.subtitle}>` text in `Stats`, after you changed the backend limits.
4. To show a loading placeholder: replace `fallback={null}` in `StatsPage` with a component.
5. To change what the charts show, edit `activity-panel.tsx` (another module), not this file.
