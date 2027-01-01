# backend-billing — part 2: billing.cpp (the whole payments engine)

## What this part is

This part is one file: `Ansekai/backend/src/billing/billing.cpp`. It is the biggest file of the billing module. It holds all the real work of taking money and keeping plans right. The header `billing.hpp` (public API) and the two helper files `money.cpp` (pure sums) and `paddle.cpp` (the HTTP client and signature check for Paddle) are described in other parts. This part only mentions them when billing.cpp calls them.

Some words first.

- **Ansekai** is the game backend (the project). **main** is the one server that owns accounts, the database of users and the billing. A **node** is another server of the fleet that only runs games. Nodes never bill. Only the main does (see `run`).
- **Paddle** is the payment company (a "merchant of record") that holds the cards, makes invoices and pays taxes. Ansekai never sees card numbers. It talks to Paddle's REST API and listens to Paddle's **webhooks** (Paddle calls our URL when something happened).
- **Environment**: Paddle has two separate worlds, `sandbox` (play money, for tests) and `production` (real money). The admin picks which one runs. Almost every table has an `environment` column so the two never mix.
- **Plan**: `solo` (free), `studio`, `live` (paid), and `unlimited` (a special plan the admin gives by hand; `ansekai::auth::kUnlimited`). A plan has `dollars` (price per month, used here as a rank to compare plans), `included_cents` (credit of usage included) and `included_runs`.
- **Overage**: usage above the credit of a plan. A developer may allow overage up to a limit (`overage_limit_cents`) and it is charged to the card on top of the plan.
- **Balance**: money a developer paid ahead (a "top-up"). Solo has no card, so it pays its overage from the balance. The same goes for a paid plan without a subscription: one the admin gave, or one whose subscription ended within the month. Plans with a subscription use the balance first too and then the card.
- **Rules** (`spend_rules`): a JSON per account that every game server reads. It tells how much an account may spend above its plan. The main computes it (`rules_for`) and pushes it to the **homes** (a **home** is the server that owns a game and decides its rooms).
- **Gift**: the admin gives an account a paid plan for some months, no payment.
- **Tsunagi/Kura/Kumi** are not used in this file.

What the file does in short:

1. Serves the HTTP routes of the panel (checkout, cancel, top-up, limits, stops, state, spend curve) and of the admin (payments switch, prices, revenue).
2. Receives Paddle's webhook, checks its signature, stores each event once and moves accounts between plans.
3. Runs a background thread (`run`) that every few seconds does housekeeping: end gifts, end "paid until" periods, charge weekly overage, pay Solo and given plans from the balance, send notices, ask Paddle about subscriptions it lost news of, replay failed webhooks.
4. Offers nine public functions to the rest of the backend: `configure`, `enabled`, `refresh_limits`, `give_plan`, `give_balance`, `cancel_plan`, `subscribed`, `add_routes` and `run`.

## How it works from start to finish

```
start of server (main.cpp)
  billing::configure(config)   read env settings, make the two Account structs
  billing::add_routes(router)  register /api/billing/* and /api/admin/payments*
  jthread -> billing::run()    the background loop

buying a plan (browser + Paddle.js)
  GET  /api/billing            state(): prices, subscription, charges, balance, overage
  POST /api/billing/checkout   checkout(): make Paddle customer, answer {customerId, priceId, userId, proof, trial}
  browser opens Paddle checkout (Paddle.js) with user id and proof in custom data -> user pays
  Paddle --POST /api/billing/paddle--> webhook()
        verify signature -> insert billing_events (once)
        subscription.*     -> store_subscription (a new one shows its proof) -> settle_account -> users.plan
        transaction.completed -> take_transaction (-> keep_transaction, take_topup)
        adjustment.*       -> take_adjustment (refunds, chargebacks)
        COMMIT, then refresh_rules, look_at_trial, notices, announce

money above the plan
  limits (set_account_limit / set_game_limit) -> refresh_rules -> rules_for -> users.spend_rules -> homes
  every week:  charge_usage -> add_charge -> pay_from_balance -> send_charge -> Paddle /charge
  refused twice: unpaid_of().cents > 0 -> rules_for allows nothing above the plan -> POST /api/billing/retry -> send_charge
  no card (Solo, a given plan), every usage pass (10 min by default): charge_solo -> pay_from_balance

safety nets (run -> run_once)
  paid_until passed          -> drop paid_plan, settle_account
  period ended, no news      -> check_overdue asks Paddle
  failed webhooks            -> replay_failed
  unsure charges             -> settle_unsure
  second trial still running -> end_second_trials

payments switched (admin side, or keys in the env file and a restart)
  counted::follow ends the span that runs and begins a new one, let_everyone_go takes the limits off
  counted::measure_all measures every account once, from then on use has a price and the limits hold
  every minute it measures again: what is new counts when its server told last after the start
```

The "answer then settle" pattern appears everywhere: do the database changes of one event in ONE transaction, commit, and only then do the slow things (calls to Paddle, mails, pushes to homes). That is why `take_answer`, `webhook` and `cancel_plan` look like "transaction block, then a list of follow-up calls".

## Files

### `Ansekai/backend/src/billing/billing.cpp` — Paddle plans, top-ups, overage charges, webhook, admin payment controls and the billing thread

All helpers live in an anonymous namespace (two of them, one near the top and one for admin routes), so they are private to this file. The public functions are defined at the very end with the full names `ansekai::billing::...`. Database access goes through `ansekai::db::Database` (`database.query(sql, params)` returns rows of nullable strings; `*row[0]` reads a value) and `ansekai::db::Transaction` (RAII: begins in the constructor, rolls back in the destructor unless `commit()` was called; nested ones become SAVEPOINTs, so a helper may open its own Transaction inside a bigger one). Every request handler gets its connection with `ansekai::db::thread_connection()`.

Reading tip: money is always `int64_t` cents. Paddle sends amounts as text in the smallest unit; `amount_of` converts them.

#### Usings, includes and constants (top of the file)

Short names: `Database`, `Transaction`, `error_response`, `Request`, `Response`, `RouteMode`, `Router`, `json` (nlohmann), `paddle` (namespace alias of `ansekai::billing::paddle`).

Global constants (all in the table later too):
- `kMinimumCents` = 100. A charge under one dollar is not sent, it waits for the next week.
- `kTopups` = {1000, 2500, 5000}. The three amounts the panel offers; sent to the panel in `balance_json` as `amounts`.
- `kMinTopup` = 500, `kMaxTopup` = 1,000,000. Allowed range of one top-up.
- `kTopupsPerHour` = 10. Rate limit of top-up attempts per account.
- `kMaxChargeAttempts` = 6. How many times a failed charge is tried.
- `kPausesAfter` = 2. Refusals of one charge after which use above the plan stops until it is paid. One refusal alone changes nothing, a card fails now and then.
- `kCallsPerHour` = 20. Calls of one account per hour to the checkout, and the same number to the customer pages. Each is a call to Paddle, whose limit is one for all accounts.
- `kRetriesPerHour` = 3. How often per hour a developer may send a refused charge again.
- `kPaymentsNoteMax` = 500. Length of the "payments are off" note.
- `kOffersFor` = 10 minutes. How long Paddle's prices are cached. `kOffersAgain` = 1 minute, the wait after Paddle did not answer. `kOffersWait` = 2 seconds and `kOffersWaiting` = 2: how long, and how many, requests wait for the very first prices.
- `kRunEvery` = 5 seconds. Tick of the billing thread.

Macros:
- `ANSEKAI_RUNNING` = `('active', 'trialing', 'past_due')`. SQL list of subscription states that keep their plan. `past_due` is included on purpose: a payment that failed gets the days Paddle gives it to retry.
- `ANSEKAI_SUBSCRIPTION_COLUMNS`. The SQL column list for reading a subscription; all dates formatted as ISO UTC text (`YYYY-MM-DDTHH:MM:SSZ`). `paid_plan` is only returned while `paid_until > now()`. The order of columns must match the constructor of `Subscription` in `running_subscription`.

