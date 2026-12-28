# frontend-dashboard-game-auth — part 1: the Auth section of a game in the dashboard

## What this part is

Ansekai is a game backend. A developer registers a "game" in the Ansekai dashboard (a Next.js web app in `Ansekai/frontend`). Each game has "modules" (auth, data, rooms, and so on). This part is the **Auth module page** of one game: the screens at `/dashboard/games/<gameId>/auth` and `/dashboard/games/<gameId>/auth/users`.

On these screens the developer decides how their players sign in (email and password, Google, guest), which Google OAuth client IDs are accepted, when idle guest accounts are deleted, what kind of token a signed-in player keeps, and (on the Users tab) looks at players and does admin actions on them: copy id, reset password, reset sessions, delete.

All files are React components. Files with `"use client"` run in the browser and keep state. Files without it (`layout.tsx`, `page.tsx`, `users/page.tsx`) are server components: they run on the server, read the game with `getGame`, and pass plain data down. The browser components never talk to the C++ backend directly. They call `/api/game/...` routes (registered in `Ansekai/backend/src/games/routes.cpp` with `router.add`). The browser calls the dashboard's own origin, and `rewrites()` in `Ansekai/frontend/next.config.ts` forwards every `/api/:path*` request to the backend (`backendUrl`). There is no `frontend/src/app/api` folder, so no Next.js handler gets in the way.

Words used here: **main** is the central Ansekai server that serves the dashboard and the admin API. A **module** is one feature area of a game with its own settings. A **guest** is a player without an account (no email). A **session** is one signed-in device of a player. A **token** is what the player keeps after sign in to prove who they are.

## How it works from start to finish

```
/dashboard/games/<id>/auth          (layout.tsx wraps both pages)
  layout.tsx  -> Header: getGame -> title "Auth", <AuthSettings> (module settings drawer/tabs + Tokens tab), <AuthTabs>
  page.tsx    -> Auth: getGame -> <SignInMethods>
                                  <GoogleClients>  (only if google on, or clients exist)
                                  <GuestCleanup>   (only if guest on, or guestDays > 0)
/dashboard/games/<id>/auth/users
  users/page.tsx -> <UserList>  -> fetch /api/game/players (search, page)
                                -> <UserActions> menu + dialog -> POST /api/game/player/...
```

1. The layout runs first. It awaits `params`, loads the game with `getGame(gameId)`; if the game does not exist it redirects to `/dashboard`.
2. It draws the title, `AuthSettings` (which reuses the generic `ModuleSettings` and adds a "Tokens" tab), a subtitle and the `AuthTabs` sub navigation (Methods, Users).
3. The Methods page draws `SignInMethods` always, and the two extra cards only when they matter. Each card posts to its own endpoint and calls `router.refresh()` so the server components re-read the game.
4. The Users page is entirely client side after the first render: `UserList` fetches pages from `/api/game/players`, and `UserActions` posts admin actions, then asks the list to reload by bumping a `version` counter.

## Files

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/auth-settings.tsx` — the settings control of the Auth module, with a Tokens tab

A thin client component. It renders the generic `ModuleSettings` (from `../module-settings`) with `module="auth"` and passes an `extra` tab called "Tokens" whose panel is `TokenSettings`. `ModuleSettings` calls `extra.panel(onSaved)`; the callback marks the settings as changed (`setChanged(true)` inside `ModuleSettings`).

#### `type AuthSettingsProps`
Props: `gameId: string`, `webSdk: boolean` (does the game use the web SDK; passed through to `ModuleSettings`), `config: ModuleConfig & { token: ModuleToken }` (the module config plus the token settings; types come from `@/lib/auth`).

#### `AuthSettings({ gameId, config, webSdk })`
Returns `<ModuleSettings ... extra={...}>`. No state, no network. Called only by `layout.tsx`. Why it exists: Auth is the only module with a token tab, so the extra tab is added here instead of in the shared component.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/auth-tabs.tsx` — the Methods / Users sub navigation

