# frontend-dashboard-root: module index

## What this module is

Ansekai is a game backend platform. A game developer signs in to a web panel (the "dashboard") to create games and manage them. The panel is a Next.js app (React, App Router) in `Ansekai/frontend`.

This module is the root of the dashboard: the top-level files of `Ansekai/frontend/src/app/dashboard`. It is the shell (header, navigation, warning banners), the `/dashboard` home page, and the games list with the "Create game" dialog. Sub-routes (`plans`, `balance`, `account`, `games/[gameId]`) are other modules.

Project words: "main" is the central Ansekai server that owns accounts and the database. A "node" is a game server in a region. A "region" is a named group of nodes. A "plan" gives an account its limits: Solo is free, the paid ones, like Studio and Live, are made by the admin. "Unlimited" is a mode where the server admin lifted all limits.

## Where it sits

```
browser --> Next.js server (frontend)
              dashboard layout.tsx / page.tsx  (server components)
                 | getCurrentUser, getGames, getRegions (@/lib/auth) --> main over HTTP, with the visitor's cookie
                 | getSite (@/lib/site), dictionaries (@/lib/i18n)
              games-panel.tsx, dashboard-nav.tsx, sign-out-button.tsx (client components, in the browser)
                 | POST /api/games, POST /api/auth/logout
```

- Who calls it: Next.js routes `/dashboard` and every `/dashboard/...` page (the layout wraps them all).
- What it calls: the helpers in `@/lib/auth`, `@/lib/site`, `@/lib/i18n`, `@/lib/ping`, `@/lib/return-to`, `@/lib/initials`, `@/lib/plans`, `@/lib/site-data`, and the motion components.

## Files

| File | What it holds | Where in the part |
|---|---|---|
| `dashboard-nav.tsx` | `DashboardNav`, the top links | [part-1.md](part-1.md#ansekaifrontendsrcappdashboarddashboard-navtsx--the-top-navigation-links) |
| `games-panel.tsx` | `GamesPanel`, `errorMessages`, `tone`, `createdOn`, `serversOf`, `healthOf`, `closeOnBackdrop` | [part-1.md](part-1.md#ansekaifrontendsrcappdashboardgames-paneltsx--games-list-and-create-game-dialog) |
| `layout.tsx` | `Chrome`, `HeldNotice`, `PlanNotice`, `DashboardLayout` | [part-1.md](part-1.md#ansekaifrontendsrcappdashboardlayouttsx--the-shell-around-all-dashboard-pages) |
| `page.tsx` | `metadata`, `Overview`, `DashboardPage` | [part-1.md](part-1.md#ansekaifrontendsrcappdashboardpagetsx--the-dashboard-page) |
| `sign-out-button.tsx` | `SignOutButton` | [part-1.md](part-1.md#ansekaifrontendsrcappdashboardsign-out-buttontsx--the-sign-out-button) |
| `dashboard.module.css` | all styles of the files above | [part-1.md](part-1.md#ansekaifrontendsrcappdashboarddashboardmodulecss-not-in-this-chunk) |

Also: [settings, constants and limits](part-1.md#settings-constants-and-limits), [things that bite](part-1.md#things-that-bite), [how to change it](part-1.md#how-to-change-it). Architecture: [ARCHITECTURE.md](../../../frontend/src/app/dashboard/ARCHITECTURE.md).

## Key concepts

- Server component: runs on the server, may call the backend directly (`layout.tsx`, `page.tsx`).
- Client component (`"use client"`): runs in the browser, uses hooks (`dashboard-nav.tsx`, `games-panel.tsx`, `sign-out-button.tsx`).
- `<Suspense>`: shows a fallback at once, streams real content when data arrives.
- `router.refresh()`: re-runs server components so new data shows (used after creating a game).
- hold: the admin suspended or banned the account. A hold notice hides the plan notice.
- Game limit: the plan's maximum number of games. The UI only hints; the server enforces it.

## Reading order for a newcomer

1. [part-1.md](part-1.md) "What this part is" and "How it works from start to finish".
2. `layout.tsx` entry, then `page.tsx`.
3. `games-panel.tsx` (the most logic).
4. `dashboard-nav.tsx` and `sign-out-button.tsx`.
5. "Things that bite", then [ARCHITECTURE.md](../../../frontend/src/app/dashboard/ARCHITECTURE.md).
