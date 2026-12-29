# frontend-dashboard-balance — part 1: the Balance page (page.tsx, balance-view.tsx)

## What this part is

Ansekai is the game backend platform. Its web panel (the "dashboard") is a Next.js app in `Ansekai/frontend`. This part is the **Balance page** of that panel, at the route `/dashboard/balance`. The balance is money inside Ansekai, counted in cents. Two kinds of money exist: the **plan credit** (a monthly amount your plan gives, it starts again every month) and the **added balance** (money you top up yourself, it never expires). Use above the plan (rooms in more regions, usage over the plan) spends them in that order: plan credit first, then added balance, then (with a subscription) your card. Solo has no card, and neither has a paid plan that the admin gave.

The part has two files. `page.tsx` is a server component: it runs on the server, loads the user and billing data, decides what to show (redirect, "paused" note, or the real page). `balance-view.tsx` is a client component (`"use client"`): it runs in the browser, draws the numbers, handles the top-up form, the "stops" form of accounts without a card, and the history list. A third file in the folder, `balance.module.css`, is not part of this chunk (it styles both files, see "Files").

Payments go through **Paddle**, a payment company that takes the card, handles taxes and sends the invoice. The card never reaches the Ansekai server. The page asks the server for a Paddle transaction id, then opens a Paddle overlay (a popup on the page). When Paddle says the checkout is done, a webhook (a call from Paddle to the Ansekai server) adds the money; the page polls until it sees the new amount.

## How it works from start to finish

```
browser GET /dashboard/balance
  -> BalancePage (static shell: h1 + lead text)
      -> Suspense -> Balance (async server component)
           getCurrentUser() + getBilling()   (in parallel)
           no user            -> redirect /login
           plan "unlimited"   -> redirect /dashboard
           billing disabled   -> paused note
           else -> Notifications + BalanceView (client)
                     |
   user picks amount, ticks terms, clicks "Add $X"
     topUp(): POST /api/billing/topup {cents, acceptTerms:true}
        -> transactionId -> loadPaddle() -> Paddle.Checkout.open(overlay)
     Paddle event "checkout.completed"
        -> waiting=true, poll GET /api/billing every 1.5 s
           until balance.cents changed or 60 s passed
        -> router.refresh()  (server component runs again with new data)
   no card (Solo, a given plan): saveStops(): POST /api/billing/stops -> router.refresh()
```

Server side: the data comes from `getBilling()` in `@/lib/auth` and the types from `@/lib/billing`. The sidebar link to this page is made in `app/dashboard/dashboard-nav.tsx` (only when plans are shown). Nothing else imports `BalanceView`.

## Files

### `Ansekai/frontend/src/app/dashboard/balance/page.tsx` — server page: guards and loads data

It exports the page metadata, the default page component, and has one private async component. Imports: `redirect`, `Suspense`, the `Notifications` component, `getBilling`, `getCurrentUser`, `pausedNote`, the CSS module, and `BalanceView`.

#### `metadata`
A Next.js `Metadata` object. Sets the browser tab title to "Balance · Ansekai". Read by Next.js itself.

