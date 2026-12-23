# frontend-dashboard-game-rooms — part 1: Rooms pages (list, template editor, settings, cheats)

## What this part is

Ansekai is the game backend platform. A **game** owner uses a web dashboard (a Next.js app in `Ansekai/frontend`) to manage it. This part is the **Rooms** section of one game's dashboard, under `/dashboard/games/[gameId]/rooms`.

A **room** is a running match, lobby or world that players join. A **template** is the recipe for rooms: Luau code (Luau = the scripting language; Kumi = the visual graph editor that can produce it), a tick rate (how many times a second the room code runs), a player limit, a lifetime, connection settings and an optional **world** (a physics/collision scene exported from Unity or Godot). Every room runs its own copy of the template code. A **node** is a server machine that runs rooms; a **region** is a place where nodes live. A **plugin** here is only a visual card style reused for templates.

The part has two pages. The list page (`rooms/page.tsx` + `room-list.tsx`) shows open rooms, templates, recently closed rooms, cheat reports and logs, and refreshes every 2 seconds. The editor page (`rooms/[templateId]/page.tsx` + `template-editor.tsx`) is an IDE-like screen: code on the left, side cards on the right (tick rate, connection, world, matching, versions, delete). All files are front end only; the real work happens in API routes under `/api/game/...`; they are not in the frontend folder, `next.config.ts` rewrites them to the C++ backend (rooms routes live in `Ansekai/backend/src/rooms/routes.cpp`).

## How it works from start to finish

```
/dashboard/games/G/rooms   (page.tsx, server)
   getGame(G) -> RoomList (client)
      GET /api/game/rooms?id=G   every 2 s  -> templates, open, recent, logs, plan, tickRates, regions
      "+ New template" -> POST /api/game/rooms/templates/create -> router.push(.../rooms/<id>)
      "Open a room"    -> POST /api/game/rooms/open
      "Close"          -> POST /api/game/rooms/close
      <CheatList>      -> GET /api/game/rooms/cheats?id=G

/dashboard/games/G/rooms/T   (page.tsx, server)
   TemplateEditor (client)
      GET /api/game/room-template?id=G&templateId=T
      Save draft -> POST .../templates/save
      Publish    -> save, then POST .../templates/publish
      Go back    -> POST .../templates/rollback
      Delete     -> POST .../templates/delete
      <ConnectionSettings> and <WorldSettings> -> POST .../templates/save (partial body, instant)
      <SyncedObjects>                           -> the same with syncObjects, from its own Save objects
```

Draft versus publish: saving only stores a draft. Publishing makes a numbered version live; new rooms use it, open rooms keep running their old code. `liveVersion === null` means never published (shown as "Draft").

## Files

### `rooms/page.tsx` — server page for the room list

A server component. Exports `metadata` (title "Rooms · Ansekai").

#### `Rooms({ params })` (private async function)
Awaits `params` (a promise in Next.js), calls `getGame(gameId)` from `@/lib/auth`. If the game is not found (or not owned by the user) it calls `redirect("/dashboard")`. Otherwise renders the title, a subtitle and `<RoomList gameId={game.id} />`. Called only by `RoomsPage`.

#### `RoomsPage` (default export)
The route component. Wraps `Rooms` in `<Suspense fallback={null}>` because it awaits. Parameter type is the generated `PageProps<"/dashboard/games/[gameId]/rooms">`.

### `rooms/room-state.tsx` — shared types and small formatting helpers

No React, just types and pure functions. Used by `room-list.tsx`, `template-editor.tsx`, `connection-settings.tsx`.

#### `RoomConnection` (type)
How players reach rooms: `mode` (`websocket`, `webtransport`, `tcp`, `udp`), `delivery` (`reliable`, `reliable_unordered`, `sequenced`, `unreliable`; only matters for UDP), `encryption` and `keyExchange` (free strings, ids from `@/lib/modules`).

#### `RoomTemplate` (type)
One template row: `id`, `name`, `tickRate`, `maxPlayers`, `emptyClose` (seconds before an empty room closes, or `null` = never), `lifetime` (seconds), `liveVersion` (`null` = draft), `updatedAt`, `connection`, `matchSize`, `matchWait` (seconds), `playersOpen` (may players create rooms from the game client).

#### `RoomRecord` (type)
One room: `id`, `template` (name), `node` (server address), `region`, `tickRate`, `players`, `createdAt`, `closesAt`, `closedAt` (null while open), `closeReason`.

