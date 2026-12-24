# backend-billing — part 3: money sums and the Paddle client

## What this part is

**Ansekai** is the game backend platform. Players and studios pay for **plans** (free, solo, studio, unlimited and so on). The seller of the plans is **Paddle** (Paddle Billing). Paddle keeps the cards, invoices and taxes, so Ansekai never sees a card number. Ansekai only talks to the Paddle HTTP API and receives **webhooks** (HTTP calls that Paddle sends to us when something happened).

This part covers two small `.cpp` files of the billing module:

- `money.cpp` is pure arithmetic. It has no database, no network and no clock. It decides how much a month of use owes, which plan counts for a month, where a month starts and ends, how a prepaid balance pays old debts, and what a charge result means. Because it is pure, every rule has a unit test in `backend/tests/billing_test.cpp`.
- `paddle.cpp` is the thin HTTP client for Paddle (it uses libcurl) and the check of the webhook signature. All the larger flows (checkout, subscriptions, weekly overage charge, webhook handler) live in `billing.cpp` (another part of this guide) and call into these two files.

Words used here: **overage** is money a game spends above the credit its plan includes. It is charged to the card of the account. **Cents** are the unit of every amount, as `int64_t` integers. A **month** is a text `YYYY-MM`. **Main** is the one server that owns accounts and payments.

## How it works from start to finish

```
billing.cpp (weekly charge, main only)
   for every month with use:
       money::month_range(month)            -> from, until timestamps for the SQL query
       money::plan_of_month(had, current)   -> which plan's credit counts
       money::owed_for_month(...)           -> cents owed for that month
   money::pay_oldest_first(owed, balance)  -> the balance pays old months first
   paddle::call("POST", "/subscriptions/<id>/charge", ...)
       -> money::charge_outcome(status)    -> Charged / Refused / Unknown

billing.cpp (checkout, portal, cancel, prices, sync)
   paddle::call / paddle::call_in -> libcurl -> Paddle API
   paddle::problem(answer)        -> words for the log and for the user

Paddle -> POST /api/billing/paddle (webhook)
   paddle::signed_by_paddle(header, body, secret, now, &why)
```

1. At start `billing::configure` calls `paddle::configure(config)`. That stores the API address and key of both environments (sandbox and production) and the default environment.
2. Any code that needs Paddle calls `paddle::call` (the environment in use) or `paddle::call_in` (a named environment). The answer is an `Answer`: a status and a JSON body. Status 0 means Paddle could not be reached.
3. When a call fails, `paddle::problem` makes readable words from the answer.
4. When Paddle sends a webhook, the route checks `paddle::signed_by_paddle` before it trusts the body.
5. The weekly charge uses the `money::` functions to decide how many cents to ask Paddle for and what the answer means.

## Files

### `backend/src/billing/money.cpp` — the sums of billing, no database

Includes `ansekai/auth/plans.hpp` (for `find_plan` and `kUnlimited`), `<algorithm>` and `<format>`. Everything is in the namespace `ansekai::billing::money`. The functions are called from `billing.cpp` (in the overage code that walks months) and from `backend/tests/billing_test.cpp`.

#### `owed_for_month(int64_t used_cents, int64_t included_cents, int64_t limit_cents, int64_t charged_cents)` returns `int64_t`

What a month still owes. The formula is:

```
owed = max( min( max(used - included, 0), limit ) - charged, 0 )
```

In steps: take the use, remove the credit the plan includes (never below 0), cap the result at the limit, remove what was already charged for this month, never go below 0. Example: used 1500, included 1000, limit 300, charged 100 gives min(500, 300) = 300, minus 100 = 200 owed. Used 800 with 1000 included gives 0.

Why it exists: the weekly charge may run many times in a month, so it must only ask for what was not charged yet. The limit is a safety cap on how much one month may ever be charged as overage. No side effects. Edge cases: negative `charged_cents` would raise the result (the caller is expected to pass sums of real charges); the result is never negative. Called from the month loop in `billing.cpp` (the debt-computing function that also calls `month_range` and `plan_of_month`).

