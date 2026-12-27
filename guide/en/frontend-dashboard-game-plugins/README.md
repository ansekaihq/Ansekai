# frontend-dashboard-game-plugins

## What this module is

Ansekai is a game backend. A game developer owns a "game" in the Ansekai dashboard (the website panel, written with Next.js and React). A **plugin** is a piece of Luau code (Luau is a small, safe scripting language) that runs on the Ansekai server, not on the player's device. Players cannot change it.

This module is the **front end of plugins**: the two dashboard screens under `/dashboard/games/<gameId>/plugins`.

- The **list screen** shows every plugin of the game as a card, four numbers (live plugins, runs, errors, average run time), a log console and a "New plugin" dialog.
- The **editor screen** (`.../plugins/<pluginId>`) has a code editor (or the Kumi visual graph editor; Kumi = Ansekai's visual scripting that compiles to Luau), a "Try it" test box, a list of what the plugin offers, its own connection settings, a version history, and turn off / delete buttons.

The code lives in [`frontend/src/app/dashboard/games/[gameId]/plugins`](../../../frontend/src/app/dashboard/games/%5BgameId%5D/plugins/). There are 6 source files and no CSS files of its own.

## Where it sits

```
browser (game developer)
   |  opens /dashboard/games/G/plugins[/P]
   v
this module (Next.js pages + React client components)
   |  fetch /api/game/...        (next.config.ts rewrite forwards /api/* to the backend)
   v
backend (C++ server; backend/src/plugins/routes.cpp mentions these routes)
```

- **Who calls it:** Next.js, by URL. Nothing else in the frontend imports these files (checked with grep).
- **What it calls:** `getGame` from `@/lib/auth` (server side), `ModuleSettings` and `ScriptArea` (sibling folders), helpers `pluginStarter`, `readGraph`, `toneOf`, and HTTP routes. It never touches a database or a file.

## Files

| File | What it holds | Where to read |
| --- | --- | --- |
| `plugins/page.tsx` | Server page of the list: loads the game, redirects if missing, draws title, settings gear and list | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidpluginspagetsx--server-page-of-the-list) |
| `plugins/plugin-settings.tsx` | Tiny client wrapper around `ModuleSettings` for the whole Plugins module | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidpluginsplugin-settingstsx--thin-client-wrapper-around-the-module-settings) |
| `plugins/plugin-list.tsx` | Cards, stats, logs, polling every 10 s, "New plugin" dialog (`PluginList`, `stateOf`, `kinds`, `refreshMs`) | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidpluginsplugin-listtsx--the-list-stats-logs-and-new-plugin-dialog) |
| `plugins/[pluginId]/page.tsx` | Server page of the editor; `key={pluginId}` resets state | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidpluginspluginidpagetsx--server-page-of-the-editor) |
| `plugins/[pluginId]/plugin-editor.tsx` | Whole editor: save, publish, rollback, toggle, delete, test (`PluginEditor`, `every`, `nameOfError`, `outcomes`) | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidpluginspluginidplugin-editortsx--the-whole-editor-screen) |
| `plugins/[pluginId]/own-settings.tsx` | Switch and settings of a plugin's own connection settings (`OwnSettings`) | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidpluginspluginidown-settingstsx--own-settings-card) |

Other sections of the part: [how it works](part-1.md#how-it-works-from-start-to-finish), [constants and limits](part-1.md#settings-constants-and-limits), [things that bite](part-1.md#things-that-bite), [how to change it](part-1.md#how-to-change-it). Architecture: [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/plugins/ARCHITECTURE.md).

## Key concepts

- **Draft / live / off:** the editor text is a draft. "Publish" makes a numbered version that clients run. `liveVersion === null` = "Draft"; published and disabled = "Off"; published and enabled = "Live vN".
- **Handler kinds:** `rpc` (shown "call", a function the game calls by name), `hook` (shown "event", runs when something happens: `player.registered`, `player.signed_in` or `player.verified`), `job` (shown "timer", runs every N seconds).
- **Own settings:** a plugin follows the Plugins module settings unless you turn on its own copy (module name `plugin:<pluginId>`).
- **Test run:** "Try it" sends the editor text to the server; the server runs it and the UI says nothing is saved. A mail the code sends in a test run doesn't go out either.
- **Polling:** the list reloads every 10 seconds.

## Reading order for a newcomer

1. [part-1: What this part is](part-1.md#what-this-part-is) and [how it works](part-1.md#how-it-works-from-start-to-finish).
2. `page.tsx` and `plugin-settings.tsx` (short).
3. `plugin-list.tsx`.
4. `[pluginId]/page.tsx`, then `plugin-editor.tsx`, then `own-settings.tsx`.
5. [Things that bite](part-1.md#things-that-bite), then [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/plugins/ARCHITECTURE.md).