#### `RoomPlan` (type)
The limits of the account's plan: `maxTickRate`, `maxRooms` (rooms open at once).

#### `duration(seconds)`
Turns seconds into text. Under 60: `"45 s"`. Under 3600: rounded minutes, `"5 min"`. Otherwise hours, integer or one decimal: `"2 h"`, `"1.5 h"`. Example: `duration(90)` gives `"2 min"` (Math.round of 1.5). No side effects. Callers: `timeLeft`, `room-list.tsx`, `template-editor.tsx`. Note: seconds are not rounded below 60, so a fraction would print as is.

#### `timeLeft(closesAt, now)`
Seconds between the ISO date `closesAt` and `now` (ms, passed in so the page controls the clock), rounded to whole seconds with `Math.round`, never below 0, then `duration`. "It moves with the clock of the browser": it is only as fresh as the `now` state, which `RoomList` updates on each load.

#### `nodeName(node)`
Takes a node address (URL) and returns its host with `new URL(node).host`. If the string is not a URL, returns it unchanged (try/catch).

#### `reasons` (private constant)
Map of close reason strings from the backend to nice text: `code`, `panel`, `empty`, `lifetime`, `"the game is stopped"`, `"the server stopped"`, `"the game is gone"`.

#### `closeReason(reason)`
Returns `""` for null/empty. Otherwise the mapped text; if the reason starts with `"error: "` returns `"Error: <rest>"`; unknown reasons are shown raw.

### `rooms/room-list.tsx` — the Rooms page body (client)

The big client component. Polls the list, creates templates, opens and closes rooms. Imports `modeLabels` from the template editor's connection settings, `roomStarter` (starter Luau code) from `@/lib/starter-code`, `ConfirmDialog`, `Select`, `timeAgo`, `toneOf` (a stable color from a text).

#### `Log` (type)
`{ template, failed, message, at }`: one log line of a room (opens, closes, errors, `ansekai.log` lines).

#### `refreshMs` (constant)
`2000`. Poll interval.

#### `problems` (constant)
Maps backend error codes to messages: `name_taken`, `invalid_name`, `invalid_tick_rate`, `tick_rate_over_plan`, `too_many_templates` (50 per game), `template_not_published`, `too_many_rooms`, `invalid_lifetime`, `invalid_data` (not JSON or over 12 KB), `region_not_allowed`, `region_unavailable`. Unknown codes fall back to "Couldn't do that. Try again."

#### `RoomList({ gameId })`
State: `templates` (null until loaded), `open`, `recent`, `logs`, `plan`, `rates` (allowed tick rates), `regions`, `region`, `now`, `onlyErrors`, `failed`, `name`, `rate` (default 8), `chosen`, `lifetime`, `data`, `closing`, `pending`, `problem`, `message`. Two `<dialog>` refs: `creating` and `opening`. Derived: `shownLogs` (filtered by `onlyErrors`) and `published` (templates with a live version; only these can open rooms).

- `load(signal?)`: GET `/api/game/rooms?id=...`. Throws on a non-OK answer. Fills all state, sets `now`, clears `failed`.
- `useEffect`: runs `read` once at timeout 0 and then every `refreshMs`; the cleanup clears both timers and aborts the fetch. AbortError is ignored; other errors set `failed`.
- `post(path, body)`: POST to `/api/game/rooms/<path>` with `gameId` added; returns `{ response, answer }` where `answer` is the parsed JSON or null.
- `create(event)`: submit of the "New template" form. Posts `templates/create` with trimmed `name`, `tickRate: rate`, and `source: roomStarter`. The name input has `maxLength` 64 (the server checks 64 too). The tick chips in this dialog are disabled above the plan max (128 if the plan is not loaded yet). On success closes the dialog first (an open modal would block the next page), clears the name and `router.push`es to the editor of the new id. On failure shows a `problems` message.
- `startOpening(template?)`: prepares and shows the "Open a room" dialog: chosen template (argument or first published), first region, empty lifetime and data, no problem.
- `openRoom(event)`: parses `data` as JSON if not blank (invalid sets `invalid_data` and stops; the 12 KB limit is checked by the server). Posts `open` with `template`, `region`, `lifetime` (minutes turned into seconds, or null for "use the template's") and optional `data`. On success closes the dialog and reloads. The room code reads data as `ansekai.room.data`.
- `closeRoom(room)`: closes the confirm dialog, posts `close` with `roomId`; shows "That room has closed already." if it failed; reloads.

