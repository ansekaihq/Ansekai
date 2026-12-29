# frontend-app-admin — part 2: admin tab components and the thin tab pages

## What this part is

Ansekai is a game backend (a service that hosts accounts, rooms, scripts and data for games). Its website has a hidden admin area. The URL of that area starts with a secret word, the "admin path" (for example `/some-secret/docs`). In the code the folder is `frontend/src/app/[admin]`, and `[admin]` is the Next.js dynamic segment that holds this secret word.

This part covers two kinds of files. First, eight client components that draw one admin tab each (or a piece of one): the docs editor, the game picker, incidents, operations (with the "stores behind" banner), plan requests, pre-registrations, revenue and mail. Second, fourteen tiny `page.tsx` files, one for each admin tab URL. Each page only checks that the caller is really the admin and then renders the shared `AdminPanel` component (it lives in `admin-panel.tsx`, in part 1) with a `tab` name. The big shell, the tab bar and the other tabs are in part 1.

Every component talks to the server the same way. It calls `fetch("/api/admin/...")` and always sends the header `X-Ansekai-Admin` with the admin path as its value. Without that header the server refuses. The words on screen come in through a `words` prop, which is a slice of the translation dictionary (English or Turkish) picked by the parent. CSS comes from CSS modules (a `.module.css` file whose class names are made unique per file).

## How it works from start to finish

```
browser opens /<admin>/<tab>
   |
   v
[admin]/<tab>/page.tsx   (server component)
   |  adminState(admin, cookies, client header)  -> null => notFound() (404)
   v
<AdminPanel state tab="...">     (admin-panel.tsx, part 1)
   |  picks the component by tab:
   |    tab=docs               -> <DocsEditor>
   |    tab=pre-registrations  -> <PreRegistrations>
   |    tab=plan-requests      -> <PlanRequests>
   |    tab=mail               -> <AdminMail>
   |    tab=jams               -> <Jams> (frontend-jams)
   |    tab=incidents          -> <Incidents>
   |    tab=operations         -> <Revenue> + <Operations>
   |    every tab except operations -> <StoresBehind> banner
   |    landing editor field   -> <AdminPathContext> + <GamePicker>
   v
component useEffect -> fetch /api/admin/... with X-Ansekai-Admin
   -> shows data; buttons POST changes, then reload
```

