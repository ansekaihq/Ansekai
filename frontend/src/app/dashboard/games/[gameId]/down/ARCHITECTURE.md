# ARCHITECTURE: game "down" page

Turkish version: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md). Details per symbol: `Ansekai/guide/en/frontend-dashboard-game-down/part-1.md`.

## Parts

Ansekai: game backend. Node: a server in one region that holds a game. Main: central server with accounts and the games list. Panel: this Next.js dashboard.

- `page.tsx`: `metadata`, private async server component `Down`, default export `DownPage` (wraps `Down` in `Suspense fallback={null}`).
- `../game.module.css`: shared styles (`.downCard` and friends).
- `frontend/src/lib/auth.ts`: `getGames` (read here), `getGame` (the only redirector), the `Game` type (`down`, `pending`, `name`, `region`, `id`).

## Data flow

```
any game page -> getGame(id) -> main /api/game?id=..  -> 503
   -> redirect(/dashboard/games/<id>/down)
   -> DownPage -> Suspense -> Down
        -> await params -> getGames() -> main GET /api/games (no-store)
        -> game missing -> redirect(/dashboard)
        -> game.pending ? "still opening" card : "node has a problem" card
   -> Try again (Link) -> /dashboard/games/<id> -> (loop if still 503)
```

## State

None. No client state, no database, no files, no cache (`no-store`). Everything is rebuilt per request from the main's list.

## Threads and locks

None in this module. Next.js renders it as a server component; `Suspense` only lets it stream.

## Failure and recovery

- Main not OK: `getGames` throws, the Next.js error page shows.
- Game not in the list (wrong id, dropped after the pending time, other account): silent redirect to `/dashboard`.
- Node back: the user clicks "Try again" and the real page opens. There is no automatic polling.

## Security

- Trusts the main and the session headers added by `backendRequest` in `lib/auth.ts`. The main decides which games belong to the account; the page only finds an id in that list, so it cannot show another account's game.
- Text is static JSX (React escapes `game.name` and `game.region`).
- The redirect in `getGame` uses `encodeURIComponent` on the id.

## Performance

One request to the main per render, never cached. (unclear: the main's latency or limits are outside this module.)

## Tests

(unclear: no test file for this page was found in the frontend; none were searched outside it beyond a grep for "/down".)

## How to add / change

1. Wording: edit the strings in `Down`. Keep `&apos;` in JSX.
2. Look: edit `.downCard` in `../game.module.css`.
3. New state (for example "locked"): add a field to `Game` in `lib/auth.ts`, send it from the main, add a branch in `Down`.
4. Send users here from elsewhere: `redirect(`/dashboard/games/${encodeURIComponent(id)}/down`)`.
5. Never call `getGame` here (endless loop). The "two minutes" text is hard-coded and must match the main (unclear: the main's real value was not checked).
