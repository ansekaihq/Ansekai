# frontend-dashboard-game-settings — part 1: the game Settings page (page, room regions, deploy keys)

## What this part is

Ansekai is a game backend: developers make a "game" in a web panel (the dashboard), and Ansekai runs the servers, saves, rooms and scripts for it. This part is the **Settings page of one game** in that panel, at the URL `/dashboard/games/<gameId>/settings`. It is a Next.js (React) page with four tabs. Three files of the folder are here, the Mail tab is in [part 2](part-2.md):

- `page.tsx` is the page itself. It runs on the server, loads the game, and shows the cards of the open tab.
- `room-regions.tsx` is the card where you pick in which **regions** the game's **rooms** may open. (A region is a group of servers in one place, for example Frankfurt. A room is one live match or session of the game that players join. The game's saves stay in its "home" region for good.)
- `deploy-keys.tsx` is the card where you make **deploy keys**. A deploy key is a secret string a tool (like the Ansekai CLI or a CI job) uses to push code: plugins (Luau scripts that run on the server), room templates and loops (code that runs on a timer). The key reaches the code of this one game only, never the rest of the account.

The client cards talk to the backend through `/api/...` URLs with `fetch`. The files for those API routes are not in this folder, and no `app/api` folder with those names exists in the frontend source. `next.config.ts` has a rewrite that forwards every `/api/:path*` request to the backend (Ansekai main server) at `${backendUrl}/api/:path*`, so those routes live in the backend.

## How it works from start to finish

```
browser opens /dashboard/games/<id>/settings?tab=<tab>
        |
  page.tsx (server): await params + searchParams -> getGame(id) + getBilling()   (in parallel)
        |  no game? redirect("/dashboard")
        v
  renders: title, the row of tabs, and one of them:
  general  "Game" facts card,
           SpendLimit (only if billing.enabled),
           <DeleteGame>
  regions  <RoomRegions gameId>   (client)  -> GET /api/game/rooms/regions?id=
                                            -> GET /api/billing
                                            -> timePing() to each region probe
                                            -> POST /api/game/rooms/regions  (on click)
                                            -> POST /api/billing/extra-regions (Solo switch)
  mail     <MailAccounts gameId>  (client)  -> /api/game/mail...   (part 2)
  keys     <DeployKeys gameId>    (client)  -> GET  /api/deploy-keys?gameId=
                                            -> POST /api/deploy-keys/create | scopes | delete
```

1. The server page waits for the route params and the tab in the address, then loads the game and the billing info at the same time.
2. If the game does not exist (or the user may not see it), the page redirects to `/dashboard`.
3. Only the cards of the open tab are rendered. A client card loads its own data after the first paint, so the page shows fast and the card fills in.
4. Changes of regions and keys are saved at once, with no "Save" button (except creating a key, which is a form in a dialog).