#### `struct Account`
The settings of one Paddle environment: `environment` ("sandbox" or "production"), `client_token` (public token Paddle.js needs), `webhook_secret` and `usage_product` (id of the Paddle product that overage and balance lines are sold under). Whether its keys are there says `paddle::has_keys`, its prices are in [prices.cpp](part-3.md#backendsrcbillingpricescpp--what-the-plans-are-sold-for).

#### `struct Settings`
Holds `usage_every` (default 600 s), `check_every` (3600 s), `week` (7 days) and the two `Account`s. Filled by `configure`.

#### Globals: `settings`, `refused_webhooks`, `refusals_checked_at`
`settings` is the one `Settings` instance (written once at start, read by all threads). `refused_webhooks` counts refused webhooks in a row (atomic). `refusals_checked_at` remembers when Paddle was last asked about failing notifications (atomic).

#### `paddle_is_waiting(int64_t now)` -> bool
Asks: "does Paddle have notifications waiting to retry?" Why: anyone on the internet can POST fake webhooks, which are refused. Only a really wrong secret leaves Paddle with notifications it keeps retrying. So after 5 refusals the code asks Paddle, but at most every 600 seconds (`kCheckEvery` local constant). The compare-and-swap on `refusals_checked_at` makes sure only one thread does the call. It calls `GET /notifications?status=needs_retry&per_page=1` and answers true when 200 and a non-empty array. Called only by `webhook`. Side effect: one HTTP call to Paddle.

#### `account()` -> `const Account &`
The `Account` of the environment now in use (`paddle::environment()` is read from the site settings). Used everywhere.

#### Globals: `offers_mutex`, `offers`, `offers_environment`, `offers_until`
The cache of Paddle prices: a JSON like `{plan: {interval: {cents, currency, trial}}}`, the environment it was read for, and the time it expires. Protected by `offers_mutex`.

#### `struct Subscription`
A subscription row as the server keeps it: `id`, `status`, `plan`, `interval`, `period_ends_at`, `cancel_at`, `paid_plan` (a dearer plan still paid for, empty otherwise), `paid_until`, `started_at`, `period_starts_at`, `cents` and `currency` (what it pays, empty until Paddle told it). Dates are ISO text, empty when null.

#### `text(const json &object, const char *name)` -> string
Safe string read: gives the field when `object` is a JSON object and the field is a string, else `""`. Used on every Paddle payload because Paddle's JSON can lack fields. Never throws.

#### `value_or_empty(const db::Value &)` -> string
Turns a nullable database value into a string, null becomes `""`.

#### `nullable(const std::string &)` -> `db::Value`
The other way: an empty string becomes SQL NULL. Used to write optional timestamps.

#### `rank(const std::string &plan)` -> pair
`auth::plan_rank`: the monthly price of a plan in cents and its id, used to tell which of two plans is the better one. An unknown plan is below every plan. Whether a plan costs something is `auth::paid_plan`, its name in mails and on invoices is `auth::plan_label`.

#### `price_of(plan, interval)` -> `optional<Price>` and `intervals_json()`
The price a plan is sold for now, for the checkout (`read_choice`), and which plans are sold for which intervals, for the site and the panel. Both go over `prices::sold`: a stopped plan isn't in it, whatever codes it has.

#### `offers_for(bool trial_used)` -> json
Prices as one viewer should see them: the cached offers with `trial` set to null for a plan whose trial is off, or when `trial_used` (the account already had a subscription). Called by `public_offers` (false) and `state`.

#### `had_subscription(database, user_id)` -> bool
Did the account ever have a subscription in this environment? Then it is offered no trial. `ANSEKAI_BEGAN_BEFORE` is the other question, for one that is there: did another subscription of the account begin before it.

#### `running_subscriptions(database, user_id)` -> `vector<Subscription>`
Every subscription of the account that is in `ANSEKAI_RUNNING` states in this environment. There is one, but two checkouts that are open at the same time make two. The first of the list is the one that counts for charges and the panel: an `active` one before others, one that goes on before one with a cancel, the dearer plan, then the one that began first. Nothing in this order changes when a cancel is made for both.

#### `running_subscription(database, user_id)` -> `optional<Subscription>`
The first of them, or nothing. Used almost everywhere.

#### `subscription_json(const Subscription &)` -> json
The shape the panel sees: `id, status, plan, planName, interval, cents, currency, startedAt, periodStartsAt, periodEndsAt, cancelAt, paidPlan, paidPlanName, paidUntil` (empty text becomes null; `paidUntil` is null when there is no `paidPlan`). `cents` and `currency` are what this subscription pays, its plan may be sold for something else by now. They are null until Paddle told them, the panel then says no price instead of a wrong one. The names come along because the plan may not be on the site any more.

#### `settle_account(database, user_id)` -> `optional<string>`
The heart of plan logic. It decides which plan the account should have and updates `users.plan`. Steps:
1. Lock the user row (`FOR NO KEY UPDATE`) before anything is read. An end and a gift at the same moment run one after the other, and the second one sees what the first did.
2. If the account never had a subscription (any environment) nor a gift, do nothing (keeps plans from before gifts existed).
3. Start with `solo`. For each subscription of this environment in a running state, the plan is the subscription plan, or its `paid_plan` when that is dearer and still paid. Keep the best by `rank`.
4. Add gifts that run now. The time is `clock_timestamp()` and not `now()`: `now()` is when the transaction began, and a gift that was given while it waited for the lock would not have started yet.
5. If the user has `unlimited` (admin gave everything) or already has `best`, change nothing. Else write the new plan, bump `account_revision` (so other servers notice) and return the new plan name.

Returns nothing when nothing changed. The caller must be inside a Transaction (the lock lives until commit). Callers: `take_answer`, `webhook`, `end_gifts`, `run_once`, `switch_payments`, `give_plan`, `cancel_plan`.

#### `announce(database, changed, by_mail = true)`
After a plan change was committed: for each `(user, plan)` it runs `games::enforce_game_limit` (lock games above the new plan's game limit, or unlock when the plan grew), `loops::apply_plan` (loops take new limits), `game_mail::try_again` (mails from an address of ours that wait may have room in the day of the new plan), `network::homes::push_user` (tell the home servers), and sends the `kPlanChanged` mail. Without `by_mail` nobody is mailed, a gift with a source has a mail of its own. Order matters: games are locked BEFORE the homes hear of the account, and the caller runs `refresh_limits` before it, so the homes get the plan and its rules in one push. Never call it inside the transaction (mail and network).

#### `checkout_proof(user_id, customer)` -> string
HMAC-SHA256 (`auth::hmac_sha256_hex`) over `checkout:<user id>:<customer id>` with the webhook secret of the running environment. It says: this server gave this Paddle customer to this account. `checkout` answers it, the browser puts it into Paddle's custom data, and `store_subscription` compares it.

#### `left_subscription`, `strange_price` (thread_local) and `tell_left()`
`store_subscription` writes here why it left a new subscription, and which known one runs on a price no plan has. It runs inside a transaction, so the admin hears about it only afterwards: `tell_left` empties the texts and sends the alerts "A subscription came that belongs to nobody" and "A subscription runs on a price no plan has". Called by `take_answer` and `webhook` after their commit.

#### `store_subscription(database, subscription)` -> `optional<string>`
Saves a subscription object from Paddle into `billing_subscriptions` and returns the owner account id.
- Reads id, status, customer, `updated_at`, and finds the price from `items[].price.id` via `prices::price_with`, among what is sold and what was sold before.
- A price no plan has: a NEW subscription on it is left and the admin hears of it while it runs. One that is KNOWN keeps its plan and interval, and everything else of the event is taken, its end too. The admin hears of it once for each price.
- `price_id`, `price_cents` and `currency` are written with every event, as Paddle tells them. An event without the amount takes the one kept with the price.
- Finds the owner. A subscription that is known already stays with its account. A NEW one needs three things: its customer is in `billing_customers` (this server made it for an account), `custom_data.proof` equals `checkout_proof` of that account and customer (compared in constant time with `same_text`), or of the account that asked when that one isn't here any more and its customer belongs to a new one, and its price is `prices::still_sold`. If one is missing, the subscription is left: it is logged, the reason goes to `left_subscription` for the admin, and nobody gets a plan from it.
- `cancel_at` is set only when `scheduled_change.action == "cancel"`.
- The insert is an UPSERT with `WHERE billing_subscriptions.updated_at <= EXCLUDED.updated_at`: an OLDER copy never overwrites a newer one (webhooks can arrive out of order). Then nothing is returned (RETURNING empty) and the function returns nothing.
- `was_past_due` is remembered: true if the new status is `past_due`, or the subscription leaves good states after having been past due.
- A new one that runs next to another of the account is kept, both are paid for. The reason goes to `second_subscription` and the admin hears of it after the commit.
- Subscriptions `canceled` or `paused` clear `paid_plan` and `paid_until`.
Must run inside the caller's transaction.

#### `rules_for(database, user_id)` (forward declared)
Defined later.

#### `rewrite_rules(database, user_id)` -> bool, `refresh_rules(database, user_id)`
`rewrite_rules`, in a transaction: lock the user row, `write_rules`, commit. An account that is gone meanwhile has no rules, it gives false. `refresh_rules` calls it and then `homes::push_user` when the rules changed. With the account held while the rules are computed, rules from before a top-up never land on those from after it. Called after almost every money change.

#### `write_rules(database, user_id)` -> bool
Writes `rules_for` as JSON to `users.spend_rules`, but only if it differs (`spend_rules <> $2::jsonb`), and bumps `account_revision` then. Why compare: no needless pushes. The caller holds the account (`rewrite_rules`).

#### `look_at_trial` (forward declared)
`look_at_trial(subscription)` puts a subscription that came in its trial in a list for the billing thread (`trials_seen`), no request waits for Paddle for it. Defined below.

#### `take_answer(database, subscription)`
Use a subscription JSON that Paddle ANSWERED (not a webhook): in one transaction `store_subscription` and `settle_account`; after commit `tell_left`, `refresh_rules`, `announce`, and `look_at_trial`. Callers: `cancel`, `cancel_plan`, `end_second_trial`, `end_second_trials`, `check_overdue`.

#### `end_second_trial(database, subscription)`
A trial is only for the FIRST subscription of an account (and only when the admin has the plan's trial on). If a subscription is `trialing` but another one of the account began before it (or it began while the plan's trial was off, `trial_refused` in its row, decided once when it is first kept), Paddle is told `POST /subscriptions/{id}/activate`, which ends the trial and charges now. The first subscription keeps its trial whatever comes next to it, also when the admin turns the trial of the plan off meanwhile, and one with a cancel ends by itself and is never charged for it. On a 2xx with a non-trialing status the answer is stored by `take_answer`. Else it asks `GET /subscriptions/{id}`; when that one isn't trialing anymore, another event was faster and nothing is left to do. When it still is and Paddle's code is `subscription_payment_declined`, the subscription is canceled at once (`POST /subscriptions/{id}/cancel`, `effective_from: immediately`) and the answer is stored: a card that can't pay gets no second trial. Any other no isn't the fault of the buyer: the admin is alerted (`alerts::tell`), and `end_second_trials` tries again when the account had one before. Only the billing thread calls it, for what `look_at_trial` collected.

#### `percent_encode(std::string_view)` -> string
URL percent-encoding (keeps letters, digits and `- _ . ~`). Used for the email in the customer lookup.

#### `customer_of(database, user)` -> `optional<string>`
Gets the Paddle customer id of an account, making one the first time. Looks in `billing_customers` (per environment). Otherwise `POST /customers` with email, name and `custom_data.user_id`. On 409 (Paddle already knows the email) it does `GET /customers?email=...` and takes the first. On failure returns nothing. Inserts with `ON CONFLICT DO NOTHING` then reads back, so two parallel requests agree on one customer. A customer that already belongs to another account here stays with that one: then nothing is returned and the admin gets the alert "An account can't pay". Callers: `topup`, `checkout`.

#### `may_call(user_id, what, per_hour)` -> bool
Counts the calls of one account that reach Paddle, by kind (`topup`, `checkout`, `portal`, `retry`), with one `limits::Limiter` in memory over an hour. False when the number is reached. Paddle has one limit of calls for the whole server, and the weekly charges need it too. It counts before Paddle is asked, so many requests at the same moment don't all get through.

#### `struct Choice`
A checked buy request: the `User` and the chosen `Price`.

#### `read_choice(const Request &)` -> `variant<Choice, Response>`
Validates a checkout request. Order of checks and answers: payments off -> 404 `payments_off`; body not JSON object or wrong content type -> 400 `invalid_request`; not signed in -> 401 `not_signed_in`; plan/interval not sold -> 400 `invalid_plan`; terms box not ticked (`site::accepted_terms`) -> 400 `terms_required`. Gives either the `Choice` or the error `Response`. Caller: `checkout`.

#### `current_offers()` -> json
The price list of Paddle as it was read last. It never calls Paddle itself. When the list is older than `kOffersFor` it wakes `keep_offers` and gives the old one meanwhile. Before the first look, right after a change, and while Paddle is away since a start, it is what is kept with the prices in the database, so nobody waits. Only when an amount is missing there, like right after the import of an env file, the first `kOffersWaiting` requests wait up to `kOffersWait`. Null when nothing is known, the site shows its own prices then. Each offer: `{cents, currency, trial: null | {interval, frequency}}`. Caller: `offers_for`.

#### `read_prices(environment, sold)` -> `optional<vector<Listed>>`
Asks Paddle for every price that is sold (`GET /prices/{id}`). Nothing when one of them did not come. An amount that can't be read is 0.

#### `learn_the_rest(asked)`
Prices from the env file came without an amount. Those that are sold get theirs from `keep_offers`, this asks for all others once: the other environment, stopped plans, and old prices somebody still pays. A code Paddle doesn't know stays without.

#### `keep_offers(std::stop_token)`
A thread of its own inside `run`: it reads the prices once at the start and then whenever somebody wants them and they are old, without a lock. What it read goes into the cache and, when it is new, beside the prices in the database (`prices::learn`). After a failure the old ones stay and it is not tried again for `kOffersAgain`. When a plan or a price changed or the environment moved while it read (`offers_changed`), what it read is dropped and it reads again. A Paddle that hangs holds this thread and no other.

#### `public_offers(const Request &)` -> Response
Route `GET /api/billing/offers` for the landing page. No account needed. Answers `{enabled:false}` when payments are off or no plan that is sold has a price, else `{enabled:true, intervals, offers}` where `intervals` maps plan -> list of intervals.

#### `link(const Request &)` -> Response
Route `GET /api/billing/link?id=txn_...` for the page of a payment link, nobody has to be signed in. 404 `payments_off` while payments are off, else `payment_link::look` ([part 3](part-3.md)) in the environment that runs. It goes on when nothing is sold any more: a renewal that failed still has to be paid.

#### `struct Unpaid`
What an account used above its plan and didn't pay: `cents` (all of it), `taken_back` (the part that went back through the bank, a card can't pay that again), `asking` (Paddle didn't answer one of the charges yet, it may be paid already).

#### `unpaid_of(database, user_id)` -> `Unpaid`
Sums it up in the running environment: `overage_charges` that are `uncollectible`, or `failed` or `unsure` with at least `kPausesAfter` attempts, plus the chargebacks in `billing_adjustments` that were not reversed. A charge that is sent again counts until Paddle says it is paid. While `cents` is above 0 and a subscription runs, `rules_for` allows nothing above the plan. An account without one pays from its balance, there it stops nothing. Used by `overage_json` and `rules_for`.

#### `overage_json(database, user_id)` -> json
What the panel shows about overage: `credit`, `used`, `overage`, `reached` (from `usage::standing_of`), `limit` (the account limit), `gamesLimit` (sum of game limits), `chargeable` (a running subscription that is `active`), `byBalance` (no subscription runs, so the balance pays what is above the plan and the limits don't matter), `unpaid`, `takenBack` and `asking` (from `unpaid_of`), and `games` (id, name, limit for each live game).

#### `kMaxLimitCents` = 10,000,000
Maximum one overage limit (the comment says a hundred thousand dollars).

#### `read_cents(const json &body, const char *name)` -> `optional<int64_t>`
Reads an integer field and checks it is 0..`kMaxLimitCents`. Nothing otherwise (also for floats or strings).

#### Forward declarations of `refresh_rules`, `add_charge`, `send_charge`, `last_month_cents`, `curve_of`, `keep_used`
Only so that earlier functions can call later ones. (`refresh_rules` is declared once more further down; harmless.)

#### `set_account_limit(const Request &)` -> Response
Route `POST /api/billing/limit` body `{cents}`. Sets the overage limit of the account. In a transaction it locks the user row, sums the game limits, and refuses with 409 `limit_below_games` (with `games`) when the new limit is lower than the games together. A limit that goes down first calls `keep_used`, so what was used under the higher one stays owed. Writes the limit, commits, then `refresh_rules`. Answers `{overage: ...}`. Errors: 401, 404 `payments_off`, 400 `invalid_limit` (also for a non-integer or out of range `cents`). Note: the 401 and `payments_off` checks come before the content-type check.

#### `set_game_limit(const Request &)` -> Response
Route `POST /api/billing/game-limit` body `{gameId, cents}`. Only the OWNER of a not-deleted game can set it (404 `game_not_found` otherwise). The account row is locked; if the other games' limits plus the new one exceed the account limit it answers 409 `limit_above_account` (with `account` and `left`). Errors: 401, 404 `payments_off`, 400 `invalid_limit` (bad `cents`, or `gameId` not 36 chars). Rule: games together never go over the account limit. Then `refresh_rules` and `{overage}`.

#### `balance_of(database, user_id)` -> int64
Sum of `balance_entries.cents` of the account in this environment. Can be negative when use went past the balance. Entry kinds seen in this file: `topup`, `use`, `refund`, `gift`.

#### `balance_json(database, user_id)` -> json
For the panel: current `cents`, the stops (`stopRegionsCents`, `stopGameCents`), the offered `amounts`, `minCents`, `maxCents`, the last 20 paid `topups` (`at`, `cents`, `refundedCents`), and the last 20 `gifts` (`at`, `cents`). They stand apart: a refund goes by the top-ups.

#### `topup(const Request &)` -> Response
Route `POST /api/billing/topup` body `{cents, terms...}`. Starts a top-up. Checks in order: payments off (404), body JSON (400), signed in (401), amount in `kMinTopup..kMaxTopup` (400 `invalid_amount`), terms accepted (400 `terms_required`), account has an email (409 `email_required`), `usage_product` is set (503 `balance_unavailable`), less than `kTopupsPerHour` top-ups in the last hour, counted in the table and by `may_call` (429 `too_many_topups`), then `customer_of` (502 on failure). It creates a Paddle transaction with one custom line (`POST /transactions`, USD, `custom_data` `{user_id, kind:"balance"}`), inserts a `balance_topups` row (`pending`), records the acceptance of terms, and answers `{transactionId, customerId}`. The browser opens Paddle's checkout on that transaction. The money is put on the balance only later when the webhook says it was paid (`take_topup`).

#### `set_extra_regions(const Request &)` -> Response
Route `POST /api/billing/extra-regions` body `{gameId, on}`. For Solo games: opens rooms in every region (regions above the free ones count at a multiplier). Needs payments on, valid body, signed in, the game must be the user's (404 `game_not_found`), the plan must be `solo` (409 `has_plan` otherwise), and turning ON needs the balance above `stop_regions_cents` (409 `balance_low`), else regions would stop right away. Writes `games.extra_regions`, `refresh_rules`, answers `{extraRegions}`.

#### `set_stops(const Request &)` -> Response
Route `POST /api/billing/stops` body `{regionsCents, gameCents}`. Where an account without a card stops spending balance: first the extra regions, which only Solo has, then the game. Floors: regions >= 100, game >= 50, both <= 100000 (400 `invalid_amount`); regions must be >= game (400 `regions_below_game`). Writes both on `users`, `refresh_rules`, answers `{balance}`. (It does not check that payments are on.)

#### `spend(const Request &)` -> Response
Route `GET /api/billing/spend`. Data for the spend curve chart: hourly `samples` of this month from `spend_samples`, `monthStart`, `days` of the month, `usedCents`, `lastMonthCents`, the `curve` (5 points) and `drawn` (true when the user drew it). `usedCents` is `used_this_month`, what the panel shows and has a price. Uses `last_month_cents`, `curve_of`.

#### `state(const Request &)` -> Response
Route `GET /api/billing`. The main data of the billing page. 401 if not signed in. With payments off it answers `{enabled:false, note}`. Otherwise: `environment`, `clientToken`, `intervals`, `offers` (trial removed when `trialUsed`), `trialUsed`, current `subscription`, `otherSubscriptions` (more that run next to it), last 20 `charges` (including `reason`, `months`, `refundedCents` and `fromBalance` = whether it was paid from balance), `overage`, `balance`.

#### `checkout(const Request &)` -> Response
Route `POST /api/billing/checkout` body `{plan, interval, terms...}`. First subscription flow. After `read_choice`: refuses 409 `already_subscribed` when a subscription runs, 409 `email_required` when no email, 429 `rate_limited` after `kCallsPerHour` calls in an hour. Makes the Paddle customer (`customer_of`), records the acceptance, and answers `{customerId, priceId, userId, proof, trial}`. `priceId` is the `again` price (no trial) when no trial applies and one exists. `proof` is `checkout_proof`. The browser then opens Paddle.js with the user id and the proof in the custom data. The subscription is NOT created here: the webhook places it by its customer, and only with this proof. If a trial was opened anyway, `end_second_trial` fixes it.

#### `retry_charges(const Request &)` -> Response
Route `POST /api/billing/retry`, the **Try again** button of the panel: the card is good again, so what it refused is charged once more now. 401 without a sign-in, 404 `payments_off`, 409 `not_subscribed` unless the running subscription is `active`, 429 `rate_limited` after `kRetriesPerHour` calls in an hour. Every `failed` and `uncollectible` charge of the account becomes `failed` and goes to `send_charge`. A failed one keeps at most `kPausesAfter` attempts, so it gets its tries back; an uncollectible one gets exactly that many, so it stays unpaid until Paddle says it is paid. Then `refresh_rules`. Answers `{overage: ...}`, whose `unpaid`, `takenBack` and `asking` tell the panel what became of it.

#### `cancel(const Request &, bool stop)` -> Response
Routes `POST /api/billing/cancel` (stop=true) and `/api/billing/resume` (stop=false). Needs a running subscription (409 `not_subscribed`). When stopping, first it tries to charge what is owed above the plan (`add_charge` then `send_charge`), because a subscription surely takes a charge now; failure there does not stop the cancel. Then Paddle: a cancel at `next_billing_period` for every subscription that runs and has none yet, or `PATCH` with `scheduled_change: null` to resume, only for one: the panel names the one it showed (`subscriptionId` in the body, 409 when the account has no such one), without it the first. So an account that has two gets rid of one with a cancel and a resume. All of them are asked even when one fails, then the answer is 502. Each answer of Paddle goes through `take_answer`. Replies with the subscription as it is now (null if it ended at once).

#### `portal(const Request &)` -> Response
Route `POST /api/billing/portal`. Makes a Paddle customer-portal session (links live a short time) for the invoices and card change, with every subscription that runs. 409 `not_subscribed` when the account has no customer, 429 `rate_limited` after `kCallsPerHour` calls in an hour. Answers `{url, paymentUrl}`; `paymentUrl` is the update-payment-method link of the running subscription, or empty.

#### `amount_of(const json &totals, const char *name)` -> int64
Reads an amount that comes as text. Only digits and `-` are accepted, anything else gives 0.

#### `refund_of(database, transaction_id)`
Recomputes `overage_charges.refunded_cents` for the charge of a transaction: sum of approved refunds and chargebacks, minus reversed chargebacks, from `billing_adjustments`. Called by `take_adjustment` always, and by `take_transaction` only for a subscription charge (a top-up returns before it).

#### `keep_transaction(database, transaction)`
Records every completed payment in `billing_transactions` (id, environment, user found by customer, `kind`, currency, subtotal, tax, fee, earnings) with `ON CONFLICT DO NOTHING`. `kind`: `balance` (it is a known top-up), `overage` (`origin == subscription_charge`), `plan` (has a subscription id) or `other`. Amounts come from `payout_totals` when present (Paddle pays out in one currency), else `totals`. An empty id returns early (note: the top-up check runs before that check; harmless). Used for the revenue page.

#### `paid_topups` (thread_local vector)
Top-ups paid by the event being processed, `(user, cents)`. Filled by `take_topup` inside the transaction; read and cleared by `webhook` after commit to send notices. It is thread_local so threads do not mix.

#### `take_topup(database, transaction)` -> bool
Answers "was this transaction a top-up?". If a `balance_topups` row is `pending`, it is marked `paid`, with tax, fee, earnings, and `cents = LEAST(cents, paid)` where paid = subtotal - discount in USD. A discount means less is paid than asked, only what was paid counts. A non-USD currency gives 0 paid and no update. When paid, it inserts a `balance_entries` row `kind='topup'` with source `topup:<id>` (`ON CONFLICT (source) DO NOTHING`, so a repeated event adds nothing twice) and pushes to `paid_topups`. If nothing was updated but a top-up row exists, it returns true (already taken; logs when paid with nothing to add). Returns false for a non top-up (a charge of use).

#### `refund_topup(database, transaction_id)`
After a refund or chargeback: updates `balance_topups.refunded_cents` of a `paid` top-up from the adjustments, and writes one `balance_entries` row of kind `refund` (negative cents, source `refund:<transaction>`) with `ON CONFLICT (source) DO UPDATE` so it follows the latest total.

#### `take_transaction(database, transaction)`
For event `transaction.completed`: `line_up_transaction` first (one advisory lock for each transaction of Paddle, `take_adjustment` takes it too: a payment and its refund at the same moment are taken one after the other and see each other), then `keep_transaction`; then `take_topup`. If it was a top-up, `refund_topup` follows and it stops: a refund that arrived before its payment is taken off now. For a subscription charge (`origin == subscription_charge` with a subscription id) it finds the oldest `overage_charges` row of that subscription with the same cents, no transaction id yet, and status `charged` or `unsure` (`unsure` goes last), and sets its `transaction_id` and status `charged` (only if that transaction id is not used already). Why: Paddle does not give the transaction id when it takes the charge, so we match by subscription and amount. Then `refund_of`. Since 1.27.0 each line of a charge carries its number (`catch_up::mark_of`), then that decides and not the amount. A payment that is none of the charges here was sent by the main before this one: `catch_up::write_down` keeps it as paid ([backend-office](../backend-office/part-1.md#billingcatch_upcpp-the-money)).

#### `take_adjustment(database, adjustment)`
For events `adjustment.*` (refund, credit, chargeback). Takes the line of its transaction, upserts `billing_adjustments` (only if not older), finds the owner via subscription or customer, then `refund_of` and `refund_topup`. A refund of a PLAN does nothing else: the subscription runs until it is canceled in Paddle, which comes as its own event. A `chargeback` is logged and the admin is alerted (`alerts::tell`). Returns early if id, transaction id or time is missing.

#### `webhook(const Request &)` -> Response
Route `POST /api/billing/paddle`. Steps:
1. Payments off -> 404 `not_found`.
2. Check the `Paddle-Signature` header with `paddle::signed_by_paddle` against the running environment's secret.
3. If the signature fails: if the OTHER environment is configured and signs it, answer `{ignored: env}` (200, so Paddle stops retrying). Else log, count; after 5 in a row and `paddle_is_waiting` raise an alert `paddle webhook`. Answer 401 `invalid_signature`.
4. A good signature resets the counter and clears that alert. While a main that came back out of a copy waits for the list of events (`catch_up::buying_rests`) it answers 503 here: taken now, an event of somebody nobody knows yet would count as heard and belong to nobody.
5. Needs `event_id`, `event_type`, `occurred_at`, and object `data`, else 400 `invalid_event`.
6. In ONE transaction: `INSERT INTO billing_events ... ON CONFLICT DO NOTHING RETURNING` decides `fresh` (each event is processed once). Fresh `subscription.*` -> `store_subscription` + `settle_account`; `transaction.completed` -> `take_transaction`; `adjustment.*` -> `take_adjustment`. When the plan changed, `plan_history` gets a second row with the moment of the event: one that comes late and in another month would make the use of that month cost something that was free. The row of now stays the last one, an account that came back after a restore may be newer than what it pays for. Commit.
7. After commit: `tell_left`; `refresh_rules` for a subscription owner; `look_at_trial` (only for `subscription.*` events); notices for paid top-ups ("$x was added to your balance"); then `refresh_rules` of every account that has a top-up, a charge or an adjustment with this transaction; `announce(changed)`.
8. Answer `{}`.
If anything throws, the transaction rolls back, the error becomes a non-2xx and Paddle sends the event again, so nothing stays half done. Note the event is recorded as seen in the same transaction, so a rollback also forgets it.

#### `on_last_day(database, subscription_id)` -> bool
True when the subscription has a cancel less than a day away (or behind it). `charge_usage` makes the last charge on that day, so `rules_for` allows nothing above the plan from then on.

#### `subscribed_in(database, user_id, month)` -> bool
Did a subscription of the environment that runs still run at the end of this month? For the month that runs the question is whether one runs now. One that ended counts for the months before its last change (`updated_at`), and not for the one it ended in. Without one there is no card behind the plan of the month: it is Solo, a paid plan the admin gave, or what comes after a subscription that ended.

#### `rules_for(database, user_id)` -> json
Builds the spend rules.
- No such user: `{}`.
- Payments off, use that isn't counted yet (`counting`), unknown plan, or `unlimited`: `{"enforced": false}`.
- Which plan counts (`counts`): the best one the account had in this month (`plan_of_month`), like on the bill. So a plan that ended within the month keeps its credit, its runs and rooms elsewhere without the multiplier of Solo until the month ends. What was covered yesterday is not above the plan today.
- `credit` is the credit of that plan plus `free`, what the account used this month while payments were off. The servers compare the whole month with it, so use from before holds nothing back. `runs` is how many plugin runs of the month cost nothing. The servers know only the plan of now, so they need this number. `waiting` names servers that did not tell their part yet with the cents that count there; every server leaves the rest of them out.
- **The balance pays**: on Solo, and on a paid plan whenever no subscription runs. That is a plan the admin gave, also right after a subscription ended. An old charge that a card never paid doesn't matter here: the balance is paid ahead, and the use goes no further than what is there. The rules are `{enforced, credit, free, waiting, runs, account, hard, games, multiplier, extraRegions}`. `taken` = what was charged for this month already, summed from the `months` JSON of all `overage_charges`. What a card paid earlier in the month is in it too, else the balance would seem to owe that once more. `allowed` = taken + (balance - stop_game), at least 0 extra; `hard` = taken + max(balance, 0). Every live game gets `allowed`. `extraRegions` lists games with extra regions ONLY on Solo and while balance is above the regions stop, a paid plan has its regions. `multiplier` comes from `multiplier_of`.
- **A subscription pays**: `{enforced, credit, free, waiting, runs, account, games}`. If the running subscription is `active`, not `on_last_day`, and `unpaid_of` finds nothing, account and games get their limits; else 0. So nothing above the credit is allowed while the card can't be charged (trial or past due), while something used before is unpaid, and after the last charge before a cancel.

#### `refresh_everyone(database)`
`refresh_rules` for every owner of a live game. Only the billing thread does it: at its start, when `measure_all` says so, and at the first round of a month (the credit starts again and `free` of the month before ends).

#### `let_everyone_go(database)`, `tell_homes(database)`, `wake_billing()`
A switch of payments takes the limits off every account with one statement. `tell_homes` lets the billing thread tell the homes of those accounts, `wake_billing` makes it do so at once.

#### `open_months(database)` -> `vector<string>`
The current month and the two before, as `YYYY-MM`, oldest first.

#### `running_environment()`, `counting(database)`
`running_environment` is the environment payments run in, empty while they are off. `counting` is the span that runs in it once every account was measured. Without it `rules_for` enforces nothing.

#### `month_now`, `multiplier_of`, `cents_of`, `floor_name`
`month_now` is the month that runs. `multiplier_of` is above 1 only for Solo with a game that opens rooms in every region. `cents_of` rounds dollars. `floor_name` names a month in `overage_floors`, with the sandbox apart from production.

#### `plan_of_month(database, user_id, month, current)`
The plan a month is charged against: `money::plan_of_month` of the plans in `plan_history`.

#### `used_above(database, user_id)` -> `map<month, cents>`
What the account used above its plan, per open month, before anything charged is taken off. For each month: finds the plans the account had in it (`plan_history`) and picks one with `money::plan_of_month` (so a month on Live then moved to Solo keeps the credit of Live); skips `unlimited`/unknown; prices what `counted::priced` has for the month with `usage::price_of`; then `money::owed_for_month(used, included, limit, 0)`. The limit is the higher one of the account's overage limit and the floor of that month in `overage_floors`. A month that the balance pays gets a huge limit (`by_balance`), its rules keep it within the balance already. These are the months of Solo and those without a subscription at their end (`subscribed_in`). For the month that runs that is the same question as in `rules_for`: what the rules allow is also what is owed. The multiplier for rooms elsewhere follows the plan of now. On a paid plan it is 1 for every open month, on Solo it is the one of the plan of that month. Used by `keep_used` and `owed`.

### `include/ansekai/billing/counted.hpp` and `src/billing/counted.cpp` — which use has a price

Servers count use by the month and tell the whole number every time (`usage`). The main keeps for each account, month and server what it saw last and until when (`overage_use`). What came on top of it has a price only when payments ran all that time. So a switch of payments is one row and no account is measured for it, and a server that was away tells its part later without making a debt. The kept numbers are of one membership of the server (`joined`): one that joins again under its name counts from nothing and comes on top, one that goes back to an older build and comes again tells the same number in another row. What 1.19.0 counted twice is taken back at the first look (`mend`), only where the numbers show it for sure: a server that is on 1.18.0 now with a signed row that stands still, or one that joined again. A server that just tells less may be back from a backup and is left alone. `rest` gives what the servers read (`seen`), what of it has no price (`free`), the same with what no server counts anymore on top (`with_gone`) and who didn't tell yet (`waiting`), for the limits. `for_moved` goes through the accounts whose limits have to follow. Inside a transaction `rest` doesn't ask ScyllaDB which rows of a server that left are still read: `rewrite_rules` sees that (`lacks_rows`), undoes what it wrote, asks (`ask_rows`) and writes the rules with the answer.

#### `struct Span`
Payments that run in an environment: `started` in milliseconds (empty until every account was measured once, 0 for payments that ran before this was kept), `created`, `measured` (when the numbers of every server were in last). `running(database)` reads the one that is open from `billing_spans`.

#### `follow(database, environment)`
Compares the environment payments run in (empty while they are off) with the open span. When they differ it ends that span and begins a new one, in one short transaction. Called by the switches of the admin and by every round of `run`, so keys that came with the env file and a restart count too. The first start of a build that keeps this leaves payments that run as they were: everything of the open months counts. When payments stop while ScyllaDB is away, the admins hear since when the use on the other servers isn't charged; what was measured before that stays owed.

#### `measure_all(database)` -> bool
Once a minute: `usage::told_until`, then `usage::measure` for a hundred accounts at a time, and `note` writes what changed. The first round of a span needs the numbers of every server. Until it went through nothing is charged or held back, and after 20 minutes the admins hear that it waits for ScyllaDB. A round that fails in the middle is done again. True when the rules of the accounts change: use has a price from now on, or a server told its part.

#### `note(...)` (private)
For each server of an account: what is new since `seen`. What the admin threw away and the server took back since (`Told::at_most`) is no use that was seen, so it comes off `seen` first. The new use goes to `counted` of the environment when `money::counts_since` says that payments ran since the server was heard last (`seen_at`, or `billing_servers.told_at` for an account that did nothing since), else it stays free. A server counts from a minute after the start (`kMargin`): clocks differ a little and use waits some seconds in memory. One line per account (`db::line_up`), and none once the span ended. With ScyllaDB a month of a server that still waits for the admin is left out (`undecided_of`), and `rest` counts what has a price there in its place.

#### `waiting_of(...)`, `tell_late(...)` (private)
Members that didn't tell everything since the start. Their part of an account is left out of the limits. The admins hear of one that lives and is late for 20 minutes, also of one that told everything before and says nothing anymore, over the main and with ScyllaDB. `heard_since` is when this server could hear them last: a time without ScyllaDB is no silence of theirs. While payments are off `look_for_late` looks for servers that tell the main nothing, the space of a plan counts over all of them.

#### `measure_one(database, user_id)`
The same for one account at once, before something of it is charged.

#### `priced(...)`, `rest(...)`
`priced` is what has a price in an environment, by server. `rest` is for the limits: what is free on each server, and the servers that wait. Both are numbers and not dollars, so regions that count more do so as they are now, for the free part too.

#### `servers_of(database)`, `rows_kept(...)`, `keep(...)` (private)
`steps::Servers` out of `billing_servers`, `network_members` and the names that left: this server under its own name, and without ScyllaDB which servers count (`counts_from`). `rows_kept` reads the rows of an account in a month, with the row under the empty name folded into the one of this server; `keep` writes a row, and for this server the one under the empty name beside it. `name_rows` does that once after each start for rows a release before this wrote.

#### `start_counting(...)` (private)
Without ScyllaDB: a server whose first whole round was measured counts from here on, what it told until then stays free. It has to be left out of the rules for a round before that. Its rows go to the other servers from then on.

#### `rename(database, from, to)`
This server gets another name (`network.cpp`, the setup of the admin side): its rows go there in the same transaction. It holds the settings first, `note` holds them for reading and leaves an account alone whose numbers were read under another name.

#### `write_off(...)`, `had_price(database, server, since)`, `refresh_later(user_id)`
`write_off` takes numbers of a month as seen without a price, for use the admin threw away or that had no price when it came. `had_price` says that: the server had told everything until `since`, counted by then, and the payments of now ran already. `refresh_later` puts an account on the list of `for_moved`.

### `include/ansekai/billing/steps.hpp` and `src/billing/steps.cpp` — the rules of it, without the database

`Servers`, `Paid`, `Kept`, `Step`: what the functions below need of the network, the payments and a kept row. `billing_test.cpp` runs them over the months of a small network.
- `step_of(servers, server, kept, told)`: what is new in the numbers, whether they are the first ones of a membership, and whether they are late. This server's own numbers never begin again. Two moments of joining less than a second apart are one membership: it was copied to another main.
- `count(...)`: the row after it. What is new has a price when payments ran since the server was heard last and the server counts.
- `unnamed(kept)`, `fold(named, unnamed, joined)`, `to_fold(...)`: the row under the empty name that releases before this read and write. It says of which server it is by the moment that one joined, another main leaves it alone.
- `renamed(kept, before)`: the row under another name, on top of what a server that had the name before used.

### `include/ansekai/billing/use_page.hpp` and `src/billing/use_page.cpp` — the use on the servers, on the Network page

- `GET /api/admin/network/usage`: `overMain`, `payments`, `servers` (`toldAt`, `countsFrom`), `apart` (what waits, `member_store::apart`), `over` and `overCount` (`usage::over_plan`, a hundred at most).
- `POST /api/admin/network/usage/decide` `{server, account, kind, dollars, through}`, a critical action with its words from here. `dollars` is what the admin saw: when more waits by now than a quarter and 20 dollars on top, letting it through gives 409 `use_changed`. Nothing there gives 404 `nothing_waits`. Thrown away, or without a price when it came (`had_price` with `Apart::heard`), it goes through `write_off`. The rules of the account are written in the same transaction: the limits know that it is free in the moment they count it.

#### `keep_used(database, user_id)`
Called by `set_account_limit` before a lower limit is written, under the lock of the user row. Writes what each open month used above the plan until now into `overage_floors` (`GREATEST` keeps the higher value). So a lower limit holds only what comes after it, what was used before stays owed whenever the next charge comes.

#### `owed(database, user_id)` -> `map<month, cents>`
What the account still owes above its plan, per open month: `used_above` minus what was already charged. Only positive amounts are returned. Already charged amounts come from the `months` JSON of `overage_charges` (the charges of the environment in use, and older ones from before use was kept by environment). What was owed before payments stopped is owed again as soon as they run.

#### `pay_from_balance(database, user_id, reason)` -> `map<month, cents>`
Pays owed use from the balance first. In a transaction: lock the user, `counted::measure_one`, compute `owed`, `money::pay_oldest_first(months, balance)` (oldest months first). If something was paid: insert an `overage_charges` row `status='charged'`, detail "paid from the balance", set `transaction_id = "balance:<id>"` (so it never matches a Paddle transaction), then spend the oldest top-ups first by inserting `balance_entries` of kind `use` (source `use:<charge>:<topup>`) limited by what each top-up still has (cents - refunded + uses). A rest with no top-up (a gift, or a won chargeback) is one entry with source `use:<charge>`. So paid money goes first and a gift after it. Commit and return what is STILL owed. Callers: `add_charge`, `charge_solo`.

#### `leave_to_balance(database, user_id, months)`
Takes the months of Solo, and those without a subscription at their end, out of what a card pays. They have no card: what the balance did not cover waits for a top-up, and a card that comes with a later plan never pays it.

#### `add_charge(database, user_id, reason)` -> `optional<int64_t>`
Makes the card charge row for what is still owed after the balance, without the months that only the balance pays (`leave_to_balance`). The account is locked until the row is written, so two calls at once (two cancels, or a cancel and the weekly run) never double-charge. Under `kMinimumCents` it commits and returns nothing (waits for next week). Else inserts `overage_charges` with `months` JSON and returns its id. It does NOT contact Paddle.

#### `send_charge(database, charge_id)` -> bool
Sends a charge to Paddle. Rules:
- Nothing while `catch_up::held()`: after a restore everything is compared with Paddle first. And nothing unless more than half of the other servers say now that this one is the main (`office::papers::may_charge`).
- No subscription runs: mark `uncollectible`, false.
- Subscription `past_due`: do nothing, false (wait for the card to work).
- No `usage_product`: mark `failed` with at least one attempt, false. It waits an hour like a refused one, but it counts as no refusal: a setting of the admin is missing.
- Builds one invoice line per month: "Use above the Studio plan in March 2026", USD, `tax_mode account_setting`.
- Takes the charge: an UPDATE makes it `unsure` with `sent_at` and the subscription id, only while it is `waiting` or `failed`. If no row changed, another sender has it: false. So one charge is sent by one sender, and a server that dies in the middle leaves it `unsure`, not sent twice.
- `POST /subscriptions/{id}/charge` with `effective_from: immediately`.
- `money::charge_outcome(status)`: `Charged`, `Refused`, `Unknown`. `Unknown` leaves it `unsure` (Paddle has no idempotency key, so it is not sent again until the transactions show whether it happened). Otherwise marks `charged` or `failed`. Each of the three counts one attempt.
- After a clear answer `refresh_rules`: a second refusal stops the use above the plan, a payment lets it go on.
- On the last failed attempt (`kMaxChargeAttempts`) it alerts the admin.
Returns true if charged.

#### `charge_solo(database)`
Runs on every usage pass of `run_once` (every `usage_every`, 600 s by default; the word "hour" is only the `reason` text written on the charge row) for accounts with balance entries that are on Solo or have no running subscription, and for Solo accounts with extra-region games: `pay_from_balance(..., "hour")` and `refresh_rules` (a new month restarts the credit, a top-up changes what may be spent).

#### `dollars(int64_t cents)` -> string
`"$12.34"` formatting.

#### `last_month_cents(database, user_id)` -> int64
What last month cost, of the use that has a price (`counted::priced`), with the plan's included runs and the account's multiplier. 0 for an unknown user and for a month without payments.

#### `curve_of(database, user_id, drawn)` -> `vector<int64_t>`
The five points of the spend curve (start, quarters, end). If the user drew 5 points they are used. Otherwise a straight line to last month's cost plus a quarter, at least 1000 cents ($10).

#### `spend_curve_at(database, user_id, drawn)` -> double
The value of the curve now: how far through the month we are (from the database clock) times 4 picks the segment, then linear interpolation.

#### `check_notices(database)`
For every account with balance entries or an active/past_due subscription in this environment, tells things the account asked to hear of (`site::notify`): balance low (`kBalanceLow`, not for a gift that nothing was taken from yet: it is small and didn't run low; the text says what happens next, on Solo that regions and the game stop, with a subscription that the card goes on, on a given plan that use above it stops), regions stopped (`kRegionsStopped`, Solo with extra regions at or below the regions stop), game stopped (`kGameStopped`, when `standing.reached`), spending faster than the curve (`kSpendFast`, used >= 100 and above the curve now). Each is `tell`-ed and `clear`-ed so it is told once and again only after it cleared. The mails and the samples count `used_this_month`, without use from while payments were off. It also stores an hourly `spend_samples` row (only if none in the last hour) and deletes samples older than 40 days.

#### `settle_unsure(database)`
For charges `unsure` for at least 10 minutes: list the subscription's transactions in Paddle. If one is a `subscription_charge` created after the send time (minus a minute), with the same subtotal, and not used by another charge, the charge becomes `charged` with it, less a refund that is here already. If none: the charge becomes `failed` ("it goes again") with `updated_at` pushed back by one hour per attempt so the retry waits properly. If Paddle can't be asked (not 200) it waits. At the end `refresh_rules` of every account it settled. One that was sent under an earlier number of the office stays `unsure` when Paddle has nothing of it: only the admin knows that the machine of before is off.

#### `charge_usage(database)`
The weekly overage charging. Finds active/past_due subscriptions whose week is due (`overage_weeks.next_at` null, past, or the last day before a cancel). For each: on the last look before a cancel `refresh_rules` first, so nothing above the plan is used after the last charge. If it is not the first sight (`next_at` null means the first time: only schedules), `add_charge` with reason `end` (last look before cancel) or `week`, then `send_charge`. Writes the next time (`now + settings.week`); after the last look before a cancel it moves next time past the cancel so it is not charged twice. Then `settle_unsure`, and then retries charges `waiting`/`failed` with attempts under the max after waiting `attempts` hours. The round ends early when Paddle gave no answer in the last minute (`paddle::silent`) or payments were turned off meanwhile: the next one goes on, and a switch doesn't wait behind hundreds of calls.

#### `check_events()`
Once a day it asks Paddle for one event, and with every round as long as it doesn't get one. A key that may not read events is an alert: after a restore this server would charge nobody until it could.

#### `check_overdue(database)`
A safety net for lost webhooks. For running subscriptions whose period ended more than a day ago or whose cancel passed an hour ago, and not checked in 6 hours (max 100 per run), and for those from before 1.25.0 without a `price_id`, which are asked about once: `GET /subscriptions/{id}`, set `checked_at`, and `take_answer` it. One without a `price_id` that is in its trial isn't asked about, the event that ends the trial brings the price. The round ends when Paddle gives no answer (`paddle::silent`): one call that waits for it holds up everything else of this thread, so one is enough. Such a call sets no `checked_at`, the next round asks again.

#### `end_second_trials(database)`
Subscriptions that are still `trialing`, have no cancel and began after another one of their account (max 100 per run): `GET /subscriptions/{id}` and `take_answer` it, the next round ends the trial. For the time when Paddle or this server was away while the event came.

#### `replay_failed(database)`
Asks Paddle for failed notifications (`GET /notifications?status=failed&per_page=200`) and replays them (`POST /notifications/{id}/replay`). It only replays real events (`origin == "event"`) of types `subscription.*`, `transaction.completed`, `adjustment.*`; skips events already in `billing_events`; at most `kMaxReplays` = 5 times per notification (counted in `billing_replays`). After 5 it logs and alerts the admin.

#### `end_gifts(database)`
For accounts with a gift whose `ends_at` passed and not `ended`: one transaction per account marks gifts ended and runs `settle_account`. Then `refresh_limits` for those that changed, and `announce`: the rules are written first, so the homes hear both together.

#### `run_once(database, next_usage, next_check)`
One pass of the billing loop: (1) accounts with `paid_until` passed lose `paid_plan`/`paid_until` and are re-settled, then `announce`; (2) when `next_usage` is due (every `usage_every`): `charge_usage`, `charge_solo`, `check_notices`; (3) when `next_check` is due (every `check_every`): `check_overdue`, `end_second_trials`, `replay_failed`.

#### Admin section (second anonymous namespace)

#### `admin_revenue(const Request &)` -> Response
Route `GET /api/admin/revenue`, admin only (404 otherwise to hide the route). Gives, for the running environment: `total` and `month` sums by kind and currency from `billing_transactions` (count, gross, fee, earnings, refunded), `since` (first transaction time), `expected` (`renewalsCents` of active subscriptions that renew before the month ends, each at the price it runs on, `usageCents` still not charged), and `balance` (`addedCents`, `spentCents`, `refundedCents`, `heldCents`, `accounts`, `giftCents`): money held that is not ours to take out yet. Only what was paid counts in it. For each account, held is the balance, but never more than its top-ups have left, so what is left of a gift isn't in it. Spent is what was added less what went back and what is held. `giftCents` is what was given, beside the rest. The `sums` lambda builds the grouped query and the `refunded` SQL expression.

#### `admin_payments(const Request &)` -> Response
Route `GET /api/admin/payments`, admin only. `environment`, `enabled`, `note`, `requests` (plan request form open), `sandbox`/`production` (does it sell something, `prices::sells`), `adminEmail` (does the admin have an email). Also the answer returned by the changes of this route. Prices and trials are on the page Plans.

#### `turn_payments(request, admin, wanted)`
Turns payments on/off. Needs a boolean (400 `invalid_enabled`), an admin email (409 `admin_email_required`), and when turning on, the environment must sell something (`prices::sells`, else 409 `payments_not_configured`). If the value did not change it just answers. Otherwise updates `site_settings.payments_enabled`, `site::load`, `counted::follow` (use until now is free), `let_everyone_go`, logs. The admin hears of it by mail: from the gate of the admin side with the second step on, else from here (`kPaymentsChanged` with time and IP).

#### `set_payments_note(request, wanted)`
Sets the text the checkout shows while payments are off. A string up to `kPaymentsNoteMax` (400 `invalid_note`). No admin email is required since it sells nothing.

#### `open_plan_requests(request, wanted)`
Opens/closes the plan request form (boolean, 400 `invalid_requests`). Works with payments on or off.

#### `switch_payments(const Request &)` -> Response
Route `POST /api/admin/payments`. One route, many jobs picked by a key in the JSON body: `enabled` -> `turn_payments`; `note` -> `set_payments_note`; `requests` -> `open_plan_requests`; otherwise `environment` switches between sandbox and production. A body with `sell` or `trials`, like a page from before 1.25.0 sends it, is 400 `invalid_request`: it names an environment too and must not move the payments there. A switch needs an admin email, a target that sells something, and does nothing if it already runs. It writes `site_settings.paddle_environment`, reloads, `counted::follow`, `let_everyone_go`, re-settles every account that ever had a subscription (the plans now follow the new environment), `announce` and logs. The admin hears of it like in `turn_payments`. Non-admins get 404.

#### Public functions

#### `ansekai::billing::configure(const core::Config &)`
Called once from `main.cpp`. Calls `paddle::configure`. For each environment it builds an `Account`: trims the webhook secret and warns when it contains a space, `#` or a quote (a comment in the env file by mistake). Copies the three timing settings. Then migrates old rows: customers and subscriptions with empty `environment` get the env file's environment. Last, `prices::take_over` reads the price list of the env file into the database, once for each environment. Side effect: two UPDATEs, and at most two more for the prices.

#### `ansekai::billing::enabled()` -> bool
True when the payments of the running environment run (`prices::runs`: its keys are there and it sells something or did) AND the admin switched payments on. It doesn't say that something can be bought, that is `prices::sells`: who has a subscription is heard, can cancel and pays its use also when nothing is sold any more. Used a lot, also outside this file's docs scope.

#### `ansekai::billing::sale_changed()`
A plan or a price that is sold changed: the cached offers are forgotten and read again, until then the site shows what is kept with the prices. Caller: `plan_routes.cpp`.

#### `ansekai::billing::refresh_limits(database, user_id)`
Like `refresh_rules` but without the push to homes: it only writes the rules if changed. The caller tells the homes. Called by `end_gifts`, `give_plan`, `cancel_plan` and `games/routes.cpp`.

#### `ansekai::billing::give_plan(database, user_id, plan, months, given_by)` -> `Gift`
Admin gift. Returns `Invalid` (plan not choosable/paid or months not 1..`kMaxGiftMonths`), `UnknownUser`, `NotAbove` (the account already has this plan or better or is unlimited, unless a gift of the same plan runs and can be extended), or `Done`. In one transaction it locks the user, inserts a gift that starts when the running gift of that plan ends (or now), and `settle_account`. Then `refresh_limits` and `announce`. With a `source` it is given once and without the `plan_changed` mail, see [part 1](part-1.md). Callers: `site/users.cpp`, `site/plan_requests.cpp`, `jams/gifts.cpp`.

#### `ansekai::billing::give_balance(database, user_id, cents, source)` -> `Gift`
Balance nobody paid for, once for each source: an entry of kind `gift` without a top-up, then `refresh_rules`. `Invalid` for a bad amount, an empty source or while payments are off. Caller: `jams/gifts.cpp`.

#### `ansekai::billing::cancel_plan(database, user_id)` -> `Cancel`
Admin ends the paid plan now. `UnknownUser`, `NothingToCancel` (free plan with no running subscription), `PaddleFailed` (a cancel call failed; it returns at once, subscriptions cancelled before that one in the loop stay cancelled), `Done`. With payments on: first charges what is owed (`add_charge` + `send_charge`), then cancels every running subscription at once in Paddle (`effective_from: immediately`), `take_answer`, and forces the local row to `canceled` (an answer we could not keep, or an old event arriving late, must not revive it). Then, in a transaction, ends all gifts and `settle_account`; an account with a plan from before gifts goes to `solo`. Then `refresh_limits` and `announce`. Caller: `site/users.cpp`.

#### `ansekai::billing::subscribed(database, user_id)` -> bool
Payments on AND a running subscription exists. Used by `games/routes.cpp` (a plan that comes from Paddle only changes through Paddle).

#### `ansekai::billing::add_routes(Router &)`
Registers all routes, all `RouteMode::Blocking` (they may wait on the database or Paddle):

| Method | Path | Handler |
|---|---|---|
| GET | `/api/billing` | `state` |
| GET | `/api/billing/offers` | `public_offers` |
| GET | `/api/billing/link` | `link` |
| POST | `/api/billing/checkout` | `checkout` |
| POST | `/api/billing/cancel` | `cancel(request, true)` |
| POST | `/api/billing/resume` | `cancel(request, false)` |
| POST | `/api/billing/portal` | `portal` |
| POST | `/api/billing/retry` | `retry_charges` |
| POST | `/api/billing/topup` | `topup` |
| POST | `/api/billing/extra-regions` | `set_extra_regions` |
| POST | `/api/billing/stops` | `set_stops` |
| GET | `/api/billing/spend` | `spend` |
| POST | `/api/billing/paddle` | `webhook` |
| GET | `/api/admin/payments` | `admin_payments` |
| GET | `/api/admin/revenue` | `admin_revenue` |
| POST | `/api/billing/limit` | `set_account_limit` |
| POST | `/api/billing/game-limit` | `set_game_limit` |
| POST | `/api/admin/payments` | `switch_payments` |

The routes below `/api/admin/plans` come from `add_plan_routes`, see [part 3](part-3.md#backendsrcbillingplan_routescpp--the-page-plans-of-the-admin-side).

#### `ansekai::billing::run(std::stop_token)`
The billing thread (started in `main.cpp` as a `std::jthread`). It sleeps `kRunEvery` (5 s) with a condition variable that wakes on stop and on `wake_billing`. Each round is `run_round`. Each tick, only on the main (`site::settings()->role == "main"`): `counted::follow`, `tell_homes`, `counted::measure_all`, and `refresh_everyone` when that says so or the month is another one than the last time (`synced`, empty at the start); then `end_gifts`; then, if payments are enabled, `run_once`. Nodes skip all of it. Each part is in its own try/catch, an error is logged and the loop goes on. It also starts the thread of `keep_offers`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kMinimumCents` | 100 | A card charge under $1 waits for the next week |
| `kTopups` | 1000, 2500, 5000 | Top-up amounts the panel offers (others in range are allowed) |
| `kMinTopup` | 500 | Smallest top-up in cents |
| `kMaxTopup` | 1,000,000 | Largest top-up in cents ($10,000) |
| `kTopupsPerHour` | 10 | Top-up attempts per account per hour |
| `kMaxChargeAttempts` | 6 | Tries for a failed overage charge |
| `kPausesAfter` | 2 | Refusals of one charge before use above the plan stops until it is paid |
| `kCallsPerHour` | 20 | Checkouts, and customer pages, per hour per account |
| `kRetriesPerHour` | 3 | Tries again of refused charges per hour per account |
| `plan_store::kCheckoutFor` | 24 h | How long a replaced price, or one of a stopped plan, may still start a subscription |
| `kPaymentsNoteMax` | 500 | Max length of the "payments off" note |
| `kOffersFor` | 10 min | Cache time of Paddle prices (1 min after a Paddle failure) |
| `kRunEvery` | 5 s | Tick of the billing thread |
| `kMonthNames` | 12 English names | Invoice line text |
| `kMaxLimitCents` | 10,000,000 | Max overage limit (account or game) |
| `kMaxReplays` (local in `replay_failed`) | 5 | Replays per failed notification |
| `kCheckEvery` (local in `paddle_is_waiting`) | 600 s | Min time between asks to Paddle about waiting notifications |
| refused webhook alert threshold | 5 in a row | Then Paddle is asked and an alert may be raised |
| Stops floor (`set_stops`) | regions >= 100, game >= 50, max 100000 | Cents |
| Curve minimum (`curve_of`) | 1000 cents | End of default curve at least $10 |
| `settings.usage_every` | config `billing_usage_seconds`, default 600 s | Weekly-charge/Solo/notice pass |
| `settings.check_every` | config `billing_check_seconds`, default 3600 s | Overdue check and replay pass |
| `settings.week` | config `billing_week_seconds`, default 7 days | Overage charge period |
| Unsure charge wait | 10 min | Before `settle_unsure` looks |
| Overdue check | period ended 1 day / cancel passed 1 hour, recheck 6 h, 100 per run | `check_overdue` |
| `spend_samples` | one per hour, kept 40 days | Curve chart data |
| Env `ANSEKAI_PADDLE_PRICES` | `plan:interval:price_id[:again_id],...` | Read once into the database, from releases before 1.25.0 (`prices::take_over`) |
| Gift max | `kMaxGiftMonths` = 120 (billing.hpp) | Ten years |

## Things that bite

- **Transaction, then slow work.** `store_subscription`, `settle_account`, `take_*` must run inside a Transaction. Calls to Paddle, mail, `announce` and `homes::push_user` must run AFTER commit. Do not call Paddle while holding the user row lock if you can avoid it.
- **`settle_account` needs the lock.** It holds the user row with `FOR NO KEY UPDATE` and then reads and writes; calling it without a Transaction makes the lock end at once.
- **`FOR NO KEY UPDATE`, not `FOR UPDATE`.** Writing a row that names the account (a subscription, a gift) already holds the account a little. Two webhooks that both did that and then asked for `FOR UPDATE` would wait for each other.
- **Use has a price only while payments run.** Anything new that turns payments on, off or to another environment must end in `counted::follow`, and anything new that charges must take its numbers from `counted::priced`, after `measure_one`.
- **User row lock order.** `add_charge` locks the user, calls `pay_from_balance` which locks again (same transaction, fine, nested as a savepoint). Keep every money function locking the user row first so two threads do not deadlock.
- **Webhooks arrive out of order and twice.** Idempotency comes from `billing_events` (insert once), `ON CONFLICT` upserts guarded by `updated_at`, and `source` uniqueness in `balance_entries`. Keep those guards when changing a handler.
- **Events of the other environment** are answered `{ignored}` on purpose; never turn that into an error or Paddle will retry forever.
- **Paddle has no idempotency keys.** That is why `Unknown` charges are `unsure` and are resolved by listing transactions (`settle_unsure`) and not resent blindly. `send_charge` marks a charge `unsure` before it asks Paddle; anything new that sends a charge must go through it.
- **Custom data proves nothing by itself.** The browser writes what Paddle carries. A new subscription is placed by `checkout_proof`, so keep `proof` in every checkout the panel opens. A new webhook secret makes the proofs of checkouts that are open at that moment invalid.
- **Charge matching by amount.** `take_transaction` matches a Paddle transaction to a charge by subscription and subtotal, oldest first. Two equal charges at once are matched in order.
- **`balance:` transaction ids** mark charges paid from the balance. `state` finds them with `transaction_id LIKE 'balance:%'` for `fromBalance`. Do not use that prefix for anything else.
- **Paddle is never called with `offers_mutex` held.** Only `keep_offers` reads prices for the site. `sale_changed` empties `offers_environment` and `offers_tried` and raises `offers_changed`, so a read from before is not kept.
- **An old price is never taken out of the book.** A subscription is known by its price alone. `old` entries stay so existing subscriptions still resolve (`prices::price_with`), and so nobody can give their price to another plan (`prices::owner_of`).
- **`runs` and `sells` are two questions.** Whoever pays needs the first (webhook, cancel, card page, charges), whoever wants to buy the second (checkout, offers, turning payments on, moving them). With one question for both, taking the last price away would stop the renewals and cancels of everybody.
- **Admin routes return 404 to non-admins** on purpose (hide the path).
- **Rules default to "allow nothing".** With a subscription that isn't `active`, with something unpaid (`unpaid_of`), or on the last day before a cancel, a paid plan's rules give account and game limits 0. Without any subscription they allow what the balance has, also when an old charge is unpaid.
- **A lower limit is no way to owe less.** `overage_floors` keeps what was used before it. Anything new that lowers `overage_limit_cents` of an account must call `keep_used` first.
- **Only the main runs `run`.** Nodes never charge.
- **Solo has no card, and neither has a given plan.** All their spending above the credit comes from the balance; `owed` gives them a huge limit because `rules_for` already stops them. Who pays is decided in three places, `rules_for`, `used_above` and `leave_to_balance`. Change them together.
- **The plan of the month isn't the plan of now.** `rules_for` and `used_above` both take the best plan of the month. The servers can't know it, so the credit and the runs travel in the rules.
- **Money is cents everywhere; strings from Paddle** go through `amount_of` (non-digit text becomes 0, not an error). `std::stoll` on database values assumes valid numbers.
- **Mixed content-type checks.** Some handlers check sign-in before content type, some after; error codes differ by order. Keep the order when editing.
- **`announce` before/after:** `refresh_limits` first, in `announce` then `enforce_game_limit`, then homes hear the plan. Keep that order.
- (unclear: `set_stops` does not check `billing::enabled()`; it may be on purpose because stops only matter to an account without a card.)

## How to change it

1. **Add a new webhook event type.** In `webhook`, add a branch next to `subscription.`, `transaction.completed`, `adjustment.` that calls a new `take_xxx(database, event["data"])` in the anonymous namespace (write it above `webhook`). Keep it inside the same Transaction and idempotent (use `ON CONFLICT`). Add the same type to the `wanted` list in `replay_failed` so lost events can be replayed. If the event needs follow-up after commit, add it after the `transaction.commit()` block.
2. **Add a new paid plan or interval.** The admin makes plans and types their prices on the page Plans, nothing here names one: `settle_account` and `rules_for` work through `rank` and `find_plan`. A new interval goes into `kIntervals` of `plan_routes.cpp` and the check of `prices::read_list`, then the panel.
3. **Change a limit (top-up range, attempts, floors).** Edit the constants at the top (`kMinTopup`, `kMaxTopup`, `kTopupsPerHour`, `kCallsPerHour`, `kRetriesPerHour`, `kMaxChargeAttempts`, `kPausesAfter`, `kMinimumCents`, `kMaxLimitCents`). For stops, change the numbers in `set_stops`. If the panel shows these numbers, `balance_json` gives `minCents`/`maxCents`, so the panel follows. For the weekly period and passes use the config values `billing_week_seconds`, `billing_usage_seconds`, `billing_check_seconds` (read in `configure`).
4. **Add a new admin payment setting.** Add a column in a NEW migration (never edit an old one), add a handler like `open_plan_requests` that validates, `UPDATE site_settings`, calls `site::load` and returns `admin_payments`; add a key test in `switch_payments` before the `environment` fallback and show the value in `admin_payments`.
5. **Add a new route.** Write the handler in the anonymous namespace (check `auth::request_user`, `billing::enabled()`, `auth::is_json`, use `db::thread_connection()`), then register it in `add_routes` with `RouteMode::Blocking`. Money changes: take the user lock in a Transaction, commit, then `refresh_rules`.
6. **Add a new notice for developers.** Add a kind in `site::notify` (other module), then in `check_notices` call `notify::tell(...)` when the condition holds and `notify::clear(...)` when it does not, so it is told once per episode.
