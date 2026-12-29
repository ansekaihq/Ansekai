# frontend-dashboard-account — part 1: the Account page and its cards

## What this part is
Ansekai is the game backend platform. Its web panel (the "dashboard") is a Next.js app in `Ansekai/frontend`. This part is the `/dashboard/account` page: the place where a signed-in user manages their own account (not a single game). It shows these blocks in order: Profile (name and picture), Email, Telegram, Notifications, Connected apps, Plan and, when billing is on, the spend limit.

The page itself (`page.tsx`) is a server component. It loads the user on the server and passes plain values down. The cards that need clicks, forms or fetch calls are client components (they start with `"use client"`). They talk to the backend through relative `/api/...` URLs (the Next app proxies these to the Ansekai server; the proxy is outside this part). All styling is in `account.module.css` (not in the chunk list, described in one line below).

Word list: "ticket" here means a short-lived opaque token the server gives back after it sent a mail code; the browser must return it together with the typed code. "OAuth app" means a program (for example an AI assistant using the MCP server, MCP being the remote tool protocol Ansekai exposes at `/mcp`) that the account allowed to act for it.

## How it works from start to finish
```
browser GET /dashboard/account
  -> AccountPage (server)  -> Suspense -> Account (async server)
       getCurrentUser, then Promise.all: getBilling, getGames, siteOrigin   (lib/auth, lib/site)
       no user -> redirect("/login")
       renders: ProfileCard, EmailCard, TelegramCard, Notifications box,
                ConnectedApps, Plan facts, SpendLimit (maybe)
client cards then call:
  ProfileCard   POST /api/account/name | /avatar | /avatar/remove
  EmailCard     POST /api/account/email -> POST /api/account/email/code
  TelegramCard  GET /api/account/telegram, POST .../link, POST .../unlink
  ConnectedApps GET /api/oauth/apps, POST /api/oauth/apps/revoke
```
After a successful change, ProfileCard and EmailCard call `router.refresh()` so the server component re-reads the user and the header avatar/name update.

## Files

### `Ansekai/frontend/src/app/dashboard/account/page.tsx` — the server page that assembles the cards
Called by Next's router for the URL `/dashboard/account`. The nav (`dashboard-nav.tsx`) and the avatar link in `dashboard/layout.tsx` point here, and `components/billing/spend-limit.tsx` links to it ("Account limit").

#### `metadata`
Sets the browser tab title to "Account · Ansekai".

#### `Account()` (async, private)
Fetches the current user (`getCurrentUser` from `@/lib/auth`). If there is no user it calls `redirect("/login")`. Only then it fetches billing info and the game list in parallel (`getBilling`, `getGames`), with the address of the site (`siteOrigin`): without an account `getGames` throws. Computes a plan label: "Unlimited" when `user.plan === "unlimited"`, else the name of `ownPlan(user)` (from `@/lib/plans`). Renders:
- `ProfileCard` with email, displayName, avatar.
- `EmailCard` with email and `hasPassword={user.hasPassword !== false}` (so if the field is missing it is treated as "has a password"), and `admin={user.isAdmin}`.
- `TelegramCard` (renders nothing if the server has no bot).
- A Notifications section using the shared `Notifications` component, with `solo` true when the plan is "solo", the email, and `row` layout.
- `ConnectedApps` with `docsAddress`, the address of the site and `/mcp/docs`.
- A Plan section: plan name plus a "Change" link to `/dashboard/plans` (hidden for unlimited), and the game count: just the count when `gameLimit` is null, otherwise "N of limit".
- `SpendLimit` (initial = `billing.overage`) only if `billing.enabled` and the plan is not unlimited.

#### `AccountPage()` (default export)
The page shell: heading "Account", a lead sentence, and `Account` wrapped in `Suspense` with a null fallback (nothing shows while loading).

### `Ansekai/frontend/src/app/dashboard/account/profile-card.tsx` — name and picture
Lets the user change the display name and the avatar. Used only by `page.tsx`.

#### `kSide` (constant, 256)
Side in pixels of the square avatar. The comment says the server keeps no more than this.

#### `problems` (constant)
Maps server error codes to messages: `invalid_name` ("1 to 80 letters"), `invalid_avatar`, `avatar_too_large`. Unknown codes fall back to "Couldn't save that. Try again."

#### `square(file)` (private, async)
Turns a picked image into a 256x256 Blob. Steps: `createImageBitmap(file)`, take the biggest centered square (`side = min(width, height)`), draw it scaled onto a canvas, close the bitmap, then `canvas.toBlob(..., "image/webp", 0.88)`. The comment says WebP where the browser can and PNG where it cannot (browsers fall back to PNG when WebP encoding is unsupported). Rejects with "no picture" if `toBlob` gives null. Example: a 1000x600 photo gives the middle 600x600 area shrunk to 256x256. `createImageBitmap` throws for a non-image file; the caller catches that.

#### `ProfileCard({ email, displayName, avatar })`
State: `name` (input text), `saved` (last saved name), `picture` (avatar URL or null), `pending` ("name", "picture" or null; blocks all buttons while set), `message` (text plus problem flag), and a `picker` ref to a hidden file input.

