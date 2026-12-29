# frontend-dashboard-plans — part 1: plans page, checkout, apply form, subscription card

## What this part is

Ansekai is a backend service for multiplayer games. Its website has a customer dashboard (a Next.js app in `Ansekai/frontend`). This part is the "Plan" area of that dashboard, at the address `/dashboard/plans`. It is where a game developer sees their plan (Solo is the free one, then paid ones, and "unlimited" on servers that lifted every limit), sees their Paddle subscription, and changes plan.

Paddle is the company that takes card payments, handles taxes and sends invoices. The site never sees the card. There are three screens:

1. `/dashboard/plans` shows the subscription card (if there is one) and a picker with one box per plan.
2. `/dashboard/plans/checkout?plan=...&interval=...` is the payment page. For a paid plan it opens the Paddle checkout inside the page. For the free plan (a cheaper move, "downgrade") it just asks the server to switch.
3. `/dashboard/plans/apply?plan=...` is a form to ask the admin for a plan without paying (for example a game jam or a school project). The admin reviews it and emails the answer.

All files here are front-end code. They call backend routes under `/api/...` (`/api/plan-requests`, `/api/billing`, `/api/billing/checkout`, `/api/billing/portal`, `/api/billing/cancel`, `/api/billing/resume`, `/api/plan`). Those routes are not in this folder. Grep found no matching route folder under `frontend/src/app/api`, so they are served some other way: `next.config` has a rewrite that sends `/api/:path*` to the backend URL.

## How it works from start to finish

Each `page.tsx` is a server component. It reads the user and billing data from the backend (`getCurrentUser`, `getBilling`, `getGames`, `getPlanRequest` in `@/lib/auth`), decides whether the page makes sense, redirects if not, and otherwise renders a client component that holds the interactive part.

```
/dashboard/plans (page.tsx)
   |-- SubscriptionCard  --POST /api/billing/portal|cancel|resume--> backend
   '-- PlanPicker  --link--> /dashboard/plans/checkout?plan=&interval=
                                  |
                      checkout/page.tsx (checks, redirects)
                                  |
                           CheckoutForm
          paid plan:  tick terms box -> POST /api/billing/checkout
                      -> Paddle.js inline checkout -> "checkout.completed"
                      -> poll GET /api/billing until the webhook set the plan
                      -> go back to /dashboard/plans
          free plan:  button -> POST /api/plan -> /dashboard
          can't pay:  link -> /dashboard/plans/apply?plan=
                                  |
                      apply/page.tsx -> ApplyForm -> POST /api/plan-requests
```

A plan never changes with one click on the picker: every change goes through the checkout page. A running subscription keeps its plan and interval. To switch, the user cancels it on the plans page, keeps it until the period ends, then buys another one.

After Paddle takes the payment, the plan is not turned on by the browser. Paddle sends a webhook (a call from Paddle to the backend) and the backend then sets the plan. The browser only waits and looks.

## Files

### `Ansekai/frontend/src/app/dashboard/plans/page.tsx` — the plans page (server component)

Imports `PlanPicker`, `SubscriptionCard` and the `plans.module.css` styles. Called by Next.js for the route `/dashboard/plans`. Links to it come from the dashboard home, the dashboard layout, the nav, the games panel, the account page and the spend-limit component.

#### `metadata`
Sets the browser tab title to "Plan · Ansekai".

#### `Plans()` (private async function)
Loads the user, the billing info and the site in parallel (`Promise.all`).
- No user: redirects to `/login`.
- `user.plan === "unlimited"`: redirects to `/dashboard`, because there is nothing to buy on a server that lifted every limit.
- `subscription` is `billing.subscription` when billing is enabled, otherwise `null`.
- `own` is `ownPlan(user, site.plans)`: the plan of the account with its name, price and limits, also when nobody can buy it any more.
- Renders `SubscriptionCard` only when billing is enabled, then `PlanPicker` with the plans that are sold (`site.plans`), `own`, the subscription, `intervals` and `offers` (both `null` when billing is off), and `mails`, which is true when the site has addresses for the mails of games.
Side effects: three backend reads. Edge case: if the backend call fails inside `getBilling` the behavior depends on that function (unclear: not read here).