#### `plan_of_month(const std::vector<std::string> &plans, const std::string &now)` returns `std::string`

Picks the plan whose credit counts for a month. `plans` are the plan ids the account had during that month. `now` is the plan the account has today.

Rules, in order:
1. If any of the plans is the unlimited plan (`ansekai::auth::kUnlimited`, found through `find_plan`), return it at once. The unlimited plan pays for everything, so that month owes nothing.
2. Otherwise return the plan with the largest `included_cents`. A plan id that `find_plan` does not know is skipped.
3. If nothing was picked (the list is empty or no id is known), return `now`.

Why: a month that began on a dearer plan must not be charged against a cheaper plan that was taken later in the month. Pure function; no side effects. Edge: on a tie of `included_cents` the first plan in the list wins (the comparison is strict "greater"). Note that `now` is returned as is, even if it is unknown; the caller runs `find_plan` on the result and must handle "not found" (the caller in `billing.cpp` does `auto plan = find_plan(...)`).

#### `month_range(const std::string &month)` returns `std::pair<std::string, std::string>`

Gives the first moment of a month and of the next month as UTC timestamps, for example `"2026-12"` gives `{"2026-12-01T00:00:00Z", "2027-01-01T00:00:00Z"}`. December rolls to January of the next year. It reads the year from the first four characters and the month from characters 6 and 7 with `std::stoi`, and formats them with `std::format("{:04}-{:02}-01T00:00:00Z")`. Used to build the `from` and `until` of the SQL query that sums the use of one month.

Edge cases: the input must look like `YYYY-MM`. A short or non-numeric text makes `std::stoi` or `substr` throw (`std::invalid_argument`, `std::out_of_range`). The function does not check that the month is 1..12 (month 13 would produce `2026-14-01`...). The callers pass months that came from the database, so this is safe in practice.

#### `pay_oldest_first(const std::map<std::string, int64_t> &owed, int64_t balance)` returns `std::map<std::string, int64_t>`

A prepaid balance (cents the account loaded in advance) pays debts, oldest month first. `owed` maps `YYYY-MM` to cents owed. Because `YYYY-MM` sorts in time order and `std::map` iterates in key order, a plain loop goes from the oldest. For each month it takes `min(part, left)` and records it only if above zero. The result maps each month to what the balance pays of it. A negative balance counts as 0.

Example: owed `{2026-10: 300, 2026-11: 500}`, balance 400 gives `{2026-10: 300, 2026-11: 100}`. Pure function. Called in `billing.cpp` after the months are computed, with `balance_of(database, user_id)`.

#### `counts_since(int64_t started, int64_t margin, int64_t since)` returns `bool`
Has what a server counted since a moment a price? True when payments ran before anybody kept it (`started` 0), or when the moment is a margin after they started. All in milliseconds. Caller: `has_price` in `counted.cpp`.

#### `enum class Outcome { Charged, Refused, Unknown }`

What became of a charge request:
- `Charged`: Paddle charged it.
- `Refused`: Paddle answered and charged nothing, so it can be asked again.
- `Unknown`: no answer or an answer that does not say. Paddle has no idempotency keys here, so the charge may have happened; the caller must not retry blindly.

#### `charge_outcome(long status)` returns `Outcome`

Maps an HTTP status to an `Outcome`. 200 and 201 give `Charged`. 0 (could not reach Paddle), 408 (time out) and any status 500 or above give `Unknown`. Everything else (for example 400, 403, 404, 409) gives `Refused`. Why: the difference between "refused" and "unknown" decides whether the weekly job marks the row `failed` (retry later) or `unsure` (a human or a later check must look at Paddle, to avoid charging twice). Called in `billing.cpp` right after the `/subscriptions/<id>/charge` call.

### `backend/src/billing/paddle.cpp` — the Paddle HTTP client and the webhook signature check

