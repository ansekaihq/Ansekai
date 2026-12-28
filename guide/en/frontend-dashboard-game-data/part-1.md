# frontend-dashboard-game-data — part 1: Player Data page (browser, settings, route)

## What this part is

Ansekai is a game backend. A game owner uses a web panel (the "dashboard", written in Next.js and React) to manage a game. This folder is the **Player Data** page of that panel, at the URL `/dashboard/games/<gameId>/data`. "Data" is one of the game's modules (a module is one feature switch of a game: auth, data, realtime, plugins, storage, cache, content). Player Data stores small JSON values per player, saved under text names called **keys** (for example `gold` with value `250`).

The page has two jobs. First, a **browser**: a list of the game's players on the left, and the saved keys of the chosen player on the right. You can filter keys, open one, edit it, delete it, or add a new key. Second, **settings**: a button next to the title opens the module settings, with an extra tab called "Keys" where you set who may read or write each key (private, public, server).

The folder has three files: `page.tsx` (the server-side route that loads the game), `data-browser.tsx` (the player list and key table), and `data-settings.tsx` (the settings button with the extra "Keys" tab). The edit dialog (`ValueEditor`), the access rules editor (`AccessRules`) and the settings drawer (`ModuleSettings`) live one folder up and are only used here.

## How it works from start to finish

```
browser opens /dashboard/games/<id>/data
  page.tsx  DataPage  -> Suspense -> Data (server component)
        getGame(gameId)  -> no game? redirect /dashboard
        renders title + DataSettings (client) + DataBrowser (client)

DataBrowser (client, in the browser)
  typed text --250 ms pause--> search, page=1
  GET /api/game/players?id&search&page   -> list of players (left side)
  first player (or the clicked one) -> playerId
  GET /api/game/data?id&playerId         -> that player's keys (right side)
  click a key / "+ Add key" -> ValueEditor dialog
        POST /api/game/data/<set|delete> (done inside ValueEditor)
        onChanged -> version+1 -> keys are fetched again
```

Step by step:

1. Next.js renders `DataPage`. It wraps `Data` in `Suspense` (a React tool that shows a fallback while an async part loads; here the fallback is nothing).
2. `Data` waits for the route params to get `gameId`, then calls `getGame(gameId)` on the server. If the game does not exist (or the user cannot see it), the user is sent to `/dashboard`.
3. It draws the title, `DataSettings` (with the game's `modules.data` config and whether the game has the `web` SDK) and `DataBrowser`.
4. `DataBrowser` runs in the browser. It fetches one page of players, shows them, auto-selects the first, and fetches that player's keys.
5. Editing is done by `ValueEditor`. After it saves or deletes, it calls `onChanged`, and `DataBrowser` bumps a counter that makes the keys effect run again.

## Files

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/data/data-browser.tsx` — the player list and the key table

A client component (`"use client"` on top: it runs in the browser and uses state and effects). It imports `Arrow` (an icon for the pager), the type `DataAccess`, the helpers `playerName`, `timeAgo`, `toneOf`, `typeOf` from `@/lib/format`, the shared CSS module `../game.module.css`, and `ValueEditor` with its type `Editing`.

#### `type Player`
`{ id, email, createdAt, lastSignInAt }`. One player row from the server. A comment says that `email` already holds a guest name when it arrives: guests have no email, so the code replaces it (see `DataBrowser`). `lastSignInAt` can be `null` (never signed in).

#### `type Page`
`{ players: Player[]; total: number; perPage: number }`. One page of the player list plus the total count and page size, used to work out the last page.

#### `export type Entry`
One saved key of one player: `key` (name), `value` (any JSON, so `unknown`), `version` (a number the server uses to detect that someone else changed it), `updatedAt` (date text) and `access` (`DataAccess`: `"private"`, `"public"` or `"server"`). It is exported. A grep finds no other file importing it right now; it is only used inside this file.

#### `const searchDelayMs = 250`
How long the player search waits after the last keystroke before it sends a request.

#### `const accessStyle`
A map from `DataAccess` to a CSS class: `private` gets `accessTag`, `public` adds `accessPublic`, `server` adds `accessServer`. It colors the small access tag in each key row. Because the type is `Record<DataAccess, string>`, adding a new access value in `@/lib/auth` makes TypeScript demand a style here.

#### `function Search({ label, value, onChange })`
A private small component: a rounded box with a magnifier SVG and a `type="search"` input. `label` is both the `aria-label` (for screen readers) and the placeholder. It is controlled: the value comes from the parent and every change calls `onChange(newText)`. Used twice: "Search by email" (players) and "Filter keys". No side effects.

#### `export function DataBrowser({ gameId })`
The main component. Only caller: `page.tsx`. It has this state:

- `typed`: what is in the player search box right now.
- `search`: the same text, trimmed, but only after the 250 ms pause. This is what is sent to the server.
- `pageNumber`: the current page of players (starts at 1).
- `page`: the last loaded `Page`, or `null` before the first answer.
- `chosen`: the player the user clicked, or `null`.
- `loaded`: `{ playerId, entries }`, the keys of one player together with whose they are.
- `filter`: the text of the key filter box.
- `failed`: true when the last request failed.
- `editing`: what the edit dialog is showing, or `null` (closed).
- `version`: a counter. Changing it re-fetches the keys.

Derived values (computed on every render, not stored):

- `player = chosen ?? page?.players[0] ?? null`. If nobody was clicked, the first player of the page opens by itself ("an empty half of the screen says nothing", says the comment).
- `playerId = player?.id`.
- `entries`: only the loaded keys if they belong to the current `playerId`, else `null`. This prevents showing player A's keys while player B is still loading.
- `shown`: `entries` filtered by a case-insensitive "key contains filter" test (filter is trimmed and lower-cased).
- `lastPage`: `max(ceil(total / perPage), 1)`.

Effects (code that runs after render):

1. **Debounce effect** (depends on `typed`): sets a 250 ms timer; when it fires, it sets `search` to the trimmed text and `pageNumber` to 1. The cleanup clears the timer, so each new keystroke restarts the wait. Example: typing "bob" quickly sends one request, not three.
2. **Players effect** (depends on `gameId`, `search`, `pageNumber`): creates an `AbortController`, calls `GET /api/game/players?id=<gameId>&search=<search>&page=<n>`. On a non-OK status it throws. On success it parses the answer as `Page`, rewrites every player's `email` with `playerName(player)` (the email, or `Guest <first 8 chars of id>` if there is none), stores it in `page` and clears `failed`. On error it sets `failed`, except for `AbortError` (which just means a newer request replaced this one). The cleanup aborts the request, so an old slow answer cannot overwrite a newer one.
3. **Keys effect** (depends on `gameId`, `playerId`, `version`): does nothing if there is no player. Otherwise `GET /api/game/data?id=<gameId>&playerId=<playerId>`, expects `{ entries: Entry[] }`, and stores `{ playerId, entries }` in `loaded`. Same abort and error rules as above. Because `version` is a dependency, bumping it reloads the keys.

While the game has no players (the first page is empty and nothing is searched for) all of it is one [`Empty`](../frontend-components-small/part-1.md#ui) card: "No players yet", what comes there, and the link "Connect your game" to the SDK page of the game (`/dashboard/games/<gameId>/sdk`). Otherwise the layout has two halves.

*Left side* (`aside.dataPlayers`, label "Players"): the search box; the hint "No player matches this search." when the page has zero players; a list of buttons, one per player, each with a colored round avatar (color from `toneOf(email)`, first letter of the name) and "Seen <time ago>" from `timeAgo(lastSignInAt)` (shows "never" when null, lower-cased). `aria-pressed` marks the selected player. Clicking sets `chosen` and clears the key filter. A pager appears only when `lastPage > 1`: "n of m" with Previous and Next buttons (disabled at the ends, using the `Arrow` icon).

*Right side* (`section.dataMain`, label "Saved data"):
- With no player: it stays empty.
- With a player: a header with avatar, name, and "`<count> of 100 keys`" (or "Loading") plus "Joined <time ago>". The number 100 is hard-coded in this text; it matches `kMaxKeysPerPlayer = 100` in `backend/include/ansekai/data/data.hpp`, which `backend/src/data/data.cpp` checks when a key is added.
- A tool row: the key filter box and a "+ Add key" button, which sets `editing` to `{ start: "" }` (a new key with an empty name).
- Messages: an `Empty` box with "Nothing saved yet" when the player has zero keys; "No key matches this filter." when keys exist but the filter hides all.
- A table (only when `shown` is not empty): header columns Key, Type, Value, Access, Updated; each row is a button. Clicking a row sets `editing` to `{ name, value, version }` (an existing key). The row shows the key name, the type tag from `typeOf(value)` (`text`, `number`, `boolean`, `object`, `list`, `null`...), the value as `JSON.stringify(value)`, the access tag, and the update time.
- If `failed`: "Couldn't load that. Try again."
- If a player and `editing` are set: renders `ValueEditor` with `endpoint="/api/game/data"`, `target={{ gameId, playerId }}`, `field="key"`, `placeholder="gold"`, `onClose` that sets `editing` to null, and `onChanged` that does `setVersion(version + 1)`.

Edge cases: `failed` is shared between the players request and the keys request, and either success clears it. If the chosen player is no longer on the page after a search, `chosen` still wins and its keys still show (the left list just does not highlight anyone). `chosen` is never reset when the game changes (unclear: whether the page is remounted per game; the route is per `gameId`, so normally it is).

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/data/data-settings.tsx` — settings button with the extra "Keys" tab

A client component. Imports the type `DataSettings` (renamed `Settings` on import), `ModuleConfig`, the `dataAccess` options list from `@/lib/modules`, and the sibling components `AccessRules` and `ModuleSettings`.

#### `type DataSettingsProps`
`gameId: string`, `webSdk: boolean` (does the game use the web SDK; passed through to the generic settings), `config: ModuleConfig & { settings: Settings }` (the module's config; `settings` has `defaultAccess?` and `keys?`).

#### `export function DataSettings({ gameId, config, webSdk })`
Only caller: `page.tsx`. It returns `ModuleSettings` for module `"data"`. `ModuleSettings` provides the settings tabs shared by every module. This component adds the one tab only Player Data has, through the `extra` prop: label "Keys", and a `panel` function that receives `onSaved` (a callback that tells `ModuleSettings` something changed) and returns an `AccessRules` editor with:

- `endpoint="/api/game/data/rules"` and `field="keys"` (the request body name for the rules);
- `options={dataAccess}`: three choices, `private` ("Only the player reads and writes it."), `public` ("Every player reads it, only its player writes."), `server` ("The player only reads it. For gold, ranks and anything players could cheat.");
- `fallback`: `config.settings.defaultAccess ?? "private"`, the access of a key with no rule;
- `rules`: `config.settings.keys ?? {}`, the existing per-key rules;
- `newRule="server"`: a newly added rule starts as `server`;
- `placeholder="gold"`, the hint text (clients reach a key by these rules; a key without a rule follows the default; the panel and server-side code reach everything), `title="Rules for single keys"`, `save="Save keys"`, and `onSaved`.

`AccessRules` itself has a cap of 200 rules (`maxRules` there). The Keys rules are for game clients only; the panel (this browser page) and server code (plugins) ignore them.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/data/page.tsx` — the route

A server component file (no `"use client"`).

#### `export const metadata`
Next.js page metadata: the tab title "Player Data · Ansekai".

#### `async function Data({ params })` (private)
`params` is a Promise (Next.js 15+ style). It awaits it for `gameId`, calls `getGame(gameId)` (server-side, from `@/lib/auth`), and `redirect("/dashboard")` if there is no game. Otherwise it renders the title row (`h1` "Player Data" and `DataSettings` with `game.id`, `game.modules.data`, and `game.sdks.includes("web")`), a subtitle "What <game name> saves for each player.", and `DataBrowser` with `game.id`.

#### `export default function DataPage({ params })`
The page Next.js serves. Typed with the generated `PageProps<"/dashboard/games/[gameId]/data">`. It wraps `Data` in `<Suspense fallback={null}>`. Nobody calls it directly; Next.js does.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `searchDelayMs` | 250 | Pause after typing before the player search is sent |
| "100 keys" text | 100 (text in JSX) | Shown as the key limit per player; only a label here |
| `defaultAccess` fallback | `"private"` | Access used when the game has no default set |
| `newRule` | `"server"` | Access given to a newly added key rule |
| `endpoint` (editor) | `/api/game/data` | Base for the `/set` and `/delete` posts by `ValueEditor` |
| `kPlayersPerPage` (backend) | 25 | Page size of the player list, sent back as `perPage` |
| `endpoint` (rules) | `/api/game/data/rules` | Where `AccessRules` saves (`change_rules` in `backend/src/data/routes.cpp`) |
| list requests | `/api/game/players`, `/api/game/data` | GET endpoints used by the browser (handlers: `player_list` in `backend/src/games/routes.cpp`, 25 players per page via `kPlayersPerPage`; `panel_list` in `backend/src/data/routes.cpp`) |
| `maxRules` (in `access-rules.tsx`) | 200 | Maximum key rules |

## Things that bite

- Every fetch uses an `AbortController` and the cleanup aborts it. Keep that, or a slow old answer can replace a newer one. `AbortError` must not set `failed`.
- `entries` is only trusted when `loaded.playerId` equals the current `playerId`. Do not simplify this to plain state, or you will flash another player's keys.
- `player.email` is overwritten with the guest name on load. Everything below (avatar letter, color, title) relies on it. Do not read the real email from the object.
- After the editor changes something, you must call `setVersion` (done in `onChanged`), because nothing else re-fetches the keys.
- The `ValueEditor` sends the entry's `version` back so the server can refuse a stale write ("conflict"). Do not drop `version` from the `editing` object for existing keys. A new key has only `start`, no version.
- `accessStyle` is a full `Record<DataAccess, string>`: a new access kind breaks the build until you add it.
- The "of 100" in the header is a literal string; it does not read any setting. If the real limit changes, edit it by hand.
- `getGame` returning nothing redirects; the page never shows a "not found".

## How to change it

1. **Add a column to the key table.** In `data-browser.tsx` add a `<span>` to the `keyHead` block and the matching element in the `keyRow` button. Then adjust the grid columns in `../game.module.css` (classes `keyHead`, `keyRow`) so header and rows line up. If the new data is not in `Entry`, add it to the type and make sure the `/api/game/data` answer sends it.
2. **Add a new access level (for example "owner").** Add it to `DataAccess` in `@/lib/auth`, add an option to `dataAccess` in `@/lib/modules`, add a class and an entry in `accessStyle`, and add the CSS class in `../game.module.css`. The server must also accept it (outside this chunk).
3. **Change the search delay or page behavior.** Edit `searchDelayMs`, or the `pageNumber` logic in the debounce effect. Page size comes from the server (`perPage`), not from here.
4. **Add another settings tab for Player Data.** `ModuleSettings` takes a single `extra` tab. To add one more, extend `ModuleSettings` in `../module-settings.tsx` first, then pass it from `data-settings.tsx`.
5. **Show more in the page header.** Edit `Data` in `page.tsx`; it has `game` with name, id, modules and SDK list.
