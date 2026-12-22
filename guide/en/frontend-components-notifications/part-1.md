# frontend-components-notifications — part 1: the notifications drawer and the spend curve chart

## What this part is

Ansekai is the game backend platform in this repo. The panel (the web dashboard, written in Next.js/React under `Ansekai/frontend`) lets a developer choose which notices they get: for example "your balance runs low". A notice can go by email, by Telegram, or both.

This module is the UI for that choice. It has a button, and a drawer (a panel that slides in from the right) that opens from the button. In the drawer you flip small email/Telegram boxes per notice, search notices, link or unlink Telegram, set a money amount, and drag a "spending curve" on a chart. Every change saves by itself about 0.6 seconds after the last one.

There are two source files plus a CSS module (`notifications.module.css`, which styles both: the button, drawer, rows, toggles, chart lines, legend). `notifications.tsx` is the drawer. `spend-curve.tsx` is the chart that is shown inside the drawer when the developer edits the "Spending passes your curve" notice. "Solo" is a plan name; some notices only make sense on the Solo plan (`user.plan === "solo"`).

## How it works from start to finish

```
page (balance or account) renders <Notifications solo email row?>
   |
   |- on mount: GET /api/account/notifications  +  GET /api/billing/spend   (in parallel)
   |            then GET /api/account/telegram
   |- button shows "N on" (count of notices that will really be sent)
   |
   |- click -> drawer opens (open=true)
   |     |- Escape / scrim / X -> hide() -> 200 ms slide-out -> closed
   |     |- toggle email/telegram -> flip() -> change() -> wait 600 ms -> POST /api/account/notifications
   |     |- "Link" Telegram -> POST /api/account/telegram/link -> open url -> poll GET /api/account/telegram every 2 s (max 10 min)
   |     |- "Unlink" -> POST /api/account/telegram/unlink -> reload telegram
   |     |- chip on "Balance runs low" -> number input (dollars) -> change()
   |     |- chip on "Spending passes your curve" -> <SpendCurve> -> drag points -> change()
```

The pages that use it: `app/dashboard/balance/page.tsx` (as its own button, no `row`) and `app/dashboard/account/page.tsx` (as a row inside a card, `row`). Both pass `solo={user.plan === "solo"}` and `email={user.email}`.

The routes `/api/...` are served by the Next.js side/the backend; this module only calls them. Their server code is not in this chunk (unclear: exact server handlers).

## Files

### `Ansekai/frontend/src/components/notifications/notifications.tsx` — the button, the drawer, saving and Telegram linking

It is a client component (`"use client"`). It imports `SpendCurve` and the type `Spend` from `./spend-curve`, and styles from `./notifications.module.css`.

#### type `Channels`
`{ email: boolean; telegram: boolean }`. Where one notice goes.

#### type `Settings`
`Record<string, Channels & { cents?: number; curve?: number[] }>`. A map from notice id (like `balance_low`) to its channels. `cents` is only used by `balance_low` (the amount, in cents). `curve` is only used by `spend_fast` (5 numbers in cents, see `SpendCurve`).

#### type `Telegram`
`{ available; linked; username }`. What `/api/account/telegram` returns: whether the Telegram bot exists on this server, whether this account is linked, and the Telegram username.

#### type `Notice`
`{ id, title, text, solo?, setting? }`. One line in the list. `solo: true` hides it for non-Solo accounts. `setting` is `"amount"` or `"curve"` and makes a small chip appear that opens an editor under the row.

#### constant `groups`
The list of every notification, in groups. Today there is one group, `balance` ("Balance and spending"), with five notices: `balance_low` (amount), `spend_fast` (curve), `topup`, `regions_stopped` (solo), `game_stopped` (solo). The comment says: a new notification is one line here plus its event on the server. The ids must match the ids the server uses in its notification settings.

#### function `MailIcon()`
Returns an inline SVG envelope, 15x15, uses `currentColor`. Used in the email channel card, the group header button and the toggles. No side effects.

#### function `PlaneIcon()`
Same, a paper plane (Telegram symbol).

#### function `Toggle({ on, label, children, onFlip })`
A small button with `role="switch"` and `aria-checked={on}`. `label` is both `aria-label` and `title`. `children` is the icon. It is green while on (done in CSS from `aria-checked`, via `styles.toggle`). Calls `onFlip` on click. Used once per notice per channel.

