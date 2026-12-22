# frontend-dashboard-game-realtime — part 1: the Realtime Database page

## What this part is
Ansekai is a backend for games. A game has several modules (auth, data, realtime, plugins, storage, cache, content). The panel is the Next.js web dashboard where the owner manages a game. This part is the dashboard page `/dashboard/games/[gameId]/realtime`. It is the page for the **Realtime Database**: a tree of values that every player of the game shares. When a value changes, every client that listens to it hears the change at once.

The page has three small files. `page.tsx` is a server component: it loads the game and lays out the title, the settings button and the browser. `realtime-browser.tsx` is a client component: a tree view where you open folders, edit values, add values and delete values. `realtime-settings.tsx` is a client component that adds the "Paths" access-rules tab to the shared module settings.

Words: a **path** is a slash-separated name like `config/version`. A **node** is a value stored at a path, with a `version` number (used to detect two people editing at once) and an `access` level. A **folder** is a path that has values under it. Nothing in these files talks to the database directly: they call `/api/game/realtime...` routes. These routes are not in the frontend: they are registered by the C++ backend in `Ansekai/backend/src/realtime/routes.cpp` (the frontend has no `app/api/game/realtime` folder).

## How it works from start to finish
```
browser opens /dashboard/games/<id>/realtime
  page.tsx: RealtimePage -> Suspense -> Realtime (async)
     getGame(gameId)  -> no game? redirect /dashboard
     renders title + <RealtimeSettings/> + <RealtimeBrowser/>
RealtimeBrowser (client)
  mount -> refresh(): GET /api/game/realtime?id&path  for "" and every open path
  every 10 s -> refresh() again
  click folder -> toggle() -> readLevel(path)
  click value  -> startEdit(): simple value = inline input, object/list = ValueEditor dialog
  Enter        -> saveInline(): POST /api/game/realtime/set {gameId,path,value,version}
  x button     -> ConfirmDialog -> remove(): POST .../delete  or  .../delete-tree (loop)
```
The tree is stored as `levels`: a map from a folder path to the list of its children. The root folder has the path `""`. Only opened levels are loaded, so a huge database is never loaded whole.

## Files

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/realtime/page.tsx` — server page that loads the game and shows the browser

Imports `getGame` from `@/lib/auth`, shared styles from `../game.module.css`, and the two client components.

#### `metadata`
Next.js page metadata. Title is "Realtime Database · Ansekai".

#### `Realtime({ params })` (private async component)
Awaits `params` (in this Next.js version params is a promise), takes `gameId`, calls `getGame(gameId)`. If the game is missing (not found, or not yours) it calls `redirect("/dashboard")`. Otherwise it renders the title row with `<RealtimeSettings gameId config webSdk>`, a subtitle ("Values that everyone in <game name> shares, ..."), and `<RealtimeBrowser gameId>`. `config` is `game.modules.realtime`; `webSdk` is true when `game.sdks` includes `"web"` (used by the settings component). Called only by `RealtimePage`. Side effect: a server-side data fetch through `getGame`.

#### `RealtimePage({ params })` (default export)
The route component. It wraps `Realtime` in `<Suspense fallback={null}>` so the page streams and shows nothing while the game loads. `PageProps<"/dashboard/games/[gameId]/realtime">` is the typed-routes helper that types `params`.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/realtime/realtime-settings.tsx` — settings button with the extra "Paths" tab

A client component (`"use client"`). It does not hold state. It renders the generic `ModuleSettings` (in `../module-settings`, outside this part) with `module="realtime"` and gives it one `extra` tab.

#### `RealtimeSettingsProps` (type)
`gameId: string`, `webSdk: boolean`, `config: ModuleConfig & { settings: Settings }` where `Settings` is `RealtimeSettings` from `@/lib/auth` (`defaultAccess?` and `paths?` map from path to access).