#### `AuthTabs({ gameId })`
Client component. Reads the current URL with `usePathname()`. Builds two tabs: `Methods` (root `/dashboard/games/<gameId>/auth`) and `Users` (`<root>/users`). Renders a `<nav>` with class `styles.subnav` (from `../game.module.css`) and `Link`s. The tab whose `href` equals the pathname gets `aria-current="page"`. The comparison is exact, so a trailing slash or a deeper path would not highlight anything. `data-iris="off"` is an attribute on each link (unclear: its consumer is not in this part, it looks like a switch for some global effect). Called by `layout.tsx`.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/google-clients.tsx` — the list of accepted Google OAuth client IDs

Google makes an ID token for one OAuth client. Every platform of a game (web, Android, iOS) has its own client ID, and tokens made for other clients are refused. This card lets the developer manage up to 10 IDs.

#### `type GoogleClientsProps`
`gameId: string`, `clients: string[]` (the saved IDs).

#### `maxClients` (10) and `clientPattern`
`maxClients = 10`: the form disappears when the list has 10. `clientPattern = /^[A-Za-z0-9._-]+\.apps\.googleusercontent\.com$/`: letters, digits, dot, underscore, dash, then the Google suffix.

#### `GoogleClients({ gameId, clients: savedClients })`
State: `clients` (local copy), `typed` (input text), `removing` (which client is waiting for remove confirmation), `pending`, `error`.
- `id = typed.trim()`, `valid` = matches the pattern and length at most 200. This is only a front-end check; the backend must check again (unclear: what `change_google_clients` checks).
- `save(next)`: sets pending, POSTs JSON `{ gameId, clientIds: next }` to `/api/game/google-clients`. On a non-OK status it throws; on success it updates `clients`, clears `typed` and `removing`, and calls `router.refresh()`. On any failure sets `error`. Always clears `pending` at the end. The whole new list is sent each time (replace, not add/remove), so two browser tabs can overwrite each other.
- Remove flow: first click "Remove" sets `removing`; then "Remove" confirms (`save` with the list filtered) or "Keep" cancels. A warning says players on that platform cannot sign in with Google but their accounts stay.
- Add form: on submit, `preventDefault`, and only if valid and not already in the list, `save([...clients, id])`. The button is disabled while pending, invalid or duplicate. Typing clears the error.
- Messages: empty list text, pattern warning when text is typed but invalid, error text on failure.
Called by `page.tsx` (shown when Google is on, or when clients exist so they can still be removed).

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/guest-cleanup.tsx` — automatic deletion of idle guests

Guests pile up: someone tries the game once, clears the browser or deletes the app, and that guest can never be used again. This card turns on a cleanup that deletes guests not seen for N days, with their saves and files. Players who added an email stay.

#### `type GuestCleanupProps`
`gameId`, `days` (saved value; 0 means keep guests forever).

#### Constants
`minDays = 30`, `maxDays = 3650`, `suggestedDays = 180` (used as the starting value when the cleanup is off).

#### `GuestCleanup({ gameId, days: savedDays })`
State: `on` (switch, starts as `savedDays > 0`), `days`, `counted` (`{ days, guests }` the last count answer), `pending`, `status` (`"saved" | "failed" | null`).
Derived values:
- `valid`: integer between 30 and 3650.
- `changed`: if on, days differ from saved; if off, saved is not 0.
- `idle`: the guest count, but only when it was counted for the same `days` that are typed now (a count for other days is old, so `null`, shown as "Counting...").

Effect (preview count): when on and valid, after a 300 ms pause it GETs `/api/game/idle-guests?id=<gameId>&days=<days>` and stores `{ days, guests }`. The effect cleans up with `clearTimeout` and `AbortController.abort()` so quick typing sends one request and old answers are dropped. A failed count is ignored silently; saving still works.

`save()`: POSTs `{ gameId, days: on ? days : 0 }` to `/api/game/guest-cleanup`. Success sets `status = "saved"` and `router.refresh()`; failure sets `"failed"`. Turning the switch off saves 0.

UI: a `role="switch"` toggle, a number input (changes reset `status`), a count line, a red warning when saving would delete guests (`on && changed && idle > 0`: "within the hour. It can't be undone."), and a Save button disabled when pending, nothing changed, or on with invalid days. The hint says it is "Checked every hour" (the hourly job itself is in the backend, not in this part).
Edge cases: an empty number input gives `NaN`, which is not an integer, so `valid` is false. The count is a preview; guests that appear before the sweep are deleted too.
Called by `page.tsx` when guest is on or `guestDays > 0`.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/layout.tsx` — the shared frame of both Auth pages

#### `Header({ params })` (private async server component)
Awaits `params`, `getGame(gameId)`, redirects to `/dashboard` when missing. Renders an `h1` "Auth", `AuthSettings` (with `game.modules.auth`, and `webSdk = game.sdks.includes("web")`), the subtitle "How players sign in to <game name>." and `AuthTabs`.

#### `AuthLayout({ children, params })` (default export)
Wraps `Header` in `Suspense` (fallback `null`, because it awaits data) and then renders `children` (the page). Typed with the generated `LayoutProps<"/dashboard/games/[gameId]/auth">`. Next.js calls it.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/page.tsx` — the Methods page

