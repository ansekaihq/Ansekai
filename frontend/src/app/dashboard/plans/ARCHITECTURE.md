# ARCHITECTURE: dashboard/plans

Ansekai is a backend for multiplayer games. This folder is the "Plan" part of its customer dashboard (Next.js). Details of each file: [guide/en/frontend-dashboard-plans/part-1.md](../../../../../guide/en/frontend-dashboard-plans/part-1.md). Index: [README](../../../../../guide/en/frontend-dashboard-plans/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## Parts and how they talk

```
/dashboard/plans            page.tsx (server) --> SubscriptionCard (client)
                                             '--> PlanPicker (client)
/dashboard/plans/checkout   checkout/page.tsx (server) --> CheckoutForm (client)
/dashboard/plans/apply      apply/page.tsx (server)    --> ApplyForm (client)
```

- Server pages (`page.tsx` x3) read data with `getCurrentUser`, `getBilling`, `getGames`, `getPlanRequest` from `@/lib/auth`, redirect when the screen makes no sense, and pass plain props down.
- They also read `getSite` from `@/lib/site`: `site.plans` are the plans that are sold, with their limits, and `ownPlan(user)` is the one of the account, also when nobody can buy it anymore. Then it stands between the others by price, with its own limits. When the site has addresses for the mails of games (`readyMail`), `PlanPicker` adds a line with the mails a day of a plan.
- Client components talk to the backend with `fetch` on `/api/...`. `next.config.ts` rewrites `/api/:path*` to the C++ backend (routes: `backend/src/billing/billing.cpp`, `backend/src/site/plan_requests.cpp`).
- Helpers from `@/lib/billing` (`money`, `priceText`, `trialText`, `everyText`, `twelveMonthsText`, `buyable`, `shownInterval`, `pausedNote`), `@/lib/paddle` (`loadPaddle`, `onPaddleEvent`), `@/lib/countries` (`guessCountry`), `@/lib/plans` (`perksOf`, `statsOf`, `byPrice`, `ownPlan`).
- While payments are on, a paid plan without a code of Paddle isn't shown, and one without a code for a year keeps its month. Upgrade or move is a question of the price, never of the place in a list.
- `SubscriptionCard` says what the subscription really costs (`cents`, `currency`), which can be another price than the plan is sold for now. Without them it says no price.
- Pages are linked by query string only: `?plan=&interval=` and `?plan=`.

## Main data flows

Buy a paid plan:

```
PlanPicker link --> checkout/page.tsx checks --> CheckoutForm
 user ticks terms --> POST /api/billing/checkout {plan, interval, acceptTerms}
                  <-- {customerId, priceId, userId, proof}  (kept in the buyer ref)
 loadPaddle --> Paddle.Checkout.open (inline, customData.user_id and proof)
 Paddle events: checkout.loaded/updated --> totals (tax) shown in Order box
                checkout.completed --> paid=true --> poll GET /api/billing every 1500 ms
 Paddle --webhook--> backend sets plan
 poll sees subscription.plan == bought plan (or 60 s) --> /dashboard/plans
```

Downgrade to Solo: `CheckoutForm.confirm` --> `POST /api/plan {plan}` --> `/dashboard`.

Subscription actions: `SubscriptionCard.post` --> `POST /api/billing/portal|cancel|resume` --> new tab (portal) or `router.refresh()`. An account with a second subscription (`otherSubscriptions` of `GET /api/billing`) reads that it pays twice: a cancel ends every one, resume keeps the one that is shown (`subscriptionId`).

Ask the admin: `ApplyForm.send` --> `POST /api/plan-requests` --> notice with status; the admin answers by email (admin side not in this module).

## State and where it lives

- Memory (browser): React state (`interval`, `pending`, `problem`, `confirming`, `accepted`, `totals`, `paid`, form fields) and refs `buyer`, `waiting`. Lost on reload.
- Database (backend): plan, subscription, charges, plan requests, terms acceptance. This module never stores anything itself.
- Paddle: customer, subscription, payment.
- Files: none. No localStorage, no cookies set here.
- Truth after a change always comes from the server: `router.refresh()` or polling `/api/billing`.

## Threads and locks

Single-threaded browser code. The only concurrency guards are `pending` (disables buttons while a request runs), the `waiting` ref (one polling loop), and the `buyer` ref (one customer per page visit). No locks.

## Failure and recovery

- Network error: message "Can't reach the server. Check your connection."; the user can retry.
- Backend error codes in checkout: `too_many_games`, `too_much_data`, `already_subscribed`, `email_required`, else `message`.
- Paddle.js blocked or fails: message to check `cdn.paddle.com`; ticking again is blocked once `opened`, reload the page to retry.
- Webhook late: after 60 s the user goes back to `/dashboard/plans`; a refresh shows the plan when it arrives.
- Past-due payment: the card shows an alert; the user opens the Paddle portal.
- Wrong URL typed by hand: server pages redirect to `/dashboard/plans`, `/dashboard` or `/login`.

## Security boundaries

- Trusts: the session (`getCurrentUser`) and the backend answers. Does not trust the URL: `plan` and `interval` are matched against `site.plans` and `billing.intervals`.
- The card never touches this code; Paddle draws the form. The plan is turned on only by the webhook, never by the browser.
- The redirects are UX, not security. The backend must enforce games count, data size, existing subscription (hence the error codes above).
- Apply form: email comes from the account on the server, not from the form.
- Terms acceptance is sent as `acceptTerms: true` and kept by the backend.

## Performance limits

Small pages. Polling is 1 request per 1.5 s for at most 60 s. Server pages do their reads in `Promise.all`. Paddle.js is loaded only when the terms box is ticked.

## Tests

None in this folder. The texts and numbers of the cards are covered by `src/lib/plans.test.ts`, the interval a card shows by `src/lib/billing.test.ts`.

## How to add / change

1. New paid plan: the admin makes it on the page Plans of the admin side. No change here.
2. New checkout error text: add a branch in `send` of `checkout-form.tsx`.
3. New apply field: state + input in `apply-form.tsx`, JSON body in `send`, text in `errors`, backend route and `PlanRequest` in `@/lib/auth`.
4. Change the post-payment wait: the `1500` and `60_000` values in the second `useEffect` of `checkout-form.tsx`.
5. New subscription action: extend the union in `post` of `subscription-card.tsx`, add a button, add backend `/api/billing/<name>`.
6. Do not rename classes in `checkout.module.css` without checking `apply-form.tsx`, which reuses them.
7. Add a CHANGELOG.md line under Unreleased for every feature.
