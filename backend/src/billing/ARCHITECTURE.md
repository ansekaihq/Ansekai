# Architecture of the billing module

Short version: billing sells plans through Paddle, keeps every account on the right plan, charges overage (use above the plan) and keeps prepaid balances. Only the **main** server (the one that owns accounts) bills. A **node** (any other server of the fleet) does nothing here. A **home** is the server that owns a game. Money is always `int64_t` cents. Paddle is the payment company: it keeps cards, invoices and taxes. Webhooks are HTTP calls Paddle sends to us.

Detailed per-function reading: [part 1](../../../guide/en/backend-billing/part-1.md), [part 2](../../../guide/en/backend-billing/part-2.md), [part 3](../../../guide/en/backend-billing/part-3.md). Index: [README](../../../guide/en/backend-billing/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## The parts and how they talk

```
 headers (backend/include/ansekai/billing/)
   billing.hpp   money.hpp   paddle.hpp   prices.hpp   plan_routes.hpp   payment_link.hpp
 sources (this folder)
   billing.cpp  ------------> money.cpp     pure sums, no database, no clock
                ------------> catch_up.cpp  what was paid since a copy, asked for at Paddle
        |  \---------------> paddle.cpp     libcurl client + webhook signature check
        |                        |
        |                        +--> auth (hmac_sha256_hex, same_text), site::settings (environment)
        +--> prices.cpp      what the plans are sold for, in site_settings.prices
        |         ^
        |   plan_routes.cpp  the page Plans of the admin side: auth::plan_store + prices + paddle, words for site::critical
        +--> payment_link.cpp  what the page of a payment link may know: one transaction of Paddle, for whoever opened it
        +--> db (Database, Transaction, thread_connection)
        +--> auth (plans, request_user), usage (month_spend, standing_of)
        +--> games::enforce_game_limit, loops::apply_plan, game_mail::try_again, network::homes::push_user
        +--> site (settings, load, alerts, notify, mail, accepted_terms)
```

- `paddle.cpp`: three globals (`sandbox`, `production`, `fallback`), `has_keys`, `call`, `call_in`, `problem`, `Place`, `signed_by_paddle`.
- `prices.cpp`: a book of prices for each environment, sold and old (`runs`, `sells`, `sold`, `still_sold`, `owner_of`, `replace`), the import from the env file (`take_over`) and what Paddle says of them (`learn`).
- `plan_routes.cpp`: the routes below `/api/admin/plans` and the words of the critical ones.
- `payment_link.cpp`: `look`, the answer of `GET /api/billing/link`.
- `money.cpp`: `owed_for_month`, `plan_of_month`, `month_range`, `pay_oldest_first`, `counts_since`, `charge_outcome`.
- `counted.cpp`: which use has a price (`follow`, `measure_all`, `measure_one`, `priced`, `rest`). It reads `usage::measure` and writes `billing_spans`, `overage_use` and `billing_servers`.
- `steps.cpp`: the rules of that without the database and without a clock: what is new in the numbers a server tells (`step_of`, `count`), whose membership they are of, another name of a server (`renamed`), and the row of the release before (`fold`, `unnamed`).
- `use_page.cpp`: the card about the use on the servers on the Network page: `GET /api/admin/network/usage` and the critical `POST /api/admin/network/usage/decide`.
- `billing.cpp`: everything else. Helpers sit in an anonymous namespace. Public functions are at the end: `configure`, `enabled`, `refresh_limits`, `give_plan`, `give_balance`, `cancel_plan`, `subscribed`, `add_routes`, `run`.

Callers from outside: `main.cpp` (`configure`, `add_routes`, a `std::jthread` with `run`), `site/users.cpp` and `site/plan_requests.cpp` (`give_plan`, `cancel_plan`), `jams/gifts.cpp` (`give_plan`, `give_balance`), `games/routes.cpp` (`subscribed`, `refresh_limits`).

## Main data flows

### Buying a plan

```
 browser            billing.cpp                         Paddle
   | POST /api/billing/checkout |                          |
   |--------------------------->| read_choice (checks)     |
   |                            | customer_of --POST /customers--> 
   |<- {customerId, priceId, proof} |                      |
   | opens Paddle.js with the proof, user pays ----------->|
   |                            |<-- POST /api/billing/paddle (webhook)
   |                            | signed_by_paddle? (else 401)
   |                            | BEGIN
   |                            |  INSERT billing_events ON CONFLICT DO NOTHING (once)
   |                            |  store_subscription -> settle_account -> users.plan
   |                            | COMMIT
   |                            | refresh_rules, look_at_trial, notices, announce
```

The subscription is not created by the checkout route. The webhook places a new one by its Paddle customer, and only when its custom data carries the `proof` of `checkout` (an HMAC over the account and the customer) and its price is sold now or was until a day ago. One that fails this gives nobody a plan, and the admin gets an alert. A subscription that is known already stays with its account.

### Paying with a link of a mail

```
 mail of Paddle          panel (/pay)                payment_link.cpp                 Paddle
   | /pay?_ptxn=txn_... --> |                              |                             |
   |                        | GET /api/billing/link?id= -->| form of the id, limits      |
   |                        |                              |--GET /transactions/<id>---->| (30 s kept)
   |                        |                              | customer -> billing_customers -> email
   |                        |<- {environment, clientToken, state, account, yours}        |
   |                        | says whose payment it is, Paddle.js opens the transaction->|
```

Nobody signs in here. The default payment link at Paddle is `https://<site>/pay`, and Paddle puts `?_ptxn=<transaction>` behind it in its mails. The webhook does the rest, like for any payment.

### Plans and prices from the admin side

```
 panel                     site/critical.cpp                 plan_routes.cpp                      Paddle
   | GET /api/admin/plans ------------------------------------> page(): plans, prices, revision
   | POST .../plans/save        |                              |
   |--------------------------->| guard: words? --------------> words_of: read_change ----------> only codes that are new
   |                            |                              |           carry_out, undone again
   |<-- 403 confirm_required, or the error of the change ------|
   |  password, app, mail: a ticket with its code              |
   | the same request again --->| the code fits this body ---> run_change: read_change ---------> asked again
   |                            |                              |  BEGIN  settings and plans FOR UPDATE
   |                            |                              |         revision as the admin saw it? (else 409 plans_changed)
   |                            |                              |         auth::plan_store + prices::replace
   |                            |                              |  COMMIT load_plans, site::load, sale_changed
   |<-- the whole page ----------------------------------------|
```

The revision names every plan and which code belongs where. It travels in the body, so the code of the mail is bound to the state the admin saw, and two saves at once can't both be done. A change is tried and undone before a code is mailed: what can't be done costs nobody a code.

A plan is **sold** while `stopped_at` is empty. It can be **bought** for an interval while it is sold and has a code there. A code belongs for good to the plan and interval it was first saved for, old ones stay in the book, because a subscription is only known by its price. For real money the month costs what the plan says. Stopping a plan, or replacing a price, leaves a day to whoever stood in the checkout (`still_sold`), and a plan that had a price is deleted a day after its stop at the earliest.

### Weekly overage charge (main thread `run`)

```
 run (every 5 s) -> run_once -> charge_usage
    owed():  used_above (month_range, plan_of_month, owed_for_month, overage_floors, counted::priced) minus what was charged
    pay_from_balance (pay_oldest_first) -> balance_entries kind 'use'
    add_charge   -> row in overage_charges (user row locked, nothing sent)
    send_charge  -> nothing while catch_up::held() or the other servers don't say that this is the main (office::papers::may_charge)
                    takes the row ('unsure', with the number of the office), then POST /subscriptions/{id}/charge, each line with the number and the month of the charge
        charge_outcome(status): Charged -> 'charged'
                                Refused -> 'failed' (retry, max 6)
                                Unknown -> stays 'unsure' (never resent blindly)
    refresh_rules: refused twice -> nothing above the plan until it is paid
    later: webhook transaction.completed -> take_transaction matches the row by subscription + amount
             a charge nobody here knows was sent by the main before this one: catch_up::write_down keeps it as paid
           settle_unsure lists Paddle transactions to resolve 'unsure'; one from before a restore that isn't there waits for the admin
           POST /api/billing/retry -> retry_charges sends refused charges again (the developer fixed the card)
```

`catch_up.cpp` is what a main does once it came back out of a copy: it reads the events and charges of Paddle since then, and until that is done nothing is charged and no checkout opens. [office](../office/ARCHITECTURE.md) calls it.

On the last day before a cancel the last charge is made, and from then on nothing above the plan is allowed. An account that lowers its limit keeps owing what it used under the higher one: `keep_used` writes it to `overage_floors` first.

### Payments switched on, off or to the other environment

```
 turn_payments / switch_payments / every round of run (keys in the env file and a restart count too)
   counted::follow   billing_spans: the span that runs ends, a new one begins (one row, whatever the number of accounts)
   let_everyone_go   one statement takes the limits off, the billing thread tells the homes
 the billing thread, at once and then every minute
   measure_all       overage_use: account, month, server -> seen, seen_at, counted by environment
     first round of a span: the numbers of every server or nothing, then started_at = when it began, the limits hold again
     every round: new use of a server goes to counted when payments ran since it was heard last, else it stays free
     a server that joined again under its name: its numbers begin at nothing, they come on top (joined says of which membership a row is)
     a server that went back to a build that signs nothing, and came again: one row in the place of the other
     a server that told nothing since the start: "waiting" in the rules, its part is left out of the limits
     without ScyllaDB a server that never told anything: the same, until its first whole round. What it told until then is seen and has no price
```

Every server stands under its own name in `overage_use` and `billing_servers`, the main too, with the moment its membership began. So another main can go on with the same rows. Up to 1.25 the main stood there under an empty name, and a release that is put back still reads only that one. Therefore each row of the main has a second one under the empty name: the same `seen`, nothing in `counted`. A release from before goes on there without charging anything again, and what it counts comes to the real name at the next start or the next use (`name_rows`, `rows_kept`). A main that gets another name takes its rows along (`rename`), in the transaction that names it, and nobody measures under the old name meanwhile (`same_name`).

In a network without ScyllaDB a new member is left out of the limits for a round before it counts (`start_counting`), so every server knows from the rules that its first numbers are free before it hears them. Use the admin threw away is taken as seen without a price (`write_off`) until the server takes it back, and so is what is let through from while the use there had none (`had_price`): from before the server counted, or before the payments of now ran. With a ScyllaDB that was set later a month that still waits is left out of the bill and of the limits until the admin decided.

Use only has a price while payments run. What an account used while they were off is on top of its credit (`free` in the rules) and in no debt, whether it pays from its balance or with a card. The other way around, what has a price and is in no row the servers read anymore (a server that joined again, or left before it signed anything) comes off `free`, by what it adds to the price of what they do read (`Rest::with_gone` and `Rest::seen`), so the limits hold where the bill says.

All three open months are measured in every round. The first look of this build at a row of 1.19.0 takes back what that one counted twice, where the numbers show it for sure (`mend`): a server that is on 1.18.0 now, whose signed row stands still (`Told::frozen`) and was added to the unsigned one, or one that joined again once and has more counted than was seen of it. That look waits until gossip told the build of the server and its rows are as new as what was seen (`may_look`). A server that only tells less than before may be back from a backup and is left alone: what was seen stays, and nothing counts until it is past it. Each time is one line in the log. A charge that was made isn't paid back by that.

Accounts whose use and rows went apart have their rules written again after the round (`for_moved`), each until it worked, and those where they stay apart after every round: the runs of the plan are free once, so the distance in money changes with every run. An account whose rows ScyllaDB said nothing of stays in that list too.

### Top-up (prepaid balance)

```
 POST /api/billing/topup -> Paddle POST /transactions (custom line) + balance_topups 'pending'
 webhook transaction.completed -> take_topup: 'paid', balance_entries 'topup' (source topup:<id>, unique), then refund_topup for a refund that came first
 refund/chargeback webhook -> take_adjustment -> refund_topup: balance_entries 'refund'
 a gift for a game jam -> give_balance: balance_entries 'gift' (no top-up behind it, unique source)
```

### Spend rules

```
 any money change -> refresh_rules -> rules_for -> users.spend_rules (only if different)
                                   -> account_revision + 1 -> homes::push_user
 refresh_limits (public) does the same but WITHOUT pushing: the caller tells the homes
```

Who pays the use above the plan depends on whether there is a card:

| Account | Who pays | What the rules allow above the credit |
|---|---|---|
| Solo | The balance, every 10 minutes (`charge_solo`) | What the balance has, down to the stops the developer set |
| A paid plan without a subscription: one the admin gave, also after a subscription that ended in this month | The balance, in the same way | The same, without the stop for more regions. A paid plan has its regions |
| A subscription | The balance first, then the card every week | The limits of the account and its games, 0 while the card can't be charged or something is unpaid |

A month belongs to the balance when no subscription ran at its end, and the month that runs when none runs now (`subscribed_in`). Such a month is only ever paid from the balance (`leave_to_balance`). A card that comes with a later plan never pays it. An old charge that stayed unpaid holds back an account with a subscription, and none that pays ahead.

Within a month the best plan counts, also when it ended (`plan_of_month`). Its credit and its runs are in the rules (`credit`, `runs`), because the servers know only the plan of now. The bill counts the same way, so the limits hold where the bill says. What was charged for the month already is on top of what the rules allow (`taken`), also what a card paid before its subscription ended: nothing is asked for twice.

### Admin gives or ends a plan

`give_plan`: transaction, lock user, insert `plan_gifts`, `settle_account`, commit, then `refresh_limits` and `announce`. With a `source` it is given once, however often it is called, and without the mail about a new plan. `cancel_plan`: charge what is owed, cancel Paddle subscriptions at once, then end gifts and settle in a transaction, then `refresh_limits` and `announce`. A gift that runs out ends in the same way (`end_gifts`).

The rules are written before `announce`, so the homes hear the plan and its rules in one push. `announce` also asks again about mails that wait for the day of an address of ours (`game_mail::try_again`), the new plan may have more of them.

## State and where it lives

| State | Where | Notes |
|---|---|---|
| Account plan, spend rules, limits, stops | database: `users` (`plan`, `spend_rules`, `account_revision`) | `settle_account` and `refresh_rules` write them |
| Subscriptions, customers | `billing_subscriptions`, `billing_customers` | per environment. `price_id`, `price_cents` and `currency` are what a subscription pays, its plan may be sold for something else by now |
| Prices of the plans | `site_settings.prices` | `prices.cpp`, written with the row held. `imported` says that the env file was read |
| Webhook events seen, replays | `billing_events`, `billing_replays` | idempotency |
| Charges and weekly schedule | `overage_charges`, `overage_weeks`, `overage_notices` | statuses: waiting, charged, failed, unsure, uncollectible |
| What a month used above the plan under a limit lowered later | `overage_floors` | one row per account and month, only grows |
| Use of each account, month and server, and how much of it has a price in each environment | `overage_use` | numbers, not dollars; priced with the plan and the regions of the moment. `joined` counts only while `joined_for` equals `seen_at`: a main on an older build writes `seen_at` alone |
| When payments ran, in which environment, and until when each server told everything | `billing_spans`, `billing_servers` | written by `counted::follow` and `measure_all`. `counts_from` is since when the use on a server counts, empty before its first whole round; ScyllaDB networks don't read it |
| Balance | `balance_topups`, `balance_entries` | entry kinds `topup`, `use`, `refund`, `gift`; unique `source`. A gift is spent after the top-ups, is no revenue and no part of what is held |
| Money seen at Paddle | `billing_transactions`, `billing_adjustments` | revenue page, refunds |
| Gifts, plan history, spend samples | `plan_gifts`, `plan_history`, `spend_samples` | samples hourly, kept 40 days |
| Admin settings | `site_settings` (`payments_enabled`, `paddle_environment`, `prices`, `trials`, notes) | read through `site::settings()` |
| Process memory | `settings` (timings, two `Account`s), the Paddle price cache (`offers`), the call counter of `may_call`, two atomics, `Endpoint` globals in `paddle.cpp` | lost on restart; rebuilt |
| Files | none | env file read at start by `core::Config` |

The plans themselves are in `plans`, see [auth](../auth/ARCHITECTURE.md). The tables were created by `backend/migrations/078_billing.sql`, `083_overage_limits.sql`, `120_balance.sql`, `172_billing_floors.sql`, `179_billing_starts.sql`, `183_use_by_membership.sql` and `213_plan_prices.sql` (and others in between; (unclear: the full list of migrations that touch billing tables)).

## Threads and locks

- HTTP route handlers run `RouteMode::Blocking` on worker threads. They may wait for the database or Paddle (up to 20 s per call, `kTimeoutSeconds`).
- One `std::jthread` runs `billing::run`. It wakes every 5 s (`kRunEvery`) or on stop. A second one inside it (`keep_offers`) reads the prices of Paddle when somebody asks for them.
- The database lock that matters is `SELECT ... FOR NO KEY UPDATE` on the user row (rows that name the account can still be written, so two webhooks never wait for each other). Money functions lock the user row first (`add_charge`, `pay_from_balance`, `give_plan`, `settle_account`, `refresh_rules`, the limit routes) and read after it. Nested `Transaction` objects become savepoints. Keep that order to avoid deadlock.
- `offers_mutex` guards the Paddle price cache. It is never held during a call to Paddle. Requests wait only for prices nothing is known of, two of them up to 2 s.
- A critical change of the plans waits in line (`db::line_up` "plans"), then holds the settings, then every plan. Whoever gives a plan holds its row for reading (`plan_store::hold`) before the account. Paddle is asked before any of that.
- `refused_webhooks` and `refusals_checked_at` are `std::atomic`. A compare-and-swap makes only one thread ask Paddle about waiting notifications.
- `paid_topups`, `left_subscription`, `second_subscription` and `strange_price` are `thread_local`: filled inside a transaction, read after commit.
- One charge has one sender: `send_charge` takes the row with an UPDATE that only finds it `waiting` or `failed`, so the loop, a cancel and **Try again** never send the same one twice.
- The `Endpoint` globals in `paddle.cpp` and `settings` in `billing.cpp` have no lock. They are written once at start by `configure`.

## How it fails and recovers

- **Webhook handler throws**: the transaction rolls back, including the "event seen" row. The response is not 2xx, so Paddle sends it again. Nothing is half done.
- **Webhook arrives twice or out of order**: `billing_events` (once), upserts guarded by `updated_at`, unique `source` in `balance_entries`. A refund that comes before its payment is taken off when the payment comes, and two at the same moment stand in one line (`line_up_transaction`). An event that comes late changes the plan from when it happened on, not only from when it was heard: `plan_history` has a row for both.
- **A webhook while a main that came back out of a copy still waits for the list of events**: 503. It comes again, and the list brings the account back first. See [office](../office/ARCHITECTURE.md).
- **Two checkouts open at once**: both subscriptions are kept, the better plan counts, the admin is told, the Plans page shows both. A cancel ends every one that runs, taking it back keeps one.
- **Server stops while payments are switched**: the switch is one short transaction, and the first round of measuring is done again from its start.
- **ScyllaDB away when payments start**: nothing is charged or held back until it answers, use until then is free. After 20 minutes the admins hear it.
- **A server that was away over a switch**: its part is left out of the limits until it told it, and what it used in between is free however late it comes. The admins hear of one that lives and is late for 20 minutes.
- **ScyllaDB away when payments stop**: what was measured stays owed, use on the other servers since then isn't charged and the admins hear since when.
- **Lost webhooks**: `check_overdue` asks Paddle about subscriptions whose period ended; `replay_failed` asks Paddle to replay failed notifications (max 5 per notification, then alert).
- **Charge with no answer, or a server that died while it asked**: the charge stays `unsure`; `settle_unsure` lists the subscription's transactions after 10 minutes and sets `charged` or `failed`.
- **Failed charge**: retried after waiting `attempts` hours, up to `kMaxChargeAttempts` (6), then the admin gets an alert. After `kPausesAfter` (2) refusals the use above the plan stops until it is paid. A charge that waits for an answer of Paddle isn't paid yet.
- **Payment taken back through the bank**: stops the use above the plan at once, until the bank gives it back. No card pays that one.
- **Second trial that can't be ended**: a card that is refused loses the subscription at once; on any other answer the admin gets an alert and `end_second_trials` tries again every hour.
- **The trial of a plan is turned off while accounts have it**: theirs run to the last day, only one that begins afterwards (`subscription.created`) is ended like a second one.
- **Paddle down or hanging for prices**: the old offers stay, after a start those kept with the prices, and only when there are none the site shows its own; `keep_offers` tries again after a minute. No request waits for it.
- **Exceptions in `run`**: each part has its own try/catch, it is logged, the loop goes on. `counted::follow`, `measure_all` and `refresh_everyone` are tried again on the next round.
- **`cancel_plan` partial failure**: earlier Paddle cancels stay canceled; the function returns `PaddleFailed` and nothing else changes.
- **Bad line in the price list of the env file**: it is left out with a line in the log, the server starts. The list is only read once for each environment (`prices::take_over`), and never again after the admin saved a price.
- **The last price goes, or the last plan is stopped**: nothing can be bought, everything else goes on: renewals, cancels, the card page, charges (`prices::runs` and `prices::sells`).
- **A subscription on a price no plan has**, like after a change by hand in Paddle: a known one keeps its plan and its end is heard, a new one gives nobody a plan. The admin gets an alert for both.
- **Somebody changed plans or prices since the admin looked**: 409 `plans_changed`, nothing is done, and the server reads both again.

## Security boundaries

- **Trusted**: the env file, the admin (admin routes answer 404 to anyone else), the database.
- **Not trusted**: every webhook body. `signed_by_paddle` checks an HMAC-SHA256 over `ts:rawbody` with a constant-time compare and a 300 s time window, both ways. Events of the other environment answer `{ignored}`. After 5 refusals in a row billing asks Paddle and may alert the admin.
- **Not trusted**: browser input. Each route checks sign-in, payments on, JSON, ranges (`kMinTopup`, `kMaxTopup`, `kMaxLimitCents`, stops floors), terms accepted, and ownership of the game.
- **Not trusted**: what the browser gives Paddle. The custom data and the price of a checkout are written by the browser, so a new subscription is placed only with the proof of `checkout`, compared in constant time, and only on a price that is sold.
- **Not trusted**: whoever opens a payment link. The page says whose account it is for, by the customer this server made and with the first letter of the email only; ids are looked at before Paddle is asked, 10 a minute for one address and 30 for all strangers, then one for each line. An account with a subscription has looks of its own, so nobody keeps it from its payment.
- **Rate limits** per account and hour: 10 top-ups (`kTopupsPerHour`), 20 checkouts and 20 customer pages (`kCallsPerHour`), 3 tries again of refused charges (`kRetriesPerHour`). They count before Paddle is asked.
- Paddle JSON fields are read with `text` and `amount_of`, which never throw on odd shapes. A code an admin types becomes a part of an address only when it is letters, digits and underscores (`prices::valid_code`).
- The Paddle API key and webhook secret are never logged. Making, pricing, selling and deleting a plan and switching payments are critical actions of the admin side: password, app and mail, and every admin hears of them after. Without the second step a mail still goes out when payments or prices change.
- Card data never reaches Ansekai.

## Performance limits

- Paddle calls are blocking, up to 20 s. Never call them on a network or tick thread.
- The Paddle price cache lasts `kOffersFor` (10 min). A slow Paddle slows only the thread that reads it.
- A switch of payments is quick whatever the number of accounts. The billing thread measures every account with a game once a minute, a hundred at a time, and writes only those that did something.
- `kPlaces` (3) requests wait for Paddle at once, the next one gets 503 `paddle_busy`. The charges of a round and `check_overdue` stop when Paddle gave no answer.
- `check_overdue` and `end_second_trials` handle at most 100 subscriptions per pass. `replay_failed` reads 200 notifications per pass.
- Passes: usage pass every `billing_usage_seconds` (600), check pass every `billing_check_seconds` (3600), overage every `billing_week_seconds` (604800).
- (unclear: any load numbers; none are measured in this module.)

## How it is tested

- `backend/tests/billing_test.cpp`: unit tests of `money.cpp`: `owed_months`, `plans_of_months`, `ranges`, `balances`, `outcomes`, called from `main`; and of `steps.cpp` with the rows of a small network: the writing moves to another main and back (`moves`), from the rows of the release before (`moves_from_the_release_before`), with another moment of joining (`moves_with_another_moment`), a new name in the middle of a month (`names`), a server from an old copy (`old_copies`), going back to the release before (`rollbacks`), the first round (`first_days`). See [tests ARCHITECTURE](../../tests/ARCHITECTURE.md).
- `backend/tests/prices_test.cpp`: unit tests of `prices.cpp`: the book, codes, who has one, when a subscription may begin, the list of the env file.
- `backend/tests/e2e/plans.py`: the page Plans, codes, checkouts while a plan stops, the import, and the words with the gate on: `test_plan_page`, `test_plan_prices`, `test_plan_checkouts`, `test_plan_import`, `test_plan_gate`.
- `backend/tests/e2e/billing.py`: end to end against a fake Paddle (`paddle_api_url`) with signed webhooks: `test_billing`, `test_plan_ends`, `test_balance`, `test_solo_balance`, `test_gifted_balance`, `test_balance_after_subscription`, `test_revenue`, `test_payment_attacks`, `test_billing_fixes`, `test_overage_escapes`, `test_trials`, `test_payment_orders`, `test_payments_switched`, `test_paddle_hangs`, `test_payments_of_many`, `test_payments_on_servers`, `test_use_of_members`, `test_use_of_two_rows`, `test_use_counted_twice`, `test_prices`.
- `backend/tests/e2e/shares.py`: the bill over servers without ScyllaDB.
- `backend/tests/e2e/website.py` and `alerts.py` also touch the billing routes.

## How to add or change

- **New money rule**: pure function in `money.hpp` and `money.cpp`, a test in `billing_test.cpp`, then use it in `billing.cpp`.
- **New Paddle call**: no change in `paddle.cpp`; use `paddle::call` and show `paddle::problem(answer)` on failure. Percent-encode user text in the path.
- **New webhook event type**: add a `take_xxx` in `billing.cpp`, call it in `webhook` inside the same transaction, make it idempotent, add the type to the list in `replay_failed`.
- **New route**: handler in the anonymous namespace (check `auth::request_user`, `enabled()`, `auth::is_json`), register in `add_routes` as `RouteMode::Blocking`. Money change: lock the user row in a `Transaction`, commit, then `refresh_rules`.
- **New admin setting**: a NEW migration (never edit an old one), a handler like `open_plan_requests`, a key branch in `switch_payments`, show it in `admin_payments`.
- **Change a limit**: constants at the top of `billing.cpp` and `kMaxGiftMonths` in `billing.hpp`; timings are config values read in `configure`.
- **New paid plan**: the admin makes it, nothing here names one. `settle_account` follows `rank` (price, then id) and `rules_for` the limits of the plan. A deleted plan keeps its row, so months that are over are still billed with it.
- **New critical change of a plan**: a reader in `plan_routes.cpp` that gives a `Change` with its words, a line in `add_plan_routes`, and one in the table of `site/critical.cpp`.
- **Every feature** also adds a line to `CHANGELOG.md` under Unreleased.