Includes `auth/crypto.hpp` (HMAC and constant-time compare), `site/site.hpp` (the settings the admin picked), libcurl, and standard headers. It declares two file-level constants and keeps three pieces of state in an unnamed namespace.

#### `using ansekai::billing::paddle::Answer; using json = nlohmann::json;`

Shortcuts for the `.cpp`. `Answer` is declared in `paddle.hpp`: `long status = 0` (0 when Paddle could not be reached) and `nlohmann::json body` (the `data` part on success, the `error` part on failure).

#### `constexpr long kTimeoutSeconds = 20`

The libcurl total time out of one call. 20 seconds, because a change that charges a card at once takes Paddle longer than a read. A call that goes over it ends with a curl error and a status 0 answer.

#### `constexpr int64_t kSignatureTolerance = 300`

How many seconds a webhook signature time may differ from the clock of this server. Older or newer signatures are refused. The comment says events are taken once by their id anyway, so a late retry cannot do harm.

#### Unnamed namespace: `struct Endpoint`, `sandbox`, `production`, `fallback`, `collect`

- `struct Endpoint { std::string base_url; std::string api_key; }` is where one environment lives and its key.
- `Endpoint sandbox;` and `Endpoint production;` are global variables filled by `configure`. `std::string fallback = "sandbox";` is the default environment name.
- `collect(char *data, size, count, void *output)` is the libcurl write callback. It appends the bytes received to the `std::string` that `output` points to and returns the number of bytes handled (returning less would make curl stop with an error).

These globals are written once at start (`configure`) and read from many threads later. They are not locked: do not call `configure` again while requests run (unclear: no code in this file does so; `billing::configure` is called once at start).

#### `configure(const core::Config &config)` returns `void`

Stores the endpoints. Sandbox URL is `config.paddle_api_url` or, if that is empty, `https://sandbox-api.paddle.com`. Production URL is `config.paddle_api_url` or `https://api.paddle.com`. Keys come from `config.paddle_sandbox.api_key` and `config.paddle_production.api_key`. `fallback` becomes `config.paddle_environment`. The comment says the tests give one fake Paddle address for both. Called from `billing::configure`.

#### `environment()` returns `std::string`

Which environment is in use now: `"sandbox"` or `"production"`. It reads `ansekai::site::settings()->paddle_environment` (what the admin picked in the settings). If that is empty it returns `fallback` (the env file value, `ANSEKAI_PADDLE_ENVIRONMENT`, default `sandbox`; `core/config.cpp` rejects any other value at start). It copies the string first because the settings can be reloaded while this runs (the settings pointer is a shared snapshot). Called by `call`, and by `billing.cpp` in several places (for example choosing which webhook secret and settings are active, and the status route that returns `environment`).

#### `call(std::string_view method, const std::string &path, const json &body = nullptr)` returns `Answer`

The everyday call: runs `call_in(environment(), method, path, body)`. `method` is `"GET"`, `"POST"` or `"PATCH"`. `path` begins with `/` (for example `/transactions`). A body only goes with a verb other than GET. Called from many places in `billing.cpp` (checkout, customers, transactions, subscriptions cancel or activate or charge, portal sessions, notifications and replays).

#### `call_in(const std::string &environment, std::string_view method, const std::string &path, const json &body = nullptr)` returns `Answer`

Does the real work, in a chosen environment. The admin uses it to list the prices of an environment that may not be the one in use (`billing.cpp` prices import and check).

