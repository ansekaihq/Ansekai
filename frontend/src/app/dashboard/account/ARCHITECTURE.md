# Architecture: dashboard/account

Detailed per-function notes: [guide/en/frontend-dashboard-account](../../../../../guide/en/frontend-dashboard-account/README.md). Turkish version: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## What it is
The `/dashboard/account` page of the Ansekai panel (Next.js, in `Ansekai/frontend`). A signed-in user manages their own account here: name, picture, email, Telegram link, notifications, connected OAuth apps, plan and spend limit.

## Parts and how they talk
```
page.tsx (server)
  |-- ProfileCard   (client)  -> /api/account/name, /avatar, /avatar/remove
  |-- EmailCard     (client)  -> /api/account/email, /email/code
  |-- TelegramCard  (client)  -> /api/account/telegram (+ /link, /unlink)
  |-- Notifications (shared component, components/notifications)
  |-- ConnectedApps (client)  -> /api/oauth/apps, /apps/revoke
  |     `-- DocsAddress (client): the address /mcp/docs with a copy button, no call
  |-- Plan facts (inline) + link to /dashboard/plans
  `-- SpendLimit    (shared component, components/billing)
account.module.css: styles for all of them
```
The cards do not talk to each other. They only share the page and the CSS module. The `/api/...` calls are proxied to the Ansekai backend (outside this module).

## Main data flows
Page load:
```
GET /dashboard/account
  AccountPage -> Suspense (null fallback) -> Account
    getCurrentUser, then Promise.all(getBilling, getGames, siteOrigin)
    no user -> redirect("/login")
    else render cards with plain props
```
Email change:
```
type email (+password) -> POST /api/account/email
   <- { code: {ticket,email}, current?: {ticket,email} }
type code(s)  -> POST /api/account/email/code { ticket, code, currentTicket?, currentCode? }
   <- { email } -> close(), router.refresh()
```
Avatar:
```
pick file -> square() (canvas, 256x256, webp 0.88) -> POST /api/account/avatar (raw blob)
   <- { user } -> picture updated, router.refresh()
```
Telegram link:
```
POST /link -> { url } -> window opens bot -> poll GET /api/account/telegram every 2 s, up to 10 min
```

## State and where it lives
- Server: user, billing and games are read per request in `Account`. The real data (name, avatar, email, Telegram link, OAuth grants) lives in the backend database.
- Browser memory: React state inside each card (typed values, tickets, `pending`, messages, loaded lists). Nothing is stored in files, localStorage or cookies by this module. The session cookie is handled elsewhere.
- After a save, `router.refresh()` re-reads the server data.

## Threads and locks
None. Browser single thread. Concurrency is limited by `pending`, which disables buttons during a request. TelegramCard polling uses `setTimeout` and is not cancelled on unmount (it stops when linked or after 10 minutes).

## How it fails and recovers
- Network error: the card shows "Can't reach the server. Check your connection." (Profile, Email) or a card-specific text; the user retries.
- Server error codes: mapped by the `problems` objects; unknown codes give a generic message.
- No user: redirect to `/login`.
- Telegram first load fails: the card hides itself (looks like "no bot").
- Connected apps load fails: "Connected apps couldn't load."
- Email `code_expired`: user presses Cancel and starts again.

## Security boundaries
- Trusts: the backend session (cookie) to say who the user is; `page.tsx` only redirects when there is no user.
- Checks in the browser: only comfort checks (input `maxLength`, no empty codes, avatar resize and accepted types). The server must validate again (`invalid_name`, `invalid_avatar`, `avatar_too_large`, ownership of OAuth grants).
- Email change needs codes from the new address (and the current one for accounts without a password) plus the password when there is one. An admin with an authenticator app also types its code (`second`), because the codes of the admin side go to that email.
- The Telegram link URL is opened with `noopener`.
- (unclear: CSRF protection of the POST routes lives in the backend/proxy, not here.)

## Performance limits
- The avatar is cut to 256x256 in the browser before upload.
- Telegram polls every 2000 ms for up to 600000 ms.
- The server page fetches in parallel with `Promise.all`.

## How it is tested
There are no frontend unit tests for these files (unclear: none found by grep). The backend routes they call are covered by e2e scripts: `backend/tests/e2e/accounts.py` (name, avatar, email codes), `backend/tests/e2e/website.py` (email change), `backend/tests/e2e/oauth.py` (`/api/oauth/apps` and revoke).

## How to add / change
- New card: add `my-card.tsx` (client component with `section className={styles.card}`), import it in `page.tsx`, place it in `Account()`, add styles to `account.module.css`.
- New error text: add the backend code to the `problems` object of the right card.
- Avatar size: change `kSide` in `profile-card.tsx` and check the server limit.
- Show more of a connected app (for example `uri`): edit the row in `ConnectedApps`.
- Telegram wait: edit the 600_000 and 2000 numbers in `link()` of `telegram-card.tsx`.
- Keep `router.refresh()` after saves that change header data.
