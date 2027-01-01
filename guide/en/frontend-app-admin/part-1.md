# frontend-app-admin — part 1: the admin panel and its setup cards

## What this part is

Ansekai is a backend for games. It has a website with a hidden admin area. This module is the admin area of the website. It is written in React (Next.js, "use client" components). The folder is `Ansekai/frontend/src/app/[admin]`. The `[admin]` name is a dynamic route segment: the real URL prefix is a secret "admin path" chosen at setup (called `adminPath` in the code). Every request the admin screens make carries that path in the header `X-Ansekai-Admin`, so the server can check that the caller knows the hidden path.

This part (chunk 0) has twelve files: the big shell `admin-panel.tsx` that draws the side menu and all tabs, ten smaller "cards" that the shell shows, and one helper (`video-file.ts`). The cards: alerts, admin email, the videos behind the headline of the landing, legal data, metrics graphs, payments, rollout (release roll-out to nodes), servers (join codes, databases, the login of ScyllaDB), second-factor security and the second-step gate. The remaining files of the folder (docs editor, incidents, operations, revenue, pre-registrations, plan requests, game picker, CSS, `page.tsx` files) are in part 2. How the admin side is opened, how a critical change asks for its codes and the page Plans are in [part 3](part-3.md).

Project words used here. **main** = the one server that owns the accounts and settings. **node** = an extra server that joins the network of the main and runs game rooms. **network** / **member** = the main plus its nodes; every server is a "member". **room** = one running match of a game. **Paddle** = the payment company the site sells plans through. **landing** = the public front page of the site. **plan** = a subscription level (solo is free; the others are paid, for example studio). **Tsunagi** = the io_uring network engine under the servers. This part only talks to HTTP routes under `/api/admin/...`; it never touches Tsunagi directly.

## How it works from start to finish

```
browser opens /<adminPath>/<tab>
   |
   v
<tab>/page.tsx -> AdminPage (server component, part 3) loads AdminState (and NetworkState for "network")
   |   locked -> UnlockScreen (part 3), no second step yet -> SecondStepGate
   v
<AdminPanel state tab network>            admin-panel.tsx, inside AdminCalls and PlansContext (part 3)
   |-- side menu (SideMenu) -> links to every tab
   |-- tab "site"    : switches + docs URL + heartbeat URL  -> POST /api/admin/settings
   |-- tab "setup"   : AdminEmail, AdminSecurity, AdminAlerts, AdminPayments, AdminLegal,
   |                   then language/access/region/name card -> POST /api/admin/setup
   |-- tab "landing" : AdminHero (videos behind the headline)  -> POST /api/admin/hero/upload, /api/admin/hero
   |                   section editor (Field tree)            -> POST /api/admin/content
   |-- tab "network" : Network (AddServer, transport, members + DatabasePills, ServerUseCard, shared keys, ScyllaLogin) + AdminRollout
   |-- tab "users"   : Users (list, hold, gift, cancel plan)
   |-- tab "plans"   : Plans (part 3)
   |-- tab "observe" : Observe (numbers, polled every 5 s)
   |-- tab "stats"   : AdminMetrics (graphs, polled every 60 s)
   |-- other tabs    : components from part 2
```

