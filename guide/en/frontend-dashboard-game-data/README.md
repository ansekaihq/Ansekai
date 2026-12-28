# frontend-dashboard-game-data: the Player Data page

## What it is

Ansekai is a game backend. A game owner manages a game in a web panel (the "dashboard", written in Next.js and React). A game has switchable features called modules (auth, data, realtime, plugins, storage, cache, content). This module is the page of the `data` module: **Player Data**, at `/dashboard/games/<gameId>/data`.

Player Data keeps small JSON values per player under text names called keys (for example key `gold`, value `250`). The page lets the owner:

- see the game's players (searchable, 25 per page) and pick one;
- see that player's keys, filter them, open one to edit or delete it, or add a new key;
- open the module settings, which has an extra "Keys" tab that sets who may read or write each key (`private`, `public`, `server`).

It is only three small files. The heavy parts (the edit dialog `ValueEditor`, the rules editor `AccessRules`, the settings drawer `ModuleSettings`) live one folder up and are shared with other pages.

## Where it sits

```
Next.js router --> page.tsx (server) --> getGame()  (@/lib/auth)
                      |-- DataSettings (client) --> ModuleSettings, AccessRules (../)
                      '-- DataBrowser  (client) --> ValueEditor (../)
                                  |
                                  v   fetch from the browser
                   backend (C++): /api/game/players, /api/game/data(/set|/delete|/rules)
```

- Called by: Next.js only (it serves `page.tsx`); `page.tsx` calls the two client components.
- Calls: `getGame` on the server; the backend HTTP routes from the browser; sibling components `ValueEditor`, `AccessRules`, `ModuleSettings`; `Arrow` and `Empty` from `@/components/ui`; helpers from `@/lib/format` and `@/lib/modules`.

## Files

| File | What it holds | Where in the detail |
|---|---|---|
| `page.tsx` | Server route: loads the game, redirects if missing, draws title, settings and browser | [part-1](part-1.md#export-const-metadata), [Data](part-1.md#async-function-data-params--private), [DataPage](part-1.md#export-default-function-datapage-params-) |
| `data-browser.tsx` | Player list, key table, search debounce, fetching, editor wiring | [Player](part-1.md#type-player), [Page](part-1.md#type-page), [Entry](part-1.md#export-type-entry), [searchDelayMs](part-1.md#const-searchdelayms--250), [accessStyle](part-1.md#const-accessstyle), [Search](part-1.md#function-search-label-value-onchange-), [DataBrowser](part-1.md#export-function-databrowser-gameid-) |
| `data-settings.tsx` | Settings button with the extra "Keys" tab | [props](part-1.md#type-datasettingsprops), [DataSettings](part-1.md#export-function-datasettings-gameid-config-websdk-) |
| `ARCHITECTURE.md` | How the parts talk, flows, failures, recipes | [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/data/ARCHITECTURE.md) |

There are no CSS files and no test files in this folder. Styles come from `../game.module.css`.

## Key concepts

- **Module**: one feature switch of a game. This page is for `data`.
- **Key / entry**: a name and a JSON value saved for one player. An entry also has `version` (to detect stale writes), `updatedAt` and `access`.
- **Access**: `private` (only the player reads and writes), `public` (everyone reads, only the owner player writes), `server` (the player only reads; for gold, ranks, anything cheatable). These rules apply to game clients only. The panel and server code (plugins) reach everything.
- **Server component / client component**: `page.tsx` runs on the server; the other two files run in the browser (`"use client"`).
- **Debounce**: wait for a pause in typing (250 ms) before searching.
- **AbortController**: cancels an old request so a slow old answer cannot overwrite a newer one.
- **version counter**: a number in `DataBrowser`; bumping it re-fetches the keys after an edit.

## Reading order for a newcomer

1. This README.
2. [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/data/ARCHITECTURE.md) for the big picture.
3. `page.tsx` (small), then `data-settings.tsx` (small).
4. `data-browser.tsx`, reading [part-1](part-1.md) alongside it.
5. Then the siblings it uses: `../value-editor`, `../access-rules`, `../module-settings`.
