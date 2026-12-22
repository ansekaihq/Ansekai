# frontend-dashboard-game-content: module index

## What this module is

Ansekai is a game backend. Its web panel (the "dashboard") is a Next.js app in `Ansekai/frontend`. This module is one page of that panel: the **Content** page of a game, at `/dashboard/games/<gameId>/content`.

On this page a game owner edits **texts** (one string per key per language, for example `menu.play`) and **config** (remote settings with a type, for example `shop.gem_price` = 100). Edits go to a **draft**. Only **Publish** makes a numbered **version** that players get at their next start. You can also make an old version live again (rollback) or delete a version that is not live.

The module has no logic of its own for storage or validation. It is a thin screen over the backend routes `/api/game/content/...`.

## Where it sits

```
browser --> Next.js page.tsx (server)  --> getGame() from @/lib/auth
              |
              +--> ContentEditor (client, content-editor.tsx)
                      |  fetch GET/POST /api/game/content/...
                      v
              next.config.ts rewrite /api/:path* --> backend (C++, Ansekai/backend/src/content/routes.cpp)
```

- Who calls it: Next.js routing, when a person opens the Content tab of a game. The game menu (`../game-menu.tsx`) links to it.
- What it calls: `getGame` (server side), `ModuleSettings` from `../module-settings`, the shared UI `ConfirmDialog` and `Select`, `timeAgo` from `@/lib/format`, and the backend routes `GET /api/game/content`, `POST /api/game/content/save|publish|rollback|versions/delete`.
- Backend side is described in `Ansekai/backend/src/content/ARCHITECTURE.md`.

Words: **main** = the central Ansekai server, which serves the panel and the API. **draft** = the editable copy on the server. **live** = the version players receive.

## Files

| File | What it holds | Part and anchor |
|---|---|---|
| `page.tsx` | Server page: `metadata`, `Content`, `ContentPage` | [part-1](part-1.md#files) |
| `content-editor.tsx` | The whole client editor: types, patterns, CSV helpers, `TextCell`, `ConfigRow`, `ContentEditor` | [part-1](part-1.md#files) |
| `content.module.css` | CSS module `own`: styles for the add-key and add-language forms, language bar, table, config rows, versions list, empty states, toolbar and filters | [part-1](part-1.md#what-this-part-is) (only its use is noted) |
| `ARCHITECTURE.md` | Architecture of the module | [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/[gameId]/content/ARCHITECTURE.md) |

Useful anchors inside part 1: [Settings, constants and limits](part-1.md#settings-constants-and-limits), [Things that bite](part-1.md#things-that-bite), [How to change it](part-1.md#how-to-change-it).

## Key concepts

- **Draft and publish**: every edit is saved to the draft at once; players see nothing until Publish.
- **Version and live**: a publish creates version N. One version is live. Rollback makes an old one live; the draft is kept.
- **The server answer is the whole draft**: after each POST the editor replaces its `draft` state with the answer. All numbers on the screen are computed from it on each render.
- **Fallback language**: the default language. A player gets its own language, then the language it is a dialect of, then the default.
- **Empty text means delete**: saving an empty cell sends `null` for that language.
- **CSV import never deletes**: empty cells are skipped; rows go in groups of 1000.
- **Validation here is only for comfort**: `languagePattern` and `keyPattern` help the user, the backend is the real check.

## Reading order for a newcomer

1. This README, then the "What this part is" and flow diagram in [part-1](part-1.md).
2. `page.tsx` (43 lines, easy).
3. The small helpers in `content-editor.tsx`: `readValue`, `shownValue`, `parseCsv`, `csvCell`.
4. `TextCell` and `ConfigRow`, then `ContentEditor` (`send` first).
5. [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/[gameId]/content/ARCHITECTURE.md) for flows, failure and the recipes.