Each card reads its own data when it appears (in a `useEffect`) and keeps it in `useState`. Every request goes through `useAdmin()` of `admin-calls.tsx` ([part 3](part-3.md#admin-callstsx--every-change-of-the-admin-side)), which adds the path and asks for the codes when the server wants them. Secrets (Telegram token, Discord webhook, payment keys) are only written, never shown back. The server answers with the new state, and the card replaces its own copy with it.

The common pattern in all cards: `const admin = useAdmin()`, a read is `await admin.get(path)` and a change `await admin.post(path, body)`. Both carry the header `X-Ansekai-Admin`, are never cached and never throw: `ok` says whether it worked, status 0 that nobody answered, and `cancelled` that the admin closed the question for the codes, then the card says nothing. A card that has no data yet, or got none, shows `WaitingCard` instead of staying away. A status line with `role="status"` (or `role="alert"` for problems) lets screen readers hear the result, `Said` of `forms.tsx` draws it.

The text of every label comes from the dictionary `dictionaries[language].admin` (file `@/lib/i18n`), passed in as `words`. Every card has `type Words = (typeof dictionaries)["en"]["admin"]`. Languages are en and tr.

## Files

### `Ansekai/frontend/src/app/[admin]/admin-alerts.tsx` — where server problems are sent (email, Telegram, Discord)

A form card. The main watches the servers and finds "problems" (for example a dead node). This card chooses where a problem is told: the email of the admins, a Telegram chat, a Discord channel. It lists the current problems at the top. Secrets are write-only: the inputs are `type="password"`, they start empty, and an empty field means "keep what is stored".

Rendered by `AdminPanel` in the "setup" tab.

#### `type Words`
Alias of the English admin dictionary type.

#### `type Alerts`
Shape the server returns: `email` (bool, email alerts on), `telegram` (bool, a Telegram token is stored), `telegramChat` (string, chat id, shown in full), `discord` (bool, a webhook is stored), `problems` (list of `{ title, detail }`).

#### `AdminAlerts({ words })`
The component. State: `alerts` (last server answer, null until loaded), `missing` (the load failed), `email` (a `SwitchRow`), `token`, `chat`, `webhook` (inputs), `status` (text beside the buttons), `problem` (is the status an error), `arrived` (what came of the last test). Until `alerts` loaded it draws a `WaitingCard`, which says so when the load failed.
- On mount (`useEffect`, depends on `admin`): `GET /api/admin/alerts`. On success it fills `alerts`, the `email` switch and the `chat` input.
- `change(body)` (inner helper): posts to `/api/admin/alerts`, a critical change. On success it stores the answer and shows "saved". On failure it maps the server error code to a text: `invalid_telegram_token`, `invalid_telegram_chat`, `invalid_discord_webhook`, otherwise a generic "failed", and marks `problem`. A closed question says nothing. Returns whether it worked; what was typed stays when it didn't.
- `save(event)`: form submit. Builds `{ email, telegramChat }`, adds `telegramToken` only if the token input is not empty, adds `discordWebhook` only if the webhook input is not empty, and clears the two secret inputs after a success.
- `removeButton(field)`: a small button that sends `{ [field]: "" }` (an empty string is the way to delete a secret) for `telegramToken` or `discordWebhook`.
- `test()`: POST `/api/admin/alerts/test` with `{}`. The server answers `sent: { email, telegram, discord }` booleans. The card shows a `Tag` for each channel that says whether it arrived. If nothing is configured it shows the "none" text.
The remove buttons appear only while a secret is stored (`alerts.telegram` / `alerts.discord`). Edge case: the placeholder of the secret inputs says "set" when a secret exists.

### `Ansekai/frontend/src/app/[admin]/admin-email.tsx` — the admin's own email, changed with a mailed code

Two exports. The first card changes the admin's email in two steps (type new email, password and the code of the app, then type the code of 8 letters and digits that was mailed). The second is the same card on every other tab while the admin has no email at all (older setups created the admin without one): critical changes are confirmed by mail, so nothing of them works before.

#### `type Words`
English admin dictionary type.

#### `useAdminEmail()`, `EmailCard({ words, language, email, onChanged })` (private)
The hook asks `GET /api/auth/me` once and returns `email` (`null` = not known yet, `""` = none), `failed` and `setEmail`. `EmailCard` is the card itself. It uses `dictionaries[language].setup.errors` to turn server error codes into texts (the same table the setup wizard uses). State: `typed` (new email), `password`, `secondStep` (is there an authenticator app, from `GET /api/admin/second-factor`), `second` (its six digits), `ticket` (opaque id the server gives after step one; while it is set, the code form is shown), `code`, `pending`, `message`.
- `post(path, body)`: sets `pending`, clears the message and sends with `admin.post`. A failure shows `errors[error]` or the generic failed text and returns `null`. On success returns the parsed answer.
- `send(event)`: step one. POST `/api/account/email` with `{ email: typed, password, second }`, `second` only with an app. The password is required so a stolen session alone cannot move the account to another inbox, the app because the codes of the admin side go to this inbox. On `answer.code` it keeps `answer.code.ticket`, clears password and code, and shows "code sent to {email}".
- `confirm(event)`: step two. POST `/api/account/email/code` with `{ ticket, code }`, the code as it was typed: the server takes small letters, spaces and a dash too. On `answer.email` it tells `onChanged`, drops the ticket and shows "saved". The server locks the admin side with it, so the next change asks to open it again.
The code input: `autoComplete="one-time-code"`, `autoCapitalize="characters"`, no spell check, pattern `[0-9A-Za-z \-]{8,10}`, `maxLength` 10. The email input has `maxLength` 254, the password 128.

#### `AdminEmail({ words, language })`, `AdminEmailMissing({ words, language })`
The first one stands in the "setup" tab, with a `WaitingCard` until the email is known. The second one shows the `EmailCard` only if the call succeeded and the user has no email. It stays after one was saved, to say that it worked. `AdminPanel` draws it on every tab except "setup". If `/api/auth/me` fails it stays hidden.

### `Ansekai/frontend/src/app/[admin]/admin-hero.tsx`: the videos behind the headline of the landing

A card on top of the landing tab. It shows every scene of the first screen, the ones that come with the site and the ones the admin added. The admin sets which are shown, in which order they come, whether the next one follows the order or is random, and adds new ones. What a scene is and how a visitor gets one is in `lib/hero.ts` ([lib, part 1](../frontend-lib/part-1.md)). Styles: `admin-hero.module.css` and `admin.module.css`.

Two things are saved on their own: the files go to the server when a video is added to the list, the list goes when the admin presses save. Before that no visitor sees anything of it.

#### `type Words`, `type Draft`, `emptyDraft`, `mostScenes`, `blankId`
`Draft` is a video that isn't in the list yet: `wide` and `tall` (a `ReadVideo` or null), `words` (light or dark), `focus` and `alt` in both languages. `mostScenes` is 20, the server takes no more. `blankId` stands for files that are still in this browser, so that `sceneToShow` can draw a draft.

#### `Preview({ scene, words, content })`
The headline and the text of the landing over the picture of the scene, on a computer and on a phone, in the places and colors a visitor sees. Without an upright video the phone shows a part of the wide picture. `content` is the hero section of the language that is being edited.

#### `Settings({ scene, words, tall, onChange })`
What can be set for an added scene: what it shows in English and in Turkish (300 letters each, read out for people who can't see the video), light or dark words, and what stays in sight on a phone (0 to 100 percent from the left). The last one is only there without an upright video.

#### `PickVideo({ label, video, tall, words, onPick, onProblem })`
A button with a hidden file input (`video/mp4`, `video/webm`). It gives the file to `readVideo` and then shows its name, its size in pixels and in MB. `onProblem` gets the name of what is wrong with a file.

#### `AdminHero({ words, language, content })`
State: `order` (`turn` or `random`), `scenes` (null until loaded), `open` (the scene whose settings are shown), `draft`, `sent` (percent of the files on their way), `changed`, `saving`, `problem`, `saved`, `removing` (the scene that waits for the confirm dialog) and `fresh`: pictures of scenes that were only just added, taken from this browser, since the server gives them to nobody before the list is saved.

- Load: `GET /api/admin/hero`, then `savedScenes(hero)` of `lib/hero.ts`, which adds the scenes of the site that are not in the saved list.
- `change(next)`, `patch(id, part)`, `move(index, by)`: change the list on the screen and mark it as not saved.
- `insert()`: needs a text in one of the two languages. It sends the files one after the other with `useAdmin().upload` to `POST /api/admin/hero/upload?kind=picture|video` as `application/octet-stream`, pictures before their videos, and shows the percent of all bytes. The new scene gets the id of its picture as its own, that is a name nobody else has. It stands at the end of the list, shown.
- `save()`: `POST /api/admin/hero` with `{ order, scenes }`; the answer replaces the list.
- Render: head with the save button, a status line, the switch between in order and random, the list, and the form for a new video. A row has a small picture, the name (or what it shows), whether it comes with the site or was added, buttons up and down, edit, and a switch (`role="switch"`) for whether it is shown. An open row shows the `Preview`; an added one also has its `Settings` and a delete button with a `ConfirmDialog`.
- The last scene that is shown can't be hidden or deleted, the card says so instead (`nothing_shown`). The server refuses such a list too.
- A deleted scene is gone from the list at once and its files go when the list is saved. The scenes of the site can be hidden, not deleted.
- Errors: the words of the server and of `readVideo` are keys of `words.hero.errors`; an unknown one shows `words.failed`.

#### `Chevron({ down })`
The small arrow of the two move buttons.

### `Ansekai/frontend/src/app/[admin]/admin-legal.tsx` — who sells through this site

A form with four fields that name the seller: name, address, country, email. The terms, privacy and refund pages use them, and Paddle checks them before it allows selling. Below the fields are links (new tab) to the legal pages from `legalPaths` of `@/lib/legal`.

#### `type Words`
English admin dictionary type.

#### `AdminLegal({ words, initial })`
`initial` is the `Legal` object the server page loaded (`state.legal ?? {}`). State: `legal` (copy being edited), `status` (`""`, `saving`, `saved`, `failed`).
- `save(event)`: POST `/api/admin/legal` with the whole `legal` object as JSON, a critical change. Sets `saved` if the answer is ok, otherwise `failed`, and nothing after a closed question. It does not replace `legal` with the server answer.
- `field(key, label, hint, max, type)` (inner render helper): one labeled input, the address is a `<textarea>` of its own. The value is `legal[key] ?? ""`, `maxLength` is `max`. Limits: name 200, address 500, country 80, email 254 (`type="email"`).
Save button is disabled while saving. Only the HTML length limits stop long text; validation beyond that is on the server (unclear: the exact server rules are not in this file).

### `Ansekai/frontend/src/app/[admin]/admin-metrics.tsx` — graphs of one server

The "stats" tab. It shows six summary tiles and thirteen line charts for one server of the network. The data is one point per minute for two days and one point per hour for three months (the comment in the file; the server decides, the file only reads `series.resolution`).

#### `type Words`
English admin dictionary type.

#### `kRanges`
`["1h","24h","7d","30d","90d"]`, the buttons of the range selector. Type `MetricRange` comes from `@/lib/metrics`.

#### `AdminMetrics({ words, language })`
State: `range` (default `24h`), `node` (`""` means "this server"), `nodes` (names for the picker), `series` (`MetricSeries`: `points`, `span` seconds, `resolution` seconds), `failed`.
- Effect (depends on `admin`, `range`, `node`): `GET /api/admin/metrics?range=..&node=..`. The answer is `{ node, nodes, series }`. It reloads every 60 000 ms with `setInterval`. A local `active` flag stops late answers from setting state after the effect is cleaned up. Errors set `failed`, a success clears it.
- Helpers computed in render: `amount = count(language)` (number formatter), `per` (words "per hour" if `resolution >= 3600`, else "per minute"), `sum(key)`, `peak(key)` over all points, `last` (the newest point).
- `tiles`: Requests (sum, plus error percentage), p95 latency (latest, plus max), Connections (latest, max), Rooms (latest, plus room players), CPU (latest, max), Memory (latest, plus disk percent). Before the first answer the value shows "–".
- `chart(title, lines, format)`: inner helper returning a `MetricChart`. It passes `span` and `resolution` converted to milliseconds (defaults 86 400 s and 60 s), the language, and the "empty" text.
The thirteen charts, with their point keys: requests (`requests`, `errors`), latency (`p50`, `p95`, `p99`), connections, rooms (`rooms`, `roomPlayers`), room traffic (`roomSent`, `roomReceived`; formatted with `bytes`), late ticks (`lateTicks`), tick time (`tickP95`), CPU (`cpu`), memory (`memory`), queries (`queries`, `queryFailed`), query time (`queryMs`), runs (`runs`, `runErrors`), disk (`disk`). "Tick" is one step of a room's game loop; a late tick is one that ran past its time. "Runs" are plugin runs (unclear: this file does not say what a run is; the dictionary key is `metricsRuns`).
The node picker (`Select`) appears only when `nodes.length > 1`. The first node of the list gets value `""` (this server), the others use their name. `slot` on each line picks the colour slot (1, 2, 3 or "one").

### `Ansekai/frontend/src/app/[admin]/admin-panel.tsx` — the shell of the whole admin area

The biggest file. It defines `AdminPanel` (exported, used by every `page.tsx` in the folder) and five private pieces: `AccountActions` (the right-click menu), `Field` (generic editor for landing content), `Network` (network tab), `Users` (users tab) and `Observe` (observe tab). It also holds the landing-content editor inline.

Imports worth noting: CSS modules `admin.module.css` (`styles`), `../dashboard/dashboard.module.css` (`panel`, the page frame shared with the player dashboard) and `../dashboard/games/[gameId]/game.module.css` (`game`, reused for lists, stats, pager and row menus). It reuses `DashboardNav`, `SignOutButton`, `Logo`, `SideMenu`, `Segmented`, `SwitchRow`, `ConfirmDialog`, `MoreIcon`, `Arrow`.

#### `type Tab`
Union of the fifteen tabs: setup, site, landing, docs, network, users, plans, pre-registrations, plan-requests, mail, jams, incidents, operations, observe, stats. Each `page.tsx` passes its own value.

#### `type Observed`
Shape of `/api/admin/observe`: `server` (name, role, region, software version, `format`, uptime seconds), `games` (counts: active, pending, deleted, purged, held, homeNotTold), `accounts` (total, suspended, banned), `scylla` (enabled, connected, lastShared; ScyllaDB is the replicated database for usage and logs), `members` (each with name, role, region, self, status, software, games, and for other servers optional `calls`: total, failed, averageMs, inFlight, leftAlone, lastFailure). `format` is the version number of the data format; "home" in `homeNotTold` is the node that is the home of a game (unclear: this file does not define "home"; the label is `notTold`).

#### `type Account`
One row of the users list: id, email, displayName, username, plan, isAdmin, createdAt, status (`active|suspended|banned`), statusUntil (ISO or null = for good), statusReason, games, deletedGames, `gift` (`{plan, endsAt}` or null).

#### `type AccountMenu`
`{ account, x, y }`: which account the context menu is for and where the pointer was.

#### `menuEdge` = 8
Pixels of margin that keep the context menu inside the window.

#### `AccountActions({ menu, words, onClose, onGift, onCancelPlan, onHold, onLift })`
The right-click / "more" menu of a user row. Position: `useLayoutEffect` measures the box, clamps `left`/`top` between `menuEdge` and the window size minus the box, and focuses the first button. Closing: `useEffect` adds window listeners for `pointerdown` (outside the box), `scroll` (capture), `resize` and `Escape`; they are removed on cleanup. Items: Gift plan (always); Cancel plan (only if `account.plan !== "solo"`, red); Copy id (`navigator.clipboard.writeText`, errors swallowed); Suspend and Ban (only if the account is not admin and is active); Lift (only if the account is held, meaning status is not `active`). Every click calls `onClose()` first, then the action. An admin can never be suspended or banned from this menu.

#### `type UserPage`
`{ users, total, perPage, cameFrom?, stats? }`, the answer of `/api/admin/users`. `cameFrom`: the labels of links with the most accounts, `{ from, accounts }`. `stats`: accounts, held, newThisWeek, games.

#### `holdDays` = `[1, 7, 30, null]`
Choices for how long a hold lasts; `null` means for good.

#### `previewOf(value)`
Returns the first non-empty text inside a section (string itself; first element of an array; first non-empty value of an object, depth first). Used to show a one-line preview on a closed landing section. Returns `""` if none. Note: a boolean returns `""`, and `null` is not expected by the type (an object branch is entered for non-string, non-array values).

#### `type Words`, `type Json`
`Words` is `Dictionary["admin"]`. `Json` is `string | boolean | Json[] | {[key]: Json}`: the shape of landing content, which the editor treats as a generic tree.

#### `labelOf(words, key)`
Label for a field name: `words.fields[key]` if present, else the key split at capitals and capitalised (`heroTitle` becomes "Hero Title").

#### `blank(sample)`
Makes an empty copy of a value with the same shape: strings become `""`, booleans stay, arrays become `[]`, objects are copied key by key recursively. Used when the admin presses "+ add" on a list: the new row copies the shape of the first row.

#### `Field({ name, value, words, onChange })`
Recursive editor. A boolean draws nothing (visibility is handled by the section switch), and neither does the list `plans`: the cards of the plans have a part of their own (`PlanCards`, [part 3](part-3.md#plan-cardstsx--the-words-on-the-cards-of-the-landing)). A string draws an `<input>`, or a `<textarea rows=3>` with the `wide` style if longer than 70 characters or containing a newline. An array named `games` draws `GamePicker` (part 2): the landing's game list must come from this server's real games, not free text. Any other array draws a fieldset where each item has its own `Field` and a "×" remove button, plus "+ add". An object draws a group, one `Field` per key. All changes are immutable: a new array/object is built and passed to `onChange`. Edge case: a list whose first item is missing uses `""` as the sample, so a new row is a string.

#### `Network({ network, words, language })`
The "network" tab. State: `network` (copy of server state, refreshed), `now`, `note`, `asking` (which confirm dialog is open: remove, forget, end, renew, games), `switching` (the server whose switch for new games is on its way), and `databases` with `again` from `useDatabases`.
- Effect: every 3000 ms `GET /api/admin/network` (gossip changes every second, so it asks every few seconds). On success it replaces `network` and `now`; on error it keeps the last answer.
- `ago(time)`: relative time ("3 minutes ago") via `Intl.RelativeTimeFormat`, seconds below 60, minutes below 3600, else hours.
- `endUpdate(name, deadline)`: POST `/api/admin/network/update` `{ name, deadline }`. A node that is updating tells its rooms to end by a deadline; the admin can only move the deadline closer (comment in code). Two buttons use it: "end in an hour" (deadline = now + 3 600 000 ms, shown only if the current deadline is more than one hour away) and "end now" (confirmed, deadline = now). Failure sets a note.
- `remove(name, forget)`: POST `/api/admin/network/remove` `{ name, forget }`. "Remove" takes a node out for good: it never returns under its name and the others get new keys it never sees. "Forget" does the same but keeps the name free for a fresh install. Both are critical, like everything here but taking back a join code. On success the member is dropped from the local list and a note says forgotten / removed / removed with N games. If the server answers `member_has_games` a note says how many games block a forget. Other failures: generic failed note.
- `pickTransport(transport)`: optimistic update. It sets the new value, POSTs `/api/admin/network/transport` `{ transport }`, and puts the old value back on any error, with a failed note, or without one when the admin closed the question. Transports: `tcp`, `quic`, `http`; they say how members call each other (the main picks, nodes follow). Each radio button also shows call counts, average time (`average(micros)` formats µs or ms) and fallbacks (`fellBack`) when `network.transports` has numbers.
- `takeGames(name, takes)`: POST `/api/admin/network/games` `{ name, takes }`, critical. The switch of a server at the end of its row: on goes at once, off asks first. `stopPoints(name)` makes the lines of that dialog: the games that live there go on, and where new games of the region open then, on which servers or nowhere.
- `average(micros)`: `"1.5 ms"` for 1000 µs or more, otherwise `"N µs"`.
- `renew()`: POST `/api/admin/network/renew`, after a confirm dialog: every server gets a new gossip key and a new key for releases. Shows a note, `words.renewed` or the generic failed one.
- Render: `<AddServer>`, transport card, a "behind" banner when `network.format < network.newestFormat` listing members whose `protocol[1]` is older, a banner when no server takes new games, the members list (region, how many games live there, "this server", joined date, software version, last heard, `<DatabasePills>`, dead problem label, unsigned warning, update info, status badge, role badge, buttons end hour / end now / forget / remove; forget and remove are hidden for the server itself; a line when no server of its region takes new games; and the switch), `<ServerUseCard>`, the card of the shared keys (only with more than one member), `<ScyllaLogin>`, then `<AdminRollout>`, then the `ConfirmDialog` for the pending `asking`.
Gotcha: a join code is only in the answer that made it (`AddServer`); the 3-second refresh brings the list of open codes, never a code.

#### `Users({ words, language })`
The "users" tab: four stat tiles, a search box, the links accounts came with (a press lists the ones of a link), a paged list, and two dialogs (hold and gift).
- State: `search`, `page`, `list`, `version` (a counter that, when changed, makes the list reload), `holding`, `days` (default 7), `reason`, `failed`, `cancelFailed`, `gifting`, `giftPlanId` (the next plan above the one of the account), `giftAmount` (1), `giftUnit` (`month`/`year`), `giftProblem`, `menu`, and two `<dialog>` refs.
- `openMenu(event, account)`: stops the default browser menu and opens `AccountActions` at the pointer. Used by right click on a row and by the "more" button.
- Effect (depends on `admin, search, page, version`): after a 200 ms debounce, `GET /api/admin/users?search=..&page=..`; an `AbortController` cancels the older request on every change.
- `change(account, status, holdFor, why)`: POST `/api/admin/users/hold` `{ userId, status, days, reason }`. Used to suspend, ban (with days or `null` for good) and to lift (`active`, `null`, `""`). On success it closes the dialog and bumps `version`.
- `giftPlan(account)`: POST `/api/admin/users/gift` `{ userId, plan, months }` where months = amount times 12 if unit is year. Error `not_above` shows "gift must be above the current plan"; anything else shows a generic gift failure. A gift ends by itself.
- `cancelPlan(account)`: asks `window.confirm`, (its text names the account by `displayName`, or the email if there is no name), then POST `/api/admin/users/cancel-plan` `{ userId }`. The comment says: gifts end, a subscription is canceled at once, games above the free plan are stopped. Sets `cancelFailed` on failure and bumps `version` (even after failure, to re-read), a closed question changes nothing.
- `startGift(account)`: resets the gift form and opens the dialog with `showModal()`.
- `startHold(account, status)`: resets the hold form (suspend defaults to 7 days, ban defaults to for good) and opens its dialog.
- Derived: `pages`, `first`, `last` for the "shown X to Y of Z" line.
- Row: avatar colour from `toneOf(name)`, name, admin tag, email or username, joined date, gift end note, hold note (until date or for good, plus the reason), game count (tooltip with deleted games), plan name from `usePlans()`, status pill, menu button. The plan of a gift is a `PlanChoice` over `useGivable()`: every paid plan that isn't deleted, sold or not. Amount is clamped to 1..120 months or 1..10 years. Reason input `maxLength` 300.

#### `Observe({ words, language })`
The "observe" tab: read-only numbers. `GET /api/admin/observe` immediately and every 5000 ms (with an `active` flag). Returns `null` until the first answer. Cards: this server (version, role, region, uptime as "N min" or "H h M min", data format), games counts, accounts counts, Scylla (connected or not, last shared time, or "off"). Then a members list with region, games count, version, and for other servers: calls total / failed / average ms, or "no calls", and a red note if `leftAlone` is above zero (seconds a node was left alone; unclear: exact meaning is in the server code). `ago` here goes only to minutes. `numbers(pairs)` is a small helper that renders `<b>value</b> label` spans.

#### `AdminPanel({ state, tab, network })`
The exported shell. `state` is `AdminState` from `@/lib/site-fetch`; `network` is given only on the network page. It only wraps the private `Panel` in `AdminCalls` (the hidden path, every change and the dialog for the codes) and `PlansContext` (`state.plans`, every living plan). All below is `Panel`.
- State: `settings` (public, landing, signIn, signUp, unlimited, preRegistration, docsUrl, heartbeatUrl, language), `stored` (landing content saved per language), `editing` (language being edited), `content` (the editor's working copy, from `editableContent(language, state.content, plans)`: `landingContent` with only the words the admin really wrote on the cards of the plans), `open` (expanded landing section), `server` (region, name), `status` (`saving|saved|failed|null`), `problem`. `words` follows the chosen `settings.language`.
- `post(path, body)`: `admin.post` to `/api/admin/<path>`, sets `status`, returns true/false. Used for `settings` (site tab) and `content` (landing tab).
- `lock()`: POST `/api/admin/lock`, then the whole page is loaded anew. The item "Lock" at the end of the menu calls it, it is there while `state.gate` says that the admin side asks for codes.
- `switchLanguage(language)`: changes which language of the landing is edited and reloads `content` from `stored`.
- `changeSection(id, value)`: replaces one section in `content` and clears `status`.
- `saveSetup()`: POST `/api/admin/setup` with language, public, landing, region, name. The admin account is not touched. If the server answers an error code known in `words.setupErrors`, that text is shown.
- `saveContent()`: stores only what differs from the defaults: `changedFrom(defaultContent[editing], content) ?? {}` under the language key, then POST `/api/admin/content` `{ content: next }`; on success updates `stored`.
- Render: header (`Logo`, `DashboardNav`, `SignOutButton`), `SideMenu` with two groups (site, setup, landing, docs; then network, users, plans, pre-registrations, plan-requests, mail, jams, incidents, operations, observe, stats), a title and lead from one map by `tab` (the page Plans has a heading of its own), the email card of an admin without one (every tab but setup), `StoresBehind` (every tab but operations), and then the tab body:
  - docs: `DocsEditor`; pre-registrations: `PreRegistrations`; plan-requests: `PlanRequests` (open flag from `state.planRequests`); mail: `AdminMail`; jams: `Jams` (see [frontend-jams](../frontend-jams/part-1.md#the-page-of-the-admin)); incidents: `Incidents`; operations: `Revenue` and `Operations`; plans: `Plans` ([part 3](part-3.md#planstsx--the-page-plans)); users: `Users`; observe: `Observe`; stats: `AdminMetrics` (all from part 2 except `Jams`, `Plans` and the last three).
  - setup: `AdminEmail`, `AdminSecurity`, `AdminAlerts`, `AdminPayments`, `AdminLegal`, then a card with language, access (local or public), landing switch, region (`maxLength` 40), server name (disabled when `state.nameLocked`), role text, save.
  - network: `Network`.
  - site: switches `signIn`, `signUp`, `preRegistration`, `unlimited`; inputs `docsUrl` and `heartbeatUrl` (both `type=url`, `maxLength` 300, trimmed on change); shows the admin path as `/<adminPath>`; save posts all of `settings` to `/api/admin/settings`.
  - landing: if `settings.landing` is off, a note; otherwise `AdminHero` with the hero section of the language that is being edited, then language switch, save, and an ordered list of `sectionOrder`. Each section has an expander (preview), a visibility switch (`role="switch"`), and when open a `Field` tree, for the prices also `PlanCards`, and a reset button that restores the default text but keeps the visibility.
Caller: `AdminPage` in `admin-page.tsx`, for every `page.tsx` of the folder.
Gotcha: the title and the lead stand in one map with a key for each `Tab`, TypeScript refuses a new tab without them.

### `Ansekai/frontend/src/app/[admin]/admin-payments.tsx` — Paddle on/off, sandbox or production

#### `type Words`, `type Payments`, `type Move`
`Payments`: `environment` (`sandbox` or `production`), `enabled`, `note`, `requests`, `sandbox`/`production` (can something be sold there: the keys are set and a plan on sale has a price), `adminEmail` (does the admin have one). `Move` is `sandbox`, `production`, `on` or `off`.

#### `AdminPayments({ words })`
Card in the setup tab. Draws a `WaitingCard` until `GET /api/admin/payments` answered. Each change posts to `/api/admin/payments`. Only an admin with an email may move payments, and that email is told (comment in code). The price codes and the trials belong to the plans: a line with a link leads to the page Plans ([part 3](part-3.md#planstsx--the-page-plans)).
- `move(to)`: for `on`/`off` sends `{ enabled }`, for `sandbox`/`production` sends `{ environment }`, both are critical. On success replaces state and says turned/moved. Errors: `payments_not_configured`, else failed. Always clears `pending` and the dialog.
- `saveNote()`: POST `{ note }` (trimmed, max 500). The note is shown to visitors while payments are paused (default text is `pausedNote` from `@/lib/billing`, used as placeholder).
- `openRequests(requests)`: optimistic toggle of "plan requests" (the form where people ask for a plan by hand, `PlanRequests` in part 2). It works with payments on or off, so no admin email is needed. Rolls back on error. Neither this nor the note is critical.
- Render: a `Tag` for each environment; a line that says what runs, with the button "turn on/off" (disabled if no admin email, or off and nothing to sell in the running environment) and the button to switch to the other environment (disabled if no email or nothing to sell there); warnings; the line about the page Plans; the address of payment links (`/pay` of this site, the default payment link at Paddle) with a button to copy it; the plan-requests switch; the note textarea; and a `ConfirmDialog` for `asking`.
Gotcha: all four moves (turn on, turn off, go live, use sandbox) first open a `ConfirmDialog`; only `move` is called on confirm, and the dialog for the codes comes after it.

### `Ansekai/frontend/src/app/[admin]/admin-rollout.tsx` — roll a signed release out to the nodes

#### `type RolloutMember`, `type Rollout`
Member: name, `state` (waiting, asked, done, failed, skipped...), `progress`, `message`, `askedAt`, `finishedAt`, `software`, `status`, `update` (`{deadline, rooms}` or null). Rollout: `sequence`, `version`, `state` (running, paused, failed, others), `wave` (how many nodes at once), `canaryMinutes` (wait after the first node finishes before the others), `startedAt`, `finishedAt`, `members`.

#### `AdminRollout({ words, language })`
When the main signs a release it goes to the nodes by itself. This card shows it and lets the admin pause, resume, retry a failed node, skip a node, and change wave size and canary time. State: `rollout` (`undefined` = not loaded, `null` = none), `wave`, `canary` (strings), `status`, `now`.
- Effect: `GET /api/admin/network/rollout` now and every 3000 ms. The `wave` and `canary` inputs are filled only if empty (`current || ...`), so the admin's typing is not overwritten.
- `change(body)`: POST `/api/admin/network/rollout` with an `action` (`settings`, `pause`, `resume`, `retry`, `skip`), each is critical. Returns true and replaces `rollout` if the answer has `rollout`; else shows failed and returns false.
- `save(event)`: `change({ action: "settings", wave, canaryMinutes })`, then "saved". Inputs: wave 1..50, canary 0..10080 minutes.
- `time(value)`: short locale date and time.
- Render: returns `null` while loading. With no rollout, only the explanation. Otherwise: release line (version, sequence, state, start time, and "others start at..." while the canary wait lasts), the settings form (only if state is running, paused or failed; pause/resume hidden when failed), and the member list with state, progress (only for `asked`), finish time (only for `done`), software, message, update info (only for `asked`), retry (failed members) and skip (waiting, asked or failed); retry and skip appear only while the rollout is running, paused or failed. The "others start at..." text shows only while the state is `running` and some member is still `waiting`.
`othersAt` = earliest `finishedAt` of done members plus canary minutes. Edge case: with no done member `Math.min` of an empty list is Infinity, which `Number.isFinite` turns into 0.
Used by `Network` in `admin-panel.tsx`.

### `Ansekai/frontend/src/app/[admin]/admin-office.tsx` — after a restore

The card "After the restore" of the network tab. It draws nothing on a main that never came back out of a copy.

#### `OfficeCard({ words, language })`
Reads `GET /api/admin/network/office` at once and every 10 s. One row for each part with its state, why it waits (`words.office.problems`, or the words of Paddle) and its lines (`words.office.lines`, by `kind`; one the page doesn't know isn't drawn). `apart` has the accounts two servers know in two ways, with `theirs` and `ours`; more than five of one server get one button for all of them. `change(body)` posts an `action`; `charge`, `send`, `ours` and `theirs` are critical actions. "Charge again now" shows only once Paddle was asked, "Put this away" only when nothing waits.

### `Ansekai/frontend/src/app/[admin]/admin-use.tsx` — what accounts use on the servers

The card "Use of accounts on the servers" of the network tab. `Network` in `admin-panel.tsx` draws it and gives it the release of each member.

#### `ServerUseCard({ software, words, language })`
Reads `GET /api/admin/network/usage` at once and every 15 s, the last answer stays when one fails. It draws nothing on a server alone when nothing waits and nobody is over its plan. Three parts:
- What waits (`apart`): the server, the account, the month with its dollars or the size, since when, and two buttons. `decide(row, through)` posts to `/api/admin/network/usage/decide` with the dollars that are shown, a critical action. `use_changed` says that it grew a lot since, 404 that it doesn't wait anymore.
- The servers, in a network that shares over its main. `stateOf(server)` is one sentence: this server, since when it counts and until when it told everything, not counted yet, or not counted because it runs another release and needs the update.
- Who keeps more on all servers together than the plan has (`over`), a hundred at most, with how much lies where.

### `Ansekai/frontend/src/app/[admin]/admin-servers.tsx` — join codes, the databases of each server and the login of ScyllaDB

The parts of the network tab that are about servers. `Network` in `admin-panel.tsx` draws them.

#### Types `DatabaseState` and `Databases`
`DatabaseState`: `postgres` and `scylla` (true, false, or null for not used or not known) and `scyllaProblem`; the whole is null while nobody knows, because the server didn't answer or runs a build from before this. `Databases`: `members` (a state by name) and `scylla` (`configured`, `user`, `passwordSet`).

#### `useDatabases()`
A hook. `GET /api/admin/network/databases` at once and every 15 s, the last answer stays when one fails. Returns `databases` (null at first) and `again()`, which asks now.

#### `DatabasePills({ state, words })`
Two pills beside a member, PostgreSQL and ScyllaDB: connected, not connected or not used (`data-state` `good`, `bad`, `off` for the color). A text that they aren't known for a null state, nothing before the first answer. The problem of ScyllaDB stands below: what the cluster said last while it is away, or beside "connected" that the login typed last isn't taken.

#### `Rests({ member, state, words, language, onLifted })`
A line below the databases for each game or account whose code rests on this server, with the time the rest ends and a button. `lift(rest)`: POST `/api/admin/network/lift` `{ member, game, account }`, then `onLifted` asks for the state again.

#### `AddServer({ invites, words, language })`
The card "Add a server". A form with an optional address (up to 253 letters).
- `make(server, again)`: POST `/api/admin/network/invite` `{ name }`. Shows the code with a copy button and until when it works; the code is in this answer only. An error goes through `words.codeErrors`, else the generic failed text. For a name that is taken (`taken`) it says what "It joins again" does and offers it: the same call with `again: true`, whose confirmation says that the old keys end.
- `takeBack(id)`: POST `/api/admin/network/uninvite` `{ id }`. The row leaves the list at once (`gone`), and the code on the screen closes.
- The list shows the open codes of `invites`: for whom and until when.

#### `ScyllaLogin({ databases, words, onSaved })`
The card of the login. Draws nothing before the first answer of `useDatabases`. User and password, up to 200 letters each; the password field is empty, dots stand in it while one is kept, and an empty one keeps it. An empty user takes the login away. The text says when this server has no cluster in its env file.
- `save(event)`: POST `/api/admin/network/scylla` `{ user, password }`. On success the password field is emptied and `onSaved` runs 2.5 s later: the servers log in again, a moment later they can say how it went.

### `Ansekai/frontend/src/app/[admin]/admin-security.tsx` — second step for the admin login (authenticator app)

#### `type State`
`{ enabled, recoveryLeft }`.

#### `AdminSecurity({ words, onEnabled })`
Card in setup. `GET /api/admin/second-factor` on mount. State: `state`, `missing`, `setup` (`{ secret, uri }` while enrolling), `codes` (fresh recovery codes), `code`, `password`, `status`, `problem`. Draws a `WaitingCard` until loaded.
- `post(route, body)`: POST `/api/admin/second-factor<route>`. Error codes mapped to texts: `wrong_code`, `too_many_tries`, `wrong_password`, `too_many_logins`. On success clears status and code and returns the answer; on failure returns `null`.
- `start(event)`: POST `/start` with the password (re-checked first). On `secret` and `uri` it shows the QR step and clears the password.
- `submit(event, route)`: POST `/confirm` with `{ code }`, or `/disable` or `/recovery`. These two are critical: the dialog of [part 3](part-3.md#confirm-changetsx--the-question-before-a-critical-change) asks for everything, so the card asks for no code of its own. Only on a server without the gate (`admin.gate` false) it has a code field and sends `{ code }`. For `/disable` the dialog takes a recovery code too. On success a code of `/confirm` is remembered as used (`spendCode`), it updates `state`, leaves the QR step and shows `recoveryCodes` if the answer has them. After turning the step off with the gate the page is loaded anew: every page then leads to setting it up again. When the answer says `enabled` it also calls the optional prop `onEnabled` (the second-step gate uses it).
- `codeField` and `statusLine` (inner render values, not functions): the one-time-code input of the setup, and of the two buttons on a server without the gate (`autoComplete="one-time-code"`, `maxLength` 24, required; a recovery code fits too), and the result beside the buttons (`Said`).
- Render: a `Tag` on or off; recovery codes box (copy via `navigator.clipboard?.writeText`, and "I saved them" clears them from memory); when off: password form; when enrolling: QR (`QrCode`, value is the `otpauth` URI), open link, the secret in groups of four characters, code field; when on: how many recovery codes are left and the two buttons. The enabled form decides between `/disable` and `/recovery` by the `value` attribute of the submitter button.
Gotcha: recovery codes exist only in React state; if the admin does not copy them before pressing "saved" they are gone.

### `Ansekai/frontend/src/app/[admin]/second-step-gate.tsx` — the page an admin without a second step sees

An admin without a second step sees nothing of the admin side but this page. The server opens no admin route for that admin until TOTP is on (`site::admin_of` answers 404), and `AdminPage` redirects every other tab here.

#### `SecondStepGate({ adminPath, language })`
Client component. Takes its words from `dictionaries[language].admin`. State: `enabled` (false). Draws a card with `words.secondRequired` (title) and `words.secondRequiredText`, then `AdminSecurity` with `onEnabled={() => setEnabled(true)}`, and, once `enabled` is true, a button `words.secondContinue` that calls `window.location.reload()`. The reload asks `adminState` again; now `secondStep` is true, the session is locked and `UnlockScreen` asks for everything. The code that turned the step on is used up, so the app needs its next one, up to 30 seconds later: whoever types the old one again is told how long.
Gotcha: the button appears right after the step is on, and the reload loses recovery codes that were not copied yet, so save them first.

### `Ansekai/frontend/src/app/[admin]/video-file.ts`: what the panel finds out about a video before it is sent

No React in it, only `admin-hero.tsx` uses it.

#### `type ReadVideo`
`file` (as it was picked), `still` (the picture of its first frame), `preview` (an address of that picture in this browser), `width`, `height`, `sky` (a color) and `words` (light or dark).

#### `mostWide` = 2560, `mostBytes` = 1.9 MB
The widest picture that is made, and its largest size. The server takes 2 MB for a picture.

#### `picture(canvas, type, quality)`, `average(canvas, left, top, width, height)` (private)
`canvas.toBlob` as a promise, and the average color of a part of the canvas, given in parts of its size. It draws the part into 16x16 pixels and adds them up.

#### `readVideo(file, tall)`
Opens the file in a `<video>` that isn't on the page and returns a `ReadVideo`. It throws an `Error` whose message is the name of the problem:

| Name | When |
|---|---|
| `file_too_large` | over 16 MB |
| `unreadable` | this browser can't play it, or it has no first frame within 15 seconds |
| `upright`, `wide` | the first video has to be wider than high, the one for phones higher than wide |
| `small` | under 1280 pixels on its long side |
| `long` | over 60 seconds |
| `invalid_picture` | no picture under 1.9 MB came out of the first frame |

The first frame becomes the picture. It is written as WebP, or as JPEG in a browser that writes no WebP, first with a quality of 0.84, then 0.72 and 0.6 until it is small enough. `sky` is the average of the upper 12 percent. `words` is `light` when the part where the headline stands is dark (a brightness under 165 of 255), the admin can change that. In the end the address of the file is given back to the browser.

## Settings, constants and limits

| Name | Value | Meaning |
| --- | --- | --- |
| `menuEdge` | 8 px | margin of the user context menu from the window edge |
| `holdDays` | 1, 7, 30, null | suspend or ban lengths; null = for good |
| `kRanges` | 1h, 24h, 7d, 30d, 90d | metric ranges |
| Metrics refresh | 60 s | `AdminMetrics` polling |
| Network refresh | 3 s | `Network` and `AdminRollout` polling |
| Databases refresh | 15 s | `useDatabases` polling, and 2.5 s after a new login of ScyllaDB |
| Observe refresh | 5 s | `Observe` polling |
| Users search debounce | 200 ms | before `GET /api/admin/users` |
| End-in-an-hour | 3 600 000 ms | deadline for "end in an hour"; the button shows only if deadline is farther |
| Gift amount | 1..120 months or 1..10 years | clamped in the input |
| Hold reason | 300 chars | input `maxLength` |
| Landing long text | over 70 chars or has newline | switches `Field` to textarea |
| docsUrl / heartbeatUrl | 300 chars | input `maxLength` |
| region | 40 chars | setup input |
| Legal limits | name 200, address 500, country 80, email 254 | `AdminLegal` |
| Payments note | 500 chars | textarea |
| Rollout wave | 1..50 | input |
| Rollout canary | 0..10080 min | input (7 days) |
| Code input (email) | 8-10 chars | pattern `[0-9A-Za-z \-]{8,10}` |
| Second-factor code | 6 digits | of the app; to turn the step off the dialog also takes a recovery code, up to 24 chars |
| Scenes behind the headline | 20 (`mostScenes`) | the button for a new one is off then |
| Video | 16 MB, 60 s, 1280 pixels or more | `readVideo`; the server checks the size and the kind again |
| Picture of a video | 2560 pixels wide, 1.9 MB | made from the first frame |
| Text of a scene | 300 chars | input `maxLength` |
| Header | `X-Ansekai-Admin` | the hidden admin path, sent on every admin call |

## Things that bite

- Every admin call goes through `useAdmin()`: a `fetch` of its own can't open a locked side again and can't ask for the codes, the server answers it with 404 or with 403 `confirm_required`. `npm test` looks for such calls.
- `AdminHero` has a save button of its own, the one of the section editor below it doesn't save the scenes.
- A file that was sent and never saved in a scene stays on the server for a day at least, a later save takes it away. A reload of the page before saving loses the draft and the new scenes of the list.
- Secret inputs (Telegram token, Discord webhook, password fields) are never pre-filled. An empty value means "keep"; to delete, send an empty string for that exact field (done by `removeButton` in `AdminAlerts`).
- `AdminPanel` keeps `settings.language` as the language of the admin UI, and `editing` as the language of the landing text. They are different things.
- Landing save stores only the difference from `defaultContent` (`changedFrom`). A reset button keeps `visible` but sets every text back to the default.
- `Field` renders nothing for booleans: visibility is only changed by the switch in the section head.
- `useDatabases` asks on its own, every 15 s: the list of members may be a little newer than what is known of their databases.
- Optimistic updates (`pickTransport`, `openRequests`) roll back on failure; those that rely on the server answer (`move`, `save`) do not change anything on failure.
- `cancelPlan` uses the browser `window.confirm`, while network actions use `ConfirmDialog`.
- Polling effects use an `active` flag or `AbortController` so a late answer does not set state after unmount. Copy this when adding a poller.
- Nothing critical works without an admin email, payments neither; `AdminEmailMissing` stands on every tab until there is one, and a critical change opens `EmailFirst`.
- `Users` bumps `version` to reload.
- The plans of a page come from the prop `state.plans` and never from a state: Next keeps hidden pages alive, they would go on with an old list. The page Plans calls `router.refresh()` after each change.
- Native `<dialog>` elements (`showModal()`/`close()`) are used for hold and gift; their forms render only when `holding`/`gifting` is set.

## How to change it

1. **Add a new admin tab.** Add its name to `type Tab` and a menu item in the `SideMenu` groups in `AdminPanel`; add `words.<tab>` and `words.<tab>Text` to the admin dictionary in `@/lib/i18n` (en and tr); add them to the map of titles; render the component with `{tab === "<tab>" && ...}`; create `[admin]/<tab>/page.tsx` copying an existing one (it only draws `<AdminPage tab="<tab>">`), and add the name to `adminPages` in `src/proxy.ts`.
2. **Add a card to the setup tab.** Create `admin-<name>.tsx` like `AdminAlerts` (prop `words`, `useAdmin().get` on mount, `WaitingCard` until loaded, changes with `useAdmin().post`, classes of `forms.module.css`), add its texts to the dictionary, import it in `admin-panel.tsx` and place `{tab === "setup" && <AdminName .../>}` in the setup block. The server route `/api/admin/<name>` must exist and stand in the table of `backend/src/site/critical.cpp`.
3. **Add a new alert channel.** In `admin-alerts.tsx` add a field to `type Alerts`, a state and an input, include it in the `save` body, add its server error code to the `errors` map in `change`, and add it to the `names` map in `test()`. The server side must answer `sent[channel]`.
4. **Add a metric graph.** The server must put the key in each metric point. In `admin-metrics.tsx` add a `chart(title, [{ key, label, slot }], formatter)` call to the grid, and the dictionary label. Use a formatter from `@/lib/metrics` (`count`, `bytes`, `milliseconds`, `percent`).
5. **Add a setting to a scene of the landing.** Add the field to `SavedScene` in `lib/hero.ts` and use it in `sceneOf`, add an input to `Settings` in `admin-hero.tsx`, put it into the scene in `insert()`, and let the server keep it in `hero::read` (`backend/src/site/hero.cpp`): fields it doesn't know are dropped.
6. **Add an item to the user context menu.** In `admin-panel.tsx` add an `onX` prop to `AccountActions`, a button with `role="menuitem"` that calls `onClose()` then `onX(account)`, an async function in `Users` that POSTs to a new `/api/admin/users/<x>` route and bumps `version`, and pass it as a prop where `<AccountActions>` is rendered.