#### `RealtimeSettings({ gameId, config, webSdk })`
Returns `<ModuleSettings>` with an `extra` object: `label: "Paths"` and `panel: (onSaved) => <AccessRules ... />`. The `AccessRules` component (outside this part) is a rules editor. It gets:
- `endpoint="/api/game/realtime/rules"` and `field="paths"`: where and under which field it saves.
- `options={realtimeAccess}`: the four access levels from `@/lib/modules`: public (everyone with the game key reads, even before sign-in), players (signed-in players read), shared (signed-in players read and write), server (clients cannot see it).
- `fallback`: `config.settings.defaultAccess ?? "public"`, the level used when no rule matches.
- `rules`: `config.settings.paths ?? {}`.
- `newRule="players"`: the level a newly added rule starts with. `placeholder="events/summer"`.
- `hint`: "A rule covers everything under its path, the closest rule wins. Only the panel writes unless a path is shared." So the dashboard can always write, clients write only where the level is `shared`.
- `title`, `save` texts and `onSaved`, the callback `ModuleSettings` passes so it can refresh after saving.
Called only by `page.tsx`. Side effect: none itself; saving happens inside `AccessRules`.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/realtime/realtime-browser.tsx` — the tree view of all values

A client component with local state only. It uses `ValueEditor` (dialog to add or edit a value, `../value-editor`) and `ConfirmDialog` (`@/components/ui/confirm-dialog`).

#### `Node` (type)
`{ value: unknown, version: number, access: RealtimeAccess }`. One stored value.

#### `Child` (type)
One line in the tree: `name` (last part), `path` (full path), `paths` (count of values at and under this name), `node` (the value stored exactly here, or `null` if this is only a folder).

#### `Inline` (type)
State of the in-line editor: `path`, the `text` being typed, the `version` the edit started from, and `bad` (the text was not valid JSON).

#### Constants
`refreshMs = 10000`, `maxChildren = 200`, `maxExpanded = 100`, `root = ""`. See the table below.

#### `accessStyle`
Map from access level to a CSS class string for the small tag. `public` gets the public colour, `server` the server colour, `players` and `shared` the plain tag.

#### `valueTone(value)`
Picks a CSS class by JavaScript type: string, number, boolean, `null`, else (object/array) the object class. Used to colour the value button.

#### `hasFolder(child)`
True when `child.paths > (child.node ? 1 : 0)`. If the child has its own value that counts as 1, so a folder means "something more under it". Used for the arrow, the delete mode, and the expand logic.

#### `isSimple(value)`
True for `null` and for non-objects (string, number, boolean). Objects and arrays are not simple. Decides inline editing versus the dialog.

#### `RealtimeBrowser({ gameId })`
Main component. State: `levels` (path to children), `open` (set of opened paths), `failed`, `editing` (dialog target), `inline`, `asking` (child waiting for delete confirm), `problem` (error text under one row), `goal` (the "go to" box text), `busy`. `openRef` mirrors `open` so the timer's `refresh` always sees the newest open set without being re-created; a `useEffect` keeps it in sync.

Inner functions:

- **`readLevel(path)`** (useCallback on `gameId`): `GET /api/game/realtime?id=<gameId>&path=<path>`. Throws `Loading failed with <status>` when not ok. Returns the `children` array. Callers: `refresh`, `toggle`, `expandAll`, `goTo`.
- **`refresh()`** (useCallback): reads the root plus every open path in parallel. A failing single level becomes an empty list (`.catch(() => [])`), so one bad level does not break the page. It replaces `levels` entirely with only those paths (levels of closed folders are dropped), clears `failed`. The outer `catch` sets `failed`. Called by the effect (first load with a 0 ms timeout, then every `refreshMs`), after save, after delete, and after the dialog changes something. This polling is how changes by players or another tab show up (the panel does not subscribe live).
- **the effect**: sets the first timeout and the interval, clears both on unmount or when `refresh` changes.
- **`toggle(path)`**: if open, removes it and every path below it (`item.startsWith(path + "/")`) so reopening is calm. If closed, adds it and, if its level is not loaded, loads it with `readLevel` and stores it. Note: a failure in that `readLevel` is not caught here (unclear: an unhandled promise rejection is possible).
- **`expandAll()`**: sets `busy`, then walks the tree breadth first from the root with a queue. It reuses loaded levels, loads missing ones, adds each non-root path to `next`, and queues children that are folders. It stops when `next.size` reaches `maxExpanded` (100), because a big game has no end. Then it sets `levels`, `open`, and `busy` false. If a read throws, `busy` stays true (unclear: no try/finally).
- **`goTo(event)`**: the "Go to a path" form. Prevents the default submit, trims slashes, splits on `/`, and for each prefix (`a`, `a/b`, ...) loads the level and opens it if it has children. So typing `config/version` opens `config` and shows its children.
- **`saveInline()`**: parses `inline.text` with `JSON.parse`. On a parse error it marks `bad` and shows `This isn't valid JSON, text needs "quotes".` Otherwise `POST /api/game/realtime/set` with `{ gameId, path, value, version }`. On success it clears inline and problem and refreshes. On failure it reads `error`: `version_conflict` gives "Something else changed this, press Esc and try again.", `storage_full` gives "Your plan has no room left for this.", anything else "Couldn't save that." The sent `version` lets the backend refuse the write if the value changed in the meantime.
- **`remove(child)`**: sets `busy`. For a folder it posts to `/api/game/realtime/delete-tree` over and over while the answer is ok and `more` is true (the server deletes big folders in parts). For a plain value it posts to `/api/game/realtime/delete`. Then `busy` false and refresh. Failed responses are silent: the loop stops and the refresh shows the truth. Listeners hear every deletion.
- **`startEdit(child)`**: does nothing without `child.node`. Clears `problem`. Simple values open the in-line input with `JSON.stringify(value)`; objects and arrays open `ValueEditor` with `{ name, value, version }`.
- **`renderLevel(path)`**: recursive. Returns `null` if the level is not loaded. For each child draws a row: an arrow button (only for folders), the name (a button for folders), the value button (shown when there is a node and it is not being edited; text is `JSON.stringify(value)`), the in-line input while editing (Enter saves, Escape cancels, blur cancels unless a `problem` is showing, typing resets `bad`), a "N values" count for closed folders, the access tag, and two action buttons: `+` (open the dialog with `start: "<path>/"` to add under it) and `×` (disabled while `busy`, sets `asking`). A problem paragraph appears under the row it belongs to, and an opened folder renders a nested `<ul>`. If a level has `maxChildren` (200) or more children it adds "Only the first 200 are shown here." because the server page size is 200 (`kMaxPage` in `routes.cpp`); the delete-tree part size `kTreePart` is also 200.

