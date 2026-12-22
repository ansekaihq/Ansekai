# Architecture: dashboard game Stats page

Module: `frontend/src/app/dashboard/games/[gameId]/stats`. One file, `page.tsx`. Route: `/dashboard/games/<gameId>/stats`.

## Parts and how they talk
```
game-menu.tsx (link "Stats")
      |
      v
StatsPage (sync, default export)
  <Suspense fallback={null}>
      |
      v
Stats (async server component)
  |-- await params           -> gameId
  |-- getGame(gameId)  ----> main backend  GET /api/game?id=   (src/lib/auth.ts)
  |-- redirect("/dashboard") when null
  `-- renders h1 + p + <ActivityPanel gameId>  (client component, ../activity-panel.tsx)
```
Styles come from the shared `../game.module.css` (classes `title`, `subtitle`).

## Main data flows
Page load:
```
browser GET /dashboard/games/<id>/stats
  -> Next.js: StatsPage -> Suspense -> Stats
       getGame: fetch(backendUrl/api/game?id=<encoded>, user headers, no-store)
          200 -> game -> HTML with ActivityPanel
          404/401 -> null -> redirect /dashboard
          503 -> redirect /dashboard/games/<id>/down
          other -> throw Error("Loading the game failed with <status>")
```
Charts, after the page is in the browser (not this module): `ActivityPanel` fetches `/api/game/metrics?id=&range=` with range `24h`, `7d` or `30d`, and again every 60 seconds.

## State and where it lives
This module keeps no state: no memory, database or files. Game data is fetched on every request (`cache: "no-store"`). Chart state (range, series, failed flag) lives in `ActivityPanel` in the browser.

## Threads and locks
None. It is a plain async function on the Next.js server, one run per request.

## How it fails and recovers
- Unknown or foreign game, or not logged in: redirect to `/dashboard`.
- Game server down: `getGame` redirects to the `down` page of the game.
- Other backend errors or network failure: the error is thrown and Next.js shows its error page. Nothing retries; the user reloads.
- While loading, the content area is blank (`fallback={null}`).
- Chart load failures are handled inside `ActivityPanel`, not here.

## Security boundaries
- Trusts: the backend decision about who owns the game. The page does not check ownership itself; it only follows the `null` answer.
- Checks: `getGame` sends the user's cookie headers and `encodeURIComponent`s the id. `game.name` is rendered as a React text node, so it is escaped.
- The page passes only `game.id` to the client component.

## Performance limits
One backend request per page view, uncached. Every game tab fetches the game again. No other cost here.

## How it is tested
No test file exists in this module (checked: none under the `stats` folder). The only tests in the frontend found are under `src/lib/kumi`, which are unrelated.

## How to add / change
- Rename the tab: edit `metadata.title` here and `label: "Stats"` in `game-menu.tsx`.
- Add another panel: put it after `<ActivityPanel />` in `Stats`, pass `game.id`.
- Change the retention sentence: edit the subtitle text; it is hard-coded and not enforced here (unclear: where the 1 min / 1 hour resolution is enforced).
- Loading placeholder: replace `fallback={null}` in `StatsPage`.
- Change the charts: edit `../activity-panel.tsx`.
- Do not wrap `redirect` in try/catch, and always `await params`.