The render has: a plan hint (rooms and ticks allowed; "a room is paid like a loop, by its memory, its code time and its ticks"), error lines, the **Open rooms** card (row: template, short id, region and node host, players and tick rate, time left, Close button), the **Templates** grid (card with state "Draft" / "Ready" / "N open", ticks, players, lifetime, connection mode, empty-close rule, an Open button if published, and a "+ New template" card), a **Closed lately** card with the reason, `<CheatList>`, the **Logs** console with All / Errors toggle, the `ConfirmDialog` for closing, and the two dialogs. The region select only shows if there is more than one region; an empty region name displays as "This server". Edge: the "+ Open a room" button is disabled while nothing is published.

### `rooms/cheat-list.tsx` — anti-cheat suspects (client)

#### `Report` and `Suspect` (types)
`Report`: one violation (`at`, `template`, `room`, `player`, `object` number, `kind`, `by` meters past the rule, `suspicion` 0 to 1, `kicked`). `Suspect`: one player with their `reports`, `worst` suspicion, `last` time, `kicked`.

#### `kinds` (constant)
Labels: `wall` "Through a wall", `inside` "Inside a wall", `speed` "Too fast", `teleport` "A jump", `float` "Floating". Unknown kinds print raw.

#### `CheatList({ gameId })`
On mount fetches `/api/game/rooms/cheats?id=...` once (no polling; errors just leave the card hidden). Groups reports by `player` into suspects (name from `body.players`, else `Guest <first 8 chars>`), tracking worst suspicion, latest time, and whether any report was kicked. Sorts by worst, descending. Returns null until loaded. With none, shows an explanation; otherwise a row per suspect (colored mark, name, report count, a meter bar, the worst value, a Kicked tag) that expands (`opened` state, one at a time) into its reports. Only rooms whose template has a world produce reports. Called by `RoomList`.

### `rooms/[templateId]/page.tsx` — server page for the editor

Exports `metadata` (title "Room template · Ansekai"). `Editor({ params })` awaits `gameId` and `templateId` and renders `<TemplateEditor key={templateId} ...>`; the `key` resets all editor state when the template changes. `TemplatePage` (default export) wraps it in `Suspense`. It does not check the game itself (unclear: access is then decided by the API; the editor redirects to the list if the load fails).

### `rooms/[templateId]/template-editor.tsx` — the IDE-like template screen (client)

#### `Template` and `Settings` (types)
`Template` = `RoomTemplate` plus `source`, `graph` (Kumi graph, unknown shape), `versions` (list of `{version, createdAt}`), `world`, `kickSuspicion`, `interestRadius`, `syncObjects`. `Settings` is what the side panel edits and saves with the code: `tickRate`, `maxPlayers`, `lifetimeMinutes`, `emptyClose`, `matchSize`, `matchWait`, `playersOpen`.

#### `problems` (constant)
Error code messages: `invalid_tick_rate`, `tick_rate_over_plan`, `invalid_max_players` (1 to 1000), `invalid_lifetime` (10 seconds to a day), `invalid_empty_close`, `invalid_match_size` (1 to 1000), `invalid_match_wait` (0 to 600 s), `template_not_published`, `too_many_rooms`.

#### `settingsOf(item)`
Converts a `RoomTemplate` into `Settings` (lifetime seconds divided by 60 into minutes).

#### `TemplateEditor({ gameId, templateId })`
Keeps data in state (`item`, `plan`, `rates`, `settings`, `start`, `notice`, `problem`, `pending`, `changed`, `asking`, `startGraph`, `drawing`) and in refs that must not cause re-render (`text` current code, `drawn` current Kumi graph, `current` current settings). Inner functions:

- `post(path, body)`: POST `/api/game/rooms/<path>` with `gameId` and `templateId`; returns `{ response, answer }`.
- `load()`: GET `/api/game/room-template`. If it fails, `router.replace` back to the list and returns null. Otherwise sets item, plan, tick rates, returns the template.
- `useEffect`: on mount loads once (timeout 0), copies `source` to `text`, parses `graph` with `readGraph`, sets `drawing`/`startGraph`/`settings`/`start`. Errors are swallowed.
- `change(next)`: merges into `current`, updates state, sets `changed`. Ignored until settings loaded.
- `save()`: posts `templates/save` with source, graph, all settings (`lifetime` = minutes times 60 rounded). On failure sets a `problems` message. Returns true/false.
- `act(work)`: wrapper that sets `pending`, clears problem and notice, runs `work`, turns a thrown error into "Can't reach the server...", and clears `pending`. Buttons are disabled while `pending`.
- `saveNow()`: save, then notice "Saved." and reload. Also bound to the editor's save shortcut (`onSave` of `ScriptArea`).
- `publish()`: save first; if OK posts `templates/publish`. A `code_error` answer shows the compiler message from `answer.message`. Then reloads.
- `rollback(version)`: posts `templates/rollback` with `version`; "Version N is live again." Same code_error handling.
- `openRoom()`: posts to `/api/game/rooms/open` with the template name (note it posts directly, not through `post`). Success tells the user to look at the Rooms page.
- `remove()`: closes the confirm, posts `templates/delete`, and on success `router.push`es to the list.

Render: returns null until loaded. Left: a bar (back link, `name.luau` with a green dot if live, a status line "Not saved yet" or the notice, Save draft, Publish) and the `ScriptArea` (shared code editor, `kind="room"`; its `onChange` keeps the text and graph in refs and marks changed). The `lightConsole` class is used when a Kumi graph is drawn. Right side cards: **Room** (tick chips disabled above `plan.maxTickRate`, players at most, lifetime minutes, empty-close checkbox default 30 s and seconds field, explanatory hint, "Open a room" button disabled until published), **Connection** (embeds `ConnectionSettings`, saved immediately), `WorldSettings`, `SyncedObjects`, **Matching** (match size, max wait, players can open rooms), **From Luau** (hint about `ansekai.rooms.create`, `rooms.add`, `rooms.current()`, `rooms.join(id)`), **Versions** (list with Live tag or Go back), and **Delete** with a `ConfirmDialog`. Number inputs fall back to 1 on NaN (matchWait falls back to 0). The settings changed in the Room and Matching cards are only saved with Save draft or Publish; the Connection and World cards save at once, Synced objects with its own button.

### `rooms/[templateId]/connection-settings.tsx` — connection dialog

#### `tabs` (constant)
Two tabs: `connection`, `security`.

#### `roomModes` (constant)
`modes` from `@/lib/modules` without `http` (a room talks to players all the time and HTTP cannot push).

#### `modeLabels` (exported constant)
Display names: WebSocket, WebTransport, TCP, UDP. Used by the editor and the list.

#### `ConnectionSettings({ gameId, templateId, connection, onSaved })`
A gear button that opens a modal `<dialog>`. State: `selected`, `tab`, `error`; refs `dialog`, `saving` (a promise chain), `saved` (last confirmed value). `overTls` is true for websocket and webtransport.
- `save(change)`: shows the choice at once (optimistic), then chains the POST to `/api/game/rooms/templates/save` (body: gameId, templateId, whole `connection`) onto `saving`, so saves run one after another and the last click wins. On success updates `saved` and calls `onSaved`. On failure rolls `selected` back to `saved` and shows "Couldn't save that. Try again."
- `clickBackdrop(event)`: closes the dialog when the click target is the dialog element itself (the backdrop).

Connection tab: choose mode; the Delivery block opens only for UDP. A browser has no TCP/UDP so it uses WebSocket for them. Security tab: for TLS modes only a hint is shown (WebTransport uses QUIC TLS with the HTTPS port certificate; WebSocket uses TLS with a quantum-safe key when the client supports it); for TCP and UDP the Encryption and Key exchange choices show. New sessions use these settings; players already in rooms keep theirs.

### `rooms/[templateId]/world-settings.tsx` — world, kick and interest settings

#### `TemplateWorld` (exported type)
`{ id, name, version, liveVersion } | null`.

#### `WorldSettings({ gameId, templateId, world, kickSuspicion, interestRadius, onSaved })`
Loads worlds from `/api/game/worlds?id=` on mount. Imports the `World` type from `../../worlds/world-list`. Shows a "View" link to the world page when a world is set. Offers a `Select` with "No world" and worlds having `version > 0` (published at least once).
- `save(change)`: POST `templates/save` with `worldId`, `kickSuspicion` or `interestRadius` (only the changed field). On failure shows "It couldn't be saved." On success computes the picked world and calls `onSaved`. Note: when a different world is picked, `liveVersion` becomes null (it is only kept for the same world).
- Hints describe the state: no world (moves are not checked), not yet published, live version older than latest, or fully live (server checks every move of a synced object against it).
- Kick checkbox (default 0.9 when turned on) and a number 0.05 to 0.99; only values strictly between 0 and 1 are saved. The checkbox only shows when a world is set.
- Interest radius checkbox (default 50; unlike the kick checkbox it shows even without a world) and meters 1 to 10000; out of range values are not saved. Objects within the radius are made on a player's screen, farther ones are removed; the hint says that a player without an object sees nothing and names `ansekai.room.spectate`.