#### `Balance()` (private async component)
Loads the user and the billing state with `Promise.all([getCurrentUser(), getBilling()])` (two requests at the same time, so it is faster). Then, in this order:
1. No user: `redirect("/login")`.
2. `user.plan === "unlimited"`: `redirect("/dashboard")`. Comment in code: nothing is ever paid on a server that lifted every limit, so the page is pointless.
3. `billing.enabled` is false: returns a paragraph with the paused text. The text is the admin's `billing.note` (trimmed) or, if empty/missing, the default `pausedNote` ("Online purchases are paused for now. Contact us and we will set up {plan} for your account."). `{plan}` is replaced with "a balance" using `replaceAll`.
4. Otherwise renders a `div.corner` holding `Notifications` (props `solo` = plan is "solo", and the user `email`) and then `BalanceView` with: `balance`, `overage`, `charges` (filtered to only those with `fromBalance` true, i.e. usage charges that were paid from the balance and not from the card), `plan`, `environment` ("sandbox" or "production" for Paddle) and `clientToken` (Paddle's public client token).
Side effects: network calls to the backend through the auth/billing helpers; redirects. Called only by `BalancePage`.
Edge cases: since the check `billing.enabled` narrows the type, `billing.balance`, `billing.overage` etc. exist only in the enabled branch.

#### `BalancePage()` (default export)
The page itself. Renders `div.page`, an `h1` "Balance", a lead sentence ("Your plan gives credit every month, what you add never expires."), and `Suspense` (with `fallback={null}`, so nothing shows while data loads) around `Balance`. Called by Next.js for the route.

### `Ansekai/frontend/src/app/dashboard/balance/balance-view.tsx` — client view: numbers, top-up, stops, history

A client component. It uses `useRouter`, `useEffect`, `useRef`, `useState`, the `LegalLinks` component, the helper `dayText` and types `Balance`/`Overage`/`UsageCharge` from `@/lib/billing`, `freePlan` and the type `OwnPlan` from `@/lib/plans`, and `loadPaddle`/`onPaddleEvent` from `@/lib/paddle`.

#### `legalNames` (constant)
`{ terms: "Terms of Service", privacy: "Privacy Policy", refunds: "Refund Policy" }`. The display names for the three links `LegalLinks` fills into the sentence "I have read and accept the {terms}, the {refunds} and the {privacy}."

#### `dollars(cents)` (private)
Turns cents into text like `$12.50`. Uses the absolute value with two decimals and puts `-` before the `$` for negatives (so -250 becomes `-$2.50`). Used everywhere on the page. No side effects.

#### `renewal()` (private)
Returns the text of the first day of next month (UTC), through `dayText`. This is when the plan credit starts again. It uses the browser clock (`new Date()`), so it follows the user's machine, but calculates in UTC.

#### `Props` (type)
`balance: Balance`, `overage: Overage`, `charges: UsageCharge[]`, `plan: OwnPlan`, `environment`, `clientToken`. The `Balance` type (from `lib/billing.ts`) has: `cents` (can go under zero once use went past it), `stopRegionsCents`, `stopGameCents` (where an account without a card stops), `amounts` (quick-pick amounts), `minCents`/`maxCents` (typed amount range), `topups` (list of `{at, cents, refundedCents}`), `gifts` (list of `{at, cents}`, given by the admin; missing in answers of an older server). `Overage` has `credit` (the plan credit this month), `used` (spent of it) and `byBalance` (no subscription runs, the balance pays what is above the plan; missing in answers of an older server), among other fields this page does not use.

#### `BalanceView(props)` (exported component)
The whole interactive page. Values it computes on each render:
- `solo`: plan is "solo". Only Solo has the stop for more regions.
- `byBalance`: Solo, or `overage.byBalance`. No card stands behind such a plan. It gets the stops form (see below) instead of the "what pays first" card, and its texts do not mention the card.
- `creditLeft = max(overage.credit - overage.used, 0)` and `creditShare`: percent of credit left (0 if credit is 0), used for the meter bar width.

State (all `useState` unless noted):
- `typed`: the text in the amount box. Starts as the second quick-pick amount (`balance.amounts[1]`) or the first if there is no second, divided by 100.
- `amount = Math.round(Number(typed) * 100)`: the amount in cents.
- `fits`: amount is a finite number and between `minCents` and `maxCents` inclusive.
- `accepted`: terms checkbox.
- `pending`: the request to the server is running.
- `waiting`: the payment is done in Paddle and the page waits for the webhook.
- `problem`: error text for the top-up, or null.
- `before` (a `useRef`): the balance in cents when the top-up started. A ref, not state, so the polling loop always reads the newest value without re-rendering.
- `stops`: strings of the two stop amounts in dollars with two decimals, started from `stopRegionsCents` and `stopGameCents`.
- `stopsNote`: `{ok, text}` result message for saving stops, or null.

**The `useEffect` that listens to Paddle.** It subscribes with `onPaddleEvent` and returns the unsubscribe function (so it cleans up). It ignores every event except `checkout.completed`. On that event: `setWaiting(true)`, remember the start time, then run `look()`. `look()` fetches `/api/billing` with `cache: "no-store"`; a network error becomes null. If the response is ok it reads `{balance?: Balance}`. It stops when the new `balance.cents` differs from `before.current`, or when more than 60 seconds have passed. Stopping means `setWaiting(false)` and `router.refresh()` (re-runs the server component so all numbers update). Otherwise it calls itself again after 1500 ms with `setTimeout`. Why: the money is added by the Paddle webhook, which may arrive a bit after the overlay closes. Dependency list is `[router]`.
Edge cases: if the webhook takes over 60 s, the page refreshes anyway and the old number shows until a later reload. If the balance did not change because of something unrelated (for example a charge at the same moment), it may stop early or late. The timeout chain has no cleanup, so if the component unmounts, a pending `setTimeout` can still run once more and call state setters on an unmounted component (harmless in React 18+, but it will keep polling until the 60 s end).

**`topUp()` (async inner function).** Sets `pending`, clears `problem`, stores `before.current = balance.cents`. POSTs JSON `{cents: amount, acceptTerms: true}` to `/api/billing/topup`. Reads the answer `{error?, message?, transactionId?}` (a bad JSON body becomes `{}`). If the response is not ok or no `transactionId`, it maps the error code to a human text:
- `email_required`: the account has no email, Paddle sends invoices to one; the admin adds it on the Setup page of the admin side.
- `balance_unavailable`: balances can't be bought on this server yet.
- `too_many_topups`: many top-ups in an hour; finish an open one or try later.
- anything else: `answer.message` or "Something went wrong. Try again."
Otherwise it calls `loadPaddle(environment, clientToken)` (loads the Paddle script from cdn.paddle.com, once) and `paddle.Checkout.open` with the `transactionId` and settings: overlay display, light theme, `allowLogout: false`, `showAddDiscounts: false`. A thrown error (network, or script blocked) becomes the "Can't reach the server or Paddle..." text. At the end `setPending(false)`. Called by the pay button's `onClick`. Note: the button is disabled unless `accepted` and `fits`, so the server gets `acceptTerms: true` only after the box is ticked. The server should still check the amount range itself (unclear: server-side checks are in the backend, not read in this part).

**`saveStops()` (async inner function, only `byBalance`).** Clears the note, POSTs `{regionsCents, gameCents}` (dollar text times 100, rounded) to `/api/billing/stops`. The server refuses a stop of the regions below the one of the game. Without the field for it, on a plan that isn't Solo, the page sends the higher one of both, so it follows the game. A network failure becomes null. On ok: note "Saved." and `router.refresh()`. On error maps: `regions_below_game` to "More regions have to stop at the same amount as the game or before it."; `invalid_amount` to "More regions keep $1.00 at least and the game $0.50."; anything else to "Couldn't save that. Try again." The code comment says both stops keep a little of the balance so running rooms can end by themselves. There is no client-side validation here; the server decides. Empty input becomes 0 cents, which the server will refuse as invalid_amount.

**`history`.** A list built from `balance.topups` (text "Added", positive cents, note "$X refunded" (via `dollars(refundedCents)`) when `refundedCents > 0`), `balance.gifts` (text "Gift", positive cents) and `charges` (the usage charges paid from the balance; text is "Use above the credit" for Solo, else "Use above <PlanName>"; negative cents). Sorted newest first by comparing ISO date strings with `localeCompare` (works because ISO strings sort by time).

**What it draws.**
1. `section.stats` with three boxes: "Available" (`creditLeft + balance.cents`, with a hint for Solo, for another plan without a card, and for one with a card), "Plan credit" (`creditLeft`, an accessible `role="meter"` bar, text "Of $X this month, starts again on <renewal>. Goes first."), and "Added" (`balance.cents`, "Never expires. Goes after the plan credit", plus ", before your card." with a subscription).
2. `div.grid` with the "Add balance" card: quick-pick buttons (`role="radio"`, checked when the amount equals the button; the label drops ".00", so `$10.00` shows as `$10`), a number input for any amount (min/max from the balance, step 1), an error line when not `fits` and the box is not empty ("From $min to $max at once."), the terms checkbox with `LegalLinks`, the pay button, the problem line (`role="alert"`), and a fine-print line that Paddle handles payment and the card never reaches this server. The pay button is disabled when not accepted, not fits, pending or waiting. Its label: "Adding it to your balance..." while waiting, "Opening Paddle..." while pending, `Add $X` when valid, else "Add balance".
3. Second card in the grid: with `byBalance`, "When it runs low" with two number inputs on Solo (regions stop, min 1, and game stop, min 0.5, both step 0.5), only the second one on another plan, and a Save button with a status message. A hint line says: "Both stop smoothly: nothing new starts, rooms that run end by themselves, paid from what is left." With one stop it begins with "It stops smoothly". Meaning: "Stop more regions" means new rooms open only in the first region and the game's home region; "Stop the game" means players can't start anything new until more is added. With a subscription, "What pays first": an ordered list (plan credit, added balance, card every week up to the limits on the Plan page).
4. If `history` is not empty, a "History" card; each row shows the text, date (`dayText`) and note, and the amount with `data-sign` set to "minus" or "plus" (for CSS color), plus sign added for positives.
Row keys are `at + text`; two entries with the same time and text would clash (edge case).

### `Ansekai/frontend/src/app/dashboard/balance/balance.module.css` — styles (not in this chunk)
One line: the CSS module for both files (page, lead, corner, paused, stats, stat, total, meter, grid, card, amounts, amount, custom, money, accept, pay, error, fine, hint, stop, save, quiet, saved, order, history). Not read for this part, so the exact rules are unclear.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `legalNames` | Terms of Service / Privacy Policy / Refund Policy | Link names inside the accept sentence |
| Poll interval | 1500 ms | Wait between looks at `/api/billing` after a payment |
| Poll timeout | 60 000 ms | Stop looking after this long and refresh anyway |
| `balance.amounts` | from server | Quick-pick amounts in cents |
| `balance.minCents` / `maxCents` | from server | Allowed typed amount range (inclusive) |
| Default typed amount | `amounts[1]` else `amounts[0]` | Starting value of the box |
| Regions stop minimum (UI) | $1.00, step 0.5 | Matches the server error text |
| Game stop minimum (UI) | $0.50, step 0.5 | Matches the server error text |
| Paddle checkout | overlay, light, no logout, no discounts | Options for `Checkout.open` |
| `pausedNote` | "Online purchases are paused..." | Default text when billing is disabled |

## Things that bite

- The balance only grows when the Paddle webhook arrives. The UI never adds money itself; it only polls. If the webhook is slow or broken, the user pays and sees nothing for 60 s.
- `before.current` is set when `topUp()` starts, not when the payment completes. A change of balance for another reason in between would end the wait early.
- `unlimited` plans are redirected away; an `unlimited` user opening this URL ends at `/dashboard`.
- The "paused" branch replaces `{plan}` with the words "a balance", so a custom admin note should make sense with that.
- `charges` are filtered to `fromBalance` only; card-paid charges never show in this history.
- `Available` is `creditLeft + balance.cents`. `balance.cents` can be negative (use past it), so Available can be lower than the plan credit.
- Error texts are matched by exact codes (`email_required`, `balance_unavailable`, `too_many_topups`, `regions_below_game`, `invalid_amount`). If the backend renames a code, the user sees the generic text.
- The `/api/billing/*` routes are Next.js route handlers or proxies (unclear: no `app/api/billing` folder exists in `frontend/src`, so they are probably proxied elsewhere, for example in Next config or middleware; not checked).
- Texts here are English only, on purpose (see the project's note that notices stay English).
- Number inputs use `Number(typed)`; commas as decimal marks (like `12,5`) become NaN and the amount is rejected by `fits`.

## How to change it

- **Add a new quick-pick amount:** not done here. `balance.amounts` comes from the backend billing settings; change it there. The buttons in `BalanceView` are drawn from that array automatically.
- **Add a new top-up error message:** in `balance-view.tsx`, extend the chain of conditions on `answer.error` inside `topUp()`. Make sure the backend returns the same code.
- **Add another stop:** add a field to the `stops` state, a labelled input in the "When it runs low" card, include it in the JSON body of `saveStops()`, add its error text, and extend the `Balance` type in `lib/billing.ts` and the `/api/billing/stops` handler.
- **Show another kind of row in History:** add an array to the `history` spread in `BalanceView` with `{at, text, cents, note}` and pass the data through `Props` from `Balance()` in `page.tsx`.
- **Change what a non-unlimited plan sees when billing is off:** edit the `billing.enabled` branch in `Balance()` in `page.tsx`, or change `pausedNote` in `lib/billing.ts`.