Steps:
1. Create a curl handle in a `std::unique_ptr` with `curl_easy_cleanup` as deleter, so it is freed on every path.
2. Pick the endpoint: `"production"` selects production, anything else selects sandbox. URL = base URL + path.
3. Body text is `body.dump()`, or empty when the body is null.
4. Headers: `Authorization: Bearer <api key>`, `Content-Type: application/json`, `Paddle-Version: 1`. The list is freed by a `unique_ptr` with `curl_slist_free_all`.
5. Options: URL, headers, custom request verb, `CURLOPT_TIMEOUT` of `kTimeoutSeconds`, `CURLOPT_NOSIGNAL` (needed in threads, so curl does not use signals for timeouts), the write callback `collect` and its output string. For any verb other than GET, it sets the post fields and their size.
6. `curl_easy_perform`. If it fails (network down, DNS, time out) it prints `paddle <verb> <path> failed: <curl text>` on `std::cerr` and returns an `Answer` with status 0 and a null body.
7. Otherwise it reads the HTTP status. It parses the response without throwing (`core::parse_json`). If the parsed value is an object, `body` is the `data` field for a 2xx status or the `error` field otherwise (null if missing).
8. For a non-2xx status it logs `paddle <verb> <path> answered <status>: <problem text>` to `std::cerr`.

Side effects: one blocking HTTP request (up to 20 s), so do not call it while holding a lock you cannot afford to hold, or on a thread that must not block. The API key is never logged. Edge cases: the key can be empty (not configured), then Paddle answers 401 or 403. A body that is not JSON leaves `body` null with the real status kept. The path is put in the URL as is; callers must percent-encode user input (billing.cpp has `percent_encode` for the customers lookup). Since the same path and verb appear in the log, never put secrets in the path.

#### `silent()` returns `bool`
Did the last call get no answer at all, less than a minute ago. The rounds of charges stop then.

#### `problem(const Answer &answer)` returns `std::string`

Makes the words of a failed answer for the log and for people.
- Status 0: `"Paddle couldn't be reached"`.
- If the body is an object with a string `detail`, the words start with that. If it also has an `errors` array, each element that is an object adds ` <field>: <message>.` (missing parts become `?`). This is what Paddle sends for a request it refused: it names every field it did not take and why.
- Otherwise `"Paddle answered <status>"`.

Called by `call_in` for its log line, and by `billing.cpp` for the 502 `paddle_error` message returned to the browser, for admin alerts (`site::alerts::tell`) and for the `mark(...)` status text of a charge. Pure, no side effects. It does not throw for odd shapes: each access is guarded by `is_object`/`is_string`/`is_array`.

#### `signed_by_paddle(std::string_view header, std::string_view body, const std::string &secret, int64_t now_seconds, std::string *why = nullptr)` returns `bool`

Answers: did Paddle really send this webhook body? Paddle sends a header `Paddle-Signature: ts=1671552777;h1=eb4d...`. `ts` is a Unix time in seconds. `h1` is the hex HMAC-SHA256, using the webhook secret as key, of the text `<ts>:<raw body>`.

Steps:
1. A small lambda `refuse(reason)` writes the reason into `*why` if `why` is not null and returns false. The reason never contains the secret.
2. Parse the header: split by `;`, then each part by the first `=`. `ts` sets the time (the last one wins); every `h1` is added to a list (during a secret rotation Paddle sends more than one `h1`).
3. If `secret` is empty, refuse: "no webhook secret is set".
4. If the time is empty, longer than 12 characters, not only digits, or there is no `h1`, refuse: header missing or not `ts=...;h1=...`. (The digit and length checks keep `std::stoll` safe from throwing.)
5. Compute `away = now_seconds - ts`. If `|away|` is above `kSignatureTolerance` (300 s), refuse and say how many seconds off. The check is both ways: future times are refused too.
6. Compute the expected value with `ansekai::auth::hmac_sha256_hex(secret, ts + ":" + body)`.
7. Compare it with each `h1` using `ansekai::auth::same_text` (a constant-time compare, so timing does not leak the signature). One match returns true.
8. If none match, refuse: the secret is not the one of this destination, or the body changed on its way.

