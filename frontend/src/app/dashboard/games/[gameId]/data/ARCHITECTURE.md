# Architecture: Player Data page

Detail per symbol: `Ansekai/guide/en/frontend-dashboard-game-data/part-1.md`. Index: `Ansekai/guide/en/frontend-dashboard-game-data/README.md`. Turkish: `ARCHITECTURE.tr.md`.

## 1. The parts and how they talk

| Part | Runs where | Job |
|---|---|---|
| `page.tsx` (`DataPage`, `Data`) | server | Load the game with `getGame`, redirect to `/dashboard` if missing, draw the page |
| `data-settings.tsx` (`DataSettings`) | browser | Wraps `ModuleSettings` and adds the "Keys" tab with `AccessRules` |
| `data-browser.tsx` (`DataBrowser`, `Search`) | browser | Players list, keys table, all fetching, opens `ValueEditor` |
| `../value-editor`, `../access-rules`, `../module-settings` | browser | Shared siblings, outside this folder |
| `Empty` in `@/components/ui/empty` | browser | A game without players, a player without keys |
| backend routes | server (C++) | `player_list` in `backend/src/games/routes.cpp`; `panel_list` and `change_rules` in `backend/src/data/routes.cpp` |

```
page.tsx  --props(game.id, modules.data, webSdk)-->  DataSettings --> ModuleSettings --extra tab--> AccessRules
          --props(game.id)------------------------>  DataBrowser --> ValueEditor --onChanged--> DataBrowser
```

Parents pass props down; the only upward signals are callbacks (`onSaved`, `onClose`, `onChanged`). Components do not share a store.

## 2. Main data flows

Open the page:
```
URL -> Next.js -> DataPage -> Suspense -> Data
   getGame(gameId) --none--> redirect /dashboard
   --> HTML with DataSettings + DataBrowser
DataBrowser mounts:
   GET /api/game/players?id&search&page -> {players,total,perPage}
   playerName() rewrites email (guest name) -> page state
   no player and no search -> one Empty card with a link to the SDK page, no halves
   player = chosen ?? first player
   GET /api/game/data?id&playerId -> {entries} -> loaded {playerId, entries}
```

Search:
```
keystroke -> typed -- 250 ms quiet --> search=trim(typed), pageNumber=1
          -> players effect re-runs (old request aborted) -> new page
```

Edit a key:
```
click row / "+ Add key" -> editing -> ValueEditor
   ValueEditor POST /api/game/data/set or /delete (sends version)
   success -> onChanged -> version+1 -> keys effect re-runs -> table refreshed
```

Change key rules:
```
Settings "Keys" tab -> AccessRules -> POST /api/game/data/rules {keys}
   -> onSaved -> ModuleSettings is told
```

## 3. State and where it lives

- Memory only, in `DataBrowser` React state: `typed`, `search`, `pageNumber`, `page`, `chosen`, `loaded`, `filter`, `failed`, `editing`, `version`.
- Derived each render (not stored): `player`, `playerId`, `entries`, `shown`, `lastPage`.
- No database, files, localStorage or URL state in this folder. Players, keys and rules are stored by the backend. Reloading the page forgets the selection, filter and page number.

## 4. Threads and locks

Browser code is single-threaded. There are no locks. The race to watch is between overlapping requests: each effect creates an `AbortController` and aborts it in cleanup. `entries` is also guarded by comparing `loaded.playerId` to the current `playerId`, so player A's keys never show under player B.

## 5. Failure and recovery

- Any non-OK response throws; `failed` becomes true and "Couldn't load that. Try again." shows. The next successful players or keys request clears it (the flag is shared by both).
- `AbortError` is ignored on purpose.
- No retry timer. The user retries by searching, paging, picking another player or editing.
- Stale write: `ValueEditor` sends the entry `version` so the backend can refuse with a conflict (handled in `ValueEditor`, outside this folder).
- Missing game: redirect to `/dashboard` (no "not found" page).

## 6. Security boundaries

- Login and ownership are checked on the server: `getGame` in `page.tsx` and the backend routes (the panel is not a game client, so it ignores per-key rules; see `backend/tests/e2e/connections.py`).
- The browser trusts the JSON shape of answers (a cast to `Page` / `{ entries }`, no validation).
- React escapes all shown text (names, keys, values), so values are not injected as HTML.
- Access rules saved here affect game clients only; the panel and plugins reach everything.
- (unclear: how the cookie/session reaches `/api/game/*` for these `fetch` calls; no explicit header is set here, so it is the browser's same-origin cookie.)

## 7. Performance limits

- Player page size is 25 (`kPlayersPerPage` in the backend); search is debounced at 250 ms.
- A player holds at most 100 keys (`kMaxKeysPerPlayer`), so the table is not paged and filtering is done in memory. The "of 100" text is hard-coded.
- Each key row shows `JSON.stringify(value)` fully; very large values make wide rows (unclear: whether CSS truncates).

## 8. Tests

No test file in the frontend folder. The backend end-to-end tests call the same routes: `backend/tests/e2e/players.py` and `backend/tests/e2e/games.py` (`/api/game/players`), `backend/tests/e2e/connections.py` (`/api/game/data/set` from the panel), `backend/tests/e2e/server_code.py`.

## 9. How to add or change

- **New column in the key table**: add a span to the `keyHead` block and the `keyRow` button in `data-browser.tsx`; fix the grid in `../game.module.css`; add the field to `Entry` and to the `/api/game/data` answer.
- **New access level**: add to `DataAccess` in `@/lib/auth` and `dataAccess` in `@/lib/modules`; add an entry to `accessStyle` (TypeScript forces it) and CSS; the backend must accept it.
- **Search delay or paging**: `searchDelayMs` and the debounce effect. Page size comes from the server.
- **Second extra settings tab**: `ModuleSettings` takes one `extra`; extend `../module-settings.tsx` first.
- **Change the key limit**: update `kMaxKeysPerPlayer` in the backend and the "of 100" text by hand.
- Always keep the abort cleanups and the `setVersion` call in `onChanged`.