- `send(kind, path, init, done)`: the shared POST helper. Sets pending, clears the message, POSTs, parses JSON (empty object if the body is not JSON). On `ok` with `body.user` it calls `done(user)`, shows "Saved." and `router.refresh()`. Otherwise it shows the mapped error. A network exception shows "Can't reach the server. Check your connection." Always clears pending at the end.
- `pick(file)`: ignores an empty pick; runs `square`; if that fails shows the `invalid_avatar` text; else POSTs the blob to `/api/account/avatar` with the blob's MIME type as Content-Type and updates `picture` from the returned user.
- The remove button POSTs to `/api/account/avatar/remove` with an empty init and sets `picture` from the answer (so null).
- The name form POSTs JSON `{ displayName }` to `/api/account/name`, and on success updates both `name` and `saved` with the server's version (the server may trim or change it).
- The save button is disabled while pending, when the trimmed name equals `saved`, or when it is empty. Input has `maxLength` 80.
- With no picture, the avatar circle shows `initials(saved, email)` from `@/lib/initials` (two letters from the name, else from the email). The `<img>` uses a plain tag on purpose (eslint rule disabled with a comment: the picture sits behind the account cookie, so there is nothing to optimize).
- The hidden input accepts `image/png,image/jpeg,image/webp`. Note the input is not reset after a pick, so choosing the very same file again may not fire `onChange` (unclear: browser behavior, not verified).

### `Ansekai/frontend/src/app/dashboard/account/email-card.tsx` — change the email with codes
A two-step flow. Step 1: type the new email (and the password if the account has one) and ask for a code. Step 2: type the code mailed to the new address (and, for accounts without a password, also the code mailed to the current address). Only then is the email changed, so nobody can move an account to an address they do not own.

#### `problems` (constant)
Error code to message map: `invalid_email`, `email_taken`, `too_many_codes`, `wrong_code`, `code_expired`, `rate_limited`, `password_required`, `wrong_password`, `too_many_logins`, `too_many_tries`, `current_code_required`. Unknown codes give "Couldn't do that. Try again."

#### `EmailCard({ email, hasPassword, admin })`
State: `current` (shown email), `editing`, `typed` (new email), `password`, `second` (six digits of the authenticator app), `ticket` (an object `{ticket, email}` for the new address), `oldTicket` (same shape for the current address, only when the server asks for it; the form sends `ticket.ticket` and `oldTicket.ticket` back), `code`, `currentCode`, `pending`, `message`.

- `post(path, body)`: sets pending, clears the message, POSTs JSON, reads `{error, email, code, current}`. On a non-ok response sets the mapped problem message. Returns the answer on success, `null` on failure or network error (network error message: "Can't reach the server. Check your connection."). Clears pending in both paths.
- `close()`: leaves edit mode and wipes ticket, old ticket, typed email, password and both codes.
- View 1 (not editing): shows the current email and a "Change" button.
- View 2 (editing, no ticket yet): form. Submit POSTs to `/api/account/email` with `{ email, password }` when `hasPassword`, else `{ email }`. An admin (`admin`) also has a field for the code of the authenticator app, sent as `second`: the codes of the admin side go to this email. The field empties after each try, a code of the app works once. If the answer has `code`, it stores it as `ticket`, stores `answer.current` as `oldTicket` (or null), and clears the password. Two button layouts: with a password the submit button is under the password field and is disabled until email and password are filled; without a password the button is next to the email field and a hint says a code goes to both the new and the current email. "Cancel" calls `close`.
- View 3 (ticket present): form. The codes go out as they were typed, the inputs have `autoCapitalize="characters"` and no spell check. Submit POSTs `/api/account/email/code` with `{ ticket, code }`, plus `{ currentTicket, currentCode }` when `oldTicket` exists. On an answer with `email` it sets `current`, calls `close()`, shows "Your email is changed." and `router.refresh()`. The Confirm button is disabled while pending, with an empty code, or when an old ticket exists and the current code is empty.
- Messages use `role="alert"` for problems and `role="status"` otherwise.
- Edge: the Confirm step's error (for example `wrong_code`) keeps the forms open so the user can retry; `code_expired` means start again via Cancel.

### `Ansekai/frontend/src/app/dashboard/account/telegram-card.tsx` — link the account to Telegram
Telegram is an optional notification channel. The card lets the user link or unlink it. It is hidden if the server has no bot.

#### `Telegram` (type)
`{ available, linked, username, linkedAt }` as returned by `GET /api/account/telegram`.

#### `TelegramCard()`
State: `state` (null until loaded or on a failed load), `pending`, `problem` (shown in a red line under the row when the link request fails).

