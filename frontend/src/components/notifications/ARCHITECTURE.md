# notifications: architecture

Details per function: `Ansekai/guide/en/frontend-components-notifications/part-1.md`. Index: `Ansekai/guide/en/frontend-components-notifications/README.md`.

## What it is

A client-side React module of the Ansekai panel (the web dashboard). It shows a button and a right-side drawer where a developer chooses which notices (balance low, spending passes the curve, ...) go by email or Telegram. It has no server code.

## Parts and how they talk

```
 balance/page.tsx, account/page.tsx
            |  props: solo, email, row
            v
   notifications.tsx  <Notifications>
     |  Toggle, MailIcon, PlaneIcon, groups (static list)
     |  props: spend, curve, onChange
     v
   spend-curve.tsx  <SpendCurve>   (SVG, dollars, stepOf, smoothPath)

   notifications.module.css  styles both
```

`SpendCurve` never calls the network. It gets data and reports a new curve through `onChange`; the parent saves it.

## Main data flows

Load:
```
mount --> GET /api/account/notifications --\
      \-> GET /api/billing/spend ----------+--> setSettings (spend curve wins), setAmount, setSpend
                                           \--> GET /api/account/telegram --> setTelegram
```

Save:
```
toggle / amount / drag --> change(next) --> setSettings, state=saving
                                   |  clear old timer, wait 600 ms
                                   v
              POST /api/account/notifications {notifications: whole object, balance_low.cents clamped >= 0}
                                   |--> ok: saved   |--> not ok / network error: failed
```

Telegram:
```
Link --> POST /api/account/telegram/link --> {url} --> window.open(url) --> poll GET /api/account/telegram every 2 s until linked or 10 min
Unlink --> POST /api/account/telegram/unlink --> reload telegram
```

## State and where it lives

- Memory only (React state in `Notifications`): `open`, `settings`, `telegram`, `spend`, `query`, `folded`, `editing`, `amount`, `state`, `linking`, `closing`. Refs: `close`, `timer`.
- `SpendCurve` state: `dragging`, a fixed `now`, `id`.
- Database: not touched here. The real settings live on the server behind `/api/account/notifications` (unclear: storage details).
- Files: none besides the source and the CSS module. No browser storage is used.

## Threads and locks

Single browser thread. There are no locks. Concurrency is timers only: the 600 ms save timer (ref `timer`), the 200 ms close timer, the Telegram poll `setTimeout`. Two quick saves collapse into one request, but there is no ordering guard between requests already in flight.

## How it fails and recovers

- Settings fetch fails: `settings` stays null, the button is disabled ("Loading" in row mode).
- Spend fetch fails: `spend` is null, the curve falls back to the one in settings.
- Telegram fetch fails: treated as unavailable, the Telegram UI is hidden.
- Save fails: footer shows `failed`; the user changes something again to retry. There is no automatic retry.
- Telegram link not finished: polling stops after 10 min. It has no cleanup on unmount.
- A server that omits `balance_low`, `spend_fast` or a notice id from the answer makes the code throw (it reads them unchecked).

## Security boundaries

- Trusts: the JSON answers of the `/api/...` routes and that notice ids exist in them.
- Checks: the amount becomes `max(0, round(Number * 100) || 0)` cents; drag values are rounded to 50 cents and never below 0; the curve is kept non-decreasing. This is convenience only; the server must validate (unclear: server checks).
- `window.open(url, "_blank", "noopener")` for the Telegram url, which comes from the server. The browser session cookie authenticates the calls (unclear: auth is outside this module).

## Performance limits

Small: 5 notices, 5 curve points, a handful of samples. `shown` is memoised on `query` and `solo`. Telegram poll is 1 request per 2 s for at most 10 min. The save sends the whole settings object.

## How it is tested

No test file for this module was found in the frontend (unclear: manual or e2e checks elsewhere). `backend/tests/e2e/billing.py` mentions "notifications" only for Paddle's own notifications, not this feature.

## How to add / change

1. New notice: add an entry to a group in `groups` (`id`, `title`, `text`, optional `solo`). The server must return `settings[id]`. Add a CHANGELOG line under Unreleased.
2. New group: push `{ id, title, notices }` into `groups`.
3. New editable setting: extend `Notice.setting`, add a chip and an editor block for `editing === notice.id`, make `change` send the value.
4. New channel: extend `Channels`, add an icon, a channel card, toggles in rows and the group header (`flip` takes a channel key).
5. Chart: change `ticks` together with the server's curve length (the legend reads `curve[4]`), `stepOf`, or the 50 cent rounding in `move` and keyboard steps. Keep `place` non-decreasing.
6. Keep the 200 ms in `hide` equal to the CSS closing animation.
