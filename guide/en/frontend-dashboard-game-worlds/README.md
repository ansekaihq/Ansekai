# frontend-dashboard-game-worlds

## What this module is

Ansekai is a backend for games. A developer manages a game in the **dashboard** (also called the panel), a Next.js web app in `Ansekai/frontend`. A game has **rooms** (live matches), and a room is opened from a **room template**. A **world** is the still collision of a level: floors, walls, terrain, ramps. A room template can open its rooms with a world, and the server checks every move of a synced object (AnsekaiSync, the opt-in sync feature) against that world.

This module is the Worlds area of the dashboard: the pages under `/dashboard/games/[gameId]/worlds`. It lets a developer:

- see all worlds of the game and create a new empty one,
- open a world made in the panel and edit it in 3D (boxes, spheres, capsules, cylinders, ramps), then save it as a new **version**,
- look at a world exported from Unity or Godot in 3D, read only (such a world is "locked"),
- see which room templates use a world, see the version history, and delete the world.

## Where it sits in the system

```
browser
  |  page requests
  v
Next.js frontend (Ansekai/frontend)
  worlds/page.tsx, worlds/[worldId]/page.tsx   <- this module (server pages)
  world-list, world-viewer, world-editor, ...  <- this module (client components)
  |  fetch("/api/game/world...")  (next.config.ts rewrites /api/* to the backend)
  v
backend: Ansekai/backend/src/worlds/routes.cpp   (not part of this module)
```

- Who calls it: Next.js routing (the two `page.tsx` files). Other files import small things from it: `rooms/[templateId]/world-settings.tsx` imports the `World` type from `world-list.tsx`.
- What it calls: `getGame` from `@/lib/auth`, `readWorld` / `writeWorld` from `@/lib/world-file` (the binary world format), shared UI (`ConfirmDialog`, `Arrow`, `timeAgo`), the style file `../game.module.css`, and the HTTP API `/api/game/worlds`, `/api/game/worlds/create`, `/api/game/world`, `/api/game/world/file`, `/api/game/worlds/save`, `/api/game/worlds/delete`. It also loads `three` (the 3D library) lazily.

## Files

| File | What it holds | Where to read |
|---|---|---|
| `worlds/page.tsx` | Server page of the list: title, `getGame` check, `WorldList` | [part-1](part-1.md#worldspagetsx--server-page-of-the-list) |
| `worlds/world-list.tsx` | List cards, "New world" dialog, shared `World`, `engineLabels`, `bytes` | [part-1](part-1.md#worldsworld-listtsx--client-list-of-worlds-and-the-new-world-dialog) |
| `worlds/[worldId]/page.tsx` | Server page of one world, renders `WorldViewer` | [part-1](part-1.md#worldsworldidpagetsx--server-page-of-one-world) |
| `worlds/[worldId]/shapes.ts` | Editor shape model, `toBody` / `fromBody`, `presets`, limits | [part-1](part-1.md#worldsworldidshapests--the-editors-shape-model-and-its-conversion-to-and-from-the-file-body) |
| `worlds/[worldId]/editor-scene.tsx` | three.js scene of the editor: drawing, picking, gizmo | [part-1](part-1.md#worldsworldideditor-scenetsx--the-3d-scene-of-the-editor-threejs) |
| `worlds/[worldId]/world-scene.tsx` | Read-only three.js view of a world file | [part-1](part-1.md#worldsworldidworld-scenetsx--read-only-3d-view-of-a-world-file) |
| `worlds/[worldId]/world-editor.tsx` | Editor screen: toolbar, side panel, history, hot keys, save | [part-1](part-1.md#worldsworldidworld-editortsx--the-editor-screen-toolbar-side-panel-history-save) |
| `worlds/[worldId]/world-viewer.tsx` | Loads one world, picks editor or read-only view, versions, delete | [part-1](part-1.md#worldsworldidworld-viewertsx--loads-one-world-and-chooses-editor-or-read-only-view) |

Limits, "things that bite" and "how to change it" are at the end of the part: [constants](part-1.md#settings-constants-and-limits), [traps](part-1.md#things-that-bite), [recipes](part-1.md#how-to-change-it). The module has no CSS file of its own (it uses `../game.module.css`) and no test file (unclear: tests for this folder were not found; see ARCHITECTURE).

The architecture view is in [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/worlds/ARCHITECTURE.md).

## Key concepts

- **World**: still collision of a level, stored as a binary file per version.
- **Version**: every save (or export) makes a new one: v1, v2, ... The newest is the live one.
- **Locked world**: made by an export from Unity or Godot (`engine` is `unity` or `godot`). Read only in the panel.
- **Panel world**: made here (`engine` is `panel`). Editable.
- **Shape**: one editor object (`Shape`), with `kind` (box, sphere, capsule, cylinder) and `motion` (still, dynamic, kinematic).
- **Key**: a name of a moving shape, found by room code with `world:object("key")`.
- **Gizmo**: the little arrows in the 3D view that move, turn or scale the picked shape.
- **History**: undo/redo list in the editor, 200 steps.

## Reading order for a newcomer

1. [What this part is](part-1.md#what-this-part-is) and [how it works](part-1.md#how-it-works-from-start-to-finish).
2. `world-list.tsx` and the two `page.tsx` files (small).
3. `shapes.ts` (pure logic, easy to follow).
4. `world-viewer.tsx`, then `world-editor.tsx`.
5. `editor-scene.tsx` and `world-scene.tsx` (three.js details).
6. [Things that bite](part-1.md#things-that-bite) and the ARCHITECTURE file.
