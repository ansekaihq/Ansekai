# Architecture: dashboard game Auth module

Folder: `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth`. Details per function: [part-1](../../../../../../../guide/en/frontend-dashboard-game-auth/part-1.md). Index: [README](../../../../../../../guide/en/frontend-dashboard-game-auth/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

Words: **Ansekai** = the game backend product. **main** = the central server serving the dashboard and admin API. **module** = a feature area of a game. **guest** = a player without email. **session** = one signed-in device. **token** = proof of identity kept by the player.

## Parts and how they talk

```
layout.tsx (server) --> Header --> AuthSettings (client) --> ModuleSettings(extra: TokenSettings)
                           \--> AuthTabs (client, usePathname)
page.tsx (server) --> SignInMethods (client)
                  --> GoogleClients (client)   if google on or clients exist
                  --> GuestCleanup (client)    if guest on or guestDays > 0
users/page.tsx (server) --> UserList (client) --> UserActions (client, menu + <dialog>)
```

Server components read the game with `getGame` and pass plain props. Client components call `/api/game/...`; `rewrites()` in `frontend/next.config.ts` forwards to the backend. Routes are in `backend/src/games/routes.cpp`, all `RouteMode::Blocking`.

## Main data flows

Save a setting (methods, google clients, guest cleanup, tokens):
```
click -> pending=true -> POST /api/game/<route> {gameId, ...}
      -> ok: update local state, router.refresh() (server components re-read getGame)
      -> not ok / throw: error or status = "failed" ; pending=false
```
Token save also calls `onSaved()` so `ModuleSettings` marks changed; HTTP 400 gives "invalid".

User list:
```
typed --250 ms--> search, page=1 --> GET /api/game/players?id&search&page (AbortController)
       --> page {players,total,perPage,stats} --> rows
       --> no players --> a line for a search, else Empty (components/ui) with a link to the SDK page
row menu --> UserActions --> POST /api/game/player/{delete|reset-sessions|reset-password|email}
       --> onChanged() --> version++ --> refetch
```

Guest preview: switch on and days valid --300 ms--> GET `/api/game/idle-guests?id&days`; the answer is used only when its `days` equals the typed `days`.

## State and where it lives

- Real data: in the backend database (game config, players). This folder stores nothing on disk.
- Browser memory: `useState` in each card. `SignInMethods` and `GoogleClients` copy props once, so they update their own copy on save; `GuestCleanup` and `TokenSettings` too.
- Generated password: only in memory of `UserActions`, shown once.
- URL: pathname decides the active tab. No localStorage.

## Threads and locks

Single-threaded browser code. Races are handled by `AbortController` plus `clearTimeout` in `GuestCleanup` and `UserList`. `pending` disables buttons during a save. Two tabs saving Google clients overwrite each other (whole list sent).

## How it fails and recovers

- Missing game: layout and `Auth` page redirect to `/dashboard`. `users/page.tsx` does not check (layout does).
- Save failure: error text, state unchanged, retry by clicking again. A refused new email says why (`email_taken`, `invalid_email`).
- Players fetch failure: `failed` text; the old page stays visible. Abort is ignored.
- Idle count failure: ignored silently; saving still works.
- Clipboard failure: the id is shown in the notice.

## Security boundaries

- Trusts: the `/api/game` backend to authorize the developer and check the game owner (unclear: auth check is in the backend, not read here).
- Checks in the front end (convenience only): Google client pattern and length 200, max 10, days 30..3650, password input 8..128 (HTML attributes only), token days 0..3650.
- Reset password and change email are hidden for guests. The new password comes from `crypto.getRandomValues` (12 bytes, base64url-like, 16 chars) and is sent over the API.
- A new email set by the owner closes the sessions of the player and counts as not proven. It is for a lost mailbox; players who still have theirs change it in the game, with the password and codes by mail.
- Guest cleanup deletes saves and files; the warning shows only when the count is known and above 0.

## Performance limits

Players are paged (`perPage` from the backend). Search 250 ms debounce, count 300 ms debounce. `getGame` runs in both layout and page (unclear: whether cached per request). Six skeleton rows while loading.

## Tests

No test file in this folder; the only frontend test script is `node --test src/lib/kumi/*.test.ts`, unrelated. The backend routes are covered by `Ansekai/backend/tests/e2e/players.py`.

## How to add / change

1. New sign-in method: add to `authMethods` in `frontend/src/lib/modules.ts`; extend `SignInMethodsProps` and the `active` list in `sign-in-methods.tsx`; make `change_auth_method` accept it; add a card in `page.tsx` if it needs settings.
2. New token type: add to `tokenTypes` and the `ModuleToken["type"]` type; add to `usesPublicKey` if it has a public key; backend `change_tokens` must accept it.
3. New user action: add to `Dialog["kind"]`, `copy`, a menu button calling `ask`, a branch in `confirm()`, words for its error codes, and a route in `routes.cpp`.
4. Guest range: change `minDays`/`maxDays`/`suggestedDays` and the backend limits (`change_guest_cleanup`, `idle_guests`).
5. New list column: add to `Player`, return it from `player_list`, render in the row, style in `../../game.module.css`.
Keep `Suspense` around async server components. Close the `<dialog>` with `modal.current.close()`. Keep `Player` imported as a type only. Add a CHANGELOG.md line under Unreleased for any change.
