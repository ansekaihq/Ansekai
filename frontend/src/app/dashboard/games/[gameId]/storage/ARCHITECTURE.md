# Architecture: panel Storage tab

The Storage tab of a game in the Ansekai panel (Next.js + React). Ansekai = the game backend; Kura = the object store that holds the bytes; home = the node server that runs the game; main = the central server. Details per symbol: `guide/en/frontend-dashboard-game-storage/part-1.md`.

## Parts and how they talk

```
 Next router
    |
 page.tsx  (server component)  --getGame--> backend
    |-- StorageSettings (client) --> ModuleSettings (shared) + extra tab FileRules
    |-- FileBrowser (client)
          |-- useHome  --> HomeContext {origin, ticket, link()}
          '-- Files  --> FileDetail (dialog), FolderDialog (dialog), ConfirmDialog
```

- `page.tsx`: loads the game, redirects to `/dashboard` when missing, passes `game.id`, `modules.storage` and `defaultAccess`.
- `storage-settings.tsx`: the "Files" rules form, posts settings.
- `file-browser.tsx`: everything else (types, helpers, `send`, `useHome`, dialogs, `Files`).

## Main data flows

Open the tab:
```
browser -> page.tsx -> getGame -> render
FileBrowser -> POST /api/game/ticket {gameId} -> {url, ticket}   (repeat every 4 min)
Files       -> GET  /api/game/storage?id&folder[&after] -> Page
```

Upload (bytes skip main):
```
Files.upload -> send() XHR POST <home>/api/storage/upload?gameId&name&access&folder
                header X-Ansekai-Ticket -> 201 {file} -> patch list, count, bytes
```

Other actions (rename, move, access, link, delete, folders):
```
FileDetail/FolderDialog/Files -> POST /api/game/storage/{update|url|delete|folder|folder/move|folder/delete}
   -> backend (rewrite from /api/*) -> answer -> patch locally or bump `version` to refetch
```

Preview/download: `home.link(path, params)` puts the ticket in the query because img/audio/video/anchor cannot send headers; `&v=<etag>` busts caches after a replace.

## State and where it lives

- Memory (React state only): `folder`, `page`, `version`, `filter`, `access`, `uploads`, `chosen`, `editing`, `dragging`, `target`, ticket in `useHome`. Nothing is stored in localStorage or files by this module.
- Database/files: all on the backend and home; this module has none. Settings (`playerUploads`, `defaultAccess`, `maxFileSize`, `maxFilesPerPlayer`, `fileRoad`) come in through `game.modules.storage`.

## Threads and locks

Browser, single JS thread; no locks. Concurrency rules: uploads run one after another; list loads use `AbortController`; `current` ignores a page whose `folder` is not the current one; `useHome` ignores answers after unmount.

## Failure and recovery

- Ticket call fails: old ticket kept; if none was ever obtained, `FileBrowser` draws nothing (silent).
- Expired ticket: upload fails (`problem` or `network`); the next refresh fixes it.
- List load fails: `failed` set; abort errors ignored.
- Upload error: entry stays with a message from `problems` until dismissed; `send` never rejects.
- Settings save: 400 -> "invalid", other/network -> "failed".
- A full reload (`version`) resets local patches to the server's truth.

## Security boundaries

- Trusts: the backend for authorization (a stranger gets 404 per `backend/tests/e2e/storage.py`); the browser only hides things.
- Checks: only HTML limits (`min`/`max`, max length); real checks (size 0.001 to 5000 MB, 1 to 10000 files, folder rules) are server-side. The plan can cap values further.
- Ticket: sent in a header for uploads (never in the URL for changes); in the URL only for read-only links.
- Signed links last 24 hours (`linkSeconds`).

## Performance limits

Pages are cursor-based (`after`, `next`); "Show more" appends. Search filters only loaded rows. Uploads are sequential. `Home` object is rebuilt each render (small cost). Ticket refresh every 240000 ms.

## Tests

No frontend test files for this folder (unclear: no panel UI test found). Backend routes are covered by `backend/tests/e2e/storage.py` (settings, list, rename, url, delete, folders, ownership) and touched by `backend/tests/e2e/native.py` and `network.py`.

## How to add / change

1. New file action: button in `FileDetail`, `post("name", {})`, then `onChanged`/`onDeleted` or `version`; backend route first.
2. New access level: `storageAccess` in `src/lib/modules.ts`, `accessStyle`, `StorageAccess` in `@/lib/auth`.
3. New error text: add to `problems`.
4. New file rule: state in `FileRules`, body of `save()`, `Settings` type, settings route.
5. New road: `FileRoad` in `@/lib/auth`, `fileRoads`, `roadNames`, `chosen`.
6. Keep: ticket in header for uploads; the `current` check; `key={chosen.id}` on `FileDetail`.
