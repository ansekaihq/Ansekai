# frontend-dashboard-game-storage (module index)

## What it is

Ansekai is a game backend. Its panel (the web dashboard, Next.js + React) lets a game developer manage one game. This module is the **Storage tab** of a game, at `/dashboard/games/[gameId]/storage`. Storage is the file module: every file a game keeps gets an id that lives for the life of the file. Kura is the object store that really holds the bytes. This module is only the screen in front of it: a small file manager (folders, upload, rename, move, replace, delete, links) and a settings drawer with file rules.

Folder: `Ansekai/frontend/src/app/dashboard/games/[gameId]/storage/` (three files, no CSS of its own; styles come from `../game.module.css`).

## Where it sits

- Called by: the Next.js router (route `/dashboard/games/[gameId]/storage`).
- It calls: `getGame` from `@/lib/auth`, the shared `ModuleSettings` drawer (`../module-settings`), UI helpers (`ConfirmDialog`, `Select`, `bytes`, `timeAgo`, `toneOf`, `storageAccess`).
- Network: the panel's own `/api/game/storage/*` and `/api/game/ticket` routes (forwarded to the backend by a rewrite in `next.config.ts`), and the game's home (the node server that runs the game) for upload bytes, using a short-lived ticket.
- Terms: main = the central server; node/home = the server that runs a game; ticket = a 5 minute token that lets the browser talk to the home directly.

## File -> what it holds -> part

| File | What it holds | Where |
|---|---|---|
| `page.tsx` | server page: loads the game, title, settings button, browser; `metadata`, `Storage`, `StoragePage` | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidstoragepagetsx--server-page-of-the-tab) |
| `storage-settings.tsx` | settings drawer with the "Files" tab: `FileRules`, `StorageSettings`, `megabyte`, `roadNames`, `fileRoads` | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidstoragestorage-settingstsx--settings-drawer-with-the-files-tab) |
| `file-browser.tsx` | file manager: types, helpers (`kindOf`, `parentOf`, `cleanFolder`, `closeOnBackdrop`, `send`), `useHome`, `FileDetail`, `FolderDialog`, `FileBrowser`, `Files` | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidstoragefile-browsertsx--the-file-manager) |

Limits and defaults are in [part-1, Settings, constants and limits](part-1.md#settings-constants-and-limits). Pitfalls are in [part-1, Things that bite](part-1.md#things-that-bite). Recipes are in [part-1, How to change it](part-1.md#how-to-change-it). The design is in [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/[gameId]/storage/ARCHITECTURE.md).

## Key concepts

- File id: stays the same for the life of a file; replacing bytes keeps it.
- Home and ticket: bytes go browser to home directly, with header `X-Ansekai-Ticket`; the ticket renews every 4 minutes.
- Access: `private`, `players` or `public`.
- Road: how the SDK moves bytes (auto, http, websocket, webtransport); set in the "Files" tab.
- Local patching vs reload: upload, delete and replace patch the list; move and folder changes bump `version` to refetch.

## Reading order for a newcomer

1. part-1 "What this part is" and "How it works from start to finish".
2. `page.tsx` (short).
3. `storage-settings.tsx`.
4. `file-browser.tsx`: types and helpers, then `useHome`, then `Files`, then the dialogs.
5. "Things that bite", then ARCHITECTURE.md.