The returned JSX: a search form (the go-to box), "Expand all" (disabled while busy), "Collapse" (`setOpen(new Set())`), "+ Add value" (`setEditing({ start: "" })`); an empty-state text "Nothing here yet. Add a value like config/version." when the root is empty; the tree `<ul aria-label="Values">`; an error line when `failed`; the `ValueEditor` when `editing` is set (`endpoint="/api/game/realtime"`, `target={{ gameId }}`, `field="path"`); and the `ConfirmDialog` when `asking` is set. The dialog text says the count of values that go for a folder (`toLocaleString("en-US")`, singular or plural) or that a single value cannot come back, and that every listener hears it. `onChanged` of the editor opens every part of the new value's start path (so it is in sight), updates `openRef` at once, and refreshes after a 0 ms timeout.

## Settings, constants and limits
| name | value | meaning |
|---|---|---|
| `refreshMs` | 10000 | The tree reloads all opened levels every 10 seconds |
| `maxChildren` | 200 | The server returns at most this many children per level; the UI warns at this size |
| `maxExpanded` | 100 | "Expand all" stops after 100 opened folders |
| `root` | `""` | The path of the top level |
| default access | `defaultAccess ?? "public"` | Fallback level when no path rule matches |
| new rule level | `"players"` | Starting level of a new path rule |
| access levels | public, players, shared, server | Who may read or write from a game client |

## Things that bite
- `refresh` drops levels of closed folders and rebuilds `levels` from scratch each time. A `toggle` that loads a level not in `openRef` yet can be overwritten by a refresh that began earlier.
- `openRef` is only updated in an effect, except in the editor's `onChanged` where it is set by hand so the immediate refresh sees the new folders.
- The inline `onBlur` clears the editor unless there is a `problem`, so an error stays visible until Esc.
- Values are shown and typed as JSON: a string needs quotes.
- A version conflict is not merged: the user must press Esc and try again.
- Delete of a folder removes everything under it and cannot be undone. The `delete-tree` loop has no upper limit and no error message.
- `toggle`, `expandAll`, `goTo` do not catch read errors (see above).
- Counts and the 200 cap are decided by the server route, not by this file.
- Rules: the closest path rule wins; a rule covers everything under its path.

## How to change it
1. **Change how often the tree refreshes**: edit `refreshMs` in `realtime-browser.tsx`.
2. **Add a new access level**: add it to `RealtimeAccess` in `@/lib/auth`, to `realtimeAccess` in `@/lib/modules`, and to `accessStyle` in `realtime-browser.tsx` (the type is a `Record`, so TypeScript will force this). The backend must accept it too.
3. **Add a row action (for example copy path)**: in `renderLevel`, add a button inside the `treeActions` span and write a handler next to `startEdit`.
4. **Show more than 200 children**: the cap is on the server; raise it there, then change `maxChildren` here so the warning matches.
5. **Change the page text or title**: `page.tsx` (`metadata` and the subtitle).