#### `PlansPage()` (default export)
The page itself. Draws the heading "Choose your plan", a short lead line, and wraps `Plans` in `Suspense` with an empty fallback so the shell appears while data loads.

### `Ansekai/frontend/src/app/dashboard/plans/plan-picker.tsx` — one box per plan (client component)

`"use client"` because it keeps the chosen billing interval in state.

#### `PlanPickerProps` (type)
- `plans`: the plans that are sold.
- `own`: the plan of the account (`OwnPlan`). It has a box also when it isn't sold any more, with a line that says so.
- `subscription`: the running subscription or `null`.
- `intervals`, `offers`: what Paddle sells, and its real prices and trials, or `null`.
- `mails`: games can write from an address of ours, so the box of a plan also says how many mails a day it has.

#### `PlanPicker(props)`
Starts with `wanted` = the subscription's interval, or `"month"`. `shown` are the plans with a box, by price: those that are sold and the own one. While payments are on a paid plan without a code of Paddle stays away, it would lead nowhere. `columnsFor` sets how many stand in a row. The switch for months and years is there when one of them can be bought for a year.

Per plan it works out:
- `free`: the plan is `freePlan` (`solo`).
- `interval`: `shownInterval`, a plan that isn't sold for a year keeps its month, and an own plan nobody can buy any more shows its price a month. Whoever pays for the plan sees the interval that is picked.
- `active`: it is the current plan and (it is free, or there is no subscription for it, or the subscription interval equals the shown interval). So with a yearly subscription, the monthly view does not mark that plan as yours.
- `trial`: empty for the free plan or when a subscription already exists (a trial is for a first subscription). Otherwise `trialText(offers[plan][interval].trial)`.
- `label`: "Your plan", or "Upgrade to X" for a dearer plan, or "Move to X" for a cheaper one.
- The perks: `perksOf(plan, "en", mails)`, for the own plan from its own limits.

Price drawing: whoever pays for a plan sees what the subscription really costs (`subscription.cents`), the plan can be sold for another price by now. A plan somebody was given can be another one than the subscription pays for (`paid` is null then), it shows its own price. With a trial, the real price is struck through and zero is shown (`money(0, currency)`); with a yearly view and no trial, the "twelve months" price is struck through and the yearly price shown. The line below says "<trial>, then <price> <every>" or just the every-text, the note of the plan stands under it.

Button: if the plan is active, or any subscription exists, a non-clickable span is shown ("Your plan" or "After your subscription ends"). Otherwise a `Link` goes to `/dashboard/plans/checkout?plan=<id>&interval=<interval>`; the free plan sends no interval. The footer text explains Paddle, taxes, and that use above the plan is charged every week, once it is more than a dollar. When a subscription exists it adds the sentence about cancelling first.

Edge case: with "Yearly" picked, a plan that is only sold by the month shows its month and leads there.

### `Ansekai/frontend/src/app/dashboard/plans/subscription-card.tsx` — the subscription box (client component)

#### `chargeWords` (constant)
Maps a usage charge status to a sentence: `charged` "Charged", `waiting` "Waiting for the payment to go through", `failed` "Couldn't charge, tried again soon", `uncollectible` "Not charged", `unsure` "On its way to Paddle".

#### `reasonWords` (constant)
Maps the charge reason: `week` "Weekly", `cancel` "Before the cancel", `end` "Before the subscription ended".

#### `monthText(month)` (private)
Turns "2026-12" into "December 2026" (en-GB, UTC) by building a date from `${month}-01T00:00:00Z`. Used to list the months a charge covers.

#### `SubscriptionCard({ subscription, others, charges, plans })`
Shows what the account pays, when it renews or ends, and buttons to open Paddle's portal (card and invoices), cancel, or resume. A "usage charge" is money charged for use above what the plan includes (see the footer of the picker).

