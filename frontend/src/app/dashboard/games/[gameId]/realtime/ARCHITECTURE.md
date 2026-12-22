# Architecture: dashboard Realtime Database page

Detailed per-function notes: `Ansekai/guide/en/frontend-dashboard-game-realtime/part-1.md`. Index: `Ansekai/guide/en/frontend-dashboard-game-realtime/README.md`.

## Purpose
The panel page where a game owner browses and edits the Realtime Database of one game: a tree of shared values keyed by path. Ansekai is the game backend; the panel is its Next.js dashboard.

## Parts and how they talk
```
page.tsx (server component)
  |-- getGame(gameId)  @/lib/auth      (redirect /dashboard if null)
  |-- RealtimeSettings (client)
  |      '-- ModuleSettings (extra tab "Paths") -> AccessRules
  '-- RealtimeBrowser (client)
         |-- ValueEditor (dialog)  ConfirmDialog
         '-- fetch /api/game/realtime...   -> C++ backend (backend/src/realtime/routes.cpp)
```
Props flow down only: `page.tsx` passes `gameId`, `config` (`game.modules.realtime`), `webSdk`. The two client components never talk to each other. They share state only through the backend.

## Main data flows
Load and poll:
```
mount -> refresh()
   GET /api/game/realtime?id&path   for "" and every open path (parallel)
   -> levels = map(path -> children)   (closed levels dropped)
every 10 s -> refresh() again
```
Edit a simple value:
```
click value -> startEdit -> inline input (JSON text)
Enter -> JSON.parse -> POST /api/game/realtime/set {gameId,path,value,version}
   ok -> clear inline, refresh()
   error -> version_conflict | storage_full | other -> message under the row
```
Delete:
```
x -> ConfirmDialog -> remove()
   value : POST .../delete
   folder: POST .../delete-tree  repeat while ok and "more"
   -> refresh()
```
Rules: `AccessRules` -> `POST /api/game/realtime/rules` with field `paths` -> `onSaved`.

## State and where it lives
- Memory only, inside `RealtimeBrowser`: `levels`, `open`, `openRef`, `failed`, `editing`, `inline`, `asking`, `problem`, `goal`, `busy`. It is lost on reload.
- The real data (values, versions, access, rules) lives in the backend database. The frontend stores nothing in files, cookies or localStorage (none in these files).
- Server side: `getGame` reads the game and its `modules.realtime` settings.

## Threads and locks
The browser is single threaded. There are no locks. Concurrency exists between async calls: a `refresh` that started earlier can overwrite a `levels` update from a later `toggle`. `openRef` mirrors `open` so the interval's `refresh` sees the newest set. The backend serialises writes with `version`.

## Failure and recovery
- One level fails during `refresh`: it becomes an empty list. The whole refresh fails: `failed` is set and the next tick retries.
- Save: parse error gives `bad`; backend errors give a message. A version conflict needs Esc and retry (no merge).
- Delete failures are silent. The loop stops and the next `refresh` shows the truth.
- `toggle`, `expandAll`, `goTo` do not catch read errors (unclear: unhandled promise rejection; `busy` can stay true in `expandAll`).
- Missing game: `redirect("/dashboard")`.

## Security boundaries
- The page trusts `getGame` to return only games the user owns. It does not check this itself.
- Real authorization, access levels, plan limits (`storage_full`) and validation are in the C++ routes. The frontend only checks that typed text is valid JSON.
- Access levels: `public`, `players`, `shared`, `server`. The panel can always write; clients write only on `shared`.
- Values are rendered by React as text, so they are escaped.

## Performance limits
- `refreshMs` 10000: reload of all opened levels.
- `maxChildren` 200: server page size (`kMaxPage`); the UI only warns.
- `maxExpanded` 100: "Expand all" stops here.
- `delete-tree` removes in parts of 200 (`kTreePart`); the loop itself has no upper limit.
- Only opened levels are loaded, so a huge tree is never loaded whole.

## Tests
No test file covers these three files (checked by grep in `frontend`). The backend side is exercised by `Ansekai/backend/tests/e2e/realtime.py` (also `soak.py`, `latency.py`, `network.py`, `native.py`).

## How to add or change
1. Refresh rate: edit `refreshMs` in `realtime-browser.tsx`.
2. New access level: add to `RealtimeAccess` (`@/lib/auth`), `realtimeAccess` (`@/lib/modules`), `accessStyle` in `realtime-browser.tsx`; the backend must accept it.
3. New row action: add a button in `renderLevel` inside the `treeActions` span, and a handler near `startEdit`.
4. More than 200 children: raise the cap on the server, then `maxChildren`.
5. Page text or title: `metadata` and the subtitle in `page.tsx`.
6. New settings tab content: change the `extra` prop in `realtime-settings.tsx`.
