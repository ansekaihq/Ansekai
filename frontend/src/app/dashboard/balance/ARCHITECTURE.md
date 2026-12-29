# Architecture: dashboard/balance

Folder: `Ansekai/frontend/src/app/dashboard/balance`. Detailed per-symbol notes: [part-1.md](../../../../../guide/en/frontend-dashboard-balance/part-1.md). Index: [README](../../../../../guide/en/frontend-dashboard-balance/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## Parts and how they talk

- `page.tsx`: server component. Guards (login, plan, billing on/off), loads data, passes props down.
- `balance-view.tsx`: client component. Draws, takes input, calls the backend and Paddle.
- `balance.module.css`: styles for both.
- Outside: `@/lib/auth` (`getCurrentUser`, `getBilling`), `@/lib/billing` (types `Balance`, `Overage`, `UsageCharge`, `dayText`, `pausedNote`), `@/lib/plans` (`ownPlan`, `freePlan`), `@/lib/paddle` (`loadPaddle`, `onPaddleEvent`), `LegalLinks`, `Notifications`. The `/api/*` calls are rewritten to the backend by `frontend/next.config.ts` (a `source: "/api/:path*"` rewrite); there is no `app/api` folder in the frontend.

```
 BalancePage --Suspense--> Balance (server)
                              |  Promise.all(getCurrentUser, getBilling)
                              v
              redirect /login | redirect /dashboard | paused <p> | Notifications + BalanceView
```

## Main data flows

Page load:
```
GET /dashboard/balance -> shell (h1, lead) -> Balance awaits data -> props -> BalanceView hydrates
```

Top-up:
```
click "Add $X" -> topUp()
  before.current = balance.cents
  POST /api/billing/topup {cents, acceptTerms:true} -> {transactionId}
  loadPaddle(env, clientToken) -> Paddle.Checkout.open(overlay)
  Paddle "checkout.completed" -> waiting=true
     loop every 1500 ms: GET /api/billing (no-store)
        stop when balance.cents != before OR 60 s passed -> router.refresh()
  (server side, not in this module: Paddle webhook adds the money)
```

Stops: `saveStops()` -> POST `/api/billing/stops {regionsCents, gameCents}` -> ok: note "Saved." + `router.refresh()`.

Who sees what depends on `overage.byBalance`: no subscription runs, so the balance pays what is above the plan. That is Solo, and a paid plan the admin gave. Both get the card with the stops, Solo with two of them and the other with the one of the game. With a subscription the card says in which order credit, balance and card pay.

## State and where it lives

- Database/backend: balance, top-ups, charges, stops, plan credit. This module never stores them.
- Browser memory (React state): `typed`, `accepted`, `pending`, `waiting`, `problem`, `stops`, `stopsNote`; ref `before`.
- Files: none. No browser storage used.
- After a change, `router.refresh()` re-runs the server component so props are new.

## Threads and locks

Single-threaded browser code. No locks. The one concurrency risk is the polling chain of `setTimeout`, which has no cleanup on unmount (see part-1 "useEffect that listens to Paddle"). The two server requests in `Balance()` run in parallel with `Promise.all`.

## How it fails and recovers

- No user: redirect to `/login`. Billing off: paused note (admin `billing.note` or `pausedNote`).
- Top-up errors mapped from codes: `email_required`, `balance_unavailable`, `too_many_topups`, else `message` or a generic text. Network or blocked `cdn.paddle.com`: "Can't reach the server or Paddle..." text. `pending` is always reset.
- Webhook slow: after 60 s the page refreshes anyway; the old number may show until a later reload.
- Stops errors: `regions_below_game`, `invalid_amount`, else generic. The user can retry.
- `saveStops()` has no try/catch, but its fetch error is turned into null by `.catch`.

## Security boundaries

- Trusts: the server for user, plan, billing and all amounts; Paddle for payment.
- Checks in the browser: amount between `minCents` and `maxCents`, terms ticked. These are comfort checks only; the backend must check again (unclear: backend checks not read here).
- The card never reaches Ansekai; Paddle's overlay takes it. Only the public `clientToken` is on the page.
- Redirect of `unlimited` and logged-out users happens on the server.
- All text is rendered by React (escaped); the admin note is put in a `<p>` as text.

## Performance limits

Tiny page. Polling is at most about 40 requests per top-up (60 s / 1.5 s). `history` is sorted on every render (size is the number of top-ups plus balance charges).

## Tests

(unclear: no test file for this folder was found; a search of `frontend/e2e`, `frontend/tests` and `e2e` for "balance" found nothing.)

## How to add / change

- New quick-pick amount: change backend billing settings; `balance.amounts` is drawn automatically.
- New top-up error text: extend the condition chain on `answer.error` in `topUp()`; the backend must send the same code.
- New stop: add to `stops` state, input, body of `saveStops()`, error text, the `Balance` type in `lib/billing.ts`, and the backend handler.
- New History row kind: add an array to `history` and pass data through `Props` from `Balance()`.
- Billing-off text: edit the `billing.enabled` branch in `page.tsx` or `pausedNote` in `lib/billing.ts`.
- New style: add a class in `balance.module.css` and use `styles.name`.