State: `pending` (which request runs: portal, cancel, resume or none), `problem` (error text), `confirming` (the user pressed "Cancel subscription" once).

##### `post(path)` (inner async function)
Sends `POST /api/billing/<portal|cancel|resume>` with body `{}`. On a non-OK answer shows `message` from the body or "Paddle didn't answer. Try again in a moment.". For `portal` with a `url` it opens that URL in a new tab with `noopener`. For anything else it clears `confirming` and calls `router.refresh()` so the server page reloads its data. Network errors show "Can't reach the server. Check your connection.". Always clears `pending` at the end. Note: a successful `portal` answer without a `url` falls into the refresh branch.

Rendering:
- Returns `null` if there is no subscription and no charges.
- Title: plan name (`paidPlanName` if set, else `planName`) plus yearly/monthly. For a server that doesn't say the names yet they come from `plans`.
- The price is what the subscription really costs (`cents`, `currency`), never what the plan is sold for now. Before Paddle was asked about it nobody knows, then the sentence goes without a price.
- The sentence under it has four cases in order: `cancelAt` set (ends on that day, then Solo); `paidPlan` set (the dearer plan is paid until `paidUntil`, then the cheaper plan at its price); status `trialing` (free trial until period end, then price); otherwise price and renew date.
- Buttons: "Card and invoices" always; if `cancelAt` is set, "Keep <plan>" (resume); else if `confirming`, a red "Yes, cancel"; else "Cancel subscription". All are disabled while any request runs.
- When confirming, a small note explains the plan stays until the period ends and that unpaid use above the plan is charged now when it is over $1 (text only; the rule itself lives in the backend).
- Status `past_due` shows an alert about the failed payment.
- `others` are subscriptions that run next to the first one, like from two checkouts that were open at once. Those without a cancel show an alert that names them: a cancel ends them all, "Keep" goes on with the one the card shows, it sends its id as `subscriptionId`.
- Charges: a list with date, the months covered, the amount (`cents / 100` with two decimals), the reason, "Paid from your balance" or the status words, and a refunded amount when `refundedCents > 0`.
Edge cases: the list key is `charge.at`, so two charges with the same timestamp would clash.

### `Ansekai/frontend/src/app/dashboard/plans/plans.module.css` — styles of the plans page
One CSS module for the page, the picker and the subscription card: page layout, plan boxes (`.plans`, `.plan`, `.active`, `.price`, `.note`, `.struck`, `.perks`, `.choose`, `.chosen`, `.up`), the monthly/yearly switch (`.intervals`, `.picked`), the usage-charge list (`.charges`), the billing footer (`.billing`), the subscription box (`.subscription`, `.subscriptionHead`, `.subscriptionActions`, `.quiet`, `.danger`), and messages (`.message`, `.notice`, `.error`, `.fine`, `.warning`). Some classes are listed twice because a second rule sits inside a media query (`max-width: 860px` for `.plans`, `prefers-reduced-motion` for `.choose`). Some classes (`.message`, `.notice`) are not used by the files in this part.

### `Ansekai/frontend/src/app/dashboard/plans/checkout/page.tsx` — checkout gate (server component)

#### `metadata`
Title "Checkout · Ansekai".

#### `Checkout({ searchParams })` (private)
Reads user, billing, the site and the query (`plan`, `interval`) together. No user: `/login`. Finds the wanted `plan` among those that are sold (`site.plans`), the own one is `ownPlan(user, sold)`. `interval` is `"year"` only if the query says so, else `"month"`. `subscribed` means billing is enabled and a subscription exists.

It redirects (to `/dashboard` for the unlimited plan, else `/dashboard/plans`) when any of these is true: the plan isn't sold, the plan equals the current one, a subscription runs, or it can't be bought for that interval (`buyable`). Otherwise it loads the games and the plan request, and renders `CheckoutForm` with `gameCount = games.length` and `askedFor`, the name of the plan in that request.

