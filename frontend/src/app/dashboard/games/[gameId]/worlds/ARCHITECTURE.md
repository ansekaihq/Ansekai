# ARCHITECTURE: dashboard Worlds pages

Ansekai is a backend for games; the dashboard (panel) is its Next.js web app. A **world** is the still collision of a level (floors, walls, terrain). This module is the panel UI to list, view, edit, version and delete worlds. Details per function: `guide/en/frontend-dashboard-game-worlds/part-1.md`. Index: `guide/en/frontend-dashboard-game-worlds/README.md`.

## Parts and how they talk

| Part | Kind | Role |
|---|---|---|
| `page.tsx` | server component | Checks the game with `getGame`, renders `WorldList` |
| `world-list.tsx` | client | Lists worlds, creates one, exports `World`, `engineLabels`, `bytes` |
| `[worldId]/page.tsx` | server component | Renders `WorldViewer` with `key={worldId}` |
| `[worldId]/world-viewer.tsx` | client | Loads world detail, chooses editor or read-only view, version list, delete |
| `[worldId]/world-editor.tsx` | client | Owns editor state, history, hot keys, save |
| `[worldId]/editor-scene.tsx` | client | three.js drawing, picking, gizmo (no own shape state) |
| `[worldId]/world-scene.tsx` | client | Read-only three.js view of a file |
| `[worldId]/shapes.ts` | pure TS | Shape model, conversion to and from `WorldBody`, presets |

```
page.tsx -> WorldList ----------------------> router.push(worlds/<id>)
[worldId]/page.tsx -> WorldViewer
                        |-- locked  -> WorldScene (read only)
                        '-- editable-> WorldEditor -> EditorScene
                                          |  uses shapes.ts
                                          '-- children: Templates / Versions / Delete cards
```

Outside this module: `@/lib/world-file` (`readWorld`, `writeWorld`), `@/lib/auth` (`getGame`), `../game.module.css`, and the backend routes in `Ansekai/backend/src/worlds/routes.cpp`. `next.config.ts` rewrites `/api/*` to the backend, so this module has no API routes of its own. `rooms/[templateId]/world-settings.tsx` imports `World` from `world-list.tsx`.

## Main data flows

Open and edit:

```
WorldViewer --GET /api/game/world?id&worldId--> detail (world, versions, templates)
   not locked -> WorldEditor
      GET /api/game/world/file?...&version=N -> readWorld -> fromBody -> Shape[]
      user action -> change/commit (history) -> shapes state -> EditorScene effect redraws
      gizmo drag end -> onMoved(id, change) -> change() -> commit
```

Save:

```
Save button / Ctrl+S
  shapes.map(toBody) -> writeWorld -> base64
  POST /api/game/worlds/save {gameId, worldId, file}
     ok -> dirty=false, "Saved as vN" or "Nothing changed" -> onSaved(version) -> viewer refetches
     error -> invalid_world (server message) or saveErrors text
```

Create and delete: `WorldList` POSTs `/api/game/worlds/create` then goes to the new world page; `WorldViewer.remove` POSTs `/api/game/worlds/delete` (`world_in_use` lists the templates) then goes to the list.

## State and where it lives

- Browser memory only. `WorldEditor`: `shapes`, `selected`, `mode`, snaps, `view`, `dirty`, `saving`, history (a ref, max 200 steps). `WorldViewer`: `world`, `shown`, `opened`, `dirty`, `counts`. `EditorScene`: three.js objects in refs (renderer, scene, gizmo, a `Map` of drawn groups).
- Database and files: on the backend (worlds and versions, limits per game). Not touched directly here.
- Shape `id`s exist only in the editor and are dropped on save.
- No browser storage is used (unclear: only the files of this folder were checked).

## Threads and locks

Browser main thread only. No locks. Races are handled by `stopped` flags in effects (late answers are ignored), a `saving` guard in `save()`, and `key={worldId}` / `key={opened.token}` to rebuild state. Listeners made once in `EditorScene` read the newest props through the `handlers` ref.

## How it fails and recovers

- List or detail fetch fails: list shows nothing; the viewer redirects to the list.
- File of a version unreadable: message "The file of this version couldn't be read."
- WebGL off or three.js error: editor shows "The editor couldn't start, WebGL may be off in this browser."; read-only view shows "This world couldn't be drawn."
- Save error: shown in the side panel; edits stay in memory and `dirty` stays true.
- Leaving with unsaved changes: `beforeunload` confirm; switching version is disabled while `dirty`.
- Cleanup on unmount disposes GPU objects and forces context loss.

## Security boundaries

- The page checks game ownership with `getGame` (redirects to `/dashboard` otherwise). Real authorization is on the backend (cookies go with `fetch`; unclear: not verified here).
- The client trusts nothing final: the server validates names, limits (`too_many_worlds`, `worlds_full`), lock state (`world_locked`) and the world content (`invalid_world`). Client checks (`keyPattern`, `maxObjects`, minimums) are for convenience only.
- Files are parsed by `readWorld` in the browser; shapes the editor cannot edit are dropped by `fromBody`.

## Performance limits

At most 256 moving shapes, 200 undo steps, pixel ratio capped at 2, geometries and materials disposed on removal, three.js loaded lazily by `import()`. Moving a shape does not rebuild geometry (the signature check). Heavy meshes and heightfields in the read-only view are drawn as edges only (no explicit size limit in this module).

## How it is tested

No test file exists in this folder. The only frontend tests found are `src/lib/kumi/layout.test.ts` and `src/lib/kumi/import.test.ts`, which are about something else. `shapes.ts` is pure and a good place to start tests (`toBody` / `fromBody` round trip).

## How to add or change

1. New shape kind: `Kind`, `toBody`, `fromBody`, `presets` in `shapes.ts`; `build`, the bounds code and scale baking in `editor-scene.tsx`; a case in `world-scene.tsx`; side card in `world-editor.tsx`; also `@/lib/world-file` and the server.
2. New preset: add to `presets` in `shapes.ts`.
3. Change limits or snaps: `maxObjects` (shapes.ts), snaps in the third effect of `EditorScene`, history depth in `commit`.
4. New hot key: `modes` or the keyboard effect in `WorldEditor`.
5. New error text: `problems` (list), `saveErrors` (editor), `remove` (viewer).
