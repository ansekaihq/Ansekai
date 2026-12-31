# backend-billing — part 1: the public headers (billing.hpp, money.hpp, paddle.hpp)

## What this part is

These are the three header files of the billing module. A header only declares things: names, parameters, return types and comments. The real code lives in `backend/src/billing/billing.cpp`, `money.cpp` and `paddle.cpp` (other parts of this guide). This part tells you what each declared thing is for and who uses it. Where it helps, it also says what the `.cpp` does. Those facts were read from the `.cpp` files.

Some words first. **Ansekai** is the game backend as a whole. **Main** is the one server that owns the accounts and the database of accounts. A **node** is another server of the fleet, and it keeps no accounts. **Paddle** is the company that sells the paid plans. It keeps the cards, invoices and taxes, and Ansekai only talks to its HTTP API. A **plan** is what an account has bought: free, solo, studio, unlimited and so on. A **subscription** is a Paddle plan that renews every month or year. A **gift** is a paid plan the admin gives for some months without payment. **Overage** (the "use above the credit") is the money a game spends above what its plan includes. It is charged every week. Money is always counted in **cents** (integers, `int64_t`).

The module has three layers. `paddle.hpp` is the thin HTTP client for Paddle plus the webhook signature check. `money.hpp` is pure arithmetic with no database and no network, so every rule can be unit tested (see `backend/tests/billing_test.cpp`). `billing.hpp` is the part the rest of the server sees: configure, routes, background thread, and the admin actions give plan and cancel plan.

## How it works from start to finish

```
main.cpp
  billing::configure(config)      -> paddle::configure(config), reads accounts, fixes old rows
  billing::add_routes(router)     -> /api/billing/..., /api/admin/payments..., webhook
  jthread: billing::run(stop)     -> every 5 s: gifts end, weekly charges (main only)

Browser -> /api/billing/checkout -> billing.cpp -> paddle::call("POST", "/transactions"...) -> Paddle
Paddle  -> POST /api/billing/paddle (webhook) -> paddle::signed_by_paddle(...) -> plan moves
Admin   -> site/users.cpp -> billing::give_plan / billing::cancel_plan
Games   -> games/routes.cpp -> billing::subscribed / billing::refresh_limits
Weekly charge: money::owed_for_month, plan_of_month, month_range, pay_oldest_first, charge_outcome
```

1. At start `main.cpp` calls `billing::configure(config)`, then `billing::add_routes(server.router())`. A separate `std::jthread` runs `billing::run(stop)` until the server stops.
2. A user buys a plan through a route in `billing.cpp`. That route calls Paddle through `paddle::call`. Paddle later sends a webhook to `POST /api/billing/paddle`. The webhook route checks the signature with `paddle::signed_by_paddle` and then moves the account to the plan.
3. The background thread ends gifts that expired and, on the main with payments on, charges overage and checks subscriptions.
4. The admin can give a plan or end a paid plan from the users page. The routes in `site/users.cpp` call `give_plan` and `cancel_plan`. The route that approves a plan request, in `site/plan_requests.cpp`, calls `give_plan` only.

## Files

### `backend/include/ansekai/billing/billing.hpp` — the public face of billing

This header includes `core/config.hpp` (for `core::Config`), `db/database.hpp` (for `db::Database`) and `http/router.hpp` (for `http::Router`), plus `<stop_token>` and `<string>`. Everything lives in `namespace ansekai::billing`. The big comment says: plans are paid through Paddle. Billing covers checkouts, cancels, the webhook that moves accounts between plans, and the overage charged every week up to the developer's overage limits. A running subscription keeps its plan and interval. Another one is bought only after it ended.

#### `void configure(const core::Config &config)`