Why: so nobody lands on a payment page that cannot work, even by typing the URL by hand. Note this check does not stop a downgrade when billing is disabled; the backend must enforce limits too (see `too_many_games` below).

#### `CheckoutPage()` (default export)
Wraps `Checkout` in `Suspense`; passes `searchParams` (a promise in Next 15+) cast to the expected shape.

### `Ansekai/frontend/src/app/dashboard/plans/checkout/checkout-form.tsx` — the payment page (client component)

#### `CheckoutFormProps` (type)
`plan` (wanted), `interval`, `current` (the own plan with its limits), `gameCount`, `billing`, `asking` (`open`: is the apply form open; `request`: the latest plan request of the account), `askedFor`.

#### `frame` (constant)
`"paddle-checkout"`. The CSS class of the div where Paddle.js draws its inline checkout. It is used as `frameTarget` in `Checkout.open`.

#### `subscribeNever` (constant)
A no-op subscribe for `useSyncExternalStore`: the browser language never changes under the page, so there is nothing to listen to.

#### `legalNames` (constant)
Names for the legal links: terms "Terms of Service", privacy "Privacy Policy", refunds "Refund Policy". Passed to `LegalLinks`, which fills the `{terms}`, `{refunds}`, `{privacy}` slots of the sentence.

#### `CheckoutForm(props)`
Main component. Derived values: `free` (plan is solo), `up` (price higher than current), `offers`, `offer` for this plan and interval.

State and refs: `pending`, `opened` (Paddle frame opened), `paid`, `problem`, `accepted` (terms box), `guessed` (country from the browser language via `useSyncExternalStore(subscribeNever, guessCountry, () => "")`; the server snapshot is empty so hydration matches), `totals` (currency, today totals, recurring totals from Paddle), `waiting` ref (polling started, stops double start), `buyer` ref (customer id, price id, user id and proof returned by the backend, kept so ticking again does not create another customer).

##### First `useEffect` (totals)
Subscribes with `onPaddleEvent`. On `checkout.loaded` or `checkout.updated` with `data.totals`, stores currency (default "USD"), today's totals and recurring totals. Returns the unsubscribe function. These totals include the tax, which Paddle counts for the buyer's country.

##### Second `useEffect` (after payment)
On `checkout.completed` (once, guarded by `waiting`): sets `paid`, then `look()` polls `GET /api/billing` with `cache: "no-store"` every 1500 ms. It stops and goes to `/dashboard/plans` (push and refresh) when the subscription's plan equals the bought plan, or after 60 seconds anyway. Depends on `plan.id` and `router`. Edge case: after 60 seconds the user is sent back even if the webhook has not arrived yet, so the plan may show late. A failed fetch counts as "not yet".

##### `send(path, body)` (inner)
POSTs JSON. Sets `pending`, clears `problem`. On a non-OK answer maps `error` codes to messages: `too_many_games` (uses `gameCount` and the plan name), `too_much_data`, `already_subscribed`, `email_required` (Paddle needs an email for invoices; the admin adds it on the Setup page of the admin side), else `message` or "Something went wrong. Try again.". Returns the parsed answer on success and `null` on failure (and clears `pending` on failure only; on success the caller decides).

##### `openCheckout(countryCode)` (inner)
Does nothing if billing is off or no country. If `buyer` is empty, calls `send("/api/billing/checkout", { plan, interval, acceptTerms: true })` and needs `customerId`, `priceId` and `userId` back, with the `proof` of the checkout. Then `loadPaddle(environment, clientToken)` and `paddle.Checkout.open` with the one price, the customer, the country, `customData: { user_id, proof }` (the webhook takes a new subscription only with this proof, the server made it for this customer and this account), and settings: inline display in the `frame` target, initial height 450, transparent style, light theme, `one-page` variant, no logout, no discount box. Sets `opened`. On a thrown error shows that Paddle did not load and to check that `cdn.paddle.com` is not blocked. Ends with `setPending(false)`. The card goes to Paddle only.

