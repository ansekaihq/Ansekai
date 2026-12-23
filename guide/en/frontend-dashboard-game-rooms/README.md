# frontend-dashboard-game-rooms: module index

## What it is

Ansekai is a game backend platform. A game owner manages a game in a web dashboard (a Next.js app in `Ansekai/frontend`). This module is the **Rooms** section of that dashboard, at `/dashboard/games/[gameId]/rooms`.

A **room** is a running match, lobby or world that players join. A **template** is the recipe for rooms: Luau code, tick rate, player limit, lifetime, connection settings and an optional **world** (a physics scene from Unity or Godot). A **node** is a server machine that runs rooms. A **region** is a place where nodes live.

The module is front end only. It shows rooms, edits templates, and shows cheat reports. It holds no game logic.

## Where it sits

- Who calls it: the browser, after Next.js routes `/dashboard/games/[gameId]/rooms` and `.../rooms/[templateId]` to the two `page.tsx` files.
- What it calls: the `/api/game/rooms...` and `/api/game/room-template` routes. `next.config.ts` rewrites `/api/:path*` to the C++ backend (rooms routes are in `Ansekai/backend/src/rooms/routes.cpp`). It also calls `/api/game/worlds`, and uses `getGame` from `@/lib/auth`, `@/lib/modules`, `@/lib/starter-code`, and the shared `ScriptArea`, `ConfirmDialog`, `Select`.
- Tests: none found for this module (unclear: tested elsewhere, for example by end-to-end tests).

## Files

| File | What it holds | Where |
|---|---|---|
| `rooms/page.tsx` | server page: checks the game, renders `RoomList` | [part-1](part-1.md#roomspagetsx--server-page-for-the-room-list) |
| `rooms/room-state.tsx` | types `RoomConnection`, `RoomTemplate`, `RoomRecord`, `RoomPlan`; helpers `duration`, `timeLeft`, `nodeName`, `closeReason` | [part-1](part-1.md#roomsroom-statetsx--shared-types-and-small-formatting-helpers) |
| `rooms/room-list.tsx` | list page body: polls every 2 s, create template, open and close rooms, logs | [part-1](part-1.md#roomsroom-listtsx--the-rooms-page-body-client) |
| `rooms/cheat-list.tsx` | anti-cheat suspects from cheat reports | [part-1](part-1.md#roomscheat-listtsx--anti-cheat-suspects-client) |
| `rooms/[templateId]/page.tsx` | server page for the editor | [part-1](part-1.md#roomstemplateidpagetsx--server-page-for-the-editor) |
| `rooms/[templateId]/template-editor.tsx` | code editor plus side cards: save, publish, roll back, delete | [part-1](part-1.md#roomstemplateidtemplate-editortsx--the-ide-like-template-screen-client) |
| `rooms/[templateId]/connection-settings.tsx` | connection mode, delivery, encryption dialog | [part-1](part-1.md#roomstemplateidconnection-settingstsx--connection-dialog) |
| `rooms/[templateId]/world-settings.tsx` | world choice, kick suspicion, interest radius | [part-1](part-1.md#roomstemplateidworld-settingstsx--world-kick-and-interest-settings) |
| `rooms/[templateId]/synced-objects.tsx` | the shape and the speed of each synced prefab | [part-1](part-1.md#roomstemplateidsynced-objectstsx--what-the-server-checks-each-synced-prefab-with-client) |

The whole detail lives in [part-1.md](part-1.md). Design view: [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/rooms/ARCHITECTURE.md).

## Key concepts

- **Draft versus publish.** Save stores a draft. Publish makes a numbered version live. New rooms use it; open rooms keep their old code. `liveVersion === null` means never published.
- **Polling.** The list refreshes every 2 seconds (`refreshMs`). Cheat reports load once.
- **Instant versus saved-with-code settings.** Connection and World cards save at once, Synced objects has a button of its own. Room and Matching cards save with Save draft or Publish.
- **Error codes.** The backend answers with codes. Each page maps them to text in a `problems` table.
- **Plan limits.** `RoomPlan` caps tick rate and open rooms.

## Reading order for a newcomer

1. This README.
2. `room-state.tsx` (types, small helpers).
3. `rooms/page.tsx`, then `room-list.tsx`.
4. `cheat-list.tsx`.
5. `[templateId]/page.tsx`, then `template-editor.tsx`.
6. `connection-settings.tsx`, `world-settings.tsx` and `synced-objects.tsx`.
7. The "Things that bite" section of [part-1.md](part-1.md#things-that-bite).