#### `metadata`
Title "Auth · Ansekai".

#### `Auth({ params })` (private async server component)
Gets the game (redirect to `/dashboard` if missing). Renders `SignInMethods` with `game.authMethods`; `GoogleClients` if `authMethods.google` or `googleClients.length > 0`; `GuestCleanup` if `authMethods.guest` or `guestDays > 0`.

#### `AuthPage({ params })` (default export)
Wraps `Auth` in `Suspense`. Note the game is fetched in both layout and page; `getGame` is imported from `@/lib/auth` (unclear: whether it is cached per request).

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/sign-in-methods.tsx` — turn sign in methods on and off

#### `type SignInMethodsProps`
`gameId`, `methods: { emailPassword, guest, google }` booleans.

#### `SignInMethods({ gameId, methods })`
State: `active` (list of method ids built from the booleans, in the order email_password, google, guest), `adding` (the add panel is open), `removing` (id waiting for confirmation), `pending`, `error`.
- `save(method, enabled)`: POSTs `{ gameId, method, enabled }` to `/api/game/auth-method`. On success updates `active` (add or filter out), closes the add panel and the confirmation, `router.refresh()`. On failure `error`.
- `activeMethods` / `otherMethods`: the shared list `authMethods` (from `@/lib/modules`: `email_password`, `google`, `guest`, each with label, text and `ready: true`) split by whether the id is in `active`.
- UI: the "Add method" / "Cancel" button is shown only if some method is not active. The add panel lists other methods as buttons, disabled if `!method.ready` (shows "Coming soon") or pending. Active methods show a two step Remove (Remove, then Remove/Keep) with a warning that accounts stay. An empty state says players cannot sign in until a method is added.
Called by `page.tsx`. Note: `active` is initialized once from props, so after `router.refresh()` it relies on its own state (it is updated manually in `save`).

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/token-settings.tsx` — token type and lifetime

#### `type TokenSettingsProps`
`gameId`, `token: ModuleToken` (has `type`, `days`, `publicKey`), `onSaved()`.

#### `TokenSettings({ gameId, token, onSaved })`
State: `type`, `days`, `pending`, `status` (`"saved" | "invalid" | "failed" | null`).
- `usesPublicKey`: true for `jwt_eddsa` and `paseto_v4_public`. Then the public key block is revealed (shown from `token.publicKey`, so your game servers can verify tokens).
- `save()`: POSTs `{ gameId, type, days }` to `/api/game/tokens`. OK gives "saved" and calls `onSaved()`. HTTP 400 gives "invalid" ("Use 0 to 3650 days."), anything else "failed".
- UI: a radio group of `tokenTypes` from `@/lib/modules` (opaque, jwt_hs256, jwt_eddsa, paseto_v4_public), a number input 0 to 3650 for days (0 means tokens never end; only sign out or "Reset Sessions" stops them), and a Save button.
Text says new sign ins use the new settings; tokens already issued keep their type and end date. No client side check of days beyond the input's `min`/`max` (typed values outside are caught by the backend's 400). Called through `AuthSettings` -> `ModuleSettings` extra panel.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/users/page.tsx` — the Users page

#### `metadata`
Title "Users · Ansekai".
#### `Users({ params })` (private)
Awaits params and renders `UserList` with the `gameId`. It does not check that the game exists (the layout does).
#### `UsersPage({ params })` (default export)
Wraps `Users` in `Suspense`.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/users/user-actions.tsx` — the row menu and the confirm dialogs

#### `type UserMenu`
`{ player, x, y }`: which player and where the menu opens (mouse coordinates).
#### `type UserActionsProps`
`gameId`, `menu: UserMenu | null`, `onClose`, `onChanged`.
#### `type Dialog`
`{ kind: "delete" | "sessions" | "password" | "email"; player }`.
#### Constants
`edgeGap = 8` px (minimum distance from the screen edge), `passwordBytes = 12`.

#### `newPassword()`
Makes 12 random bytes with `crypto.getRandomValues`, turns them into base64 with `btoa`, and replaces `+` with `-` and `/` with `_`. Result: a 16 character password. "Readable by a person, strong enough to hand over once." Used when the Reset Password dialog opens.

#### `post(path, body)`
Private helper: POST JSON. On a non-OK status it throws an error whose message is the `error` code of the answer, or `failed` when there is none. Used by `confirm`.