## Files

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/settings/page.tsx` — the server page with the tabs

A React Server Component. It is the only file that reads the game on the server. It imports the shared styles `../game.module.css`, its own `settings.module.css`, the `SpendLimit` card from `@/components/billing/spend-limit`, and `DeleteGame` from `../delete-game` (both outside this chunk).

#### `metadata`
Next.js page metadata. Sets the browser tab title to "Settings · Ansekai". Read by Next.js only.

#### `tabs` (constant)
The six tabs with their id and label: `general` "General", `jam` "Game jam" (only for who is in a running game jam, see [frontend-jams](../frontend-jams/part-1.md#which-jam-a-game-is-for)), `regions` "Room regions", `mail` "Mail", `keys` "Deploy keys", `costs` "Costs". Costs is missing on a server that lifted every limit. The id stands in the address as `?tab=`, General has none.

#### `createdOn(date: string)`
Private helper. Turns an ISO date string into a long English date like "December 21, 2026", always in UTC so server and browser agree. Used once, for the "Created" fact.

#### `Settings({ params, searchParams })` (async, not exported)
Does the real work. `params` and `searchParams` are Promises (Next.js 15+ style), so they are awaited to get `gameId` and the tab. A tab that isn't in `tabs` opens General. Then `Promise.all([getGame(gameId), getBilling(), getCurrentUser()])` from `@/lib/auth` loads all at once. If `game` is empty it calls `redirect("/dashboard")`. Otherwise it renders an `h1` "Settings", a subtitle and a `nav` with a link for each tab (`aria-current="page"` on the open one, `scroll={false}` so the page doesn't jump). Below stands the open tab:
- General: a "Game" card with a definition list: Name, Region (`game.region`, or the text "This server" when empty), Created, and a hint that the game and its saves stay in their region for good, while rooms may run in more regions. Then `SpendLimit`, only when `billing.enabled`, with `game.id` and `billing.overage` as `initial` (the spend limit is the money cap for usage above the plan), and `DeleteGame` with the id and the name;
- Room regions: `RoomRegions` with the game id;
- Mail: `MailAccounts` with the game id, see [part 2](part-2.md);
- Deploy keys: `DeployKeys` with the game id;
- Costs: `GameCosts`, a server component of this file. It asks `getCosts()` and shows `CostsView` with `only`, see [Costs](../frontend-dashboard-costs/README.md).
Edge case: when billing is turned off (free beta) the spend limit card is simply missing.

#### `SettingsPage({ params, searchParams })` (default export)
The page Next.js mounts. Typed with the generated `PageProps<"/dashboard/games/[gameId]/settings">`. It wraps `Settings` in `<Suspense fallback={null}>` so the async work can stream; while loading, nothing is shown. Called by Next.js only.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/settings/settings.module.css`
Styles `.tabs`: a row of pills on a sand colored bar, the open one is a white pill. On a small screen the row scrolls sideways.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/settings/room-regions.tsx` — choose where rooms may open

A client component (`"use client"`). It shows every region as a toggle button with health and ping, enforces the plan's maximum, and saves each click. It uses two CSS modules: `../../../dashboard.module.css` (imported as `panel`, for the region buttons, dots, ping chips) and `../game.module.css` (imported as `styles`, for card, hint, error).

#### Types `Regions` and `Paid`
`Regions` is the answer of `GET /api/game/rooms/regions`: `selected` (regions saved, not used by the UI here), `active` (the regions in use now, shown as ticked), `available` (list of `Region` objects from `@/lib/auth`; fields used here are `name`, `servers`, `healthy`, `probe`), `home` (name of the game's home region), `max` (how many regions the plan allows) and `extraRegions` (whether the Solo "every region" switch is on). `Paid` is the answer of `GET /api/billing`: `enabled`, and an optional `balance` with `cents` and `stopRegionsCents` (the balance level below which extra regions stop).

#### `multiplierOf(regions: number)`
Returns the price multiplier for use in regions after the first: `min(2 + 0.1 * max(regions - 2, 0), 3)`. So 2 regions = 2.0, 3 = 2.1, 12 or more = 3.0. The comment says the server counts it the same way (the server code is not in this chunk, so keep both in step by hand). Called only in the "Every region" label.

#### `problems` (constant)
Maps backend error codes to friendly text: `too_many_regions` -> "Your plan can't pick more regions."; `unknown_region` -> "That region has no server anymore."

#### `serversOf(region)`
Text under a region name. If `healthy === 0` returns "Down right now". Otherwise "N server(s)" with singular/plural, plus ", H healthy" when some servers are not healthy.

#### `healthOf(region)`
Returns "down", "partial" or "healthy". Becomes the `data-health` attribute so CSS can color the button.

#### `RoomRegions({ gameId })` (exported component)
State: `regions` (server answer), `picked` (what the screen shows as ticked), `pings` (region name -> ms or null), `problem`, `notice` ("Saved."), `paid`. Two refs: `saving` (a promise chain, so saves run one after another) and `saved` (the last list the server confirmed).

- **`load`** (useCallback on `gameId`): GETs `/api/game/rooms/regions?id=<gameId>`. On failure sets "Couldn't load the regions. Try again." and stops. Then GETs `/api/billing` (no-store; a network error becomes `null`) and stores it in `paid` only if `ok`. Sets `regions`, `picked = body.active`, `saved.current = body.active`. Then for every available region with a non-null `probe` it starts `timePing(probe)` without waiting and writes the result into `pings` as it arrives. Called by the first effect and after the Solo switch.
- **first `useEffect`**: calls `load` in a `setTimeout(0)` and clears the timer on cleanup (this avoids calling setState synchronously inside the effect).
- **`toggle(name)`**: adds or removes the region in the list. If the new list would be empty it does nothing (rooms need at least one region). Otherwise it updates `picked` at once (optimistic), clears messages, then appends to `saving.current` a step that POSTs `{ gameId, regions: next }` to `/api/game/rooms/regions`. The server must answer with `active`; that becomes `saved.current` and the notice "Saved." shows. On any error it rolls `picked` back to `saved.current` and shows the mapped problem (or "Couldn't save that. Try again."). Because the steps are chained, the last click wins and two clicks never race. Note: `next` is built from `picked` at click time, so very fast clicks build on the screen state, not on the saved state; the rollback fixes any rejection.
- **`switchEvery(on)`**: the Solo plan switch "every region, paid from your balance". POSTs `{ gameId, on }` to `/api/billing/extra-regions`. On failure, error `balance_low` shows a text with the dollar limit `stopRegionsCents / 100` (two decimals); anything else shows "Couldn't change that. Try again." On success it calls `load()` to refresh everything (the `max` and `active` list change).
- **render**: while `regions` is null it shows the load error (if any) or nothing. `full = picked.length >= regions.max`. Header shows `notice` or "`N of max`" (role status). Each region is a `button` with `role="checkbox"`, `aria-checked`. It is disabled when: not ticked and (plan full or region has 0 healthy servers), or ticked and it is the only one picked. A `title` explains why. It shows the name (or "This server" for an empty name), a ping chip (only if `probe` is not null: "··· ms" while waiting, "no answer" on null, else "N ms", colored through `speedOf`), a status dot and either "Home of the game" (when it is the home and healthy) or `serversOf`. A small SVG check mark is drawn for the ticked state. The "Every region" checkbox label is shown only when `paid?.enabled` and (`regions.max <= 1` or `regions.extraRegions` is already on). It explains the price: use in regions after the first counts `multiplierOf(...)`x, the first region and the home stay on the plan. Finally the `problem` paragraph.
Caller: `page.tsx`. Depends on `timePing` and `speedOf` from `@/lib/ping` (`timePing` fetches `<probe>/api/network/ping` once to open the connection, then 3 timed rounds, returns the best in ms, at least 1, or null on error/non-ok; `speedOf` gives "fast" under 80 ms, "ok" under 180, else "slow").

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/settings/deploy-keys.tsx` — make, restrict and delete deploy keys

