# frontend-dashboard-game-storage — part 1: Storage tab of a game in the panel

## What this part is

Ansekai is a game backend. The panel (the web dashboard, built with Next.js and React) lets a game developer manage one game. This module is the "Storage" tab of that game, at the route `/dashboard/games/[gameId]/storage`. Storage is the file module: every file a game keeps (pictures, levels, audio, player uploads) gets an id that lives for the life of the file, and the SDK reaches the file by that id. Kura is the object store inside Ansekai that really holds the bytes; this page is only the screen in front of it.

The tab has three files. `page.tsx` is the server page: it loads the game and puts the title, the settings button and the file browser on screen. `storage-settings.tsx` is the settings drawer of the module, with one extra tab called "Files" for file rules (who may upload, default access, size limits, the road the bytes take). `file-browser.tsx` is the big one: a small file manager with folders, drag and drop upload, progress bars, a detail dialog for rename, move, replace, delete, copy link, and download.

Important idea: a "home" is the server (node) that runs the game. The panel talks to the main server for settings and listing, but file bytes go straight between the browser and the home, using a short-lived "ticket" (a token). The main server cannot carry a stream on to the home, so the browser does it itself.

## How it works from start to finish

```
Browser opens /dashboard/games/<id>/storage
  page.tsx (server)   -> getGame(gameId)  -> redirect to /dashboard if missing
     |-- StorageSettings (client)  -> ModuleSettings + extra tab "Files" (FileRules)
     |-- FileBrowser (client)
            useHome: POST /api/game/ticket {gameId} -> {url, ticket}; repeats every 4 min
            (nothing is drawn until the ticket answer arrives)
            Files:
              GET  /api/game/storage?id&folder[&after]      -> Page (folders, files, next, count, bytes)
              POST <home>/api/storage/upload?gameId&name&access&folder   (XHR, header X-Ansekai-Ticket, body = the file)
              POST /api/game/storage/update | url | delete | folder | folder/move | folder/delete
            FileDetail / FolderDialog open as <dialog> elements
```

Order of events: the page renders on the server, then the client components start. `FileBrowser` shows nothing until `useHome` has a ticket. Then `Files` fetches the first page of the root folder. Uploads go to the home. Everything else (rename, move, delete, links, folders) goes through the panel's own `/api/game/storage/...` routes. After a change, the list is either patched locally (upload, delete, replace) or re-fetched by bumping a `version` counter (move, folder changes).

## Files

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/storage/page.tsx` — server page of the tab

A server component. It sets the browser title and renders the heading, the settings and the browser. It does not touch files itself.

#### `metadata`
Next.js metadata object. Title is "Storage · Ansekai".

#### `Storage({ params })` (async, private)
Waits for `params` (in this Next version params is a Promise), reads `gameId`, calls `getGame(gameId)` from `@/lib/auth`. If there is no game (not found or not yours), it calls `redirect("/dashboard")`. Otherwise it renders: a title row with `<h1>Storage</h1>` and `StorageSettings` (given `game.id`, `game.modules.storage` as `config`, and `webSdk` = whether `game.sdks` includes "web"), then a subtitle saying every file keeps its id for life, then `FileBrowser` with `game.id` and `defaultAccess` = `game.modules.storage.settings.defaultAccess` or "private" when unset. Called only by `StoragePage`. Side effect: one backend read through `getGame`.

#### `StoragePage({ params })` (default export)
The route component. It wraps `Storage` in `<Suspense fallback={null}>` because `Storage` awaits data. The prop type `PageProps<"/dashboard/games/[gameId]/storage">` is a Next generated helper type. Called by the Next router.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/storage/storage-settings.tsx` — settings drawer with the "Files" tab

A client component file (`"use client"`). It reuses the shared `ModuleSettings` (the settings drawer every module has: connection mode, tabs, etc.) and hands it one `extra` tab only Storage has.

