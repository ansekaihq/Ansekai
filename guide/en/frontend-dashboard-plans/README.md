# frontend-dashboard-plans (module index)

## What it is

Ansekai is a backend service for multiplayer games. Its website has a customer dashboard, a Next.js app in `Ansekai/frontend`. This module is the "Plan" area of that dashboard, at `/dashboard/plans`. A game developer sees their plan, sees their Paddle subscription (Paddle = the company that takes the card, does the taxes and sends invoices), and changes plan.

It has three screens:

1. `/dashboard/plans`: subscription card plus one box per plan.
2. `/dashboard/plans/checkout?plan=&interval=`: the payment page.
3. `/dashboard/plans/apply?plan=`: a form to ask the admin for a plan without paying.

It is all front-end code. The site never sees the card.

## Where it sits

```
browser --> Next.js pages (this module, server components)
                |-- read: getCurrentUser, getBilling, getGames, getPlanRequest  (@/lib/auth)
                '-- render client components (this module)
client components --fetch /api/...--> Next rewrite --> C++ backend (src/billing, src/site/plan_requests)
client components --Paddle.js--> Paddle (card, tax)   Paddle --webhook--> backend --> plan turned on
```

- Who calls it: the user's browser. Links to `/dashboard/plans` come from the dashboard home, layout, nav, games panel, account page and the spend-limit component.
- What it calls: backend routes `/api/billing`, `/api/billing/checkout`, `/api/billing/portal`, `/api/billing/cancel`, `/api/billing/resume`, `/api/plan`, `/api/plan-requests`, and Paddle.js through `@/lib/paddle` helpers. `next.config.ts` rewrites `/api/:path*` to the backend.

## Files

| File | What it holds | Where |
|---|---|---|
| `page.tsx` | plans page gate and layout | [part-1](part-1.md#ansekaifrontendsrcappdashboardplanspagetsx--the-plans-page-server-component) |
| `plan-picker.tsx` | one box per plan, month/year switch | [part-1](part-1.md#ansekaifrontendsrcappdashboardplansplan-pickertsx--one-box-per-plan-client-component) |
| `subscription-card.tsx` | subscription box, portal, cancel, resume, usage charges | [part-1](part-1.md#ansekaifrontendsrcappdashboardplanssubscription-cardtsx--the-subscription-box-client-component) |
| `plan-jams.tsx` | the game jams of the account, below the plans | [frontend-jams](../frontend-jams/part-1.md#the-jams-on-the-page-plan) |
| `plans.module.css` | styles of the three above | [part-1](part-1.md#ansekaifrontendsrcappdashboardplansplansmodulecss--styles-of-the-plans-page) |
| `checkout/page.tsx` | checkout gate (redirects) | [part-1](part-1.md#ansekaifrontendsrcappdashboardplanscheckoutpagetsx--checkout-gate-server-component) |
| `checkout/checkout-form.tsx` | Paddle inline checkout, polling, free downgrade | [part-1](part-1.md#ansekaifrontendsrcappdashboardplanscheckoutcheckout-formtsx--the-payment-page-client-component) |
| `checkout/checkout.module.css` | checkout styles (also reused by apply) | [part-1](part-1.md#ansekaifrontendsrcappdashboardplanscheckoutcheckoutmodulecss--styles-of-the-checkout) |
| `apply/page.tsx` | apply gate | [part-1](part-1.md#ansekaifrontendsrcappdashboardplansapplypagetsx--apply-gate-server-component) |
| `apply/apply-form.tsx` | request form | [part-1](part-1.md#ansekaifrontendsrcappdashboardplansapplyapply-formtsx--the-request-form-client-component) |
| `apply/apply.module.css` | apply form styles | [part-1](part-1.md#ansekaifrontendsrcappdashboardplansapplyapplymodulecss--styles-of-the-apply-form) |

Also: [constants and limits table](part-1.md#settings-constants-and-limits), [things that bite](part-1.md#things-that-bite), [how to change it](part-1.md#how-to-change-it). Architecture: [ARCHITECTURE.md](../../../frontend/src/app/dashboard/plans/ARCHITECTURE.md). Turkish: [../../tr/frontend-dashboard-plans/README.md](../../tr/frontend-dashboard-plans/README.md).

## Key concepts

- Server component: runs on the Next.js server, reads data, redirects. Client component (`"use client"`): runs in the browser, holds state.
- Plan: `solo` (free), paid plans the admin made (`/api/site` has those that are sold), `unlimited` (server with no limits; the page redirects away). They stand by price.
- Own plan: what the account has, also when nobody can buy it any more (`ownPlan` in `@/lib/plans`).
- Interval: `month` or `year`. While Paddle has no price for a year it is shown as ten months.
- Offers: real prices and trials from Paddle. The price of the plan is only the fallback.
- Webhook: Paddle calls the backend after payment; the backend turns the plan on. The browser only polls `/api/billing`.
- Usage charge: money for use above what the plan includes, charged every week once it is more than a dollar.
- Plan request: a form asking the admin for a plan for free (jam, school).
- A running subscription keeps its plan; to switch, cancel, wait for the end, buy again.

## Reading order

1. [part-1 "What this part is" and "How it works"](part-1.md#what-this-part-is).
2. `page.tsx`, then `plan-picker.tsx`.
3. `checkout/page.tsx`, then `checkout/checkout-form.tsx` (the hard one).
4. `subscription-card.tsx`.
5. `apply/page.tsx`, `apply/apply-form.tsx`.
6. [ARCHITECTURE.md](../../../frontend/src/app/dashboard/plans/ARCHITECTURE.md) for flows, failures and recipes.
