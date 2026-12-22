# frontend-dashboard-game-down: module index

## What it is

Ansekai is a game backend. A game lives on a *node* (a server in one region). The *main* is the central server that keeps accounts and the list of games. The *panel* is the dashboard website (`Ansekai/frontend`, Next.js).

This module is one small page of the panel: `/dashboard/games/<gameId>/down`. A user lands here when the node that holds their game does not answer. The page says what is going on and offers a "Try again" button. It never touches the game. It only reads the list of games from the main.

## Where it sits

- Who calls it: `getGame` in `frontend/src/lib/auth.ts`. When the main answers HTTP 503 it calls `redirect("/dashboard/games/<id>/down")`. Next.js itself serves the route.
- What it calls: `getGames` in `frontend/src/lib/auth.ts` (main: `GET /api/games`, `cache: "no-store"`), and the style file `../game.module.css`.
- Where "Try again" goes: `/dashboard/games/<id>`, the normal game page, which may redirect back here.

## Files

| File | What it holds | Part |
|---|---|---|
| `frontend/src/app/dashboard/games/[gameId]/down/page.tsx` | `metadata`, private `Down`, default export `DownPage` | [part-1.md](part-1.md#metadata-exported-constant) ([Down](part-1.md#downparams-private-async-function-component), [DownPage](part-1.md#downpageparams-default-export)) |
| `frontend/src/app/dashboard/games/[gameId]/game.module.css` (shared, not in this folder) | `.downCard`, `.downCard b`, `.downCard p`, `.title`, `.subtitle` | [part-1.md](part-1.md#related-styles-in-gamemodulecss-not-in-this-folder) |

Architecture: [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/[gameId]/down/ARCHITECTURE.md).

## Key concepts

- **pending**: the game was just created and its node has not accepted it. The main keeps trying for two minutes (the text says so; the retry is in the main), then drops the game.
- **down**: the node worked before and stopped answering. Nothing is lost.
- Why `getGames` and not `getGame`: the list lives on the main, so the page opens even when the node is dead. `getGame` would redirect here again, an endless loop.
- Server component, wrapped in `Suspense` with a `null` fallback.
- `params` is a Promise in Next.js and must be awaited.

## Reading order

1. [part-1.md](part-1.md), the section "How it works from start to finish".
2. `page.tsx` (about 50 lines).
3. `getGame` and `getGames` in `frontend/src/lib/auth.ts`.
4. [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/[gameId]/down/ARCHITECTURE.md).