1. The proxy (middleware in front of Next.js) already sends strangers to the 404 page. The page asks `adminState` again as a second check. If it returns nothing, `notFound()` shows the 404.
2. `AdminPanel` is given the `tab` name and shows the matching component. Each component loads its own data after it appears. `DocsEditor`, `Incidents`, `Operations`, `PlanRequests`, `PreRegistrations` and `AdminMail` start the load inside `window.setTimeout(..., 0)`, which delays it by one tick (this avoids React's rule against setting state synchronously inside an effect). `Revenue`, `StoresBehind` and `GamePicker` call `fetch` directly in their effect.
3. When the admin changes something, the component POSTs JSON to a route under `/api/admin/...`. It then either reloads the list or takes the new full state from the answer.

## Files

### `Ansekai/frontend/src/app/[admin]/docs-editor.tsx` — editor for the pages of the public docs site

The docs site (a separate site that the admin writes in this tab) has pages with a title, a slug (the last part of the address), a section (a group name), a markdown body and a published flag. This file shows the list of pages grouped by section and a full-screen markdown editor with live preview. It is a client component. The only caller is `AdminPanel`, on `tab === "docs"`.

#### `Words` (type)
Shortcut for `Dictionary["admin"]["docsWords"]`, the translated texts for this tab.

#### `DocSummary`, `Doc`, `View` (types)
`DocSummary` is a list row: `id`, `slug`, `title`, `section`, `position`, `published`, `updatedAt`. `Doc` is a summary plus `body` (the markdown). `View` is one of `"write"`, `"split"`, `"preview"` and says which panes of the editor are visible.

#### `slugOf(title)`
Turns a title into an address. It lower-cases, splits accents off (`normalize("NFKD")`) and removes them, turns the Turkish dotless `ı` into `i`, replaces every run of characters that are not `a-z0-9` with `-`, trims dashes at both ends, and cuts to 80 characters. Example: `"Getting Started!"` becomes `"getting-started"`. It only fills the new-page form: the slug follows the title until the admin types in the slug field by hand. Called from the create dialog's title input.

#### `grouped(docs, other)`
Groups the already-ordered list into sections. A section appears where its first page appears. A page with an empty `section` goes into a section named `other` (the "no section" word). Returns an array of `{ name, docs }`. It does not sort, so the order that the server gives is the order shown.

#### `ArrowIcon({ down })`
A small SVG chevron, pointing up by default and down when `down` is true. Used by the move-up and move-down buttons.

#### `DocsEditor({ adminPath, docsUrl, words, language })`
The component. Parameters: `adminPath` (secret path for the header), `docsUrl` (address of the docs site from the site settings), `words` (texts), `language` (`"en"` or `"tr"`, only used for date format). If `docsUrl` is empty it falls back to `http://localhost:3001`; trailing slashes are removed.

State it holds: `docs` (the list, `null` until loaded), `doc` (the page being edited, `null` when only the list shows), `changed` (unsaved edits), `view`, `pending` (a request is running), `notice` (for example "saved"), `problem` (error text), `asking` (`"delete"`, `"leave"` or none; which confirm dialog is open), `draft` (the new-page form: title, slug, section, and `typed` which becomes true once the admin edits the slug by hand). `modal` is a ref to the `<dialog>` of the new-page form. `headers` is memoized so the callbacks stay stable.

Inner functions, in source order:

- `loadList`: GET `/api/admin/docs` and stores `docs`. A failed response is ignored silently.
- `open(id)`: GET `/api/admin/doc?id=...`, stores the page in `doc` and clears `changed`, `notice` and `problem`. A failed response does nothing.
- `post(path, body)`: POST JSON to `/api/admin/docs/<path>`. Returns `{ response, answer }`, where `answer` is the parsed JSON or `null` if the body was not JSON. Paths used: `save`, `create`, `move`, `delete`.
- First `useEffect`: calls `loadList` once after mount (through `setTimeout 0`).
- Second `useEffect`: while a page is open it sets `overflow: hidden` on the `<html>` element so the page behind the editor does not scroll, and puts the old value back when the editor closes.
- `edit(change)`: merges a partial change into `doc`, sets `changed`, clears the notice. Every field in the editor goes through it.
- `save(change)`: merges an optional change on top of `doc` (the publish button uses this to flip `published` and save in one step), sets `pending`, POSTs `save` with `id, slug, title, section, body, published`. On success it stores the merged doc, clears `changed`, shows `words.saved`, and reloads the list. On failure it shows `words.errors[answer.error]` or the English fallback "Couldn't save. Try again."; if the network throws it shows "Can't reach the server. Check your connection." (these two fallbacks are English only, not translated).
- `close`: closes the editor (`doc = null`), clears `changed` and `asking`.
- Third `useEffect` (keyboard): while a page is open, Ctrl or Cmd plus S saves (and stops the browser's own save dialog); Escape goes back to the list, but if there are unsaved changes it opens the "leave" confirm first. Escape is ignored while a confirm is already open.
- `create(event)`: submit handler of the new-page form. POSTs `create` with the trimmed title, the slug and the trimmed section. If the answer has an `id`, it closes the dialog, reloads the list and opens the new page. Otherwise it shows an error.
- `move(id, direction)`: POSTs `move` with `"up"` or `"down"`, then reloads. The server decides what moving means (unclear: the rule at the border of a section is in the server route, not here).
- `remove`: POSTs `delete` for the open page, closes the editor, reloads the list.
- `updatedOn(date)`: fills `{date}` in `words.updated` with a medium-style local date.
- `preview`: memoized `renderMarkdown(doc.body)` (from `@/lib/markdown`), computed only when the view is not "write". It is put in the page with `dangerouslySetInnerHTML`, so safety depends on `renderMarkdown` escaping its input (unclear: read `lib/markdown` to confirm).

What it draws: a "+ New" button; the empty text if there are no pages; one `<section>` per group with each page as a row (title, `/slug`, a published or draft badge, the date) plus up/down buttons. Clicking a row opens the editor. The editor is a full-screen `role="dialog"` with a top bar (back, file name `slug.md`, status text, view switch, Save, Publish or Unpublish), a markdown `<textarea>` and/or preview article, and a side column with title (max 120), slug (max 80, forced lower-case), section (max 60, with suggestions from a `<datalist id="doc-sections">` of existing sections), a published switch (`SwitchRow`), the updated date, a link to `docsUrl/slug` (only when published) and a Delete card. Two `ConfirmDialog`s handle delete and leaving with unsaved changes. The `data-lenis-prevent` attribute stops the smooth-scroll library from hijacking the scroll of those areas. Returns `null` until the first list load ends.

Edge cases: saving is disabled when nothing changed (`!changed`) or a request is running; the Publish button saves the whole page with the flipped flag, so it also saves unsaved edits. Moving a page does not ask about unsaved edits because the editor is not open during a move.

### `Ansekai/frontend/src/app/[admin]/game-picker.tsx` — picker for the games shown on the landing page

Used inside the landing-page editor in `AdminPanel`. The admin picks real games of this server and writes only a genre text for each.

#### `AdminPathContext`
A React context holding the admin path (default `""`). `AdminPanel` wraps the landing editor in `<AdminPathContext value={state.adminPath}>` so deep fields do not need the path passed through every level.

#### `Shown` and `Words` (types)
`Shown` is `{ name, genre }`, one picked game. `Words` is `{ genre, remove, pickGame, noGames }`.

#### `GamePicker({ label, value, words, onChange })`
`value` is the list of picked games, `onChange` receives the full new list. It reads the admin path with `use(AdminPathContext)`. On mount (and when the path changes) it fetches `/api/admin/games` and keeps `{ id, name }` of every game. A failed response or a network error gives an empty list; an `alive` flag stops it from setting state after unmount. `left` is the list of games not yet picked, compared by name. It draws each picked game with a genre input and a remove button (the `×`), a "no games" hint when the server has none, and a `Select` that adds `{ name, genre: "" }` to the list. The select hides when every game is already picked. Note that picked games are matched by name, not by id, so two games with the same name cannot both be picked and a renamed game would stay in the list under its old name.

### `Ansekai/frontend/src/app/[admin]/incidents.tsx` — outages, maintenance and notices for the public status

"Incidents" are the entries on the status section of the landing page. Some are written by the admin; some are opened by the server itself (for example when a region goes down). Server-opened ones have a `cause`, and the admin can only change their words.

#### `Words`, `Kind` (types)
`Words` is the `incidentWords` texts. `Kind` is `"outage" | "maintenance" | "notice"`.

#### `Incident` (exported type)
Fields: `id`, `kind`, `cause` (`""`, `"region_down"` or `"stopped"`; set when the server opened it), `title`, `body`, `region`, `startedAt`, `endedAt` (null while ongoing), `hidden` (not on the public status; a short server-opened one starts hidden).

#### `Unexplained` (type)
`{ region, day, minutes }`: a day on which the status shows downtime that no incident explains.

#### `Draft` (type)
The form state: the same fields as an incident, with times as `datetime-local` strings and `id` null for a new one.

#### `localValue(iso)`
Converts an ISO moment to the string a `datetime-local` input wants, in the browser's time zone (it subtracts the time zone offset, then cuts the ISO text to 16 characters).

#### `isoValue(local)`
The reverse: a `datetime-local` string to an ISO moment; an empty string stays empty.

#### `empty()`
A blank draft: kind `outage`, no text, start time now, no end, not hidden.

#### `draftOf(incident)`
Turns a saved incident into a draft for editing (times converted with `localValue`).

#### `causeText(words, incident)` (exported)
The text the server's own incidents show when they have no title: the `regionDown` text with `{region}` filled in, the `stopped` text, or `""` if there is no cause. It is used inside this file only (as the title placeholder and as the list title fallback).

#### `Incidents({ adminPath, words, language })`
State: `incidents` (null until loaded), `unexplained`, `draft`, `busy`, `problem`.

- `load`: GET `/api/admin/incidents`. Throws on a bad status. Stores `incidents` and `unexplained` (default empty). The first effect calls it and shows `words.errors.load` if it fails.
- `send(path, body)`: POST to `/api/admin/incidents/<path>`; sets `busy`; on a non-OK answer shows `words.errors[error]` or `words.errors.failed`; on success reloads the list. Returns true or false. Paths used: `save`, `clear-day`, `close`, `delete`.
- `body(of)`: builds the save payload from a draft (id only if editing, times as ISO, `endedAt` null when empty).
- `save`: sends `save`; on success the form goes back to blank.
- `explain(day)`: fills the form with an outage for that region that starts at 00:00 UTC of that day and lasts `minutes`, then scrolls to the top. The admin then writes what happened and saves.
- `when(iso)`: short local date and time text.

`editing` is the saved incident being edited; `automatic` is true if it has a `cause`. When automatic, the kind, region, start and end fields are disabled (only title, body and hidden can change). The title input shows `causeText` as a placeholder.

Screen: a form card (kind switch, title max 120, body max 4000, region max 80, start, end, hidden checkbox, hint, save/cancel buttons, error text); a card for unexplained days (each with "Explain" and "Clear day", the latter sends `clear-day`); a list card where each incident shows a kind badge, an "ongoing" badge when not ended, "automatic" and "hidden" badges, title, body, region and time range, and buttons Edit, Hide or Show (re-saves it with `hidden` flipped), Close (only if ongoing; sends `close`) and Remove (sends `delete`, with no confirm dialog).

Callers: `AdminPanel` on `tab === "incidents"`.

### `Ansekai/frontend/src/app/[admin]/operations.tsx` — SDK store versions, AWS costs and paid servers

"Operations" is the admin's overview of what the project depends on: the SDKs published in stores (npm, Godot AssetLib, Godot store, Unity), how far they are behind GitHub releases, what AWS costs, and every server the admin pays for.

#### Types
`Words` (`operationWords`), `Kind` (`"npm" | "godot_assetlib" | "godot_store" | "unity"`), `Listing` (a store listing with `version` shown in the store, `latest` on GitHub, `problem`, `checkedAt`, `behindSince`), `Server` (`name`, `provider`, `region`, `address`, `monthlyCost`, `currency`, `renewsOn`, `panelUrl`, `notes`, `awsRegion`, optional `awsMonth`), `Costs` (`configured`, `checkedAt`, `problem`, `currency`, `month`, `lastMonth`, `days`, `regions`), `Overview` (`listings`, `behind`, `servers`, `costs`), `ListingDraft` and `ServerDraft` (form states; in `ServerDraft` the cost is a string so typing works).

#### `kinds`, `emptyListing()`, `emptyServer()`
`kinds` is the list of the four store kinds. The two functions give blank forms (new server defaults: cost "0", currency "USD").

#### `load(adminPath)`
GET `/api/admin/operations` and returns the parsed `Overview`, or `null` if the status is not OK. Used by both components below.

#### `StoresBehind({ words, adminPath })` (exported)
A banner that `AdminPanel` shows on every admin tab except `operations`. It loads the overview and keeps only the `behind` count. If the count is 0 (or loading fails) it draws nothing. Otherwise it draws a note with a link to `/<adminPath>/operations` and the text `words.behindBanner` with `{count}` filled in. Failures are swallowed (count 0).

#### `Operations({ adminPath, words, language })` (exported)
State: `overview`, `listing` (form), `server` (form), `busy`, `problem` (`{ part: "stores" | "servers", text }` so the error shows near the right form).

- `refresh`: loads the overview, throws if it fails; the first effect shows `words.errors.load` on failure.
- `send(part, path, body)`: POST to `/api/admin/operations/<path>`. The answer is the full new `Overview` (plus maybe `error`), which replaces the state. Paths used: `listings`, `listings/delete`, `check`, `servers`, `servers/delete`. Returns true or false.
- `saveListing`: sends `listings` with the form (id only when editing); clears the form on success.
- `saveServer`: sends `servers`; the cost string has `,` replaced by `.` and goes through `Number(...)` (bad text gives `NaN`, and what the server does with it is unclear here). Clears the form on success.
- `money(amount, currency)`: `Intl.NumberFormat` currency text in the user's language. A bad currency code would throw a `RangeError` while rendering (the currency input allows 3 characters, upper-cased, but does not check that the code exists).
- `when(iso)`: local date and time, or `words.never` for an empty value.
- `totals`: a map from currency to the sum of server monthly costs, plus the AWS month so far (if AWS costs are configured and above 0). It shows as "Total: A + B" with one amount per currency.

Screen: three cards.
1. Stores: each listing with its kind badge, a "behind" badge (when `behindSince` is set) or an "up to date" badge (when both versions are known), name as a link, shown version versus latest with the GitHub repo, an error text, the last check time, Edit and Remove buttons. Below is the form: kind switch, name, URL (the placeholder depends on the kind), GitHub repo. For Unity only there is also a version field, because Unity's store cannot be read by the server (the version is typed by hand; hint `words.unityHint`). Edit copies the version into the form only for Unity. For servers, Edit copies the whole item into the form (including `awsMonth`, which is then also sent back on save; unclear: whether the server ignores it). Buttons: save or add, cancel, and "Check now" (POST `check`, asks the server to compare again).
2. Costs: if AWS is not configured shows `words.costsOff`. Otherwise this month, last month, and the last day's amount, per-region amounts, any error, and the check time.
3. Servers: the total, each server with provider, region and an `EC2 · region` badge, its cost per month and the AWS amount this month, notes, address, renew date, a panel link, and Edit and Remove. Below is the form (name, provider, region, monthly cost, currency, renew date, address, panel URL, AWS region, notes). An AWS region links the server to AWS costs (see `words.awsRegionHint`).

Remove buttons here have no confirmation dialog. Callers: `AdminPanel` (renders `Revenue` and then `Operations` on `tab === "operations"`).

### `Ansekai/frontend/src/app/[admin]/plan-requests.tsx` — decide on requests for a plan

An account can ask for a higher plan with a form (as an individual or a company). The admin gives the plan as a gift for some months, or rejects the request.

#### `Words`, `Status`, `Request`, `Answer` (types)
`Status` is `"pending" | "approved" | "rejected"`. `Request` has `id`, `userId`, `email`, `currentPlan`, `kind` (`"individual"` or `"company"`), `name`, `company`, `plan` (the plan asked for), `purpose`, `message`, `status`, `createdAt`, `decidedAt`. `Answer` is `{ requests, counts, more }` (`counts` per status, `more` says another page exists).

#### `choices`
The plan options for the gift dropdown: every plan from `plans` (in `@/lib/site-data`) except `"solo"` (the free base plan), as `{ value, label }`.

#### `PlanRequests({ adminPath, words, language, open })`
`open` says whether the request form is currently on for users (`AdminPanel` passes `state.planRequests ?? false`); when false a note `words.off` shows on top (the admin can still handle old requests). It also reuses CSS from `pre-registrations.module.css` (as `pre`) and `dashboard/games/[gameId]/game.module.css` (as `game`).

State: `status` (tab), `answer`, `page`, `busy` (id of the request being decided), `problem`, `gift` (`{ id, plan, months }` while the gift form is open on one request).

- `load(wanted, upTo)`: fetches pages `0..upTo` one after another from `/api/admin/plan-requests?status=&page=`, joins them, and stores the last answer's `counts` and `more` with the joined list. Loading all pages again is on purpose: after a decision the list shrinks, so every page is refreshed. Throws on a bad status.
- Effect: reloads whenever `status` or `page` changes, showing `words.loadFailed` on error.
- `decide(request, decision)`: POST `/api/admin/plan-requests/decide`. For approve with an open gift form it sends `{ id, decision, plan, months }`; otherwise `{ id, decision }`. On success the gift form closes; on failure it stays open and shows `words.errors[error]` or `words.failed`. Then it reloads either way.
- `when`, `planName(id)` (the plan's name, or the raw id if unknown), `counts`.

Screen: a segmented switch Pending / Approved / Rejected with counts, an error line, three skeleton rows while loading, the "none" text, and a list. Each item shows an avatar letter (colored by `toneOf` from `@/lib/format`), the title (company name or person name), email, asked or decided date, a Company/Individual tag, "current plan -> asked plan" (with an `Arrow`), the purpose and the optional message. For a pending request, Approve opens the gift form (plan select, months number clamped to 1..120, Give, Cancel) with plan defaulting to what was asked and months to 1; Reject decides at once (no confirm). A "more" button raises `page`.

Callers: `AdminPanel` on `tab === "plan-requests"`.

### `Ansekai/frontend/src/app/[admin]/pre-registrations.tsx` — let people in while sign-up is gated

When pre-registration is on, new accounts wait for the admin. This tab lists those who asked.

#### `Words`, `Status`, `Request`, `Answer`
`Request` has `id`, `email`, `displayName`, `method` (`"email"` or `"google"`), `status`, `createdAt`, `decidedAt`. `Answer` is the same shape as in plan requests.

#### `PreRegistrations({ adminPath, words, language, open })`
Same pattern as `PlanRequests`: `open` false shows `words.off`; paged `load` (all pages `0..upTo` from `/api/admin/pre-registrations`); a status switch with counts; skeleton, empty text, list, "more" button.

- `decide(request, decision)`: POST `/api/admin/pre-registrations/decide` with `{ id, decision }`; shows `words.errors[error]` on failure (or English "Couldn't do that. Try again."), "Can't reach the server..." on a network error; reloads in both cases.
- Each row shows an avatar, name (or email if no display name), email, dates, the method (Google or email), and buttons: Approve (hidden once approved; the label is "let in" for a rejected one) and Reject (only for pending). So a rejected request can still be let in later.

The load-failure text and two fallbacks are English only and are not translated. Callers: `AdminPanel` on `tab === "pre-registrations"`, with `open` from `settings.preRegistration`. Its CSS module is also borrowed by `plan-requests.tsx`.

### `Ansekai/frontend/src/app/[admin]/revenue.tsx` — money received through Paddle

Paddle is the payment provider. This card shows income and the prepaid balance. It sits above `Operations` in the operations tab.

#### Types
`Kind` is `"plan" | "overage" | "balance" | "other"` (what a payment was for). `Sum` is `{ currency, payments, grossCents, feeCents, earningsCents, refundedCents }`. `Revenue` has `environment` (`"sandbox"` or `"production"`), `since`, `total` and `month` (lists of `Sum` per kind), `expected` (`renewalsCents`, `usageCents`) and `balance` (`addedCents`, `spentCents`, `refundedCents`, `heldCents`, `accounts`, `giftCents`). The last one is what was given without a payment, it has a line of its own once there is any. `kinds` is the fixed order of kinds.

#### `Revenue({ adminPath, words, language })`
Fetches `/api/admin/revenue` once. If it fails or is still loading it draws nothing (no error text). The `fetch` has no `.catch`, so a network error becomes an unhandled promise rejection and the card stays hidden. Inner helpers:

- `money(cents, currency)`: cents divided by 100 and formatted; an empty currency becomes USD.
- `table(period)`: builds the lines (one per kind per currency). The big "net" number counts only USD lines (or lines with no currency): `earningsCents - refundedCents`. Other currencies show in the table but not in the big number. If there are no lines it shows the `none` text; otherwise a table of Gross, Refunded, Net per line with the payment count.

Screen: a title, a "sandbox" badge when the environment is sandbox, two panels (this month with "expected" renewals and usage, and the total with the date since), and a balance block: held amount, then added, spent, given (the code reads `balance.refundedCents` as "given") and the number of accounts. `feeCents` is part of the type but is not shown. Caller: `AdminPanel` on `tab === "operations"`.

### `Ansekai/frontend/src/app/[admin]/admin-mail.tsx` — addresses of ours for the mails of games

A game can write to its players from a name below a domain of this server, like `moonfall@your-games.domain`. The mails go over the main and Amazon SES, see [part 3 of the mails](../backend-game-mail/part-3.md). On this tab the admin turns these addresses on, sees what comes back, and decides who may send more. All developers share the good name of one domain, so the page is mostly about noticing trouble early.

The page is one answer, `GET /api/admin/mail?page=`. Every change POSTs to `/api/admin/mail/<route>` and gets the whole page back.

#### `Words`, `MailRequest`, `Sender`, `View`, `Asked` (types)
`View` is the answer:

| Field | Meaning |
|---|---|
| `configured`, `region`, `domain` | are the settings of `deploy/ses.sh` there, and which ones |
| `on`, `checkedAt`, `checking`, `check` | the switch, the last good check, whether one runs, and how far the newest one came |
| `account`, `trouble` | what Amazon takes from us in a day and a second, what we sent, its word for our account, and what is wrong with the account or the domain |
| `week` | sent, came back and called spam in seven days |
| `holdTexts`, `holdUnproven`, `strangersOff`, `deaf` | what waits right now: mails of code, codes to new addresses (because of us or because of Amazon), and no news from the queue |
| `requests` | who asks for more mails a day (`MailRequest`) |
| `senders`, `more` | who has an address, 50 on a page |
| `promised` | the mails a day of all senders together, as their plans and numbers say |

`Sender` is one developer: names, mails a day, the number an admin gave (`limit`) or null, plan, today, the week, whether and why they are stopped. `Asked` is the question that is open: turn off, stop or take a name away.

#### `askEvery`, `liftCommand(region, tenant)`
`askEvery` is 2 seconds between two looks while a check runs. `liftCommand` is the text of an `aws` command that lets a tenant send again after Amazon stopped it. The key of the server has no right to do that, so the page only shows the command.

#### `AdminMail({ adminPath, words, language })`
State: `view`, `senders` (the pages so far joined), `page`, `busy`, `problem`, `said` (a good message), `asked`, `mailbox` (the field at the bottom).

- `load(upTo)`: fetches one page. The first one replaces the senders, later ones are added, each developer once.
- Two effects: one loads the page that was asked for. The other looks again every 2 seconds while `checking` is true. When a look fails it goes on with the page it has, so one lost answer doesn't end the watching.
- `change(route, body, done)`: POSTs, puts a refusal into words with `words.errors`, else takes the new page and starts at the first senders again.
- `confirm()`: does what the open question asked for.

Screen, from top to bottom:

1. Without the settings only a card that says how to make them.
2. The switch. It goes on only after a good check, turning it off asks first. Below it stands everything that is wrong, each in a line of its own. When too many mails came back over all games, "I looked at it, go on" counts from now on. When Amazon stopped the tenant that sends codes to new addresses (`strangersOff`), a box says so and shows the command of `liftCommand` for `strangers`.
3. The check: "Check now" and its three steps, Amazon takes the mails, the bounce comes back, the complaint comes back. It repeats every day by itself.
4. The last 24 hours of our account as a bar, and the numbers of the week. What came back turns red from 3 %, what was called spam from 0.1 %. Beside them stands how many mails a day all senders may send together.
5. "Who needs more", only when somebody asks (`RequestRow`).
6. "Who sends" (`SenderRow`) with "Show more".
7. "Open a mailbox again": an address that came back or called a mail spam gets mails again. Somebody who wants no more invitations stays without them.

#### `planName(id)`, `RequestRow(...)` (private)
One question: how many a day, who, on which plan, since when and what for. The number stands in a field and can be another one before "Give it". "Turn down" acts at once. The developer gets a mail either way.

#### `SenderRow(...)` (private)
One developer, folded. Open it shows the week, why they are stopped, their addresses, and a number a day. "Back to the plan" takes the number away. "Stop" holds back every mail of their games, "Let them go on" ends that. A stop of Amazon has no button but the command of `liftCommand` with "Copy". The cross on an address takes the name away: its game loses it, and nobody ever gets it again.

Caller: `AdminPanel` on `tab === "mail"`.

### Thin tab pages (`page.tsx`)

All are server components with the same shape, in this order: metadata `title: "Admin · Ansekai"` with `robots: { index: false, follow: false }` (search engines must not index it); an inner async `Admin` function that reads `params.admin`, calls `adminState(admin, cookieString, x-ansekai-client header)` from `@/lib/site-fetch` and calls `notFound()` if it returns nothing; and a default export `AdminPage` that wraps `Admin` in `<Suspense fallback={null}>`. The `PageProps<"/[admin]/...">` type is Next.js generated route typing. The `x-ansekai-client` header carries the client's real address set by the proxy (unclear: how it is used is inside `adminState`).

Every one of these pages also checks `state.secondStep`. When it is `false` (the admin has no second step yet) each tab page calls `redirect(`/${admin}`)` from `next/navigation`, and the root `page.tsx` returns `<SecondStepGate adminPath language />` instead of the panel. `network/page.tsx` does the same check on its `adminState` answer.

| File | Tab passed to `AdminPanel` |
|---|---|
| `[admin]/page.tsx` | `site` |
| `[admin]/docs/page.tsx` | `docs` |
| `[admin]/incidents/page.tsx` | `incidents` |
| `[admin]/jams/page.tsx` | `jams` |
| `[admin]/landing/page.tsx` | `landing` |
| `[admin]/mail/page.tsx` | `mail` |
| `[admin]/network/page.tsx` | `network` |
| `[admin]/observe/page.tsx` | `observe` |
| `[admin]/operations/page.tsx` | `operations` |
| `[admin]/plan-requests/page.tsx` | `plan-requests` |
| `[admin]/pre-registrations/page.tsx` | `pre-registrations` |
| `[admin]/setup/page.tsx` | `setup` |
| `[admin]/stats/page.tsx` | `stats` |
| `[admin]/users/page.tsx` | `users` |

The one difference is `network/page.tsx`: it also calls `adminNetwork(admin, cookie, client)` in parallel with `adminState` (`Promise.all`), calls `notFound()` if either is empty, and passes `network` to `AdminPanel` as a prop. The root `page.tsx` imports `../admin-panel` as `./admin-panel`; the others import `../admin-panel`.

### CSS modules (in this folder, used by the files above)

- `docs-editor.module.css`: layout of the docs list, the full-screen editor, its bar, panes, side cards and the new-page dialog.
- `incidents.module.css`: cards, rows, badges and buttons for incidents; also reused by `operations.tsx`.
- `plan-requests.module.css`: the list items and the gift form of plan requests.
- `pre-registrations.module.css`: head, rows, method tag, approve/reject buttons, "more" button and note; also borrowed by `plan-requests.tsx` and `admin-mail.tsx`.
- `revenue.module.css`: the revenue card, panels, table, badge and balance block.
- `admin-mail.module.css`: the check with its steps, the bar and the numbers, the lists of the page Mail and the command to copy.
- `admin.module.css`: shared admin styles (used here by `game-picker.tsx` and the banner in `operations.tsx`); belongs to part 1.
- `admin-hero.module.css`: the list of scenes, the previews and the form of `admin-hero.tsx`; belongs to part 1.

`incidents.module.css` defines `.kind[data-kind="outage"|"maintenance"|"notice"]` colors, which `operations.tsx` also uses for its "behind" and "up to date" badges. `plan-requests.tsx` also borrows `game.module.css` from the game dashboard page folder. (unclear: the rest of the CSS contents were not read for this part.)

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `X-Ansekai-Admin` header | the admin path | Sent on every admin API call |
| docs fallback URL | `http://localhost:3001` | Used when `docsUrl` is empty |
| doc title / slug / section max | 120 / 80 / 60 | Input `maxLength`; `slugOf` also cuts at 80 |
| incident title / body / region max | 120 / 4000 / 80 | Input `maxLength` |
| listing name / url / github / version max | 100 / 500 / 200 / 40 | Input `maxLength` |
| server name / provider / region / address / panel URL / AWS region / notes max | 100 / 60 / 60 / 200 / 500 / 30 / 2000 | Input `maxLength` |
| currency length | 3, upper-cased | Server currency input |
| gift months | 1 to 120, default 1 | Clamped in the plan-request gift form |
| `choices` | all plans except `solo` | Plans that can be gifted |
| skeleton rows | 3 | Placeholders while requests load |
| `kinds` (stores) | npm, godot_assetlib, godot_store, unity | Store kinds |
| incident kinds | outage, maintenance, notice | Incident kinds |
| incident causes | `""`, `region_down`, `stopped` | Who opened the incident |
| request statuses | pending, approved, rejected | For both request lists |
| `askEvery` (mail) | 2 s | Between two looks while a check runs |
| mails a day | up to 10,000,000 | What the fields of the page Mail take. The server also refuses a number that isn't above the plan, or more than Amazon takes from us |

## Things that bite

- Every fetch needs `X-Ansekai-Admin`. Forgetting it gives an error answer. Use the same header in any new call.
- The paged lists (`PlanRequests`, `PreRegistrations`) reload every page from 0 up to the current one on each change. With many pages this is many requests.
- Hidden/automatic incidents: the server-opened incidents lock kind, region and times. Do not allow editing these or the server may overwrite them (unclear: server behavior).
- Delete and remove buttons (incidents, listings, servers, plan-request reject, pre-registration reject) act at once with no confirm. Only docs delete and leave use `ConfirmDialog`, and on the page Mail turning off, a stop and taking a name away. That last one can't be undone.
- A change on the page Mail brings the first page of the senders back. Whoever adds a list there has to put it into the answer of every route, `admin_page` in `post_routes.cpp` writes it.
- Several error fallbacks are hard-coded English. The other texts come from the dictionary, so add both languages when adding a text.
- `Revenue` returns `null` on any failure, so the card silently disappears.
- The "net" total in `Revenue` counts USD only; other currencies are in the table only.
- `GamePicker` compares games by name.
- The editor in `DocsEditor` sets `overflow: hidden` on the `<html>` element and restores it in the effect cleanup. Do not remove the cleanup or the page will stay unscrollable.
- `dangerouslySetInnerHTML` is used for the markdown preview; keep `renderMarkdown` safe.
- Money values for revenue are cents; for servers and AWS costs they are plain amounts. Do not mix them.
- Each `page.tsx` must keep `notFound()` for a missing state; it is the second wall after the proxy.

## How to change it

1. Add a new admin tab with its own component: write `[admin]/<name>/page.tsx` by copying `docs/page.tsx` and changing `tab="docs"` to your tab name; create `<name>.tsx` with a client component that loads from `/api/admin/<name>` using `X-Ansekai-Admin`; add the words under `Dictionary["admin"]` (in `@/lib/i18n`, both languages); and render it in `admin-panel.tsx` as `{tab === "<name>" && <Component ... />}`, also adding the tab to the tab list there (part 1). The server route under `/api/admin` must exist too.
2. Add a new kind of incident: extend `Kind` and the list `["outage", "maintenance", "notice"]` in `incidents.tsx`, add the label in `words.kinds`, add a style for `data-kind` in `incidents.module.css`, and change the server's allowed kinds.
3. Add a new store kind in operations: add it to `Kind` and `kinds` in `operations.tsx`, add `words.kinds[...]` and `words.urlExamples[...]` texts, and teach the server checker about it.
4. Add a field to a server entry: extend `Server`, `ServerDraft` and `emptyServer` in `operations.tsx`, add an input in the servers form, show it in the list item, and update the server route.
5. Add a new currency/kind to revenue: extend `Kind` and `kinds` in `revenue.tsx` and `words.kinds`; the server must return that key in `total` and `month`.
