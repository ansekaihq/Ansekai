# frontend-dashboard-game-settings (module index)

## What this module is

Ansekai is a game backend. A developer makes a "game" in a web panel (the dashboard), and Ansekai runs servers, saves, rooms and scripts for it. This module is the **Settings page of one game**, at `/dashboard/games/<gameId>/settings`. It is a Next.js (React) page with three files and no CSS or test file of its own.

It lets the developer:
- see the game's name, home region and creation date;
- set a spend limit (only when billing is on);
- pick the **regions** where the game's **rooms** may open (a room is one live match players join; a region is a group of servers in one place);
- make, restrict and delete **deploy keys** (secret strings that tools like the Ansekai CLI use to push plugins, room templates and loops of this one game);
- delete the game.

## Where it sits

- Called by: Next.js routing, when the user opens the Settings tab of a game (the game menu links to it).
- It calls: `getGame` and `getBilling` from `@/lib/auth` on the server; `SpendLimit` and `DeleteGame` components (outside this module); and from the browser, `/api/...` URLs, which `next.config.ts` forwards to the Ansekai main server. The route code lives in the backend (`backend/src/rooms/routes.cpp`, `backend/src/billing/billing.cpp`, `backend/src/auth/deploy_keys.cpp`).
- Shared helpers: `timePing` and `speedOf` from `@/lib/ping`; styles from `../game.module.css` and `../../../dashboard.module.css`.

## Files

| File | What it holds | Part and anchor |
|---|---|---|
| `page.tsx` | server page: `metadata`, `createdOn`, `Settings`, `SettingsPage` | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidsettingspagetsx--the-server-page-that-stacks-the-cards) |
| `room-regions.tsx` | `RoomRegions` card, `multiplierOf`, `serversOf`, `healthOf`, `problems` | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidsettingsroom-regionstsx--choose-where-rooms-may-open) |
| `deploy-keys.tsx` | `DeployKeys` card, `scopes`, `problems`, `when`, `send` | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidsettingsdeploy-keystsx--make-restrict-and-delete-deploy-keys) |

Design notes and recipes: [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/[gameId]/settings/ARCHITECTURE.md).

## Key concepts

- **Server component vs client component.** `page.tsx` runs on the server and loads data. The two cards start with `"use client"` and fetch after the first paint.
- **Autosave.** Region clicks save at once. The tick moves first (optimistic) and rolls back if the server says no. Saves are chained so the last click wins.
- **Deploy key secret shown once.** It lives only in React state after create; the server keeps a hash.
- **Scopes.** read, write, publish, delete. A key always keeps at least one.
- **Home region.** Saves stay there for good; only rooms can spread.

## Reading order

1. [part-1](part-1.md) "What this part is" and the flow diagram.
2. `page.tsx` (small).
3. `room-regions.tsx`, then `deploy-keys.tsx`.
4. ARCHITECTURE.md for failure, security and "how to change it".