#### `StorageSettingsProps` (type)
`gameId`, `webSdk` (boolean, whether the game uses the web SDK), `config` (the module config plus `settings` of type `StorageSettings`).

#### `megabyte` (constant)
`1000 * 1000`. Note: decimal megabytes, not 1024-based. The form shows MB, the API gets bytes.

#### `roadNames` (constant)
Maps a real road ("http", "websocket", "webtransport") to the phrase used in the hint sentence. Excludes "auto".

#### `fileRoads` (constant)
The four radio choices for "Road of the bytes": auto, http, websocket, webtransport, each with a label and a one-line text. WebTransport text says it falls back to WebSocket where UDP is blocked.

#### `FileRules({ gameId, mode, settings, onSaved })` (private component)
The form of the "Files" tab. State: `uploads` (player uploads on/off, default true), `access` (default access of a new file, default "private"), `size` (text, biggest file in MB, default 10 MB), `count` (files per player, default 100), `road` (default "auto"), `pending`, and `status` ("saved", "invalid", "failed" or null). `chosen` is computed: when road is "auto" it follows the storage connection `mode` (websocket or webtransport stay, anything else becomes "http"); otherwise it is the road itself. It is only used for the hint text.

Radio groups are plain buttons with `role="radio"`; the "Access" list comes from `storageAccess` in `@/lib/modules`.

#### `FileRules.save()` (inner function)
Sets pending, POSTs JSON to `/api/game/storage/settings` with `gameId, playerUploads, defaultAccess, maxFileSize` (MB times 1,000,000, rounded), `maxFilesPerPlayer` (rounded) and `fileRoad`. On OK: status "saved" and `onSaved()` (this tells `ModuleSettings` that something changed). On HTTP 400: "invalid" (message: a file is 0.001 to 5000 MB and a player has 1 to 10000 files). Other statuses or a network error: "failed". Edge cases: the inputs have `min`/`max` but nothing stops the user from sending bad numbers, so the server's 400 is the real check. The hint tells that the plan (the paid tier) has the last word, so a bigger size than the plan allows is still cut by the plan.