A client component using `../game.module.css`. The secret is shown only once; the server keeps a hash (the dialog says so).

#### Types `Scope` and `DeployKey`
`Scope` is one of "read", "write", "publish", "delete". `DeployKey` is `{ id, name, prefix, scopes, createdAt, lastUsedAt | null }`. The `prefix` is the start of the secret, shown so you can recognize a key.

#### `scopes` (constant)
The four scopes with a label and a hover title: Read = list and read plugins, room templates and loops; Write = make and save them (the live version stays); Publish = put a version live or back; Delete = delete them.

#### `problems` (constant)
Error codes to text: `invalid_name` (name up to 60 characters), `invalid_scopes` (pick at least one), `too_many_keys` (20 keys at most per game), `key_not_found` (already deleted).

#### `when(date)`
Formats a date as "Dec 21, 2026" (en-US, medium, UTC) or "Never" for null. Used for "Last used".

#### `send(path, body)`
POSTs JSON, reads the JSON answer (a bad body becomes null), throws `Error(answer.error ?? "")` when the response is not ok, otherwise returns the answer (or `{}`). The answer may carry `key` and `secret`. Used by create, toggle and remove.

#### `DeployKeys({ gameId })` (exported component)
State: `keys` (null until loaded), `problem`, `name`, `picked` (scopes for a new key, default read and write), `secret` (the freshly made key), `copied`, `pending`, `leaving` (key about to be deleted), `open` ("new", "delete" or null, to show an error in the dialog it came from). Two refs to `<dialog>` elements: `making` and `deleting`.