- `load` (useCallback): GET `/api/account/telegram` with `cache: "no-store"`; sets state to the body or null on failure; returns the body.
- Effect: loads once through `setTimeout(..., 0)` and clears the timer on unmount.
- `link()`: sets pending, POSTs `{}` to `/api/account/telegram/link`. If the response is not ok or has no `url`, shows "Telegram can't be reached right now. Try again in a moment." Otherwise opens the URL (the bot with a one-time code) in a new tab with `noopener`, then polls: `look()` calls `load()` every 2000 ms until `linked` is true or more than 600000 ms (ten minutes, the code lifetime per the comment) passed, then clears pending.
- `unlink()`: sets pending, POSTs `{}` to `/api/account/telegram/unlink`, reloads state, clears pending. Errors are swallowed (the reload shows the truth).
- Render: returns null if `!state?.available` (this also hides the card when the first load failed). Shows "@username", "Linked" (linked, no username) or "Not linked", a button for Unlink or "Link Telegram" ("Waiting for Telegram..." while pending), and a hint to press Start in the opened chat.
- Trap: polling is not cancelled when the component unmounts; it keeps going up to ten minutes.

### `Ansekai/frontend/src/app/dashboard/account/connected-apps.tsx` — OAuth apps the account allowed
Lists programs the user allowed through OAuth (Ansekai has its own OAuth 2.1 server; the MCP server is the first client), what each may do, and lets the user disconnect them.

#### `App` (type)
`client` (client id), `name`, `uri`, `logo` (what the program sent at registration, mostly empty), `scopes` (string list), `games` (list of `{id, name}` or null meaning every game), `createdAt`, `lastUsedAt` (or null).

#### `ConnectedApps({ docsAddress })`
State: `apps` (null while loading), `removing` (client id being removed), `error`.
- Effect on mount: GET `/api/oauth/apps`; on non-ok or exception sets "Connected apps couldn't load." On success sets `apps` from `answer.apps`.
- `remove(app)`: POSTs JSON `{ client }` to `/api/oauth/apps/revoke`. On ok removes the app from the local list; else shows "<name> couldn't be disconnected, try again." Clears `removing`.
- Render: "Loading..." while null and no error; an empty text when the list is empty; otherwise a row per app with `AppMark` (small), the name, the games (names joined by comma, "No games" if the list is empty, "Every game" if null) and scopes, last-used time via `toLocaleString()` or "Not used yet", and a Disconnect button (text "Disconnecting..." and disabled while removing).
- `uri` is read into the type but not shown (unclear: no use in this file).
- Below the list, always: `DocsAddress` with the address it got.

### `Ansekai/frontend/src/app/dashboard/account/docs-address.tsx` — the docs for an AI assistant
One line in the card of the connected apps. The docs have an MCP server of their own that needs no account ([backend-mcp](../backend-mcp/part-1.md#response-handle_docsconst-request-request)), so an assistant that uses it never appears in the list.

#### `DocsAddress({ address })`
Shows the address and a button that copies it. For two and a half seconds the button says "Copied", or "Couldn't copy" when the browser refused it.

### `Ansekai/frontend/src/app/dashboard/account/account.module.css` — styles (not in the chunk, one line)
CSS module for all cards: page, lead, stack, card, facts list, profile/avatar, inline forms and fields, buttons (`primary`, `quiet`, `link`), rows, `problem`/`note` messages and the apps list.

## Settings, constants and limits
| Name | Value | Meaning |
|---|---|---|
| `kSide` | 256 | Avatar square side in pixels |
| avatar quality | 0.88, `image/webp` | Encoding passed to `toBlob` |
| display name `maxLength` | 80 | Input limit (server error text: 1 to 80 letters) |
| password `maxLength` | 128 | Limit on the password input in EmailCard |
| Telegram poll interval | 2000 ms | How often `look()` reloads state |
| Telegram poll timeout | 600000 ms | Stops waiting after ten minutes |
| accepted pictures | PNG, JPEG, WebP | `accept` of the hidden file input |

## Things that bite
- Server error codes are matched by string in `problems` maps. A new backend code shows only the generic message until the map is extended.
- `hasPassword` decides the whole email flow. Accounts without a password (for example signed in only with Google) need a code from the current email too; the server answers with `current`, and the form then requires it.
- Codes are sent as they were typed, the server reads small letters, spaces and dashes; the ticket must be sent back unchanged.
- `router.refresh()` is what updates server-rendered data (header name, avatar). Do not remove it after saves.
- TelegramCard hides itself when its first load fails, so a network hiccup looks the same as "no bot configured".
- `page.tsx` redirects to `/login` when there is no user; the cards are never rendered unauthenticated.
- The avatar is resized in the browser; the server must still validate it (it returns `invalid_avatar` and `avatar_too_large`).

## How to change it
- Add a new card: create `my-card.tsx` here (client component with `section className={styles.card}`), import it in `page.tsx` and place it inside `Account()`; add styles to `account.module.css`.
- Add a new error message to Email or Profile: add the backend code to the `problems` object of the matching card.
- Change the avatar size: change `kSide` in `profile-card.tsx` and check the server's limit for avatars (in the backend, outside this part).
- Show more about a connected app (for example its `uri`): edit the row in `ConnectedApps` in `connected-apps.tsx`; the data is already in the `App` type.
- Change the Telegram wait time: edit the 600_000 and 2000 numbers in `link()` of `telegram-card.tsx`; keep it in step with the server's code lifetime.
