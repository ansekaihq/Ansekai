# frontend-dashboard-game-auth

## What it is

Ansekai is a game backend. A developer registers a game in the Ansekai dashboard (a Next.js web app in `Ansekai/frontend`). Each game has modules (auth, data, rooms...). This module is the **Auth page of one game**: the screens `/dashboard/games/<gameId>/auth` (Methods) and `/dashboard/games/<gameId>/auth/users` (Users).

Here the developer chooses how players sign in (email and password, Google, guest), which Google OAuth client IDs are accepted, when idle guests are deleted, what token a signed-in player keeps, and looks at players and does admin actions on them (copy id, reset password, change email, reset sessions, delete).

Plain words: **main** = the central Ansekai server that serves the dashboard and the admin API. **Module** = one feature area of a game with its own settings. **Guest** = a player without email. **Session** = one signed-in device. **Token** = what the player keeps to prove who they are.

## Where it sits

```
browser (developer)
   |  page load                       |  button clicks / fetch
   v                                  v
Next.js server components  --getGame-->  main backend
(layout.tsx, page.tsx, users/page.tsx)   (backend/src/games/routes.cpp)
   ^                                  ^
   | router.refresh()                 | /api/game/...  (next.config.ts rewrites /api/:path* to backendUrl)
client components (cards, user list) -+
```

- Callers: Next.js routing calls `layout.tsx`, `page.tsx`, `users/page.tsx`. The shared `ModuleSettings` (in `../module-settings`) is called by `auth-settings.tsx`.
- It calls: `getGame` from `@/lib/auth`, helpers from `@/lib/modules`, `@/lib/format`, and ten `/api/game/...` routes of the backend: `auth-method`, `google-clients`, `guest-cleanup`, `idle-guests`, `tokens`, `players`, `player/delete`, `player/reset-sessions`, `player/reset-password`, `player/email`.
- It does not talk to the C++ engine directly.

## Files

| file | what it holds | details |
|---|---|---|
| `auth-settings.tsx` | settings control of Auth, adds the Tokens tab | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthauth-settingstsx--the-settings-control-of-the-auth-module-with-a-tokens-tab](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthauth-settingstsx--the-settings-control-of-the-auth-module-with-a-tokens-tab) |
| `auth-tabs.tsx` | Methods / Users sub navigation | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthauth-tabstsx--the-methods--users-sub-navigation](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthauth-tabstsx--the-methods--users-sub-navigation) |
| `google-clients.tsx` | list of accepted Google OAuth client IDs (max 10) | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthgoogle-clientstsx--the-list-of-accepted-google-oauth-client-ids](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthgoogle-clientstsx--the-list-of-accepted-google-oauth-client-ids) |
| `guest-cleanup.tsx` | idle guest cleanup switch, day count, preview | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthguest-cleanuptsx--automatic-deletion-of-idle-guests](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthguest-cleanuptsx--automatic-deletion-of-idle-guests) |
| `layout.tsx` | shared frame: title, settings, subtitle, tabs | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthlayouttsx--the-shared-frame-of-both-auth-pages](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthlayouttsx--the-shared-frame-of-both-auth-pages) |
| `page.tsx` | Methods page: picks which cards to show | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthpagetsx--the-methods-page](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthpagetsx--the-methods-page) |
| `sign-in-methods.tsx` | turn sign-in methods on and off | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthsign-in-methodstsx--turn-sign-in-methods-on-and-off](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthsign-in-methodstsx--turn-sign-in-methods-on-and-off) |
| `token-settings.tsx` | token type and lifetime | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthtoken-settingstsx--token-type-and-lifetime](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthtoken-settingstsx--token-type-and-lifetime) |
| `users/page.tsx` | Users page wrapper | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthuserspagetsx--the-users-page](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthuserspagetsx--the-users-page) |
| `users/user-actions.tsx` | row menu, confirm dialogs, password generator | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthusersuser-actionstsx--the-row-menu-and-the-confirm-dialogs](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthusersuser-actionstsx--the-row-menu-and-the-confirm-dialogs) |
| `users/user-list.tsx` | searchable paged player list, stats | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthusersuser-listtsx--the-searchable-paged-list-of-players](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthusersuser-listtsx--the-searchable-paged-list-of-players) |

Also in the folder: none other (no CSS file here; styles come from `../game.module.css`). The folder has no test files.

Source folder: [auth/](../../../frontend/src/app/dashboard/games/%5BgameId%5D/auth/). Architecture: [ARCHITECTURE.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/auth/ARCHITECTURE.md). Turkish: [README.md](../../tr/frontend-dashboard-game-auth/README.md).

## Key concepts

- Server component vs client component: files with `"use client"` keep state in the browser; the others read data on the server and pass plain props down.
- `router.refresh()`: after a save, the card asks Next.js to re-read the server components.
- Replace-whole-list save: Google clients are sent as a full list each time.
- Email verified: the player proved the email with a code from a mail of the game. The codes need an address on the [Mail tab of the settings](../frontend-dashboard-game-settings/part-2.md). How these mails look is designed on the [Mail page](../frontend-dashboard-game-mail/README.md).
- Two-step remove: Remove, then confirm or Keep.
- Debounce: the guest preview waits 300 ms, the user search 250 ms.
- Front end limits are only convenience; the backend must enforce them.

## Reading order

1. This README, then the "Baştan sona"/"How it works" section of [part-1.md](part-1.md#how-it-works-from-start-to-finish).
2. `layout.tsx`, `page.tsx`, `auth-tabs.tsx`.
3. `sign-in-methods.tsx`, then `google-clients.tsx`, `guest-cleanup.tsx`, `token-settings.tsx`.
4. `users/user-list.tsx`, then `users/user-actions.tsx`.
5. ARCHITECTURE.md for flows, failures and "how to change" recipes.