##### `accept(event)` (inner)
Handler of the terms checkbox. Stores the state; when ticked, and not already opened or pending, opens the checkout at once with `guessed || "US"`. The backend keeps the acceptance (`acceptTerms: true` is sent). Once `opened`, the box is disabled so it cannot be unticked.

##### `confirm()` (inner)
For the free plan: `POST /api/plan` with `{ plan }`; on success goes to `/dashboard` and refreshes.

Rendering: `price`, `before`, `after` (`statsOf` rows of current and wanted plan, written from their limits), `needsCheckout = !free`, `trial` text, `title` ("Upgrade to X" or "Move to X") and `lead` (three variants: nothing to pay; free trial then price; price today then every period).

Left column, in this order of branches: (1) paid plan and a pending plan request: notice that it is being reviewed; (2) paid plan and billing disabled: the admin note (`billing.note` or `pausedNote`, with `{plan}` replaced) and, if the apply form is open and it is an upgrade, an "Apply for X" link; (3) paid plan with billing on: the terms box, "Getting the payment ready...", the empty Paddle frame div (hidden until `opened` and not `paid`), problem alert, and the Paddle note; when `paid`, "Payment received. Turning on X..." replaces the box; (4) free plan: explanation and a "Move to X" button. Below that, when billing is on, the form is open, it is an upgrade and no request is pending, a link "Can't pay online? Apply for X instead".