### `rooms/[templateId]/synced-objects.tsx` — what the server checks each synced prefab with (client)

#### `SyncObject` (exported type)
One entry: `prefab`, and as far as it says them `shape` (`kind`, `radius`, `height`, `size`), `center`, `maxSpeed`, `step`, `skin`. The same JSON as `syncObjects` of the backend.

#### `kinds`, `most` (constants)
The shapes of the select (capsule, box, sphere), and 64 entries at most.

#### `SyncedObjects({ gameId, templateId, objects, onSaved })`
The **Synced objects** card. Keeps a `draft` of the list and which entry is open. **Add** makes a capsule on its feet at 6 m/s and opens it. **Save objects** and **Undo** show up when the draft differs from what is saved. `save()` trims the names, refuses an empty one and one that is there twice, and posts the whole list as `syncObjects` to `templates/save`; the backend checks the ranges again. New rooms take it without a publish. The hint says that every prefab needs an entry once there is one.

#### `Entry` (private)
One prefab: a line with its name, shape and speed that opens its fields. Which size fields show depends on the shape.

#### `NumberInput`, `NumberField`, `VectorField` (private)
A text field for a number. What is typed stays as it is (`0.` on the way to `0.4`, a comma counts as a point), only a number in the range goes on through `onChange`, and leaving the field shows the last good one. `VectorField` has three of them for x, y and z.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `refreshMs` (room-list) | 2000 | list poll interval in ms |
| default new template tick rate | 8 | `rate` state in `RoomList` |
| templates per game | 50 | error `too_many_templates` (server) |
| max players | 1 to 1000 | input and server check |
| lifetime | 1 to 1440 min | 10 s to a day on the server |
| empty close | 1 to 86400 s, default 30 | `null` means stays open |
| match size / wait | 1 to 1000 / 0 to 600 s | matching |
| kick suspicion | 0.05 to 0.99, default 0.9 | 0 to 1 |
| interest radius | 1 to 10000 m, default 50 | |
| synced objects | 64 prefabs | radius, height and size up to 20 m, speed 0.1 to 1000 m/s, step up to 2, skin up to 0.5 |
| open room data | JSON, max 12 KB | `invalid_data` |
| plan limits | `maxTickRate`, `maxRooms` | from `RoomPlan`; chips above the max are disabled; 128 used as fallback |

## Things that bite

- The Room and Matching card values are only saved by Save draft or Publish; Connection and World save at once, Synced objects with its own button, all with partial bodies. All of them go to the same `templates/save` route, so the server must accept partial bodies.
- `ConnectionSettings` serializes saves with a promise chain; keep that, or fast clicks race.
- Publish saves first; if the save fails, nothing is published.
- `TemplateEditor` is keyed by `templateId`; remove the key and stale state leaks between templates.
- The editor keeps code and settings in refs; `setChanged` is the only re-render trigger for edits.
- `openRoom` in the editor fetches directly and does not use `post`, so it sends `template` (name), not `templateId`.
- `Select` and dialogs: always close a `<dialog>` before `router.push`, or it blocks the next page.
- Error texts in `problems` must match backend codes exactly; two copies exist (list and editor).
- Cheat reports are not refreshed; reload the page to see new ones.

## How to change it

1. Add a new template setting: add the field to `RoomTemplate` (`room-state.tsx`), to `Settings` and `settingsOf`, to the `save()` body and a new input in `template-editor.tsx`; add its error code to `problems`; the backend route `templates/save` and `/api/game/room-template` must handle it.
2. Add a new close reason: add it to `reasons` in `room-state.tsx`.
3. Add a new cheat kind: add it to `kinds` in `cheat-list.tsx`.
4. Add a new connection mode: add it to `modes` in `@/lib/modules`, to the `RoomConnection["mode"]` union and `modeLabels`.
5. Change the refresh speed of the list: edit `refreshMs` in `room-list.tsx`.
