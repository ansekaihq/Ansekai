# frontend-dashboard-balance: module index

## What this module is

Ansekai is a game backend platform. Its web panel (the "dashboard") is a Next.js app in `Ansekai/frontend`. This module is one page of that panel: the **Balance page**, route `/dashboard/balance`, folder `Ansekai/frontend/src/app/dashboard/balance`.

The page shows the money a user has inside Ansekai, counted in cents:

- **Plan credit**: an amount the plan gives every month. It starts again each month.
- **Added balance**: money the user tops up. It never expires.

The page lets the user add balance (paying through **Paddle**, a payment company that takes the card and sends the invoice), shows the history, and for the Solo plan lets the user set two "stops" (amounts of balance at which new rooms in extra regions, and then the whole game, stop starting new things). A paid plan without a subscription, like one the admin gave, also goes on from the balance. It has the stop of the game alone.

Words used here: a **server component** runs on the server and sends ready HTML; a **client component** (`"use client"`) runs in the browser. A **webhook** is a call from Paddle to the Ansekai server. A **room** is one running game session; a **region** is a place (data center) where rooms can run.

## Where it sits in the system

```
Next.js router --> page.tsx (server) --> getCurrentUser(), getBilling()  [@/lib/auth]
                        |                       |
                        |                       +--> backend billing API (see ../backend-billing/README.md)
                        +--> Notifications component, BalanceView (client)
BalanceView --> fetch /api/billing, /api/billing/topup, /api/billing/stops
               (proxied by rewrite in frontend/next.config.ts to the backend)
            --> Paddle script (cdn.paddle.com) via @/lib/paddle
```

- Who calls it: Next.js, for the route. The sidebar link comes from `app/dashboard/dashboard-nav.tsx` (shown only when plans are shown). Nothing else imports `BalanceView`.
- What it calls: `getCurrentUser`/`getBilling` from `@/lib/auth`, types and helpers from `@/lib/billing`, `loadPaddle`/`onPaddleEvent` from `@/lib/paddle`, `LegalLinks`, `Notifications`.

## Files

| File | What it holds | Where in the parts |
|---|---|---|
| `page.tsx` | Server page: `metadata`, private `Balance()` (redirects, paused note, loads data), default `BalancePage()` | [page.tsx](part-1.md#files), [metadata](part-1.md#metadata), [Balance()](part-1.md#balance-private-async-component), [BalancePage()](part-1.md#balancepage-default-export) |
| `balance-view.tsx` | Client view: `legalNames`, `dollars`, `renewal`, `Props`, `BalanceView` (top-up, polling, stops, history, drawing) | [legalNames](part-1.md#legalnames-constant), [dollars](part-1.md#dollarscents-private), [renewal](part-1.md#renewal-private), [Props](part-1.md#props-type), [BalanceView](part-1.md#balanceviewprops-exported-component) |
| `balance.module.css` | CSS module that styles both files (page, lead, corner, paused, stats, stat, total, meter, grid, card, amounts, amount, custom, money, accept, pay, error, fine, hint, stop, save, quiet, saved, order, history) | [Files](part-1.md#files) |

Also see the [settings table](part-1.md#settings-constants-and-limits), [things that bite](part-1.md#things-that-bite) and [how to change it](part-1.md#how-to-change-it).

## Key concepts

- **Plan credit first, then added balance, then card** (the card only with a subscription, `byBalance` says that there is none). This is the order the page tells the user.
- **Available** = plan credit left + added balance. Added balance can be negative.
- **Webhook then poll**: the UI never adds money. Paddle calls the server, the server adds money, the page polls `/api/billing` every 1.5 s (up to 60 s) and then calls `router.refresh()`.
- **Stops**: `stopRegionsCents` (only Solo has this one) and `stopGameCents`, saved through `/api/billing/stops`.
- **Paused billing**: when `billing.enabled` is false, only a note is shown.
- **unlimited plan**: redirected to `/dashboard`.

## Reading order for a newcomer

1. This README, then the intro of [part-1.md](part-1.md).
2. `page.tsx`: what is checked on the server.
3. `balance-view.tsx`: `Props`, then the state, then `useEffect` (Paddle), `topUp`, `saveStops`, `history`, then the JSX.
4. [ARCHITECTURE.md](../../../frontend/src/app/dashboard/balance/ARCHITECTURE.md) for flows, failures and change recipes.
5. `../backend-billing/README.md` for what the backend does with these calls.
