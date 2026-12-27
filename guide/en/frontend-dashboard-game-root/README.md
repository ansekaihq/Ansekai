# frontend-dashboard-game-root

## What it is

Ansekai is a game backend. A game developer opens the Ansekai dashboard (a Next.js web app in `Ansekai/frontend`), creates a "game" and switches on features for it. Each feature is a **module** (Player Data, Realtime Database, Storage, Cache, Plugins, Loops, Rooms, Mail...). A **plugin** is a Luau script the server runs when a client calls it. A **loop** is a Luau script the server runs many times a second. A **room** is a short match players join. **Kumi** is the visual scripting tool: you draw nodes and wires and Kumi writes Luau for you. **Main** is the central server; a **node** is a game server in one region.

This module is the **top level of the folder `frontend/src/app/dashboard/games/[gameId]`**. It is not the page of one module. It is what all module pages share:

- the page frame (`layout.tsx`, `game-menu.tsx`), the home page (`page.tsx`) and the "game is locked" handling (`keep-open.tsx`, `delete-game.tsx`);
- the home panels: `usage-panel.tsx` (now, bill, cloud saves) and `activity-panel.tsx` (charts);
- the gear dialog every module has: `module-settings.tsx`, with `exclusive-switch.tsx` and `module-limits.tsx` inside;
- editors used by the data modules: `access-rules.tsx` and `value-editor.tsx`;
- the script editor used by plugins, loops and rooms: `script-area.tsx` (switch), `code-area.tsx` (text), `completions.ts` (suggestions), `kumi-area.tsx` (nodes).

Two CSS files sit in the same folder: `game.module.css` (shell, menu content, cards, dialogs, toggles, rules, meter, charts) and `kumi.module.css` (Kumi canvas, palette, nodes, pins, side panel). They have no part entry; the folder has no test files of its own.

## Where it sits

```
Next.js routing --> layout.tsx / page.tsx (server) --> getGame (@/lib/auth)
sub-folders (data, realtime, plugins, loops, rooms, mail, stats, settings, ...) --> use the shared components here
client components --fetch--> /api/game/* , /api/games/keep  (Next.js rewrites /api/:path* to the backend)
                                   |
                                   v
                            main backend (usage, metrics, games routes)
```

- Callers: Next.js routing for `layout.tsx` and `page.tsx`; the module sub-folders for everything else (for example `data/data-settings.tsx` and `realtime/realtime-settings.tsx` use `AccessRules`; `data/data-browser.tsx` and `realtime/realtime-browser.tsx` use `ValueEditor`; the plugin, loop and room editors use `ScriptArea`; every module settings file uses `ModuleSettings`; `stats/page.tsx` uses `ActivityPanel`; `settings/page.tsx` uses `DeleteGame`).
- It calls: `getGame` (`@/lib/auth`), `getSite` (`@/lib/site`), `dictionaries` (`@/lib/i18n`), `gameModules` and `moduleGroups` (`@/lib/modules`), `@/lib/kumi/*` (graph types, compile, import, layout), `@/components/*`, and the routes `/api/game/module`, `limits`, `usage`, `metrics`, `delete`, `/api/games/keep` and, for Send mail nodes, `mail` and `mail/templates`.
- It never talks to the C++ engine directly.

## Files