Important: `body` must be the raw bytes as received, not parsed and re-written JSON, or the HMAC will not match. Called in `billing.cpp` in the webhook route: first with the secret of the active environment and, on failure, with the other environment's secret. If the other secret matches, the route answers with `{"ignored": <environment>}` (taken as heard so Paddle stops retrying, but it changes nothing). If neither matches, it logs the `why` text and answers 401 `invalid_signature`. `now_seconds` is passed by the caller (so tests can set the clock).

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kTimeoutSeconds` | 20 | Total time out of one Paddle API call |
| `kSignatureTolerance` | 300 s | Largest clock difference accepted for a webhook signature (both directions) |
| Sandbox base URL | `https://sandbox-api.paddle.com` | Used unless `ANSEKAI_PADDLE_API_URL` is set |
| Production base URL | `https://api.paddle.com` | Used unless `ANSEKAI_PADDLE_API_URL` is set |
| `Paddle-Version` header | `1` | Sent with every call |
| `fallback` | `"sandbox"` until `configure` | Environment used when the admin picked none; from `ANSEKAI_PADDLE_ENVIRONMENT` |
| `config.paddle_api_url` | env `ANSEKAI_PADDLE_API_URL` | Empty means the real API; tests set a fake one for both environments |
| Site setting `paddle_environment` | `sandbox`, `production` or empty | What the admin picked; empty means `fallback` |
| Signature time size | at most 12 digits | Safety check before `std::stoll` |
| Outcome codes | 200, 201 Charged; 0, 408, 5xx Unknown; other Refused | `charge_outcome` mapping |

## Things that bite

- `call_in` blocks the calling thread for up to 20 seconds. Do not call it with a database lock or a mutex held unless you must.
- Status 0 means "could not reach Paddle", not an HTTP status. For a charge, 0 maps to `Unknown`, not `Refused`: do not retry such a charge without checking Paddle, because Paddle has no idempotency keys here and a second charge would bill twice.
- `Answer.body` is `data` on success but `error` on failure. Do not look for `data` in a failed answer.
- The signature check needs the raw request body. Any change to the body (trim, re-serialize) breaks it.
- The signature is also time bound (300 s, both ways). A server with a wrong clock will refuse every webhook. The log text says how many seconds off it was.
- Webhook secrets are per environment. A sandbox event sent to a production destination fails with the "secret isn't the one of this destination" reason.
- `month_range` throws on bad text; `plan_of_month` can return `now` even when `now` is not a known plan id.
- The Endpoint globals have no lock. Only `configure` writes them, and it should run once at start.
- `environment()` reads the site settings each time; an admin change takes effect on the next call, so two calls of one flow can in theory hit different environments (unclear: whether callers guard against this).
- `Outcome::Unknown` is a deliberate third state. Treating it as `Refused` risks a double charge; treating it as `Charged` risks losing money.

## How to change it

- **Add a new Paddle API call:** no change is needed here. In `billing.cpp` call `paddle::call("GET"|"POST"|"PATCH", "/path", body)` and check `answer.status / 100 == 2`; on failure use `paddle::problem(answer)` for the message. Percent-encode any user text in the path. For a verb other than GET, POST or PATCH (for example DELETE), `call_in` already sets the custom verb, but note the body is sent for every non-GET verb.
- **Add a new money rule:** add a pure function to `backend/include/ansekai/billing/money.hpp` (with a comment) and implement it in `money.cpp` in the same style, then add a test in `backend/tests/billing_test.cpp` and call it from `billing.cpp`. Keep it free of the database and clock.
- **Change how a status is treated for a charge:** edit `charge_outcome` in `money.cpp` and its test. Then check the caller in `billing.cpp` (the charge function that handles `Charged`, `Refused`, `Unknown`) so each outcome still sets the right row status.
- **Change the signature window or timeout:** edit `kSignatureTolerance` or `kTimeoutSeconds` at the top of `paddle.cpp`. A longer window gives replay attackers more time; event ids already stop double processing.
- **Support a third environment or another API URL:** add an `Endpoint` in the unnamed namespace, fill it in `configure`, and extend the selection line in `call_in` (today only `"production"` is special). Also extend the config check in `core/config.cpp` that only allows `sandbox` and `production`.