Reads the Paddle settings from the config and remembers them. It is called once from `main.cpp` before routes are added. What the `.cpp` does:
- Calls `paddle::configure(config)` first.
- Builds one internal `Account` for `sandbox` and one for `production`. It copies the client token, webhook secret and usage product. It trims spaces around the webhook secret. If the secret still has a space, `#` or quote inside, it prints a warning to stderr, because that is almost always a mistake in the env file. The price list of the env file (`plan:interval:price_id,...`) goes into the database once, see [`prices.cpp`](part-3.md#backendsrcbillingpricescpp--what-the-plans-are-sold-for).
- Copies the timings from config: `billing_usage_seconds`, `billing_check_seconds`, `billing_week_seconds`.
- Side effect on the database: two `UPDATE`s that give the empty environment of old rows in `billing_customers` and `billing_subscriptions` the environment of the env file. Those rows are from before environments existed.
It uses `db::thread_connection()`, so the database must be up. It returns nothing. If the database call throws, the exception goes up to `main`.

#### `bool enabled()`

Says whether payments are on. True only if the environment in use has its keys and any price, sold now or before (`prices::runs`), and the admin switch `payments_enabled` in the site settings is true. Whether something can be bought is another question (`prices::sells`): who has a subscription is heard and can cancel also when nothing is sold any more. Called by every route in `billing.cpp`, by `subscribed`, by `cancel_plan` and by `run`.

#### `void sale_changed()`

A plan that is sold or its price changed. What Paddle said of the prices is read again. Caller: `plan_routes.cpp`.

#### `bool subscribed(db::Database &database, const std::string &user_id)`

Does this account pay through a subscription that is running? If yes, its plan only changes through Paddle. It returns `enabled() && running_subscription(...).has_value()`. So it is false when payments are off. Caller: `games/routes.cpp`, in the route where a user changes their own plan to a cheaper one. If `subscribed` is true that route answers 409 `subscription_active`, because the plan must change through Paddle.

#### `void refresh_limits(db::Database &database, const std::string &user_id)`

Writes again what an account may spend above its plan, after its plan changed. It computes the rules with `rules_for(...)` and stores them in `users.spend_rules` (jsonb). It only writes if they changed, and bumps `users.account_revision` by one when it does. The revision bump is how other parts notice the account changed. The comment says the **caller tells the homes of its games**: this function does not push the news to the game servers. A "home" is the node that hosts a game. Callers: the change-plan route in `games/routes.cpp` (after `change_plan`, followed by `homes::push_user`, which is how that route tells the homes), `give_plan`, `cancel_plan`, and one more call inside `billing.cpp`.

#### `constexpr int kMaxGiftMonths = 120`

The longest gift: ten years. `give_plan` refuses more. The admin routes in `site/users.cpp` and `site/plan_requests.cpp` also check it. In `users.cpp`, a month count outside 1..120 is turned into 0, which then gives `Gift::Invalid`.

#### `constexpr int64_t kMinGiftCents = 100`, `kMaxGiftCents = 100000`

What one gift of balance may be, one dollar to a thousand. `give_balance` refuses anything else, and `jams/gifts.cpp` checks the same bounds.

#### `enum class Gift`

The result of `give_plan` and `give_balance`:
- `Done`: the gift was written, or was there already under its source.
- `Invalid`: bad plan or bad month count. For balance a bad amount, no source, or payments that are off.
- `UnknownUser`: no such account.
- `NotAbove`: the account has this plan or a better one already, or is on the unlimited plan. The routes answer 409 `not_above`.

#### `Gift give_plan(db::Database &database, const std::string &user_id, const std::string &plan, int months, const std::string &given_by, const std::string &source = "")`

The admin gives an account a paid plan for some months without payment. It ends by itself. Parameters: the user id (text of a uuid), plan id, number of months (1..120), and the id of the admin who gave it (can be empty, then stored as NULL). Steps in the `.cpp`:
1. Refuse with `Invalid` if the plan is not `auth::choosable_plan`, if it costs nothing (`auth::paid_plan`), or if months are out of range. A plan that isn't sold can be given.
2. Open a `Transaction`. Hold the plan (`plan_store::hold`, `Invalid` when it was deleted a moment ago), then lock the user row with `SELECT ... FOR NO KEY UPDATE`. No row gives `UnknownUser`.
3. If the plan's rank is not above the account's current rank, or the account is on the unlimited plan (it has no price to compare), and there is no gift of this same plan still running, return `NotAbove`. A gift of the same plan that is running is allowed, because it just gets longer.
4. Insert a row in `plan_gifts`. It starts when the running gift of that plan ends (or now) and lasts `months`. So a gift of the plan that runs goes on after it. Another plan runs beside it, and the better one counts.
5. `settle_account` recomputes which plan the account should have. If it changed, the change is remembered. Commit.
6. After the commit: `refresh_limits` writes the new rules, then `announce(...)` tells the others about the change. In this order the homes hear the plan and its rules together.
Example: an account on free gets "studio" for 3 months. A row `plan_gifts(plan=studio, ends_at=now+3 months)` appears and the account's plan becomes studio. Callers: `site/users.cpp` (admin users), `site/plan_requests.cpp` (approving a plan request) and `jams/gifts.cpp` (gifts for a game jam).

With a `source` (`plan_gifts.source`, unique) the gift is given once, however often it is asked for. The second call finds it, doesn't ask whether the plan is above, tells loops and homes once more, and returns `Done`: the server may have stopped right after the first one. There is no `plan_changed` mail with a source, the caller tells the owner in a mail of its own.
Warning: the early returns inside the transaction scope just leave it, so the transaction is dropped without commit (assumed rollback in the destructor, see `db`).

#### `Gift give_balance(db::Database &database, const std::string &user_id, int64_t cents, const std::string &source)`

The admin gives an account balance without a payment, once for each source. It writes a `balance_entries` row of kind `gift` without a top-up in the environment that runs, then `refresh_rules`, like after a top-up. Only while payments run. Nobody paid it: `admin_revenue` leaves it out of everything but `giftCents`, and there is no transaction of Paddle a refund could go to. Caller: `jams/gifts.cpp`, which mails the owner.

#### `enum class Cancel`

The result of `cancel_plan`: `Done`; `UnknownUser`; `NothingToCancel` (the account is on the free plan already and has no running subscription); `PaddleFailed` (Paddle did not cancel the subscription, nothing changed). The routes answer 409 `nothing_to_cancel` or 502 `paddle_failed`.

#### `Cancel cancel_plan(db::Database &database, const std::string &user_id)`

The admin ends the paid plan of an account now. Its gifts end, a subscription is canceled at once, the account goes to the free plan, and the games above its game limit are locked (the locking is done by `settle_account`; the header says so, the details are in another part). Steps in the `.cpp`:
1. Unknown user gives `UnknownUser`. Free plan and no running subscription gives `NothingToCancel`.
2. If payments are on: for the subscriptions of the environment in use with status active, trialing or past_due, first try to charge what is owed above the plan (`add_charge` then `send_charge`). Then for each one call Paddle `POST /subscriptions/{id}/cancel` with `effective_from: immediately`. If any answer is not 200, return `PaddleFailed` right away. Otherwise store the answer and mark the row `canceled` so a late older event cannot start it again.
3. In a transaction: end every running gift (`ends_at = now()`, `ended = true`), run `settle_account`. If nothing holds the plan and the account never had a subscription or gift but has a paid plan (a plan from before gifts existed), set it to `solo` by hand.
4. After commit: `refresh_limits`, then `announce`. Returns `Done`.
Edge case: if Paddle fails after the first of several subscriptions was canceled, that one stays canceled. The code does not roll that back. Caller: `site/users.cpp`.

#### `void add_routes(http::Router &router)`

Registers the HTTP routes, all `RouteMode::Blocking` (they may block on the database or Paddle). The list in the `.cpp`:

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

Called once from `main.cpp`. What each handler does is in the later parts of this guide.

#### `void run(std::stop_token stop)`

The background loop. The header says: plans paid until a time that passed go down, and the use above a plan is charged every week. Only the main does it. It has its own thread because a Paddle call may take seconds and the server tick cannot wait. Started in `main.cpp` as a `std::jthread`. It wakes every `kRunEvery` (5 seconds) or when the stop token fires. Each turn:
1. If this server's role is `main`: `counted::follow` notes that payments were turned on, off or moved, also when that came with the env file and a restart, and `counted::measure_all` measures every account once a minute. When that changes what the limits compare, at the start and in a new month, `refresh_everyone` rewrites the overage rules of every account. On error it logs and tries again next turn.
2. If role is main, call `end_gifts`. On error it logs.
3. If payments are off or the role is not main, skip the rest. A node keeps no accounts, the main bills them all.
4. Otherwise `run_once(...)` with the two timers (usage every `billing_usage_seconds`, check every `billing_check_seconds`). Exceptions are caught and logged as "billing failed".
Nothing escapes the loop except the stop request.

### `backend/include/ansekai/billing/money.hpp` — the sums of billing, no database

Namespace `ansekai::billing::money`. Only pure functions, so each rule has its own unit test in `backend/tests/billing_test.cpp`. Includes `<cstdint>`, `<map>`, `<string>`, `<utility>`, `<vector>`. The implementations are in `money.cpp`.

#### `int64_t owed_for_month(int64_t used_cents, int64_t included_cents, int64_t limit_cents, int64_t charged_cents)`

What a month of use owes above its plan: the use above the credit, at most the limit, less what was charged for it already. In code: `max( min( max(used - included, 0), limit ) - charged, 0 )`. Never negative. Example: used 1500, included 1000, limit 300, charged 100 gives above = 500, capped to 300, minus 100 = 200 owed. Used under the included credit gives 0.

#### `std::string plan_of_month(const std::vector<std::string> &plans, const std::string &now)`

Which plan's credit counts for a month. Picks, among the plans the account had in that month, the one with the most `included_cents` (looked up by `auth::find_plan`), of two with the same credit the one with more runs, then the dearer one. So a month that began on a dearer plan is not charged against a cheaper one taken later. If one of them is the unlimited plan (`auth::kUnlimited`), that is returned at once, because it owes nothing. Unknown plan ids are ignored. If nothing usable is found, it returns `now` (the plan of today).

#### `std::pair<std::string, std::string> month_range(const std::string &month)`

Takes `"YYYY-MM"` and returns the first moment of that month and of the next month as UTC timestamps like `2026-12-01T00:00:00Z`, which PostgreSQL reads. December wraps to January of the next year. Uses `std::stoi` on fixed positions, so a badly formed string can throw (`std::invalid_argument` or `std::out_of_range`) or give nonsense. Callers must pass a well formed month. (unclear: whether every caller validates it; this part only shows the function.)

#### `std::map<std::string, int64_t> pay_oldest_first(const std::map<std::string, int64_t> &owed, int64_t balance)`

A balance (prepaid money) pays the oldest months first. `owed` maps `"YYYY-MM"` to cents owed. Because `YYYY-MM` sorts like time, the map's order is oldest first. For each month it takes `min(owed, left)` and subtracts from the balance. Months that get nothing are left out of the result. A negative balance counts as 0. Example: owed {2026-10: 300, 2026-11: 500}, balance 400 gives {2026-10: 300, 2026-11: 100}.

#### `enum class Outcome`

What became of a charge Paddle was asked for: `Charged`, `Refused` (Paddle answered and charged nothing, so it can be asked again), `Unknown` (no answer, or an answer that does not say; Paddle has no idempotency keys, so it may have charged).

#### `Outcome charge_outcome(long status)`

Turns an HTTP status into an `Outcome`. 200 or 201 gives `Charged`. 0 (Paddle not reached), 408 or 500 and up gives `Unknown`. Everything else gives `Refused`. Why it matters: on `Unknown` the code must not charge again blindly, or the customer may pay twice.

### `backend/include/ansekai/billing/paddle.hpp` — the Paddle HTTP client and webhook check

Namespace `ansekai::billing::paddle`. Includes `core/config.hpp`, `nlohmann/json.hpp`, `<cstdint>`, `<string>`, `<string_view>`. Implemented in `paddle.cpp` with libcurl.

#### `struct Answer`

What a call returns. `long status` is the HTTP status, and 0 when Paddle could not be reached. `nlohmann::json body` holds Paddle's `data` field on success and its `error` field on failure. If the response was not a JSON object, the body stays null.

#### `void configure(const core::Config &config)`

Remembers the base URL and API key of both environments, and the fallback environment name. If `config.paddle_api_url` is empty, the URLs are `https://sandbox-api.paddle.com` and `https://api.paddle.com`. A non-empty one is used for both (the tests give a fake Paddle). Called by `billing::configure`. These are plain globals, so call it once at start before other threads use them.

#### `std::string environment()`

Returns `sandbox` or `production`: what the admin picked in the site settings, or the env file's value if none was picked. It copies the string on purpose, because the settings can be reloaded while it runs.

#### `Answer call(std::string_view method, const std::string &path, const nlohmann::json &body = nullptr)`

Calls the Paddle API of the environment in use. `method` is "GET", "POST", "PATCH" and so on. `path` starts with `/` and is appended to the base URL. A body is sent for anything that is not GET (an empty string if the body is null). Just `call_in(environment(), ...)`. It blocks the calling thread up to 20 seconds, so never call it on a network thread. That is why the routes are `Blocking` and `run` has its own thread.

#### `Answer call_in(const std::string &environment, std::string_view method, const std::string &path, const nlohmann::json &body = nullptr)`

The same, in an environment you name. The admin uses it to look at prices of an environment that is not in use. In the `.cpp`: any environment other than the exact text `production` means sandbox. It sends headers `Authorization: Bearer <key>`, `Content-Type: application/json`, `Paddle-Version: 1`. Timeout is `kTimeoutSeconds` = 20 and `CURLOPT_NOSIGNAL` is set for thread safety. If libcurl fails, it logs to stderr and returns status 0. Otherwise it fills the status, parses the JSON without throwing, and logs any non-2xx answer with `problem()`. The API key is never logged.

#### `std::string problem(const Answer &answer)`

Words for a failed answer, for logs and for people. Status 0 gives "Paddle couldn't be reached". If the body has a string `detail`, it returns that, plus one ` field: message.` for each entry of `errors`. Otherwise "Paddle answered <status>". The billing routes put this text in their 502 `paddle_error` message.

#### `bool signed_by_paddle(std::string_view header, std::string_view body, const std::string &secret, int64_t now_seconds, std::string *why = nullptr)`

Did Paddle really send this webhook? The `Paddle-Signature` header looks like `ts=1671552777;h1=eb4d...`. The signature is HMAC-SHA256 (hex) of `ts + ":" + raw body`, keyed with the webhook secret. Steps:
1. Parse `ts` and every `h1` (a secret rotation adds a second `h1`).
2. Empty secret gives a refusal, "no webhook secret is set".
3. Missing or non-numeric `ts` (more than 12 digits is also refused), or no `h1`: refusal.
4. If `ts` is more than 300 seconds (`kSignatureTolerance`) from `now_seconds` in either direction: refusal. So an old copy of an event cannot come back later.
5. Compute the expected HMAC (`auth::hmac_sha256_hex`) and compare with each `h1` using `auth::same_text`, which is a comparison made to be constant time (see the auth part).
`why`, if not null, receives the reason for the log. It never contains anything of the secret. You must pass the **raw** body bytes, not a re-serialized JSON, or the HMAC will not match. `now_seconds` is passed in so tests can fix the clock.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kMaxGiftMonths` | 120 | longest gift, ten years |
| `kMinGiftCents`, `kMaxGiftCents` | 100, 100000 | one gift of balance |
| `kTimeoutSeconds` (paddle.cpp) | 20 | time limit of one Paddle call |
| `kSignatureTolerance` (paddle.cpp) | 300 s | how far a webhook timestamp may be from the server clock |
| `kRunEvery` (billing.cpp) | 5 s | wake interval of the `run` loop |
| `config.billing_usage_seconds` | 600 | how often the main looks for a month to charge |
| `config.billing_check_seconds` | 3600 | how often subscriptions are checked |
| `config.billing_week_seconds` | 604800 | how often overage is charged (tests make it short) |
| `config.paddle_environment` | env file | environment used until the admin picks one |
| `config.paddle_api_url` | empty | empty means the real Paddle, tests set a fake |
| `config.paddle_sandbox` / `paddle_production` | per environment | `api_key`, `webhook_secret`, `client_token`, `prices` (`plan:interval:price_id,...`, read once into the database), `usage_product` |
| `payments_enabled` (site settings) | admin switch | second condition of `enabled()` |
| `kMinimumCents` (billing.cpp) | 100 | smaller overage waits for the next week |
| `kMaxChargeAttempts` (billing.cpp) | 6 | tries per charge |

## Things that bite

- `enabled()` needs both the keys and the admin switch. A plan can look unsubscribed when payments are off, because `subscribed()` returns false then.
- `give_plan` and `cancel_plan` do the database work in a transaction, but `refresh_limits` and `announce` run after the commit, in this order. `refresh_limits` does not tell the game homes; `announce` does that right after it, with the rules that are new already.
- `cancel_plan` can cancel some Paddle subscriptions and then fail on a later one. The earlier ones stay canceled.
- `Unknown` charges (`charge_outcome`) must not be retried blindly: Paddle has no idempotency keys.
- Webhook signature needs the raw body and a correct server clock (300 s tolerance).
- `paddle::call` blocks up to 20 s. Never call it from a network or tick thread.
- `paddle::configure` fills globals without a lock. Do it once, before threads start.
- `month_range` does no validation of its input.
- Old (pre-environment) rows get their environment only when `configure` runs.

## How to change it

1. **Add a new money rule**: put the pure function in `money.hpp` and `money.cpp`, add a test in `backend/tests/billing_test.cpp`, then use it from `billing.cpp`. Keep it free of database and network, as the header promises.
2. **Add a new billing route**: write the handler in the anonymous namespace of `billing.cpp`, then add a line in `billing::add_routes` with `RouteMode::Blocking`. If it calls Paddle, use `paddle::call` and show `paddle::problem(answer)` on failure.
3. **Add a new admin action on plans** (like give or cancel): declare an enum result and the function in `billing.hpp`, write it in `billing.cpp` with a transaction, `settle_account`, `refresh_limits` and `announce`, and call it from `site/users.cpp` (map each result to an HTTP status there).
4. **Change a gift limit**: edit `kMaxGiftMonths` in `billing.hpp`. The admin routes use the same constant, so nothing else needs changing.
5. **Call another Paddle endpoint**: no change to `paddle.hpp` is needed. Call `paddle::call(method, path, body)` and check `answer.status`.
