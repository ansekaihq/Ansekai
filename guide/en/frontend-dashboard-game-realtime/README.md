# frontend-dashboard-game-realtime: module index

## What this module is
Ansekai is a backend for games. The panel is its Next.js web dashboard, where a game owner manages one game. This module is one page of that panel: `/dashboard/games/[gameId]/realtime`. It is the page for the **Realtime Database**. That database is a tree of values that all players of a game share. When one value changes, every client listening to it hears it at once.

On this page the owner can open folders, read values, edit them, add new ones, delete them, and set access rules for paths. It has only three small files. There is no game logic in them.

## Where it sits
```
owner's browser
   |  opens /dashboard/games/<id>/realtime
   v
page.tsx (server) --getGame--> @/lib/auth
   |-- RealtimeSettings (client) --> ModuleSettings, AccessRules  (../module-settings, ../access-rules)
   |                                   POST /api/game/realtime/rules
   '-- RealtimeBrowser (client) --> ValueEditor, ConfirmDialog
                                       GET  /api/game/realtime
                                       POST /api/game/realtime/set | delete | delete-tree
                                              |
                                              v
                              C++ backend: backend/src/realtime/routes.cpp
```
- Who calls it: Next.js routing, when the owner opens the page. Nothing else imports these files.
- What it calls: `getGame` (server side), shared components in `../` (`ModuleSettings`, `AccessRules`, `value-editor`), `ConfirmDialog`, and the `/api/game/realtime...` routes. Those routes are not in the frontend. They are registered by the C++ backend in `Ansekai/backend/src/realtime/routes.cpp`.

## Files
| file | what it holds | where to read |
|---|---|---|
| `page.tsx` | Server page: loads the game, redirects if missing, draws title, settings button and browser | [part-1.md](part-1.md#ansekaifrontendsrcappdashboardgamesgameidrealtimepagetsx--server-page-that-loads-the-game-and-shows-the-browser) |
| `realtime-settings.tsx` | Settings button with the extra "Paths" access-rules tab | [part-1.md](part-1.md#ansekaifrontendsrcappdashboardgamesgameidrealtimerealtime-settingstsx--settings-button-with-the-extra-paths-tab) |
| `realtime-browser.tsx` | The tree view: load levels, poll, expand, go to path, inline edit, delete | [part-1.md](part-1.md#ansekaifrontendsrcappdashboardgamesgameidrealtimerealtime-browsertsx--the-tree-view-of-all-values) |

Also in part-1.md: [how it works](part-1.md#how-it-works-from-start-to-finish), [constants and limits](part-1.md#settings-constants-and-limits), [things that bite](part-1.md#things-that-bite), [how to change it](part-1.md#how-to-change-it).

Architecture (flows, state, failures, tests, recipes): [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/[gameId]/realtime/ARCHITECTURE.md).

## Key concepts
- **path**: slash-separated name, like `config/version`.
- **node**: a value stored at a path, with a `version` (to detect two people editing at once) and an `access` level.
- **folder**: a path that has values under it. Level `""` is the root.
- **level**: the list of direct children of one folder. Only opened levels are loaded.
- **access levels**: `public`, `players`, `shared`, `server`. A rule covers everything under its path and the closest rule wins. The panel can always write.
- **polling**: the tree reloads every 10 seconds. The panel does not subscribe live.
- **version conflict**: a save with an old `version` is refused. The user presses Esc and tries again.

## Reading order for a newcomer
1. "What this part is" and "How it works" in [part-1.md](part-1.md).
2. `page.tsx` (short).
3. `realtime-settings.tsx` (short).
4. `realtime-browser.tsx`: types and constants first, then `refresh`, `toggle`, `saveInline`, `remove`, `renderLevel`.
5. "Things that bite" and then [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/[gameId]/realtime/ARCHITECTURE.md).
