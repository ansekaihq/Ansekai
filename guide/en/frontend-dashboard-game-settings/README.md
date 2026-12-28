# frontend-dashboard-game-settings (module index)

## What this module is

Ansekai is a game backend. A developer makes a "game" in a web panel (the dashboard), and Ansekai runs servers, saves, rooms and scripts for it. This module is the **Settings page of one game**, at `/dashboard/games/<gameId>/settings`. It is a Next.js (React) page with four tabs: General, Room regions, Mail and Deploy keys. The tab stands in the address, like `?tab=mail`. The folder has six files: the page, three cards and two style files. There is no test file.

It lets the developer:
- see the game's name, home region and creation date;
- set a spend limit (only when billing is on);
- connect the **mail addresses** the game writes to its players from, and test them;
- pick the **regions** where the game's **rooms** may open (a room is one live match players join; a region is a group of servers in one place);
- make, restrict and delete **deploy keys** (secret strings that tools like the Ansekai CLI use to push plugins, room templates and loops of this one game);
- delete the game.

## Where it sits

- Called by: Next.js routing, when the user opens the Settings of a game (the game menu links to it). The Mail page links to the Mail tab.
- It calls: `getGame` and `getBilling` from `@/lib/auth` on the server; `SpendLimit` and `DeleteGame` components (outside this module); and from the browser, `/api/...` URLs, which `next.config.ts` forwards to the Ansekai main server. The route code lives in the backend (`backend/src/rooms/routes.cpp`, `backend/src/billing/billing.cpp`, `backend/src/auth/deploy_keys.cpp`, `backend/src/game_mail/routes.cpp`).
- Shared helpers: `timePing` and `speedOf` from `@/lib/ping`, `timeAgo` from `@/lib/format`, the words for mails from `../mail/words`; the shared UI `Segmented` and `ConfirmDialog`; styles from `../game.module.css` and `../../../dashboard.module.css`.

## Files

| File | What it holds | Part and anchor |
|---|---|---|
| `page.tsx` | server page: `metadata`, `tabs`, `createdOn`, `Settings`, `SettingsPage` | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidsettingspagetsx--the-server-page-with-the-tabs) |
| `game-jam.tsx` | `GameJam`: which game jam the game is for | [frontend-jams](../frontend-jams/part-1.md#which-jam-a-game-is-for) |
| `room-regions.tsx` | `RoomRegions` card, `multiplierOf`, `serversOf`, `healthOf`, `problems` | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidsettingsroom-regionstsx--choose-where-rooms-may-open) |
| `mail-accounts.tsx` | `MailAccounts` card, `Row`, the type `Account` | [part-2](part-2.md#mail-accountstsx-the-connected-addresses) |
| `deploy-keys.tsx` | `DeployKeys` card, `scopes`, `problems`, `when`, `send` | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidsettingsdeploy-keystsx--make-restrict-and-delete-deploy-keys) |
| `settings.module.css` | the row of tabs | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidsettingssettingsmodulecss) |
| `mail-accounts.module.css` | styles of the Mail tab | [part-2](part-2.md#mail-accountsmodulecss-the-styles-of-the-tab) |

Design notes and recipes: [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/[gameId]/settings/ARCHITECTURE.md).

## Key concepts

- **Server component vs client component.** `page.tsx` runs on the server and loads data. The cards for regions, mail and keys start with `"use client"` and fetch after the first paint.
- **Tabs are links.** Each tab is an address of its own, so it can be linked and Back works. Only the cards of the open tab are rendered, the others ask the server for nothing.
- **Autosave.** Region clicks save at once. The tick moves first (optimistic) and rolls back if the server says no. Saves are chained so the last click wins.
- **Deploy key secret shown once.** It lives only in React state after create; the server keeps a hash.
- **Scopes.** read, write, publish, delete. A key always keeps at least one.
- **Home region.** Saves stay there for good; only rooms can spread.
- **A mail password goes one way.** It is typed and sent, no answer of the server has it. An address sends nothing before a test went out.

## Reading order

1. [part-1](part-1.md) "What this part is" and the flow diagram.
2. `page.tsx` (small).
3. `room-regions.tsx`, then `deploy-keys.tsx`.
4. [part-2](part-2.md): `mail-accounts.tsx`.
5. ARCHITECTURE.md for failure, security and "how to change it".