Right column ("Order"): hero image `/characters/mage.webp`, plan name, price with strike-through rules like the picker, a stats list showing old value struck and new value, and a total list: Tax (only when Paddle's totals have tax above 0), Today (Paddle total, else trial zero, else price; "$0" for free), and the recurring line (Paddle recurring total, or the price).

### `Ansekai/frontend/src/app/dashboard/plans/checkout/checkout.module.css` — styles of the checkout
Page, back link, two-column layout, main card, lead, form, terms box (`.accept`), struck price, Paddle frame (`.paddle`), messages (`.problem`, `.notice`, `.fine`, `.plain`), the pay button (`.pay`), the order summary (`.summary`, `.hero`, `.price`, `.stats`, `.total`) and the apply link (`.apply`). The apply form also imports this file, as `checkout`, to reuse `.page`, `.back`, `.main`, `.lead`, `.notice`, `.spaced`, `.problem` and `.pay`.

### `Ansekai/frontend/src/app/dashboard/plans/apply/page.tsx` — apply gate (server component)

#### `metadata`
Title "Apply for a plan · Ansekai".

#### `Apply({ searchParams })` (private)
Loads user, plan request state, the site and the query. No user: `/login`. Redirects to `/dashboard/plans` if the form is closed (`asking.open` false) or the plan is `unlimited`. `choices` are the plans that are sold, not free and dearer than the one of the user, the cheapest first; if none, redirect. The default `plan` is the one in the query if it is among the choices, else the first choice. Renders `ApplyForm` with only `id` and `name` of each choice.

#### `ApplyPage()` (default export)
Suspense wrapper, like the others.

### `Ansekai/frontend/src/app/dashboard/plans/apply/apply-form.tsx` — the request form (client component)

#### `ApplyFormProps` (type)
`user`, `plan` (default wanted), `choices`, `request` (latest request or `null`).

#### `errors` (constant)
Maps backend error codes to text: `invalid_name`, `invalid_plan`, `invalid_text`, `plan_requests_closed`. Other codes fall back to "Couldn't send it. Try again.".

#### `ApplyForm(props)`
`waiting` is the request if its status is `pending`. State starts from it, so a waiting request comes back filled in and sending again changes it: kind (individual or company), name (default `user.displayName`), company, wanted plan, purpose, message. Also `pending`, `sent`, `problem`.

##### `send(event)` (inner)
Prevents the default submit, `POST /api/plan-requests` with `{ kind, name, company, plan, purpose, message }`. On OK with `request` it stores it in `sent`; else shows the mapped error. Network failure: "Can't reach the server. Check your connection.". The email is not sent: it comes from the account on the server.

##### `nameOf(id)` (inner)
Name of a choice. A request can still name a plan that isn't sold any more, then the text goes without a name.

Rendering: back link, title, lead; a status notice once `sent`; a segmented control Individual/Company; name (max 120 chars, required); company name only for companies (required then); read-only email; a `Select` for the plan; purpose (max 500, required); optional message (max 2000, textarea); error alert; submit button ("Send the request" or "Update the request"). Edge case: company text stays in state when the user switches back to Individual, and is still sent (unclear: whether the backend ignores it).

### `Ansekai/frontend/src/app/dashboard/plans/apply/apply.module.css` — styles of the apply form
Four classes: `.card` (the form card), `.form` (vertical layout), `.row` (two fields side by side) and `.field` (label plus input).

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `frame` (checkout-form) | `"paddle-checkout"` | Class of the div Paddle draws the checkout in |
| polling gap | 1500 ms | Wait between looks at `/api/billing` after payment |
| polling limit | 60 000 ms | Then go back to the plans page anyway |
| `frameInitialHeight` | `"450"` | First height of the Paddle frame |
| Paddle variant, theme | `one-page`, `light` | Checkout look |
| default country | `"US"` | Used when the browser language gives none |
| name / company max | 120 | Apply form |
| purpose max | 500 | Apply form |
| message max | 2000 | Apply form |
| `chargeWords`, `reasonWords` | see above | Texts for usage charges |
| `pausedNote` (lib/billing) | "Online purchases are paused..." | Default text when billing is off |
| `monthsInYear` (lib/billing) | 10 | A year while Paddle has no price for it: ten times the month, so two months free |

## Things that bite

- The page `redirect()` calls are the only guard. The backend must check the same rules (games count, data size, existing subscription), which is why the form maps `too_many_games`, `too_much_data` and `already_subscribed`.
- The plan is turned on by Paddle's webhook, not by the browser. If the webhook is slow, the user can be sent back after 60 seconds with the old plan still shown.
- `buyer` is kept in a ref so ticking the box again does not create a second customer. `waiting` stops a second polling loop.
- The tax in the summary appears only after Paddle sends `checkout.loaded`/`checkout.updated`; until then the site price is shown.
- `guessed` is empty on the server render and filled on the client. Do not read the language directly during render, or hydration will mismatch.
- The apply form reuses `checkout.module.css`; renaming a class there breaks it.
- `searchParams` is a promise; it is awaited inside `Promise.all`.
- Prices come from Paddle (`offers`), the price of the plan is only the fallback. What a subscription costs is in the subscription.
- The own plan may not be among `site.plans`: it isn't sold any more, or the admin gave it. Never look it up there, take `ownPlan`.
- Keep texts free of text arrows; the project uses the `Arrow` icon component instead.

## How to change it

1. Add a new paid plan: nothing to do here. The admin makes it on the page Plans of the admin side ([frontend-app-admin, part 3](../frontend-app-admin/part-3.md#planstsx--the-page-plans)), and the picker, the checkout and the apply form have it at once.
2. Add a new backend error message in the checkout: add a branch in `send` in `checkout/checkout-form.tsx` (the chain of `answer.error` checks).
3. Add a new apply field: add state and an input in `apply/apply-form.tsx`, add it to the JSON body in `send`, add an error text in `errors`, style with `apply.module.css`, and update the backend route and `PlanRequest` in `@/lib/auth`.
4. Change the post-payment wait: edit the `1500` and `60_000` values in the second `useEffect` of `checkout-form.tsx`.
5. Add a subscription action (for example "pause"): add its name to the union in `post` and `pending` state in `subscription-card.tsx`, a button in `subscriptionActions`, and the backend route `/api/billing/<name>`.
