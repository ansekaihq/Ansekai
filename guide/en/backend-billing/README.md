# backend-billing — module index

## What this module is

Ansekai is a game backend: studios and players use it to run online games. Some accounts pay for it. The billing module is the part of the backend that takes the money and keeps every account on the right plan.

In plain words, billing does these jobs:

1. It sells **plans** (studio, live, and so on) through **Paddle**. Paddle is the payment company. It keeps the cards, makes the invoices and pays the taxes. Ansekai never sees a card number. It only calls Paddle's HTTP API and listens to Paddle's **webhooks** (HTTP calls Paddle sends to us when something happened).
2. It moves an account between plans when Paddle says so, and when the admin gives or ends a plan by hand (a **gift**).
3. It charges **overage**: money a game spends above the credit its plan includes. Overage is charged to the card every week, up to limits the developer set.
4. It keeps a **balance** (a top-up, money paid in advance). Solo accounts have no card, so they pay overage from the balance. So does a paid plan without a subscription, like one the admin gave.
5. It writes the **spend rules** of every account (what it may spend above its plan) so the game servers can stop spending at the right point.
6. It serves the admin controls: payments on/off, the plans with their Paddle prices and trials, revenue.

Words used in this guide:

- **main**: the one server that owns accounts and the account database. Only the main bills.
- **node**: any other server of the fleet. A node keeps no accounts and never bills.
- **home**: the server that owns a game and decides its rooms. Billing writes the spend rules and the caller tells the homes.
- **environment**: Paddle has `sandbox` (play money) and `production` (real money). Most tables have an `environment` column so they never mix.
- **cents**: all money is `int64_t` cents.
- **Tsunagi** is the io_uring network engine, **Kura** is the object store and **Kumi** is the visual/Luau scripting. Billing uses none of them.

## Where it sits in the system

```
 browser (panel)  --/api/billing/*-->  +-----------------+  --HTTPS--> Paddle API
 Paddle           --POST webhook--->   |  billing module |
 admin pages      --give/cancel plan-> |  (main only     |  --SQL--> PostgreSQL
 games/routes.cpp --subscribed,        |   does charging)|
                    refresh_limits-->  +-----------------+  --calls--> auth, usage, games, loops,
 main.cpp --configure, add_routes, run                                 network::homes, site (settings,
                                                                       alerts, notify, mail)
```

Who calls billing (checked with grep):

- `backend/src/main.cpp`: `billing::configure`, `billing::add_routes`, and a `std::jthread` running `billing::run`.
- `backend/src/site/users.cpp`: `give_plan`, `cancel_plan`, `kMaxGiftMonths`.
- `backend/src/site/plan_requests.cpp`: `give_plan`, `kMaxGiftMonths`.
- `backend/src/games/routes.cpp`: `subscribed`, `refresh_limits`.
- The browser (panel and landing page) through the `/api/billing/*`, `/api/admin/payments` and `/api/admin/plans*` routes.
- Paddle through `POST /api/billing/paddle`.

What billing calls: Paddle (libcurl), the database (`db::Database`, `db::Transaction`), `auth` (plans, crypto), `usage` (month spend, standing), `games` and `loops` (limits after a plan change), `game_mail::try_again` (mails that wait), `network::homes::push_user`, and the `site` module (settings, alerts, notices, mail, terms).

## Files