- **`load`**: GET `/api/deploy-keys?gameId=`; on failure "Couldn't load the keys. Try again."; else stores `keys`. Run once by an effect through `setTimeout(0)`.
- **`fail(error)`**: maps the error message through `problems`, or "Couldn't do that. Try again."
- **`create(event)`**: form submit. Prevents default, sets pending, POSTs `/api/deploy-keys/create` with `{ gameId, name, scopes: picked }`. On success it appends the new key to `keys` and stores `answer.secret` so the dialog switches to the "Copy the key now" view. On error it shows the problem.
- **`toggle(key, scope)`**: flips one scope of an existing key. If that would leave no scope, it returns silently (the button is also disabled for the last scope). POSTs `/api/deploy-keys/scopes` with `{ gameId, keyId, scopes: next }` and replaces the key with the answer's `key`. The secret itself never changes, so tools keep working; only what they may do changes.
- **`remove`**: POSTs `/api/deploy-keys/delete` with the key id, removes it from the list, closes the dialog. Tools using it stop at once.
- **`make`**: empties the name, picks read and write, clears the secret and the problem, and opens the "new" dialog with `showModal`. The buttons "New key" and "Make the first one" call it.
- **`copy`**: writes the secret to the clipboard (`navigator.clipboard`) and shows "Copied". If the clipboard is blocked, the promise rejects (no catch here, so nothing is shown).
- **render**: a card with a hint, a list with one row per key (name, `prefix…`, four scope chips as `aria-pressed` buttons, "Last used", Delete button) and a "New key" button in its head once there is a key. Without one the shared [`Empty`](../frontend-components-small/part-1.md#ui) stands there: "No keys yet", what a key is for, and the button "Make the first one". There is a page-level error only when no dialog is open. The "new" dialog has two faces: the form (name up to 60 chars, required, scope chips, Cancel and Make key; Make key is disabled while pending or no scope) and, once `secret` exists, the copy view with the full secret, a snippet `export ANSEKAI_DEPLOY_KEY=<first 18 chars>…` plus `npx ansekai push`, and Copy key / Done. The delete dialog asks "Delete <name>?" with Cancel and Delete key. Closing either dialog sets `open` back to null (`onClose`).
Caller: `page.tsx`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| Deploy key name length | 60 chars | `maxLength` on the input and error `invalid_name` |
| Keys per game | 20 | from the `too_many_keys` text (the check is on the server) |
| Default scopes of a new key | read, write | initial `picked` |
| Scopes | read, write, publish, delete | what a key may do |
| Secret preview in snippet | first 18 chars | `secret.slice(0, 18)` |
| `pingRounds` (lib/ping) | 3 | timed pings after one warm-up; best one wins |
| `speedOf` limits | <80 ms fast, <180 ms ok, else slow | ping color |
| `multiplierOf` | 2 + 0.1 per region after 2, max 3 | price factor for extra regions |
| Region minimum | 1 | cannot untick the last region |
| `regions.max` | from the plan | how many regions may be ticked |

## Things that bite

- The multiplier formula is copied from the server ("the server counts it the same way"). Change one, change the other.
- Region saves are chained in `saving`; do not replace it with parallel fetches or an older answer may win.
- `saved.current` is the rollback point. Always update it on a good save and in `load`.
- The secret of a deploy key exists only in React state after create. Closing the dialog loses it for good; there is no way to read it again.
- The last scope of a key cannot be removed (both the button and `toggle` refuse). The server also validates (`invalid_scopes`).
- `toggle` for regions is optimistic: the tick moves before the server answers.
- The ids in `tabs` are addresses. The Mail page and the editor of a mail link to `?tab=mail`, a renamed id would open General there without an error.
- What is typed on a tab is gone when another one is opened, its card isn't rendered any more.
- `page.tsx` redirects to `/dashboard` for a missing game; there is no "not found" page here.
- Dates are UTC, so a key used just after midnight local time can show the next day.
- The client cards call `/api/...` URLs whose route files are not in this folder (they are forwarded to the backend by the `/api/:path*` rewrite in `next.config.ts`).
- The Solo "Every region" checkbox is hidden for paid plans with more than one region unless it is already on.

## How to change it

1. **Add a new scope to deploy keys**: add its id to the `Scope` type and an entry to `scopes` in `deploy-keys.tsx`; the lists and chips follow by themselves. The server must accept the same name (backend, outside this chunk). Update the `problems` text if needed.
2. **Add a new card to Settings**: make a component file in this folder (a client component if it fetches), import it in `page.tsx`, and place it in `Settings` in the tab it belongs to. A tab of its own is one entry in `tabs` and one line below the `nav`. Reuse `styles.card`, `styles.cardHead`, `styles.hint`, `styles.error` from `../game.module.css`.
3. **Add a new error text for regions**: add the backend error code to `problems` in `room-regions.tsx`.
4. **Change the ping colors**: edit `speedOf` in `src/lib/ping.ts` (it is shared with the panel), and the `data-speed` CSS in `dashboard.module.css`.
5. **Change a key limit text**: edit `problems.too_many_keys`, and the real limit on the server.