#### `UserActions({ gameId, menu, onClose, onChanged })`
Refs: `list` (menu element), `modal` (the `<dialog>`). State: `dialog`, `password`, `email` (the new address that is typed), `pending`, `error` (a text, empty when there is none), `notice`.
- Layout effect: when the menu opens, measures it and clamps `left`/`top` so it stays inside the window (opens toward the inside), then focuses the first button.
- Effect: while the menu is open, closes it on pointerdown outside, scroll (capture), resize and Escape. Listeners are removed on cleanup.
- Effect: when `dialog` is set, `modal.current.showModal()`.
- `ask(kind)`: stores `{kind, player}`, creates a new password for kind `password`, clears the typed email, error and notice, closes the menu.
- `copyId()`: closes the menu, copies the player id with `navigator.clipboard.writeText`; on failure shows the id in the notice instead.
- `confirm()`: with `target = { gameId, playerId }` does, by kind: `delete` -> POST `/api/game/player/delete`; `sessions` -> POST `/api/game/player/reset-sessions`; `password` -> POST `/api/game/player/reset-password` with `password`; `email` -> POST `/api/game/player/email` with `email`. Success: sets a notice, closes the dialog, calls `onChanged()` (the list reloads). Failure: `error` says it in words for `email_taken` (another player of this game has that email) and `invalid_email`, any other code gives "Couldn't do that. Try again."
- `copy`: titles, texts and button names for the four dialogs. The password dialog warns it is shown only once and sessions close too. The email dialog is for a player who lost the mailbox: it asks the owner to make sure that it is the owner of the account who asks, because whoever has the new mailbox gets in.
- Render: the notice, the `role="menu"` list (Copy User ID; Reset Password and Change Email only if the player is not a guest, because a guest has no email; Reset Sessions; a separator; Delete This User), and the `<dialog>` with an editable password input (`minLength` 8, `maxLength` 128) for the password kind and an email input (`maxLength` 254) for the email kind. The dialog's `onClose` resets `dialog` to null, so Cancel and Escape work.
Edge cases: the password input is editable, and the 8..128 length limits are only HTML attributes (the button is not disabled on short passwords; the backend must refuse, unclear: not read here). The notice is never cleared by a timer.
What a changed email does on the server: the player signs in with the new address, the sessions close, and the new address counts as not proven until the player types a code from it. A linked Google account is taken off too, so an account that only had Google sets a password with a code to the new address or gets one from the owner.
Called by `UserList`.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/users/user-list.tsx` — the searchable, paged list of players

#### `type Player`
`id`, `email` (a guest gets a made up name here), `guest`, `google`, `verified` (the player proved the email; optional, a server of an older version doesn't send it), `createdAt`, `lastSignInAt` (null when never), `activeSessions`.
#### `type Page`
`players`, `total`, `perPage`, `stats: { players, signedIn, newThisWeek }`.
#### Constants
`searchDelayMs = 250`, `skeletonRows = 6`.

#### `fullDate(date)`
Long local date and time in `en-US`, or "Never" for null. Used as the tooltip of the last sign in.
#### `shortDate(date)`
Medium date, `en-US`. Used for "Joined".

#### `UserList({ gameId })`
State: `typed` (the input), `search` (the debounced trimmed value), `pageNumber`, `page`, `failed`, `menu`, `version`.
- `openMenu(event, player)`: stops the default and propagation, stores the player and mouse position. Used for right click on a row and for the "more" button.
- Debounce effect: 250 ms after `typed` stops changing, sets `search` and resets `pageNumber` to 1.
- Fetch effect: on change of `gameId`, `search`, `pageNumber` or `version`, GETs `/api/game/players?id=&search=&page=` with an `AbortController`. On success it sets each player's `email` to `playerName(player)` (from `@/lib/format`, takes the whole player: the email if it is not null, else `Guest ` plus the first 8 chars of the id) and clears `failed`. On error (except abort) sets `failed`. The previous page stays visible while the next loads.
- `lastPage`, `firstShown`, `lastShown`: pager math from `total` and `perPage`.
- Render: three stat numbers (Users, Signed in, New this week; "–" while loading); a search box ("Search by email"); error text; skeleton rows while the first load runs; "No user matches this search." when a search finds nothing; without any player the shared [`Empty`](../frontend-components-small/part-1.md#ui) with "No users yet" and the link "Connect your game" to the SDK page of the game; each row with an avatar (first letter, color from `toneOf`), name, join date, a "Google" mark and "Email verified" for a proven email, last sign in (`timeAgo`), session status (green when `activeSessions > 0`), and the menu button. The pager has Previous/Next buttons using `Arrow`. `UserActions` is mounted at the bottom with `onChanged` bumping `version` to refetch.
Edge cases: after deleting the last user on a page, `pageNumber` is not moved back, so the page may be empty until the user pages back (unclear: whether the backend clamps the page). `player.email[0]` is the first letter, shown uppercased.
Called by `users/page.tsx`. `Player` is also imported by `user-actions.tsx` (type only, so no runtime import cycle).

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `maxClients` (google-clients) | 10 | most Google client IDs per game |
| `clientPattern` | `^[A-Za-z0-9._-]+\.apps\.googleusercontent\.com$` | client ID shape |
| client ID length | at most 200 | front end check |
| `minDays` / `maxDays` / `suggestedDays` (guest-cleanup) | 30 / 3650 / 180 | guest idle days range and default |
| guest cleanup `days` 0 | off | guests kept forever |
| token days | 0 to 3650 (0 = never ends) | token lifetime |
| count debounce | 300 ms | idle guest count request delay |
| `searchDelayMs` | 250 | user search debounce |
| `skeletonRows` | 6 | loading rows |
| `edgeGap` | 8 px | menu distance from window edge |
| `passwordBytes` | 12 | random bytes in a generated password |
| password input | 8 to 128 chars | HTML attribute limits |
| email input | at most 254 chars | HTML attribute limit |

Endpoints used (registered in `Ansekai/backend/src/games/routes.cpp`, all `RouteMode::Blocking`): `POST /api/game/auth-method`, `POST /api/game/google-clients`, `POST /api/game/guest-cleanup`, `GET /api/game/idle-guests`, `POST /api/game/tokens`, `GET /api/game/players`, `POST /api/game/player/delete`, `POST /api/game/player/reset-sessions`, `POST /api/game/player/reset-password`, `POST /api/game/player/email`.

## Things that bite

- The front end limits (10 clients, 30..3650 days, password length) are convenience only. The backend must enforce them.
- `google-clients` sends the full list on every change: concurrent edits overwrite each other.
- `SignInMethods` and `GoogleClients` keep their own copy of the data in state, initialized once from props. If you change the data some other way, a `router.refresh()` alone will not update that state.
- Guest cleanup deletes data for good, including saves and files. The warning is shown only when the preview count is known and above 0.
- Guests have no email: the Reset Password and Change Email items are hidden for them, and `playerName` invents a display name. Search is "by email", so guests are likely not found by name (unclear: backend search behavior).
- Change Email needs no code from anybody, it is the word of the owner of the game. A player who still has the mailbox changes the email in the game with the SDK, where the password and the codes prove who asks.
- Token changes apply only to new sign ins. Old tokens keep their old type and end date. `days = 0` means tokens never expire.
- `Player` type is declared in `user-list.tsx` and imported by `user-actions.tsx` as a type. Keep it type only.
- The `<dialog>` is opened by an effect with `showModal()`. The `onClose` handler resets state, so use `modal.current.close()` and not just state to close it.
- Server pages use `Suspense` around async components because they await `params`. Keep that when you add pages.

## How to change it

1. **Add a new sign in method.** Add an entry to `authMethods` in `Ansekai/frontend/src/lib/modules.ts` (id, label, text, `ready`). Make `SignInMethods` read its boolean from `methods` (it builds `active` by hand from the three booleans, so add the new one there and in `SignInMethodsProps`, and in the `authMethods` data from `getGame`). Make the backend `change_auth_method` accept the new id. If it needs its own settings, add a card like `GoogleClients` and show it in `page.tsx`.
2. **Add a new token type.** Add it to `tokenTypes` in `lib/modules.ts` and to the `ModuleToken["type"]` type in `@/lib/auth`. If it uses a public key, add it to the `usesPublicKey` check in `token-settings.tsx`. Backend `change_tokens` must accept it.
3. **Add a user admin action.** In `user-actions.tsx` add a value to `Dialog["kind"]`, an entry in `copy`, a menu button calling `ask("<kind>")`, texts for its error codes in the `words` of `confirm()`, and a branch in `confirm()` posting to a new `/api/game/player/<name>` route (add it in `routes.cpp` next to the other `player/...` routes).
4. **Change the guest cleanup range.** Change `minDays`/`maxDays`/`suggestedDays` in `guest-cleanup.tsx` and the matching backend limits (`change_guest_cleanup`, `idle_guests`).
5. **Add a column to the user list.** Add the field to `Player` in `user-list.tsx`, return it from the backend `player_list`, and render it in the row `<li>`. Style it in `../../game.module.css` (class names like `userRow`, `userMain`, `userSeen`, `status` live there).
