# Architecture: game Settings page

Folder: `frontend/src/app/dashboard/games/[gameId]/settings`. Detailed entries: `guide/en/frontend-dashboard-game-settings/part-1.md`. Index: `guide/en/frontend-dashboard-game-settings/README.md`.

## Parts and how they talk

```
Next.js router
   |
 page.tsx  (server component, Suspense, no client JS of its own)
   |-- getGame / getBilling  (@/lib/auth, server side, in parallel)
   |-- SpendLimit   (outside; only when billing.enabled)
   |-- RoomRegions  ("use client")  --fetch--> /api/...  --rewrite--> backend
   |-- DeployKeys   ("use client")  --fetch--> /api/...  --rewrite--> backend
   `-- DeleteGame   (outside)
```

The cards do not talk to each other. Both get only `gameId` from `page.tsx`. The `/api/:path*` rewrite in `next.config.ts` sends their requests to the Ansekai main server, where `backend/src/rooms/routes.cpp`, `backend/src/billing/billing.cpp` and `backend/src/auth/deploy_keys.cpp` hold the routes.

## Main data flows

Page load:
```
GET page -> await params -> [getGame, getBilling] -> no game? redirect /dashboard
         -> HTML with cards -> browser hydrates -> each card loads its data
```

Region click:
```
click -> toggle(name) -> picked = next (optimistic)
      -> saving.current = saving.current.then(POST /api/game/rooms/regions)
            ok:   saved.current = body.active, notice "Saved."
            fail: picked = saved.current, problem text
```

Deploy key create:
```
form submit -> create() -> POST /api/deploy-keys/create {gameId,name,scopes}
            -> keys += answer.key ; secret = answer.secret -> dialog shows copy view
Done/close -> secret is gone for good (only the server hash remains)
```

## State and where it lives

- React state in the browser only: `regions`, `picked`, `pings`, `paid`, `keys`, `secret`, dialogs. Refs `saving` (promise chain) and `saved` (rollback point).
- The truth is in the backend database (regions, keys as hashes, billing). Nothing is written to files or browser storage here.

## Threads and locks

Browser is single threaded. The only ordering rule is the `saving` promise chain, which stops two region saves from racing. Pings run in parallel and write into `pings` as they arrive. Server locks are in the backend (outside this module).

## Failure and recovery

- Missing game: `redirect("/dashboard")`.
- Load failure: a message ("Couldn't load ...") and, for regions, nothing else rendered. The user reloads.
- Failed region save: rollback to `saved.current`.
- Failed Solo switch: error text (`balance_low` shows the dollar limit).
- Clipboard blocked on copy: promise rejects, nothing shown (unclear: no catch in `copy`).
- Lost secret: cannot be recovered; delete the key and make a new one.

## Security boundaries

The browser trusts nothing it must enforce: the server validates names, scopes, key count (20), region count (plan max), unknown regions and access to the game. The UI only guides (disabled buttons, error texts). A deploy key reaches only its game, with its scopes. The secret never leaves React state except through the clipboard. Whether the backend checks ownership on each route is in backend code (unclear: not read for this document).

## Performance limits

Page is one parallel pair of server calls. Each card makes 1-2 requests; pings are 1 warm-up plus 3 timed rounds per region with a probe. The number of regions and keys is small (keys max 20 per game).

## Tests

(unclear: this folder has no test files and no frontend `tests` or `e2e` folder was found.)

## How to add / change

- New scope: edit `Scope` and `scopes` in `deploy-keys.tsx`; the backend must accept it.
- New card: new file here, import in `page.tsx`, reuse `styles.card`, `styles.cardHead`, `styles.hint`, `styles.error`.
- New region error text: add to `problems` in `room-regions.tsx`.
- Price multiplier: `multiplierOf` is a copy of the server rule; change both.
- Ping colors: `speedOf` in `src/lib/ping.ts` and the `data-speed` CSS in `dashboard.module.css`.
- Never replace the `saving` chain with parallel fetches.
