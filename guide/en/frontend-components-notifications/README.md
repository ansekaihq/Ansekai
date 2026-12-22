# frontend-components-notifications: module index

## What it is, in plain words

Ansekai is the game backend platform in this repo. Its panel (the web dashboard, Next.js/React under `Ansekai/frontend`) lets a developer pick which notices they get, such as "your balance runs low". A notice can go by email, by Telegram, or both.

This module is the UI for that choice. It is a button plus a drawer (a panel that slides in from the right). In the drawer the developer flips email/Telegram boxes per notice, searches notices, links or unlinks Telegram, sets a money amount and drags a "spending curve" on a chart. Every change saves by itself 600 ms after the last one.

"Solo" is a plan name. Some notices only show for the Solo plan.

## Where it sits

```
app/dashboard/balance/page.tsx   --\
                                     >--  <Notifications solo email row?>  --> /api/account/notifications (GET, POST)
app/dashboard/account/page.tsx   --/              |                      --> /api/billing/spend (GET)
                                                  |                      --> /api/account/telegram (GET), /link, /unlink (POST)
                                                  +-- <SpendCurve>  (chart, pure drawing, no network)
```

- Who calls it: the balance page (own button) and the account page (a row in a card). Both pass `solo` and `email` from the logged-in user.
- What it calls: only the `/api/...` routes above. Their server code is outside this module (unclear: exact handlers).

## Files

| file | what it holds | where in the detail |
| --- | --- | --- |
| `notifications.tsx` | the button, the drawer, the list of notices (`groups`), auto-save (`change`), Telegram link/unlink | [part 1, notifications.tsx](part-1.md#ansekaifrontendsrccomponentsnotificationsnotificationstsx--the-button-the-drawer-saving-and-telegram-linking) |
| `spend-curve.tsx` | the SVG chart of this month's spending and the 4 draggable curve points; `Spend`, `smoothPath`, `SpendCurve` | [part 1, spend-curve.tsx](part-1.md#ansekaifrontendsrccomponentsnotificationsspend-curvetsx--the-chart-of-the-month) |
| `notifications.module.css` | styles for both files: button, drawer, rows, toggles, chart lines, legend, slide animations | [part 1, intro](part-1.md#what-this-part-is) |

Other sections of the part: [flow](part-1.md#how-it-works-from-start-to-finish), [constants and limits](part-1.md#settings-constants-and-limits), [things that bite](part-1.md#things-that-bite), [how to change it](part-1.md#how-to-change-it). The architecture view is in `Ansekai/frontend/src/components/notifications/ARCHITECTURE.md`.

## Key concepts

- Notice: one kind of message (for example `balance_low`). Its id must match the id the server uses.
- Channel: where a notice goes, `email` or `telegram`.
- Group: notices shown under one heading (`balance` today).
- Drawer: the right-side panel. It slides out for 200 ms before it unmounts.
- Debounce: wait 600 ms after the last change, then send the whole settings object once.
- Spending curve: 5 values in cents at 0, 25, 50, 75, 100 percent of the month. A notice fires when real spending passes it.
- Telegram linking: the server gives a url, the user presses Start in the bot, the drawer polls every 2 s (max 10 min).

## Reading order for a newcomer

1. The intro and flow diagram of the part.
2. `groups`, `Settings`, `Channels` in `notifications.tsx`.
3. `Notifications`: load, `change`, `flip`, `link`.
4. `spend-curve.tsx`: `stepOf`, `smoothPath`, `SpendCurve`.
5. "Things that bite" and "How to change it".