| file | what it holds | details |
|---|---|---|
| `access-rules.tsx` | editor of a default access plus rules per name (Player Data keys, Realtime paths) | [part-1.md#access-rulestsx--editor-for-default-access-plus-rules-per-name](part-1.md#access-rulestsx--editor-for-default-access-plus-rules-per-name) |
| `activity-panel.tsx` | five number tiles and seven charts of player activity, polled every 60 s | [part-1.md#activity-paneltsx--graphs-of-what-players-did](part-1.md#activity-paneltsx--graphs-of-what-players-did) |
| `code-area.tsx` | CodeMirror 6 text editor for Luau, Ctrl/Cmd+S saves | [part-1.md#code-areatsx--the-codemirror-text-editor-for-luau](part-1.md#code-areatsx--the-codemirror-text-editor-for-luau) |
| `completions.ts` | hand-written autocomplete lists of the Luau sandbox (no React) | [part-1.md#completionsts--what-the-editor-suggests-while-you-type](part-1.md#completionsts--what-the-editor-suggests-while-you-type) |
| `delete-game.tsx` | danger box and confirm dialog to delete the game by typing its name | [part-1.md#delete-gametsx--the-delete-this-game-box](part-1.md#delete-gametsx--the-delete-this-game-box) |
| `exclusive-switch.tsx` | "Only this connection" lock, now or after 1 to 30 days | [part-1.md#exclusive-switchtsx--only-this-connection-lock-for-a-module](part-1.md#exclusive-switchtsx--only-this-connection-lock-for-a-module) |
| `game-menu.tsx` | side menu built from `lib/modules` | [part-1.md#game-menutsx--the-side-menu-of-a-game](part-1.md#game-menutsx--the-side-menu-of-a-game) |
| `keep-open.tsx` | button that picks which locked game stays open | [part-1.md#keep-opentsx--pick-the-game-that-stays-open](part-1.md#keep-opentsx--pick-the-game-that-stays-open) |
| `kumi-area.tsx` | Kumi node editor on React Flow: palette, canvas, variables, problems, Luau preview, the templates and addresses of Send mail | [part-1.md#kumi-areatsx--the-kumi-visual-node-editor](part-1.md#kumi-areatsx--the-kumi-visual-node-editor) |
| `layout.tsx` | server frame: menu plus content, locked-game notice and disabled fieldset | [part-1.md#layouttsx--frame-of-every-page-under-a-game](part-1.md#layouttsx--frame-of-every-page-under-a-game) |
| `module-limits.tsx` | rate-limit rules and IP allow/block lists | [part-1.md#module-limitstsx--rate-limit-and-ip-access-lists](part-1.md#module-limitstsx--rate-limit-and-ip-access-lists) |
| `module-settings.tsx` | gear button and settings dialog every module uses | [part-1.md#module-settingstsx--the-gear-button-and-settings-dialog-of-a-module](part-1.md#module-settingstsx--the-gear-button-and-settings-dialog-of-a-module) |
| `page.tsx` | home page of a game (name, region, usage panel) | [part-1.md#pagetsx--the-home-page-of-a-game](part-1.md#pagetsx--the-home-page-of-a-game) |
| `script-area.tsx` | Code / Kumi switch around a script | [part-1.md#script-areatsx--the-code--kumi-switch-around-a-script](part-1.md#script-areatsx--the-code--kumi-switch-around-a-script) |
| `usage-panel.tsx` | live CPU/memory/tick rate, bill estimate, cloud saves meter, polled every 2 s | [part-1.md#usage-paneltsx--the-home-of-a-game-now-bill-cloud-saves](part-1.md#usage-paneltsx--the-home-of-a-game-now-bill-cloud-saves) |
| `value-editor.tsx` | modal to create, edit or delete one JSON value with a version check | [part-1.md#value-editortsx--modal-to-create-edit-or-delete-one-json-value](part-1.md#value-editortsx--modal-to-create-edit-or-delete-one-json-value) |

CSS: `game.module.css` and `kumi.module.css` as described above.

Architecture: [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/ARCHITECTURE.md). Turkish: [README.md](../../tr/frontend-dashboard-game-root/README.md).

## Key concepts

- Server component vs client component: `"use client"` files run in the browser; `layout.tsx` and `page.tsx` run on the server and pass plain props.
- Locked game: a game over the plan's game limit opens, but `layout.tsx` wraps the page in `<fieldset disabled>`; only keeping it open or deleting it works.
- Optimistic save with a chain: `ModuleSettings` shows the change at once, sends saves one after another, rolls back on failure and refreshes the page only when the dialog closes.
- Initial-props-only state: several editors copy their props once; to edit something else, remount with a `key`.
- Version check: `ValueEditor` writes with the version it read; version 0 means "only create".
- Hand-written copy: `completions.ts` mirrors the Luau sandbox by hand.
- Polling: usage every 2 s, activity every 60 s.

## Reading order

1. This README, then [how it works](part-1.md#how-it-works-from-start-to-finish) in part-1.
2. `layout.tsx`, `page.tsx`, `game-menu.tsx`, `keep-open.tsx`, `delete-game.tsx`.
3. `usage-panel.tsx` and `activity-panel.tsx`.
4. `module-settings.tsx`, then `exclusive-switch.tsx`, `module-limits.tsx`.
5. `access-rules.tsx`, `value-editor.tsx`.
6. `script-area.tsx`, `code-area.tsx`, `completions.ts`, then `kumi-area.tsx`.
7. ARCHITECTURE.md for flows, failures and "how to change" recipes.