| File | What it holds | Where to read |
|---|---|---|
| `backend/include/ansekai/billing/billing.hpp` | public API: `configure`, `enabled`, `subscribed`, `refresh_limits`, `give_plan`, `give_balance`, `cancel_plan`, `add_routes`, `run`, `Gift`, `Cancel`, `kMaxGiftMonths`, `kMinGiftCents`, `kMaxGiftCents` | [part 1](part-1.md#backendincludeansekaibillingbillinghpp--the-public-face-of-billing) |
| `backend/include/ansekai/billing/money.hpp` | declarations of the pure money sums and `Outcome` | [part 1](part-1.md#backendincludeansekaibillingmoneyhpp--the-sums-of-billing-no-database) |
| `backend/include/ansekai/billing/paddle.hpp` | `Answer`, `call`, `call_in`, `problem`, `signed_by_paddle`, `environment` | [part 1](part-1.md#backendincludeansekaibillingpaddlehpp--the-paddle-http-client-and-webhook-check) |
| `backend/src/billing/billing.cpp` | the whole payments engine: routes, webhook, plan logic, charges, balance, rules, admin controls, background loop | [part 2](part-2.md#ansekaibackendsrcbillingbillingcpp--paddle-plans-top-ups-overage-charges-webhook-admin-payment-controls-and-the-billing-thread) |
| `backend/src/billing/money.cpp` | pure arithmetic: `owed_for_month`, `plan_of_month`, `month_range`, `pay_oldest_first`, `charge_outcome`, `counts_since` | [part 3](part-3.md#backendsrcbillingmoneycpp--the-sums-of-billing-no-database) |
| `backend/src/billing/counted.cpp` | which use has a price: `follow`, `measure_all`, `measure_one`, `priced`, `rest` | [part 2](part-2.md) |
| `backend/include/ansekai/billing/steps.hpp`, `backend/src/billing/steps.cpp` | the rules of `counted.cpp` without the database: `step_of`, `count`, `fold`, `renamed` | [part 2](part-2.md) |
| `backend/include/ansekai/billing/use_page.hpp`, `backend/src/billing/use_page.cpp` | the use on the servers on the Network page, and what the admin decides about it | [part 2](part-2.md) |
| `backend/src/billing/paddle.cpp` | libcurl client for Paddle and the webhook signature check | [part 3](part-3.md#backendsrcbillingpaddlecpp--the-paddle-http-client-and-the-webhook-signature-check) |
| `backend/include/ansekai/billing/prices.hpp`, `backend/src/billing/prices.cpp` | what the plans are sold for: the codes of Paddle, sold and old, and the import from the env file | [part 3](part-3.md#backendsrcbillingpricescpp--what-the-plans-are-sold-for) |
| `backend/include/ansekai/billing/payment_link.hpp`, `backend/src/billing/payment_link.cpp` | what the page of a payment link of Paddle may know | [part 3](part-3.md#backendsrcbillingpayment_linkcpp--what-the-page-of-a-payment-link-may-know) |
| `backend/include/ansekai/billing/catch_up.hpp`, `backend/src/billing/catch_up.cpp` | what was paid since the copy a main came out of | [backend-office](../backend-office/part-1.md#billingcatch_upcpp-the-money) |
| `backend/include/ansekai/billing/plan_routes.hpp`, `backend/src/billing/plan_routes.cpp` | the page Plans of the admin side and the words of its critical actions | [part 3](part-3.md#backendsrcbillingplan_routescpp--the-page-plans-of-the-admin-side) |
| `backend/src/billing/ARCHITECTURE.md` | how the parts fit, flows, state, threads, failures, tests, recipes | [ARCHITECTURE.md](../../../backend/src/billing/ARCHITECTURE.md) |

Useful sections inside each part: "Settings, constants and limits" (every number), "Things that bite" (traps) and "How to change it" (recipes) exist in parts 1, 2 and 3.

## Key concepts

- **Three layers.** `paddle.cpp` talks to Paddle. `money.cpp` is pure sums with no database. `billing.cpp` is the engine that joins them with the database.
- **Transaction first, slow work after.** One event changes the database in ONE transaction. After the commit come the slow things: Paddle calls, mail, pushing to homes.
- **Each webhook is taken once.** The table `billing_events` stores event ids; upserts are guarded by `updated_at`; balance entries have a unique `source`.
- **`settle_account`** decides which plan an account must have from its running subscriptions and its gifts.
- **Spend rules** (`rules_for`, `refresh_rules`) are written to `users.spend_rules` and the game servers read them.
- **Overage charge life**: `add_charge` writes a row, `send_charge` asks Paddle, `charge_outcome` says Charged, Refused or Unknown. Unknown is `unsure` and is resolved later by `settle_unsure`, because Paddle has no idempotency keys. After two refusals the use above the plan stops until it is paid (`unpaid_of`); `retry_charges` sends the charge again when the developer asks for it.
- **A new subscription shows a proof.** `checkout` gives the browser an HMAC over the account and its Paddle customer, and `store_subscription` places a new subscription only with it. One without it gives nobody a plan, the admin hears about it.
- **Floors.** `overage_floors` keeps what a month used above its plan under a limit that was lowered later, so it stays owed.
- **Only the main bills.** `run` does nothing on a node.

## Reading order for a newcomer

1. This file, then [ARCHITECTURE.md](../../../backend/src/billing/ARCHITECTURE.md) for the big picture.
2. [part 1](part-1.md): the three headers, so you know the public surface.
3. [part 3](part-3.md): `money.cpp` and `paddle.cpp` are small and pure; they teach the rules and the Paddle contract.
4. [part 2](part-2.md): `billing.cpp`. Read "How it works from start to finish" first, then `settle_account`, `webhook`, `rules_for`, `pay_from_balance`, `add_charge`, `send_charge`, `run_once`. Skip the admin section at first.
5. The tests: `backend/tests/billing_test.cpp` and `backend/tests/e2e/billing.py`.