#### `StorageSettings({ gameId, config, webSdk })` (exported)
Renders `ModuleSettings` with `module="storage"` and `extra={{ label: "Files", panel: (onSaved) => <FileRules .../> }}`. Called by `page.tsx`.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/storage/file-browser.tsx` — the file manager

Client component file. Holds the types, small helpers, the ticket hook, two dialogs and the main browser.

#### `StoredFile` (exported type)
One file as the server describes it: `id`, `name`, `contentType`, `size` (bytes), `etag` (version tag, used to bust caches), `access` (private, players or public), `folder` (path without leading slash, "" is the root), `ownerId` (player id or null meaning the game), `createdAt`, `updatedAt`. Only this file uses it (grep found no other importer).

#### `StoredFolder`, `Page`, `Upload` (types)
`StoredFolder`: `name`, `path`, `files` (count inside), `bytes`. `Page`: one listing answer with `folder`, `files`, `folders`, `next` (cursor for the next page or null), `count` and `bytes` (totals for the whole game, shown in the header). `Upload`: UI state of one upload: `key`, `name`, `loaded`, `total`, `problem`.

#### `accessStyle` (constant)
Maps each access value to a CSS class (`accessTag`, plus `accessPlayers` or `accessPublic`).

#### `problems` (constant)
Maps server error codes to friendly text: `file_too_large`, `storage_full`, `too_many_files`, `too_many_folders`, `game_locked`, `invalid_file_name`, `invalid_content_type`, `invalid_folder` (up to 16 folders of 1 to 100 characters, no `.` or `..`), and `network` (the upload was cut off, set by `send` itself).

#### `linkSeconds`, `fileDrag`, `doneShownMs`, `ticketRefresh` (constants)
`linkSeconds` = 24 hours, the lifetime of a signed link. `fileDrag` = `"application/x-ansekai-file"`, a custom drag type so a dragged file row is told apart from files dragged in from the computer (those carry `Files`). `doneShownMs` = 2500, how long a finished upload stays in the list. `ticketRefresh` = 4 minutes, because a ticket lives 5 minutes.

#### `kindOf(file)`
Returns a 4-letter uppercase label for the file icon: the extension of the name, or when there is no dot, the part after the slash in the content type. Example: `level.json` gives "JSON"; a file named `readme` of type `text/plain` gives "PLAI" (cut to 4). Called by the file row and `FileDetail`.

#### `parentOf(path)`
Folder path of the parent: everything before the last `/`, or "" for the root. `a/b/c` gives `a/b`.

#### `cleanFolder(path)`
Splits on `/`, trims each part, drops empty parts, joins again. So `" a // b "` becomes `a/b`. Used by `FileDetail` (move) and `FolderDialog`.

#### `closeOnBackdrop(event)`
For `<dialog>`: the dialog element fills the screen behind its box, so a click on the backdrop has the dialog itself as target. It checks the click is outside the box rectangle and then calls `close()`.

#### `send(url, ticket, file, onProgress)`
Uploads a file with `XMLHttpRequest` (fetch cannot report upload progress). POST, `Content-Type` is the file type or `application/octet-stream`. When a ticket exists it goes in the header `X-Ansekai-Ticket` (kept out of the address on purpose because an upload changes files). `upload.onprogress` calls `onProgress(loaded)`. Returns a promise that always resolves (never rejects) to `{ status, body }`: on load it tries to parse JSON (ignoring parse errors, body stays `{}`); on network error it resolves `{ status: 0, body: { error: "network" } }`. Called by `FileDetail.replace` and `Files.upload`.

#### `Search({ value, onChange })`
A search input with a magnifier icon, placeholder "Filter by name or id". Pure UI. Used by `Files`.

#### `Home` (type) and `HomeContext`
`Home` = `origin` (the home server URL; empty means the main itself), `ticket`, and `link(path, params)` which builds an address for things that cannot send headers (image, audio, video tags, downloads), so the ticket goes in the query string there. `HomeContext` is a React context with a default that has empty origin and ticket.

#### `useHome(gameId)` (hook)
Fetches `{ url, ticket }` with POST `/api/game/ticket` and `{ gameId }`, immediately and then every `ticketRefresh`. Ignores failures (keeps the old ticket) and ignores answers after unmount (`active` flag). Returns `null` until the first answer, otherwise a `Home`. The `link` function adds `ticket` to the query only if the ticket is not empty. Note: a new `Home` object is returned on each render, so the context value changes every render of `FileBrowser` (small cost, not a bug). Called by `FileBrowser`.

#### `FileDetail({ gameId, file, onClose, onChanged, onDeleted })`
The dialog for one file. Opens itself with `showModal()` on mount. Preview: image, audio or video tags when the content type starts with that, using `home.link("/api/storage/file", { id })` plus `&v=<etag>` so a replaced file is not served from cache; otherwise a colored box with `kindOf`. (The code notes that Next's image optimizer is avoided because it has no panel cookie.) Fields: rename (max 255), folder move (max 512), facts (ID click-to-copy, size, type, owner, changed), access radio, replace progress bar, status line, buttons Delete, Replace, Copy link, Download (an anchor with `download`).

Inner functions:
- `post(path, body)`: POST to `/api/game/storage/<path>` with `gameId` and `fileId` merged in. Sets pending. On error it sets `problem` from `problems` or a default and returns null; else returns the parsed answer (`file`, `url`, `error`).
- `copy(text, label)`: writes to the clipboard, sets the note; if clipboard is blocked, note "Copying isn't allowed here."
- `change(changes)`: calls `post("update", ...)` with name, access or folder; on success calls `onChanged(answer.file)` and notes "Saved."
- `link()`: calls `post("url", { expiresIn: 86400 })`; with the returned path it copies `origin + url` (origin is the home, or the page's own origin when empty) and notes "A link for 24 hours is copied."
- `replace(chosen)`: uploads new bytes to `<home>/api/storage/upload?gameId&id=<file id>&name=` (empty name, so the old name stays; the `id` query makes the server replace in place). On status 200 with a file: `onChanged` and note "New bytes, the same id."; otherwise a problem message.
- `remove()`: `post("delete")`, then `onDeleted()` and closes the dialog. The Delete button first sets `asking`, which shows a `ConfirmDialog`, because a deleted id never comes back.

The rename button is disabled when pending, unchanged or empty; Move is disabled when the cleaned folder equals the current one. Called by `Files`, with `key={chosen.id}` so state resets per file.

#### `FolderDialog({ gameId, folder, parent, onClose, onDone })`
Dialog to create a folder (`folder` null) or rename/move/delete an existing one. The final path `target` is `cleanFolder(parent/name)`. Inner functions: `post(path, body)` (POST to `/api/game/storage/<path>`; success calls `onDone()` and closes; an error with a text in `problems` shows it, another 400 the invalid-folder message, anything else a generic one) and `save()` (new: `post("folder", { path: target })`; existing with a different target: `post("folder/move", { from, to })`; same path: just closes). Enter in the input saves. Delete (existing folders only) asks with `ConfirmDialog` and then `post("folder/delete", { path })`; the text warns that all files inside go too. The Make/Save button is disabled when target is empty. Folder files keep their ids when moved.

#### `FileBrowser({ gameId, defaultAccess })` (exported)
The entry. Calls `useHome`; returns null until it is known ("until the server of the game is known an upload could go to the wrong one"). Then wraps `Files` in `HomeContext`. Called by `page.tsx`.

#### `Files({ gameId, defaultAccess })` (private, the main component)
State: `folder` (current path), `page`, `version` (reload counter), `loadingMore`, `failed`, `filter`, `access` (access for new uploads, starts at `defaultAccess`), `uploads`, `dragging`, `target` (folder under a dragged file row), `chosen` (file in the detail dialog), `editing` (a folder, "new", or null), refs `picker` and `nextKey`.

Derived values: `current` is `page` only if `page.folder === folder` (so a slow answer of another folder never shows under the new one). `wanted` is the lowercased trimmed filter. `shownFolders` match by name; `shown` files match by name or by id prefix. `crumbs` is the breadcrumb list.

Effects and functions:
- Load effect: on change of `gameId`, `folder` or `version` it fetches `/api/game/storage?id&folder` with an `AbortController`, sets `page` and clears `failed`; non-OK throws; abort errors are ignored; cleanup aborts.
- `open(path)`: changes folder and clears the filter.
- `loadMore()`: if `current.next` exists, fetches with `after=<cursor>` and appends the new files, skipping ids already known, and keeps the old folders list. Errors set `failed`.
- `changeUpload(key, change)`: patches one upload entry.
- `upload(files)`: remembers the folder at start (`into`), adds entries, then uploads one after another (a developer dropping a folder of assets, the server gets them in a line). URL: `<home>/api/storage/upload?gameId&name&access&folder`. On status 201 with a file it puts the new file at the top of the list if it belongs to the shown folder, raises `count` and `bytes`, marks done and removes the entry after 2.5 s. Otherwise the entry shows the problem and stays until dismissed.
- `moveFile(id, to)`: POST `/api/game/storage/update` with `folder`; success bumps `version` (reload), failure sets `failed`.
- `dropped(event)`: drop of files from the computer starts `upload`.
- `folderDrop(path)`: returns drag handlers for a folder target. Only reacts when the drag carries `fileDrag`; sets `target` for highlight; on drop reads the id and calls `moveFile`, stopping propagation so the outer section does not treat it as an upload.
- `replaced(file)`: after rename, move, access change or replace: patches the list (replace the entry; remove it if its folder changed; fix `bytes` by the size difference), sets `chosen` to the new file, and bumps `version` if the folder changed. This is passed as `onChanged` to `FileDetail`.
- `deleted(file)`: removes it from the list and lowers `count` and `bytes`.

Render: header with counts (`toLocaleString("en-US")`) and total size, a `Select` for access of new files, "New folder" and "Upload" buttons plus a hidden multi file input, the breadcrumb `nav` (every crumb is also a drop target), the upload list with progress bars, the search box, the empty-state button, the "nothing matches" message, the table (an "Up" row when inside a folder and no filter, folder rows with a "..." edit button, file rows that are draggable and open `FileDetail`), a "Show more" button, an error line, a full-section "Drop to upload" overlay, and the two dialogs. File rows show kind icon (color from `toneOf`), name and id, size, access tag, owner ("The game" or `Player` plus first 8 chars of the owner id) and time ago. Helpers imported: `bytes`, `timeAgo`, `toneOf` from `@/lib/format`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `megabyte` | 1,000,000 | MB to bytes in the settings form |
| default max file size | 10 MB | form default when `maxFileSize` is unset |
| default files per player | 100 | form default when `maxFilesPerPlayer` is unset |
| file size input range | 0.001 to 5000 MB | form min/max, server answers 400 outside |
| files per player range | 1 to 10000 | same |
| default access | "private" | when `defaultAccess` is unset |
| default player uploads | true | when `playerUploads` is unset |
| default road | "auto" | when `fileRoad` is unset |
| `linkSeconds` | 86400 | signed link life (24 h) |
| `ticketRefresh` | 240000 ms | ticket refresh (ticket lives 5 min) |
| `doneShownMs` | 2500 ms | finished upload stays visible |
| `fileDrag` | `application/x-ansekai-file` | drag type for moving a file row |
| name max length | 255 | rename input |
| folder max length | 512 | folder inputs (server rule: 16 levels, 1 to 100 chars each) |

## Things that bite

- Uploads go to the home, not the main. If the ticket call fails, `FileBrowser` stays blank forever (nothing is drawn until `useHome` succeeds, and failures are silent).
- Tickets expire after 5 minutes and are renewed every 4. An upload that starts on an expired ticket fails (shown as a problem or `network`).
- Links for images, audio, video and download put the ticket in the address; uploads put it in a header. Do not move an upload ticket into the URL.
- `current` hides a page of another folder; keep that check when you change loading.
- `loadMore` keeps the old `folders` and only appends files; after `upload` locally increases `count`, a later full reload resets everything from the server.
- The `replaced` function compares against `chosen` from the closure when deciding to reload; this works because it runs from the dialog opened for that file.
- Files are in order of a list-then-patch model: uploads put the new file on top locally, which may differ from the server's own order after a reload.
- A deleted file id never comes back, and deleting a folder deletes all files inside; both ask first.
- The numbers in the settings form are only hints; the server (and the plan) decide.
- Messages are English only and hard-coded here.
- Server routes `/api/game/storage/*` and `/api/game/ticket` are not in this folder and there is no `src/app/api` folder in the frontend at all. `next.config.ts` has a rewrite that sends every `/api/:path*` to the backend (`backendUrl`), so these routes live in the backend, not in Next.

## How to change it

1. Add a new file action (for example "duplicate"): add a button in `FileDetail`, write an inner function that calls `post("duplicate", {})`, and on success call `onChanged`/`onDeleted` or reload via `version`. The matching panel route and backend must exist first.
2. Add a new access level: add it to `storageAccess` in `src/lib/modules.ts`, add its CSS class to `accessStyle` in `file-browser.tsx`, and update the `StorageAccess` type in `@/lib/auth`.
3. Add a new error message: add the server code and text to `problems` in `file-browser.tsx`.
4. Add a new file rule to settings: add state in `FileRules`, send it in the body of `save()`, and extend the `Settings` type in `@/lib/auth` and the settings route.
5. Add a new road of bytes: extend `FileRoad` in `@/lib/auth`, `fileRoads` and `roadNames` in `storage-settings.tsx`, and the `chosen` calculation.