#### function `Notifications({ solo, email, row = false })` (exported)
The main component. Props: `solo` (is the account on the Solo plan), `email` (shown as the email destination; empty shows "No email yet"), `row` (render as a card row, "N on" plus "Manage", instead of a standalone "Notifications" button).

State it holds: `open`, `settings` (null until loaded), `telegram`, `spend`, `query` (search text), `folded` (ids of collapsed groups), `editing` (id of the notice whose editor is open), `amount` (the dollars text of the input), `state` (`saved`/`saving`/`failed`), `linking`, `closing`. Refs: `close` (the X button, to focus it) and `timer` (the save debounce timer).

Inner pieces, in source order:

- `loadTelegram` (useCallback): GET `/api/account/telegram` with `no-store`. On failure the body is null. Stores it in `telegram` and returns it. Network errors are swallowed (`.catch(() => null)`), so Telegram just looks unavailable.
- First `useEffect` (runs once, depends on `loadTelegram`): fetches notification settings and the month spend in parallel. If the settings arrived, it stores them, but replaces `spend_fast.curve` with the curve from the spend response when present (the spend endpoint's curve wins, falling back to the one in the settings). It sets `amount` to `balance_low.cents / 100` with 2 decimals. Then stores `spend` (may be null) and loads Telegram. If the settings fetch fails, `settings` stays null and the button stays disabled showing "Loading" (row) or no count.
- `hide` (useCallback): sets `closing` so CSS plays the slide-out, and after 200 ms sets `open=false`, `closing=false`. The 200 ms matches the CSS `slideOut` and `fadeOut` animations (0.2s) on `.layer[data-closing="true"]`. With `prefers-reduced-motion: reduce` the animations are off, but the 200 ms delay still runs.
- Second `useEffect` (depends on `open`, `hide`): only when the drawer is open. Registers an Escape key handler that calls `hide`, sets `document.body.style.overflow = "hidden"` so the page behind does not scroll, and focuses the close button. The cleanup restores the old overflow and removes the listener.
- `shown` (useMemo on `query`, `solo`): groups filtered. A notice is kept if (`solo` or it is not a solo notice) and the lowercase search words appear in `title + text`. Groups with no notices left are dropped.
- `change(next, cents = amount)`: the saving function. Sets `settings`, sets state `saving`, clears the old timer, and after 600 ms POSTs `{ notifications: wanted }` to `/api/account/notifications`. `wanted` is `next` with `balance_low.cents = max(0, round(Number(cents) * 100) || 0)`, so a bad number becomes 0. On response ok: `saved`; not ok or network error: `failed`. Only the last change in a 600 ms window is sent, but it sends the whole settings object. Note the amount is passed separately because the `amount` state may not be updated yet in the same render.
- `flip(ids, channel)`: toggles a channel. With a single id it simply inverts that notice. With several ids (the group header button) it computes `on = !ids.every(id => settings[id]?.[channel])`: if all are on, turn all off; otherwise turn all on. Does nothing if `settings` is null. Calls `change`.
- `link()`: Telegram linking. Sets `linking`, POSTs `/api/account/telegram/link` with `{}`, expects `{ url }`. No url: stops. With a url: `window.open(url, "_blank", "noopener")` (the user presses Start in the bot), then polls `loadTelegram` every 2 seconds until `linked` or until 600 000 ms (10 minutes) passed, then clears `linking`.
- `unlink()`: POSTs `/api/account/telegram/unlink`, then reloads Telegram state.
- `telegramOn` = `telegram?.available`. If false, all Telegram UI is hidden.
- `count`: number of visible notices that are on by email, or by Telegram while Telegram is linked. 0 until settings load. Shown as "N on" / "None on".

Rendering: the closed button (`styles.summary` for `row`, `styles.open` otherwise, disabled until settings load). When open and settings exist: a layer with a scrim (click closes) and an `aside` dialog (`role="dialog"`, `aria-modal`). Inside: a header with a close button; a channels block (Email with the address; Telegram with "Press Start in Telegram" while linking, `@username`, "Linked" or "Not linked", and a Link/Unlink button); a search box; the list (each group has a fold button, shows `title · count`, and group-wide email/Telegram buttons; each notice row has title, text, an optional chip and the toggles; below a row the editor opens when `editing` matches: a number input for `amount`, or `SpendCurve` for `curve` when `spend` and `settings.spend_fast.curve` exist); an empty message "No notification matches."; and a footer showing "Saving...", "Couldn't save, check the amount" or "Saved as you change them" (`role="status"`).

Details: a group is shown folded only if it is in `folded` and the search is empty (searching unfolds). The amount chip text is `$` + amount with 2 decimals. The money input is `type=number`, `min=0`, `step=1`. Callers: `balance/page.tsx` and `account/page.tsx`.

Edge cases: the component trusts that `settings[notice.id]` exists for every id in `groups` (a missing id would throw when rendering `settings[notice.id].email`). The initial load also assumes `notifications.balance_low` and `notifications.spend_fast` exist.

### `Ansekai/frontend/src/components/notifications/spend-curve.tsx` — the chart of the month

A client component that draws an SVG chart: the money spent this month, last month's total, and a curve of 4 draggable points. The idea: the developer says "by day 8 I expect to have spent at most $X, by day 15 at most $Y...". A notification is sent when the real spending goes above the curve.

#### type `Spend` (exported)
`{ monthStart: string; days: number; samples: {at, cents}[]; usedCents; lastMonthCents; curve: number[]; drawn: boolean }`. The result of `/api/billing/spend`. `monthStart` is a date like `2026-12-01`, `days` the length of the month, `samples` points of spending over time, `usedCents` the total so far, `lastMonthCents` the previous month, `curve` 5 values in cents. `drawn` is not used in this file (unclear: meaning, likely "the user drew a curve themselves").

#### type `Point`
`{ x, y }` in SVG units.

#### constants `width`, `height`, `pad`, `ticks`
Chart size 400 x 180, padding left 38, right 12, top 22, bottom 26. `ticks = [0, 0.25, 0.5, 0.75, 1]`: the x positions of the curve points as a share of the month (start, quarters, end). So `curve` has 5 entries.

#### function `dollars(cents)`
Formats cents for labels. 10000 cents or more: whole dollars rounded (`$120`). Otherwise `$` + value with 0 decimals if it is a whole dollar, else 2 (`$5`, `$5.50`). Used for axis labels, the tooltip and the legend.

#### function `stepOf(highest)`
Picks a round axis step so labels read $10, $20, $30. It takes `raw = highest * 1.08 / 4`, finds the power of ten below it and picks the first of 1, 2, 2.5, 5, 10 times that power that is at least `raw` (falls back to `raw`). Four steps then reach above the highest value. Example: highest 1000 cents gives raw 270, power 100, step 500 (so the axis goes to 2000).

#### function `smoothPath(points)` (exported)
Builds an SVG path string through the points as a monotone cubic curve (it never overshoots, so a rising line only rises). With fewer than 3 points it just makes straight `M`/`L` lines. Otherwise it computes slopes between points (division by zero guarded by `|| 1`), tangents (ends use the nearest slope; in the middle, 0 if the neighbor slopes change sign, otherwise the harmonic mean `2ab/(a+b)`), and emits one `C` Bezier per segment with control points a third of the way across. Pure function. Used for the curve and the actual-spend line (exported but only used in this file; no other caller found).

#### function `SpendCurve({ spend, curve, onChange })` (exported)
Props: the `spend` data, the current `curve` (5 cents values) and `onChange(newCurve)` that the parent uses to save. Called by `Notifications` only.

Setup: `svg` ref; `id` from `useId()` with `:` removed (used to make unique gradient ids so two charts do not clash); `dragging` (index of the point being dragged or null); `now` fixed once with `useState(() => Date.now())`. `step` = `stepOf(max(curve values, usedCents, lastMonthCents, 1000))` and `top = step * 4`, the top of the y axis. `start` is the month start in UTC, `span` the month length in milliseconds, `today` the share of the month passed, clamped to 0..1.

Helpers: `x(share)` and `y(cents)` map data to SVG coordinates. `curvePoints` are the 5 draggable points. `actualPoints` start at (day 0, 0), then each sample, then (today, usedCents); points whose x is not greater than the previous point are filtered out so the line goes forward only. `line` and `actual` are the smoothed paths. `steps` are the 4 grid values.

- `place(index, cents)`: moves one point and keeps the curve non-decreasing: points before it are capped at `cents` (`min`), points after it are raised to at least `cents` (`max`). Calls `onChange`.
- `move(event)`: pointer-move on the svg. Only when dragging. Converts the pointer y (using the svg bounding box) into cents, rounds to a multiple of 50 cents, never below 0, and calls `place`.

Drawing, in order: gradients and a glow filter; grid lines and dollar labels; the baseline; x labels ("Day 1", then the day numbers for the quarters and the end); the last-month dashed line (only if above 0); the curve area and line; the actual-spend area and line; the "today" vertical line and a dot at the current spend; the handles for points 1 to 4 (point 0, the month start, is not draggable). Each handle is a circle with `role="slider"`, `aria-label` "Day N", `aria-valuenow`, grows while dragging, and starts a drag on pointer down (it captures the pointer on the svg so the drag continues outside the circle). Keyboard: ArrowUp adds 50 cents, ArrowDown subtracts 50 (not below 0). While dragging a small tooltip with the value shows, kept inside the chart edges. Pointer up/cancel ends the drag. A legend below says "Your curve, $X by the end" (the last point), "This month $Y", and "Last month $Z" when above 0.

Edge cases: `curve` must have 5 entries (the legend reads `curve[4]`). `spend.days` of 0 would divide by zero in `today` (unclear: server guarantees days > 0). The tooltip text uses `curve[index]`. Colors `--brand` come from the site CSS; the green `#2fbf7f` is hard-coded.

## Settings, constants and limits

| name | value | meaning |
| --- | --- | --- |
| save debounce | 600 ms | wait after the last change before POST |
| slide-out delay in `hide` | 200 ms | time before the drawer unmounts |
| Telegram poll interval | 2000 ms | how often to check if linked |
| Telegram poll limit | 600 000 ms | stop waiting after 10 minutes |
| `width` / `height` | 400 / 180 | SVG viewBox |
| `pad` | left 38, right 12, top 22, bottom 26 | chart margins |
| `ticks` | 0, 0.25, 0.5, 0.75, 1 | curve point positions in the month |
| drag/keyboard step | 50 cents | rounding of drag, arrow key step |
| axis minimum basis | 1000 cents | the axis is never scaled for less than $10 |
| `stepOf` factors | 1, 2, 2.5, 5, 10 | allowed round steps |
| `stepOf` headroom | 1.08 | axis tops 8 percent above the highest value |
| API routes | `/api/account/notifications` (GET, POST), `/api/billing/spend` (GET), `/api/account/telegram` (GET), `/api/account/telegram/link` (POST), `/api/account/telegram/unlink` (POST) | what the UI calls |

## Things that bite

- Notice ids in `groups` must exist in the settings the server returns. The code reads `settings[notice.id].email` without a check.
- The load code reads `body.notifications.balance_low` and `spend_fast` directly; if the server drops one, the load throws inside the async effect.
- `change` always sends the entire settings object; the debounce timer is a ref, so rapid edits collapse into one request.
- The `amount` input calls `change(settings, newValue)` with the new text on purpose: `amount` state is not yet updated in that render.
- A bad amount becomes 0 cents silently. The "failed" footer message says "check the amount", meaning the server may reject some amounts.
- The curve must stay non-decreasing; `place` enforces it, keep that if you change dragging.
- Telegram polling continues with `setTimeout` even if the drawer is closed or the component unmounts (no cleanup), until linked or 10 minutes pass.
- The save timer is not cleared on unmount, so a pending save still goes out after closing (this is probably wanted).
- `hide`'s 200 ms must agree with the CSS closing animation.
- `SpendCurve` uses a fixed `now` taken once, so the "today" line does not move while the drawer stays open.
- `smoothPath` assumes x increasing; `actualPoints` is filtered to guarantee that.

## How to change it

1. Add a new notice: add an entry to a group in `groups` in `notifications.tsx` (`id`, `title`, `text`, optional `solo`). Add the matching event and default settings on the server so `settings[id]` exists in the GET answer. Add a line to the CHANGELOG under Unreleased as the project rules say.
2. Add a new group: push a new object `{ id, title, notices }` into `groups`. The group header toggles and folding work automatically.
3. Add a new editable setting: extend the `setting` union in `type Notice`, add a chip render (the `notice.setting === ...` checks in the row), add an editor block under the row for `editing === notice.id`, and make sure `change` sends the new value (the settings object is sent whole; only `balance_low.cents` is special-cased in `change`).
4. Add another channel (for example Discord): extend `type Channels`, add an icon component like `PlaneIcon`, add a channel card in the `channels` block, and add toggles in the row and the group header (`flip` already takes a channel key).
5. Change the chart: edit `ticks` (and the number of server curve points together, since `curve[4]` is read in the legend), `stepOf` for axis steps, or the 50 cent rounding in `move` and the arrow keys.
