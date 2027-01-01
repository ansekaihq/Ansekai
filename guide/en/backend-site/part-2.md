# backend-site — part 2: Operations, plan requests, pre-registrations, site core, status and admin accounts

## What this part is

This is the second half of the `site` module of the Ansekai backend. Ansekai is the game backend (accounts, games, rooms, plugins, storage). The `site` module is everything about the website and its admin side. Part 1 described alerts, notify, legal, docs, numbers, observe and the shared header `site.hpp`. This part describes the six `.cpp` files that hold most of the admin routes and the request gate, and the small `aws.cpp` that signs calls to AWS:

- `site.cpp`: the in-memory copy of the site settings, the **gate** (the function that decides which requests this server answers), the setup wizard, and the admin settings routes.
- `status.cpp`: the public status page numbers (uptime, incidents) and the minute-by-minute check of the network.
- `pre_registrations.cpp`: a waiting list. When it is on, a sign-up does not make an account; it leaves a request the admin approves or rejects. Only the code of a game jam makes one at once.
- `plan_requests.cpp`: a form where an account asks the admin for a paid plan, and the admin side to decide.
- `users.cpp`: the admin list of accounts, suspend/ban, gift a plan, cancel a plan.
- `operations.cpp`: the admin Operations page: where the SDKs are published (npm, Godot stores, Unity store) against the latest GitHub release, the AWS bill, and a list of servers the admin pays for.

Words you need. **main**: the one server that has the site, the admin side and the account database. **node**: any other server of the network; it has games but no site. **member**: a main or a node. **admin**: a user with `is_admin`. The admin side lives under a hidden path; the server only answers admin routes when a request carries that path in a header. **home**: the member that runs a game. **Tsunagi** is the io_uring network engine under everything; this part only registers HTTP routes on the `Router`. **Kura** is the object store (not used here). **gossip** is how members tell each other they are alive. **loop** is a scheduled script/job of a game (here only stopped or re-applied). **Self packet**, **Kumi**, **sync** are not used in this part.

Nearly every route here uses `RouteMode::Blocking`, which means the handler may block (database, curl) and runs where blocking is allowed. Almost every admin handler starts with the same check: `if (!ansekai::site::admin_of(request)) return error_response(404, "not_found")`. A stranger gets the same answer as for a route that does not exist.

## How it works from start to finish

Startup (`src/main.cpp`):

```
site::load(db)                 // fill the memory copy of the settings
operations::configure(config)  // AWS key, fake URL, intervals
router.set_gate(site::gate)    // every request passes the gate first
add_user_routes / add_pre_registration_routes / add_plan_request_routes
add_status_routes / operations::add_routes / site::add_routes(router, config)
jthread  operations::run(stop)                       // stores every 6 h, costs every 24 h
jthread  site::run_status(stop, status_minute)       // every 60 s
```

Life of one request:

```
request -> site::gate()
             /metrics?            -> let go
             foreign cookie?      -> 403 foreign_origin
             /api/game with two game names? -> 400 game_mismatch
             flood limit (not game, not network, not local, not /api/site) -> limiter's status + Retry-After
             unreadable protocol on member calls -> 426
             node: only games, network, panel with ticket, /api/site, /api/mail/choices and /tester -> else 404
             game on main for a game homed elsewhere -> redirect answer
             public site -> go on; local or /api/site -> go on; /api/mail/choices and /tester -> go on; else 404
        -> router finds the route -> handler
             admin route: admin_of(request) checks header X-Ansekai-Admin
                           (constant-time compare with admin_path) + signed-in user + is_admin
```

Settings flow: the admin changes something -> the handler writes `site_settings` -> calls `site::load(database)` -> a new `shared_ptr<const Settings>` replaces the old one under a mutex. Readers call `site::settings()` and keep their copy; they never wait for the database.

Status flow (main only):

```
run_status loop, every `minute`:
   check(): was the last check too long ago? -> count_gap (time we did not run counts as down)
            for each region from rooms::network::regions():
                 up = healthy servers > 0
                 add a row to status_days (checked +1, down +1 if down)
                 down 1st minute: open hidden incident; 2nd minute: show it; back up: close it
   count_numbers()  (part 1, the strip of the landing)
   beat(heartbeat_url)  (an outside service watches for silence)
```

Operations flow (main only):

```
operations::run (tick = min(30 s, every)):
   every `every` (6 h): check_stores -> GitHub latest release + each store version
                                         -> update store_listings, alerts::raise/clear
   if costs_due (24 h, kept in DB): check_costs -> AWS Cost Explorer (SigV4) -> aws_costs table
admin page: GET /api/admin/operations returns overview(); POST routes edit rows and return overview()
```

## Files

### `src/site/operations.cpp` — the Operations page: store versions, AWS costs, servers

This file has an anonymous-namespace struct `options` with the AWS key, the "fake" test server and the intervals, a mutex `checking` so the background loop and a hand check never run together, and a small curl wrapper. The public API is declared in `include/ansekai/site/operations.hpp` (namespace `ansekai::site::operations`: `configure`, `run`, `add_routes`). It talks to GitHub, npm, the Godot stores and AWS Cost Explorer, and writes the tables `store_listings`, `aws_costs`, `servers` and the columns `aws_costs_checked_at` and `aws_costs_problem` of `site_settings`.

#### Constants at file top

`kTimeoutSeconds = 20` (curl timeout), `kTick = 30 s` (how often the run loop wakes), `kCostsByHandSeconds = 3600` (a hand check asks AWS again only if the last ask is older than one hour; each ask costs a cent), `kCostsHost = "ce.us-east-1.amazonaws.com"`, `kCostsTarget = "AWSInsightsIndexService.GetCostAndUsage"`.

#### `struct Settings` and the variable `options` (anonymous namespace)

Not the same type as `ansekai::site::Settings`. Fields: `key_id`, `secret` (AWS keys), `fake` (when not empty, every outside call goes to this server; used by tests), `every` (stores interval, default 6 h), `costs_seconds` (default 24 h), `grace_seconds` (default 24 h). Filled by `operations::configure`.

#### `std::mutex checking`

Locked by `check_stores` and `check_costs`. Stops the loop and a button press from running together.

#### `struct Fetched { status, body }`

Result of one HTTP call. `status` 0 means "could not reach the other side".

#### `collect(data, size, count, output)`

The curl write callback; appends the received bytes to a `std::string`. Returns the number of bytes handled (curl needs that).

#### `reach(url)`

If `options.fake` is empty it returns the URL unchanged. Otherwise it drops the scheme and host and puts the fake server in front, keeping the path. So the tests can answer GitHub, npm and AWS from one fake server.

#### `fetch(url, header_lines = {}, body = nullptr)`

Makes one HTTP call with curl (GET, or POST when `body` is given). Always sends `User-Agent: Ansekai`, timeout 20 s, `CURLOPT_NOSIGNAL`, only `http,https` protocols. Uses `unique_ptr` for curl handle and header list so nothing leaks. If curl fails, `status` stays 0. Called by `latest_release`, `store_version`, `ask_costs`. It blocks the thread.

#### `text_field(body, name)`

Reads a string field from a JSON object; returns an empty string if missing or not a string. Same helper is repeated in several files of the module.

#### `trimmed(text)`

Cuts spaces, tabs, CR, LF from both ends. (Careful: if the text is all blanks, `find_first_not_of` returns `npos` and the first `erase` removes everything; the second erase then runs on an empty string, which is fine.)

#### `plain(text, extra)`

True when the text is not empty and every char is a letter/digit or one of the `extra` characters. A white-list check for names, versions and URL parts.

#### `part_after(url, marker, parts = 1)`

Takes what comes after `marker` in an address, up to the next `/`, `?` or `#`. With `parts = 2` it takes two path pieces (like `owner/repo`). Returns an empty string if the marker is missing or there are fewer pieces than asked. Example: `part_after("https://github.com/a/b/issues", "github.com/", 2)` gives `a/b`.

#### `github_repo(text)`

Turns whatever the admin typed (`owner/repo`, a full GitHub address, with or without `.git`) into `owner/repo`. Returns an empty string if the result is not exactly two plain parts (letters, digits, `-_.`). Used by `save_listing`.

#### `version_api(kind, url)`

Given a listing kind and its public store address, returns the address of the store's API that tells the version, or an empty string if the address is not one this code knows. Kinds:
- `npm`: from `npmjs.com/package/<name>` (two parts for scoped `@scope/name`) to `https://registry.npmjs.org/<name>` with `/` escaped as `%2F`.
- `godot_assetlib`: digits id from `godotengine.org/asset-library/asset/<id>` to the asset-library API.
- `godot_store`: `store.godotengine.org/asset/<a>/<b>` to `https://store.godotengine.org/api/v1/releases/<a>/<b>/`.
- anything else: returns `"unity"` if the URL contains `assetstore.unity.com/packages/`, else empty. Unity has no API, so its version is typed by hand.
Used by `save_listing` (to validate) and `check_stores`.

#### `clean_version(version)`

Trim, and drop a leading `v` or `V`. `v1.2.3` becomes `1.2.3`.

#### `compare_versions(first, second)`

Compares two versions by number, not by letters. It compares part by part from the left, so `1.2.10` against `1.3` gives "the second is bigger" (the middle parts: 2 < 3), and `1.2.10` against `1.2.9` gives "the first is bigger" (10 > 9, which a text compare would get wrong). Returns -1, 0 or 1. A part that is not a number ends the list (so `1.2.3-beta` reads as `1.2.3`). Each number is cut to 15 digits to avoid overflow in `stol`. Missing parts count as 0. If a version has no leading digit it gives an empty list (equal to zero).

#### `struct Look { version, problem }`

A version found plus a human-readable problem text if it could not be found.

#### `latest_release(repo)`

Asks `https://api.github.com/repos/<repo>/releases/latest` with the GitHub JSON accept header. On status 200 and a string `tag_name`, returns the cleaned tag. Otherwise returns an empty version and a problem ("GitHub couldn't be reached" or "GitHub answered N for the latest release of ..."). Called by `check_stores`.

#### `store_version(kind, api)`

Asks the store API and reads the version: npm uses `dist-tags.latest`; Godot Asset Library uses `version_string`; Godot Asset Store returns an array of releases and the highest (by `compare_versions`) wins, with "The store has no release yet" if none. Non-200 gives a problem string; an unknown shape gives "The store answered something unknown".

#### `store_name(kind)`

Nice name for messages: "npm", "the Godot Asset Library", "the Godot Asset Store", otherwise "the Unity Asset Store".

#### `check_stores(database)`

Locks `checking`. For every row of `store_listings` (id, kind, url, github, version): it asks GitHub once per repository (cached in a local map), and for non-Unity kinds asks the store. Unity keeps the version typed by hand. `behind` is true when both versions are known and the store is older than GitHub. The `problem` text is the GitHub problem if there is one, else the store problem. Then one UPDATE writes `version`, `latest` (keeping the old value if the new one is empty), `problem`, `checked_at`, and `behind_since` (set to now if not already set; cleared if not behind). A second query finds listings that have been behind longer than `grace_seconds` and calls `alerts::raise("store <id>", ...)`; others call `alerts::clear`. Called by `run` and `check_now`. Network calls happen one by one, so it can take long with many listings.

#### `ask_costs(request)`

One call of AWS Cost Explorer: a `POST /` to `kCostsHost` with the target `kCostsTarget`. [`aws::signed_headers`](#includeansekaisiteawshpp-and-srcsiteawscpp-calls-to-aws-that-are-signed) signs it, `fetch` sends it. Region and service are fixed (`us-east-1`, `ce`). Returns a `Fetched`.

#### `check_costs(database)`

Locks `checking`. Asks for daily `UnblendedCost` grouped by `REGION`, from the first day of last month to today, following `NextPageToken` pages. Rows are collected in memory as (day, region, amount, unit). On any failure (`status != 200` or no JSON object) it builds a `problem` text from the AWS message and stops. Then, inside a `Transaction`: if there is no problem it deletes `aws_costs` rows from the start day on and inserts the new ones (`ON CONFLICT (day, region) DO UPDATE`); with a problem it logs to stderr. In both cases it sets `aws_costs_checked_at = now()` and `aws_costs_problem` in `site_settings`, then commits. So a failure still counts as "checked", and the loop will not retry for a whole costs interval (unclear: whether that is intended). Services without a region come as `global` or `NoRegion`.

#### `costs_due(database, seconds)`

False when no AWS key is set. Otherwise true when `aws_costs_checked_at` is NULL or older than `seconds`. The time is kept in the database so a restart does not ask AWS again.

#### `number(value)` and `text_of(value)`

`number` reads a nullable database value as a `double` (0 if null or empty). `text_of` gives the string or empty. (`Value` is an optional string.)

#### `overview(database)`

Builds the JSON of the whole page: `listings` (all store listings with `checkedAt`, `behindSince`), `behind` (count of listings with `behind_since`), `servers` (all rows of `servers`, with `awsMonth` when the server has an `aws_region`), and `costs` (`configured`, `checkedAt`, `problem`, `currency`, `month`, `lastMonth`, `days` per-day totals this month, `regions` per-region totals this month). Months are cut in UTC. Many small queries; no writes.

#### `show(request)`

`GET /api/admin/operations`. Admin only; returns `overview`.

#### `admin_body(request, refused)`

Common start for POST routes: admin check (404), then requires a JSON content type and a JSON object body (400 `invalid_body`). Returns the body or sets `refused` and returns nothing.

#### `save_listing(request)`

`POST /api/admin/operations/listings`. Creates or edits a store listing. Reads `id`, `name`, `kind`, `url`, `github`, `version`. Checks: name 1..100 (`invalid_name`); kind one of `npm`, `godot_assetlib`, `godot_store`, `unity`, URL starts with `https://`, at most 500 chars, and `version_api` finds an API (`invalid_url`); a valid GitHub repo (`invalid_github`); version at most 40 chars and plain (`invalid_version`). With an `id` it updates (404 if not a UUID or not found); the typed `version` is only stored for `unity` listings (others learn it from the store). Without an id it inserts. Returns `overview`. The next look fills in the real versions.

#### `save_server(request)`

`POST /api/admin/operations/servers`. Creates or edits a row of `servers` (what the admin pays for): `name` (<=100), `provider` (<=60, required), `region` (<=60), `address` (<=200), `notes` (<=2000) give `invalid_server`; `monthlyCost` must be a number from 0 to 1e9 (`invalid_cost`); `currency` three capital letters (`invalid_currency`); `renewsOn` empty or `YYYY-MM-DD` shaped (`invalid_date`); `panelUrl` empty or `https://`, <=500 (`invalid_panel_url`); `awsRegion` empty or plain with `-`, <=30 (`invalid_aws_region`). Cost is formatted with two decimals. A date PostgreSQL refuses (like 2026-02-31) throws `DatabaseError`, which is caught and returned as `invalid_date`. Update uses the `id`; 404 if not found. Returns `overview`.

#### `remove(request, listing)`

Deletes a listing (when `listing` is true) or a server by `id`. 404 for a bad id or nothing deleted. When a listing is deleted it clears the alert `"store <id>"` so a deleted listing does not leave a stuck alert. Returns `overview`.

#### `check_now(request)`

`POST /api/admin/operations/check`. The "look now" button. Runs `check_stores`, then `check_costs` only if `costs_due(database, 3600)`. Blocks for the whole time. Returns `overview`. Needs a JSON body (it uses `admin_body`), even if empty `{}`.

#### `operations::configure(config)`

Copies AWS key id, secret, `operations_url` (trailing `/` removed), `operations_seconds`, `costs_seconds`, `store_grace_seconds` into `options`. Called once from `main`. Config comes from env `ANSEKAI_AWS_ACCESS_KEY_ID`, `ANSEKAI_AWS_SECRET_ACCESS_KEY`, `ANSEKAI_OPERATIONS_URL`, `ANSEKAI_OPERATIONS_EVERY`, `ANSEKAI_COSTS_EVERY`, `ANSEKAI_STORE_GRACE`.

#### `operations::run(stop)`

The background loop, run on its own `jthread`. A `do ... while (!wake.wait_for(...))` loop with a tick of `min(30 s, every)`. On every tick: skip unless `settings()->role == "main"`; if the stores interval passed, run `check_stores`; if `costs_due`, run `check_costs`. Exceptions are caught and printed so the loop survives. Note the first lap runs immediately at start (`next_stores` starts at now). The `continue` inside a `do-while` jumps to the condition, so a node just waits.

#### `operations::add_routes(router)`

Registers six routes: `GET /api/admin/operations`, `POST .../listings`, `.../listings/delete`, `.../servers`, `.../servers/delete`, `.../check`.

### `include/ansekai/site/aws.hpp` and `src/site/aws.cpp`: calls to AWS that are signed

AWS believes a call when it carries a signature made with a secret key: Signature Version 4. This file makes the header lines and nothing else, whoever calls it sends them with curl. `operations.cpp` asks for costs with it, `game_mail/ses.cpp` sends mails and reads the queue. No library of AWS is needed for that.

#### `struct Key`, `struct Call`

`Key` has the `id` and the `secret`. `Call` describes one call: `service` as the signature names it (`ce`, `ses`), `region`, `host`, `path` (`/` unless set, with nothing in it that needs an escape), `type` of the body, `target` for the services with one path (empty for the others) and `body`.

#### `signed_headers(key, call, now, method = "POST")`

Returns the header lines `X-Amz-Date`, `Authorization`, and `Content-Type` and `X-Amz-Target` when the call has them. Steps: the time as a stamp, the canonical request (method, path, the headers in the order of the alphabet, the SHA-256 of the body), the text to sign, and the key for this day, region and service, `AWS4+secret -> day -> region -> service -> aws4_request`, one HMAC after the other. A signature is good for some minutes around `now`, so it is made for each call. The anonymous helpers `bytes_of` (hex to raw bytes) and `hmac` (HMAC-SHA256 as raw bytes) chain the steps.

### `src/site/plan_requests.cpp` — accounts ask the admin for a plan

An account can fill a form (kind individual or company, name, plan, purpose, message). The admin sees the list and approves (which gives the plan as a gift for N months through `billing::give_plan`) or rejects. Table: `plan_requests`. A partial unique index means one `pending` request per user (the insert uses `ON CONFLICT (user_id) WHERE status = 'pending'`).

#### Constants

`kPageSize = 50`, `kNameMax = 120`, `kPurposeMax = 500`, `kMessageMax = 2000`.

#### `text_field`, `trimmed`

Same small helpers as in other files. `trimmed` here uses `std::isspace` on both ends.

#### `askable(plan, current)`

True when the plan can be asked for: it is sold (`auth::sellable_plan`) and costs something, the account is not on the unlimited plan and neither is everyone, and the plan stands above the current one (`auth::plan_rank`; an unknown one is below every plan). Stops useless requests or asking for a cheaper plan. The admin may give any living plan that costs something in its place, sold or not.

#### `request_json(row, at = 0)`

Makes the JSON of a request from the columns starting at index `at`: `id, kind, name, company, plan, purpose, message, status, createdAt, decidedAt` (null if not decided).

#### Macro `ANSEKAI_REQUEST_ROW`

The column list used in the queries: `r.id ... r.status`, and the two times as ISO UTC strings. Matches `request_json`. The query must alias the table as `r`.

#### `mine(request)`

`GET /api/plan-requests`. Needs a signed-in user (401). Returns `{open: settings.plan_requests, request: latest request or null}`. The plan pages use it to show the button and the status.

#### `ask(request)`

`POST /api/plan-requests`. Needs sign-in (401), the switch `plan_requests` on (403 `plan_requests_closed`), a JSON object (400). Validation: kind `individual` or `company` (`invalid_kind`); name and, for company, company name non-empty and <=120 (`invalid_name`); `askable` plan (`invalid_plan`); purpose 1..500 and message <=2000 (`invalid_text`). One `INSERT ... ON CONFLICT ... DO UPDATE ... RETURNING (xmax = 0), ...`: `xmax = 0` is a PostgreSQL trick that is true when the row was newly inserted. If new: every admin with an email gets a mail (`mail::templates::kPlanRequested`) with the email of the account, the kind and the plan. The name, the company and the texts are words of whoever asks, they stay on the page of the admin side: a mail of the site only says its own. If it only updated a waiting request: no mail (to not fill the admin inbox). Returns 201 for new, 200 for a change, with `request`. The email comes from the account, not the form.

#### `list(request)`

`GET /api/admin/plan-requests?status=&page=`. Admin only. Status must be `pending`, `approved` or `rejected` (default `pending`). Takes 51 rows to learn whether there is `more`, drops the extra. Each item adds `email`, `currentPlan`, `userId` from a join on `users`. Also returns `counts` for the three states. Page is a number from 0.

#### `decide(request)`

`POST /api/admin/plan-requests/decide` with `id`, `decision` (`approve` or `reject`), and for approve optional `plan` and `months`. Errors: 400 `invalid_request` / `invalid_decision`, 404 `request_not_found`, 409 `already_decided`. Reject: sets status `rejected` and `decided_at`, mails the user `kPlanRequestRejected`. Approve: plan defaults to the one asked for (the admin may give another), months an integer from 1 to `billing::kMaxGiftMonths` (120), plan checked with `askable(plan, "")`; a plan that fails that check, or a missing or non-integer `months`, gives 400 `invalid_gift`; then `billing::give_plan(database, user, plan, months, admin->id)`. Result not `Done` gives 409 `not_above` (plan not above what the account has) or 400 `invalid_gift`. On success the request becomes `approved` with the plan actually given. The user hears about it through the normal plan-change flow of billing, not from this file. The gift and the status update are not in one transaction (unclear: whether `give_plan` has its own).

#### `add_plan_request_routes(router)`

Registers `GET`/`POST /api/plan-requests`, `GET /api/admin/plan-requests`, `POST /api/admin/plan-requests/decide`.

### `src/site/pre_registrations.cpp` — the waiting list

When `settings.pre_registration` is on, signing up (email/password or Google) does not create a `users` row. It creates a row in `pre_registrations` (status `pending`). The admin approves (the account is made now) or rejects. Who comes with the code of a game jam doesn't wait: `auth/routes.cpp` asks `jams::opened_by` (see [Codes](../backend-jams/part-1.md#codes)) and `turned_away`, and then makes the `users` row and its place in the jam at once. Callers outside this file: `auth/routes.cpp` calls `pre_register`, `pre_registration_state`, `pre_register_google`, `turned_away` and `close_request`.

#### Constant

`kPageSize = 50`.

#### `text_field`

Same helpers as elsewhere.

#### `waiting(email)`

Builds the 202 answer `{"preRegistration": {"email", "status": "pending"}}` that tells the sign-up page "you are on the list".

#### `list(request)`

`GET /api/admin/pre-registrations?status=&page=`. Admin only; same paging pattern as plan requests (51 rows, `more`, `counts`). Each row shows `id, email, displayName, method` (`google` if a `google_id` exists else `email`), `status`, `createdAt`, `decidedAt`.

#### `decide(request)`

`POST /api/admin/pre-registrations/decide` with `id` and `decision`. Admin check comes after the JSON parse (so the body is parsed even for non-admins; harmless). 404 `request_not_found` if no row.
- Reject: if already `approved` gives 409 `already_approved` (the account exists; hold or delete that account instead). Otherwise status `rejected`, `decided_at`, mail `kPreRejected`. The password hash stays so the admin can change its mind. A rejected email cannot ask again (`pre_register` refuses it).
- Approve: if already approved returns `{}` (idempotent). For a Google request it calls `auth::google_user(...)`; `EmailTaken` gives 409 `email_taken`. For a password request it inserts into `users` directly with the saved hash; a unique violation gives 409 `email_taken`, other database errors are rethrown. If it has neither Google id nor password hash, 409 `ask_again`. Then sets `approved`, clears `password_hash` (NULL), sets `decided_at`, mails `kPreApproved`. The insert and the status update are not in one transaction.

#### `pre_register(database, email, display_name, password_hash)`

Declared in `site.hpp`. Called by the sign-up route after the email was checked. If a user already has that email: 409 `email_taken`. If a request for that email was `rejected`: 403 `pre_registration_rejected`. Otherwise upserts the row (`ON CONFLICT (email)`: takes the newer name and hash, back to `pending`, refreshes `created_at`; so an account deleted after approval may ask again). Mails `kPreRegistered`. Returns `waiting(email)`. The password hash was made by the caller; the plain password never comes here.

#### `pre_register_google(database, google_id, email, display_name)`

Same for Google sign-in. Looks up by email or google id; if rejected returns `"rejected"`. Otherwise upserts (`ON CONFLICT (email)`: sets `google_id`, status `pending`, clears `decided_at`; unlike `pre_register` it does not refresh `created_at` and does not touch an old `password_hash`) and mails. Returns `"pending"`. The caller turns these into `pre_registration_rejected` / `pre_registration_pending` errors.

#### `turned_away(database, email, google_id = "")`

True when the admin rejected a request of this email, or of this Google id if one is given. The code of a game jam opens the door for everybody who has it, but not for whoever the admin turned away.

#### `close_request(database, email)`

An account was made another way than over the request, so nobody has to decide about it any more: a `pending` request of this email becomes `approved`, its `password_hash` is cleared and `decided_at` is set. No mail. A rejected request stays as it is. Called after every sign up that made an account, with a password or with Google.

#### `pre_registration_state(database, email, password)`

Called when a sign-in failed. If a not-approved request exists for that email and the given password matches its stored hash (`auth::verify_password`), returns its status (`pending` or `rejected`); otherwise returns empty. This way only the one who asked learns the state, and a wrong password learns nothing. Google requests have no hash, so they always return empty here.

#### `add_pre_registration_routes(router)`

Registers `GET /api/admin/pre-registrations` and `POST /api/admin/pre-registrations/decide`.

### `src/site/site.cpp` — settings in memory, the gate, setup and admin settings

This is the core file. It keeps the copy of the settings, decides which requests this server answers, and has the first-run setup and the admin settings routes.

#### Constants

- `kSessionCookie = "ansekai_session"`: name of the login cookie.
- `kAdminHeader = "X-Ansekai-Admin"`: the admin side sends its secret path in this header.
- `kMinUsername = 3`, `kMaxUsername = 32`, `kMinPassword = 8`, `kMaxPassword = 128`.
- `kMaxContent = 120 * 1024`: biggest site content JSON.
- `kAdminPathBytes = 8`: random bytes for the admin path (16 hex letters).
- `kMaxDocsUrl = 300`: biggest docs or heartbeat address.
- `kSiteWait = 10`, `kAuthWait = 120`: seconds a flooding address waits (sign-in paths wait longer).
- `kAuthPaths`: 11 path prefixes with their own stricter limit (login, register, forgot, reset, account email, setup, admin second factor, admin unlock, admin confirm, admin alerts test, `/oauth/`).
- `kGamePaths`: 10 prefixes that belong to games (`/api/players/`, `/api/link/`, `/api/data/`, `/api/realtime/`, `/api/plugins/call`, `/api/storage/`, `/api/socket`, `/api/rooms/`, `/api/cache/`, `/api/content`). They stay open on a private site and on nodes, and follow the limits the game developer set instead of the site flood limit.

#### `mutex` and `current`

`current` is a `shared_ptr<const Settings>` (starts as defaults), guarded by `mutex`. Readers copy the pointer; writers replace it.

#### `loopback(address)`

True for `127.*`, `::1`, `::ffff:127.*`.

#### `text_field(body, name)`, `valid_username(name)`, `known_language(language)`

`valid_username`: 3..32 chars of letters, digits, `_`, `-`, `.`. `known_language`: only `en` or `tr`.

#### `settings_json(settings, local)`

The public JSON of the settings: `setup`, `local`, `language`, `public`, `landing`, `signIn`, `signUp`, `role`, `unlimited`, `preRegistration`, `planRequests`, `docsUrl`, `legal` (parsed JSON), `content` (parsed JSON), `hero` (`hero::shown()`, the order and the scenes behind the headline that are shown), `plans` (`auth::plans_json` of the plans that are sold, by price). Secrets are never in it.

#### `regions(request)`

`GET /api/site/regions`. Returns `{regions: rooms::network::regions(db)}`: how many servers each region has and how many answer. The visitor's browser pings each region's probe itself.

#### `site_info(config, request)`

`GET /api/site` (not blocking). The frontend asks this for every visitor. A node that is set up answers only `{setup, local, public:false, role:"node"}`. A visitor who is not local on a server that is not set up or not public learns only `setup` and `public:false`. Everyone else gets `settings_json`, and until the setup is done also `setupToken`: does the setup ask for the code of `install.sh`. (Gate lets this path through always.)

#### `setup(config, request)`

`POST /api/setup`: the first-run wizard. Needs a JSON object, a not-yet-set-up server and a local request (else 404). When `config.setup_token` is set, the field `token` must be the same (`same_text`), for a main and for a node: else 403 `wrong_setup_token`. `role` is `main` (default) or `node`. A node calls `network::setup_node(body, config)` (language must be known). For a main: a `role` that is neither `main` nor `node` is refused (400 `invalid_region` if the body has a `region` field, else `invalid_request`; a quirk of one shared check); an optional `region` must clean to something through `network::clean_region` (`invalid_region`); username valid (`invalid_username`); password 8..128 (`invalid_password`); an email that normalizes to non-empty (`invalid_email`); language known and boolean `public` and `landing`, optional booleans `unlimited` and `takesGames` (else `invalid_request`). Then in a `Transaction`: `UPDATE site_settings SET setup_done = true ... WHERE setup_done = false RETURNING id` (this makes two open setup windows unable to both win; the loser gets 404), generates a random `admin_path`, creates the admin (`auth::create_admin`; 409 `username_taken` if taken), calls `network::create(database, config, region, takes_games)` (whether new games open on this server, yes when it was left out), commits and reloads settings. After the commit it sends an email code with `auth::send_code(... kEmail ...)` (the email is only saved once the code comes back; without a mail server the code goes to the log) and returns `auth::signed_in(config, admin, 201)` with extra `code: {ticket, email}`. The admin is signed in right away.

#### `admin_state(request)`

`GET /api/admin/state`. Admin only. `settings_json` plus `plans` with every living plan, also those that aren't sold, `adminPath`, `region`, `nodeName`, `heartbeatUrl`, and `nameLocked` (true if any other member than this one exists, since members know this server by its name).

Uses `admin_before_second_step`, not `admin_of`, and adds `secondStep` to the answer: false only when the rule is on and this admin has no TOTP. The panel then shows nothing but the setup of the second step.

While the admin side of this session is closed, the answer is only `critical::locked_state`: `locked`, `needs`, the masked `email`, `language` and `adminPath`. Open, it has `locked: false` and `gate`, which says whether this server asks for the password and both codes at all. It is false with `ANSEKAI_ADMIN_SECOND_STEP=false`: the panel has nothing to lock then.

#### `web_address(body, name, current)`

Reads a URL setting. Field missing: keeps `current`. Not a string, longer than 300, not starting `http://` or `https://` (unless empty), or holding space, tab, CR, LF, `<`, `>`, `"`: returns nothing (the caller refuses). Empty string clears it.

#### `admin_legal(request)`

`POST /api/admin/legal`. Admin only. Reads `name` (<=200), `address` (<=500), `country` (<=80), `email` (normalized; if given but not valid, `invalid_legal`). Saves `legal` JSON in `site_settings`, reloads, returns it. The legal pages and Paddle use it. (The accept record helpers are in `legal.cpp`, part 1.)

#### `admin_settings(request)`

`POST /api/admin/settings`. Admin only. Required: `language` (en/tr) and four booleans `public`, `landing`, `signIn`, `signUp`. Optional (left out keeps the current value): `unlimited`, `preRegistration` (booleans), `docsUrl`, `heartbeatUrl` (through `web_address`; errors `invalid_docs_url`, `invalid_heartbeat_url`). One UPDATE writes everything, then `load`. If `unlimited` changed, then for every user: `account_revision + 1` (so every member's copy of accounts refreshes), `games::enforce_game_limit` (games above the new plan limit are locked, or released if limits were lifted) and `loops::apply_plan` (the loops here follow the new plan). That loop is heavy with many users. Returns `{}`. Note the update is not wrapped in a transaction with the per-user loop.

#### `admin_content(request)`

`POST /api/admin/content`. Admin only. Body `{content: {...}}`, must be an object; its dump larger than 120 KB gives 413 `content_too_large`. Saves it in `site_settings.content`, reloads. The landing text is read from there.

#### `site_limit`, `auth_limit`, `public_origin`

Atomics holding the per-minute limits (default 3000 and 30, set from config in `add_routes`) and the public origin string (set once before serving).

#### `origin_of(url)`

Returns scheme and host part of a URL in lower case: `https://example.com/panel` gives `https://example.com`.

#### `foreign_session(request)`

True when a request that can change things (not GET/HEAD/OPTIONS) carries the session cookie but an `Origin` header that is not the public origin. It blocks cross-site requests that use a browser's cookie. A program with no `Origin` is not blocked (it has no session anyway).

#### `limited(request)`

The flood limit. Picks the auth limit for paths in `kAuthPaths`, else the site limit. One rule: same IP, 60-second window, max count, wait time 10 s or 120 s. Uses a static `limits::Limiter`. If refused, returns an error with `retryAfter` in the body and a `Retry-After` header.

#### `site::load(database)`

Reads the single row of `site_settings` (35 columns) into a new `Settings`, sets the peer transport (`network::peers::set_transport`, default Http if unknown), sets `auth::set_everyone_unlimited(unlimited && role == "main")` (only the main decides; nodes learn plans from the main), calls `hero::load` for the scenes of the landing (they have a memory copy of their own), and swaps `current` under the mutex. The columns `ready_mail` and `ready_mail_...` aren't in `Settings`: `game_mail/post.cpp` reads and writes them itself. If the table has no row it returns and keeps the old copy. Called at start and after almost every settings change by many modules (network, billing, setup).

The secret columns (`network_secret`, `gossip_key`, `ticket_private`, `member_secret`, `member_private`, `scylla_password`) and `alerts` are opened here with `secrets::open` and `secrets::open_alerts`, so the `Settings` copy in memory holds plain values.

#### `site::admin_of(request)`

Returns the signed-in admin user only if: setup is done, `admin_path` is not empty, the `X-Ansekai-Admin` header has the same length and the same bytes as `admin_path` (compared with `CRYPTO_memcmp`, constant time), and `auth::request_user` finds a user with `is_admin`. Otherwise nothing. Every admin route in this module and many others use it.

Since the second step became required it first calls `admin_before_second_step`; when `second_step_required` is true and `auth::second_factor::required(database, admin->id)` says the admin has no TOTP, nothing comes back (so 404 everywhere). Then `auth::admin_session` has to say that this session opened the admin side.

#### `site::admin_before_unlock(request)`

`admin_of` without the last check: the admin has everything, its session didn't open the admin side yet. Only the routes of `critical.cpp` that open and lock it use it.

#### `site::admin_before_second_step(request)`

The checks of `admin_of` without the second step rule: setup done, the `X-Ansekai-Admin` header equal to `admin_path` (constant time) and a signed-in user with `is_admin`. Used by the second-factor routes (`auth/second_factor.cpp`) and by `admin_state`, the only admin answers an admin without a second step may still read.

#### `site::set_second_step_required(required)`

Stores the flag `second_step_required` (an `std::atomic<bool>`, true at the start). `main.cpp` sets it from `config.admin_second_step`. `site::second_step_required()` reads it: off, the unlock and the codes of critical actions are off as well.

#### `site::settings()`

Returns the current `shared_ptr<const Settings>` under the mutex.

#### `site::is_local(request)`

True when the peer is a loopback address and `http::from_frontend(peer, request)` is true (the frontend proves itself with a secret). A loopback connection without the frontend secret is not local; this stops a proxy on the same machine from making every visitor look local.

#### `site::gate(request)`

The most important function of the file, set with `router.set_gate`, also called by `storage/routes.cpp` for its own path. In order:
1. `/metrics` passes (it has its own token check).
2. `foreign_session` gives 403 `foreign_origin`.
3. `/api/game` or `/api/game/...` where `homes::games_differ` says the request names two games gives 400 `game_mismatch`.
4. If it is not a game path, not a network path (`/api/network/`), not local and not `/api/site`: apply `limited`.
5. A member call (a network path, or a request with `X-Ansekai-Ticket`) that names a protocol version this build cannot read gets 426 `protocol_unsupported` with the oldest and newest versions. A call that names no version is judged later by its signature.
6. On a node that is set up: only game paths, network paths, the panel's game routes with a ticket for that same game, `/api/site`, `/api/mail/choices` and `/api/mail/tester` pass; everything else is 404.
7. A game path whose game is homed elsewhere gets the `homes::misdirected` answer (tells the client where to go).
8. A set-up public site passes.
9. A local request or `/api/site` passes.
10. Otherwise: 404 when not set up or not a game/network path; else pass. `/api/mail/choices` passes here too: it is the link below a mail of a game, and whoever got the mail opens it on the home of that game, also when the site is private. So does `/api/mail/tester`, the link in the mail that asks somebody whether they want test mails.
The 404 is the same as for a route that does not exist, so a private server shows nothing.

#### `site::add_routes(router, config)`

Stores the limits and the public origin, then registers `GET /api/site`, `GET /api/site/regions`, `POST /api/setup` (it and `GET /api/site` capture `config` by reference, so the config must outlive the router), `GET /api/admin/state`, `POST /api/admin/settings`, `/api/admin/legal`, `/api/admin/content`, and calls `hero::add_routes` (part 1).

### `include/ansekai/site/critical.hpp` and `src/site/critical.cpp`: the gate of the admin side

#### `kTable`
Every POST route below `/api/admin/` with its `Kind`: `Plain` (the open admin side is enough), `Critical`, or `Sometimes` with a function `asks(body, settings)`, like the settings of the site when they change who gets in. A critical one has a function for its words. The plans have theirs from `billing/plan_routes.cpp`, over `describe`.

#### `describe(path, words)`
A module that knows its things better gives the words of one of its paths, in its `add_routes`. The function gets the database, the body and whether the site speaks Turkish. It gives a list of lines, the first one names the action, or the error the action would answer (`std::unexpected(error_response(404, "plan_not_found"))`).

#### `in_quotes(text)`
A text of the request inside the words: one line, 200 letters, in quotes, without quotes and unseen signs of its own.

#### `check_routes(router)`
`main.cpp` calls it once every route is there. It throws, and the server doesn't start, for a route of the admin side that changes something and isn't in the table, one that runs on the network thread, a critical one that streams its body or has no words, and a line of the table without a route.

#### `guard(request)`
The router asks it before every blocking and streaming handler. It lets go what isn't a POST of the admin side, what is plain, and everything while the second step isn't required. For the rest: 404 without an open admin side, 400 for a body that is no object, 409 `admin_email_required`. Without `X-Ansekai-Confirm` it answers 403 `confirm_required` with the words, or the error of the action. With it, `take_ticket` decides. `/api/admin/settings` and `/api/admin/setup` write every switch of the site at once, so for these two the words are made once more: when they aren't those of the mail, because somebody else moved a switch meanwhile, the answer is 409 `confirm_changed` and nothing is turned back. After the handler every admin gets `admin_done` when the answer is below 300, and the log has a line in any case.

#### `open_ticket(...)`, `take_ticket(...)`, `spent(...)`
A row of `admin_confirms` and its mail; and the way back. `open_ticket` counts the mails of the admin under a lock of its own (`line_up`): five in ten minutes. `take_ticket` takes a try in one statement before it compares anything, then looks at the account, the session and the epoch (410 `code_expired`), the digest (409 `confirm_changed`), the code (401 `wrong_code`), and marks the row as used, which only one of two requests can do. A ticket that opens nothing any more goes to `spent`: an answer can get lost after the action ran, so the same request of the same account and session hears 409 `confirm_done` as long as the ticket would have lived, everything else 410 `code_expired`.

#### `unlock`, `unlock_code`, `lock`, `confirm`
The four routes. `unlock` asks `second_factor::ask` unless the sign in gave both a moment ago, then mails a code; an admin without an email is in at once. `confirm` makes the words and looks for room for a mail first, so nothing that can't work uses a code of the app up.

#### `renew_code(database)`
For `ansekai --admin-code`: a new code for the newest open ticket, with its words, the account and the time.

### `src/site/status.cpp` — the status page and the minute check

Fills the public "status" strip (90 days, uptime, incidents) and the admin incidents tab. Tables: `status_days` (region, day, checked, down), `incidents` (kind outage/maintenance/notice, `cause` empty for hand-made or `region_down`/`stopped` for automatic, title, body, region, started_at, ended_at, hidden) and `site_settings.status_checked_at`.

#### Constants

`kDownToOpen = 2` (minutes in a row a region is down before the outage shows; one missed gossip beat is no outage), `kGapToCount = 3` (minutes without a check before the unchecked time counts as down), `kDays = 90`, `kMaxTitle = 120`, `kMaxBody = 4000`, `kHeartbeatSeconds = 5`.

#### `text_field`

Same helpers.

#### `count_gap(database, region, from, minute)`

When this server did not run for a while (restart or crash), the missing minutes count as down for this server's region. It inserts or adds into `status_days` for each day of the gap (`generate_series`, minutes = seconds / minute length, cut at midnight edges) and inserts one `incidents` row (`outage`, cause `stopped`) from `from` to now. Called by `check`.

#### `ignore(...)`

Curl write callback that throws the body away.

#### `beat(url)`

GET to the heartbeat URL with 5-second timeout; the answer is ignored. An outside service watches for the silence. Failures are silent.

#### `check(database, down_for, minute)`

One minute of work. Reads `status_checked_at`; if older than 3 minutes (`kGapToCount * minute`) it calls `count_gap` for this server's region. First it collects the regions of members that `gossip::health()` doesn't list yet (a main that just started reads its members on a worker): such a region that isn't up is skipped this minute, it is unknown and not down, so a restart of the main opens no outage. For each region from `rooms::network::regions`: `up` is `healthy > 0`; adds one `checked` (and one `down` if not up) to today's `status_days`. If up: `down_for[name] = 0` and closes an open `region_down` incident. If down: the first down minute opens a hidden incident (only if none open); at `kDownToOpen` minutes the incident is un-hidden so the status page shows it. Finally `status_checked_at = now()`. `down_for` is a map kept in the loop's memory only (lost at restart; the incident rows stay).

#### `incident_json(row)` and `kIncidentColumns`

JSON of an incident and the matching column list (times as UTC ISO). `endedAt` null when open.

#### `status(request)`

`GET /api/site/status`. For the last 90 days returns per-day `checked` and `down`, the overall `uptime` (fraction, or null with no checks), the visible incidents (not hidden, ended within 90 days or still open, started before 30 days from now, so planned maintenance in the near future shows too; newest first, max 200), `outages` count, `longestSeconds`, and `operational` (no visible open outage that has started). Public (no admin check).

#### `admin_list(request)`

`GET /api/admin/incidents`. Admin only. All incidents (open first, newest first, 200) and `unexplained`: days with down minutes that no incident covers (from before every minute opened an incident). The admin explains or clears them.

#### `admin_save(request)`

`POST /api/admin/incidents/save`. Admin only. Fields `id`, `kind` (`outage`/`maintenance`/`notice`, `invalid_kind`), `title` (<=120), `body` (<=4000), `region` (<=80) (`too_long`), `startedAt`, `endedAt` (string or null, else `invalid_time`), `hidden`. No `id`: creates (title and start required, `title_and_start`), 201 with the id. With `id`: must be a UUID; updates title, body and hidden always; kind, region, start and end only for hand-made incidents (cause empty), since "what the server saw stays as it saw it". On a hand-made incident an update without `endedAt` sets `ended_at` back to NULL (it reopens), and an empty `startedAt` keeps the old start. 404 `incident_not_found`. A time PostgreSQL refuses gives 400 `invalid_time`.

#### `admin_change(request, remove)`

Close (`ended_at = COALESCE(ended_at, now())`) or delete an incident by `id`. 404 if none.

#### `admin_clear_day(request)`

`POST /api/admin/incidents/clear-day`. Sets `down = 0` for a region and day in `status_days` (a test or a server move that was not an outage). 404 `day_not_found`; a bad date gives 400.

#### `site::run_status(stop, minute)`

The loop on its own thread: each lap, if set up and role is `main`, runs `check`, `count_numbers` and `beat` (if a heartbeat URL is set); exceptions are printed. Then waits `minute` (60 s by default; `ANSEKAI_STATUS_MINUTE` makes it shorter in tests) or until stop.

#### `site::add_status_routes(router)`

Registers `GET /api/site/status`, `GET /api/admin/incidents`, and POST `save`, `close`, `delete`, `clear-day`.

### `src/site/users.cpp` — accounts on the admin side

#### Constants and macros

`kUsersPerPage = 50`, `kMaxHoldDays = 3650`, `kMaxReason = 300`. Macro `ANSEKAI_ISO(column)` makes a UTC ISO time string in SQL. Macro `ANSEKAI_USER_ROW` is the column list of one user row: id, email (empty if null), display name, username, plan, is_admin, created, effective status (a hold that already ended shows as `active`), status_until, status_reason, count of live games, count of deleted games, and the running gift (`plan` + space + end time) or empty, and the label of the link it came with (`came_from`). The query must alias `users u`.

#### `user_row(row)`

Turns the 14 columns into JSON: `id, email, displayName, username, plan, isAdmin, createdAt, status, statusUntil` (null when active or no end), `statusReason` (empty when active), `games`, `deletedGames`, `gift` (`{plan, endsAt}` or null), `from` (empty without a label).

#### `list(request)`

`GET /api/admin/users?search=&page=`. Admin only. Case-insensitive search in email, display name and username, and a label that is exactly the word (the word is passed as a parameter, so no SQL injection; `%` and `_` typed by the admin are not escaped, so they act as wildcards), 50 per page, newest first. Returns `users`, `total` (for the search), `perPage` and `stats` (`accounts`, `held`, `newThisWeek`, `games`) over all accounts regardless of search. `cameFrom` has the 20 labels with the most accounts (`{from, accounts}`).

#### `hold(request)`

`POST /api/admin/users/hold`. Admin only. Body: `userId`, `status` (`active`, `suspended`, `banned`), optional `reason` (<=300), `days` (integer 1..3650, or missing/null for forever); else 400 `invalid_request`. 404 `user_not_found`; an admin cannot be held: 400 `cannot_hold_admin`. Steps: remembers whether it was held (any status other than `active`, even a hold whose end date already passed); UPDATE of `status`, `status_until`, `status_reason` and `account_revision + 1`; for `banned` deletes all `sessions` of the user; for any hold calls `loops::stop_games_of(user)` (games here stop now); calls `players::follow_hold` (players of its games follow the hold) and `network::homes::push_user` (tell the homes of other members; a home that is down hears it with the next change). Then mails the owner `kAccountHeld` (status, end date, reason) or `kAccountReleased` if it was held and now is not. Returns the new `user` row. A suspended account can look at its panel but change nothing; a banned one cannot sign in.

#### `give_plan(request)`

`POST /api/admin/users/gift`. Admin only. Body: `userId`, `plan`, integer `months`. Months outside 1..120 become 0, which `billing::give_plan` refuses. Results: `UnknownUser` 404 `user_not_found`, `NotAbove` 409 `not_above`, other failure 400 `invalid_request`. Returns the user row.

#### `cancel_plan(request)`

`POST /api/admin/users/cancel-plan`. Admin only. Calls `billing::cancel_plan`. `UnknownUser` 404, `NothingToCancel` 409 `nothing_to_cancel`, other failure 502 `paddle_failed` (the payment provider call failed). Returns the user row.

#### `add_user_routes(router)`

Registers `GET /api/admin/users`, and POST `hold`, `gift`, `cancel-plan`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `ANSEKAI_SITE_LIMIT` (`site_limit`) | 3000 / minute / IP | Flood limit for site and panel paths |
| `ANSEKAI_AUTH_LIMIT` (`auth_limit`) | 30 / minute / IP | Limit for sign-in style paths in `kAuthPaths` |
| `ANSEKAI_ADMIN_SECOND_STEP` (`admin_second_step`) | true | Every admin must set up TOTP; only the exact text `false` turns it off (tests) |
| `ANSEKAI_SECRET_KEY_FILE` (`secret_key_path`) | `/etc/ansekai/secret.key` | File with the key that locks the secrets in the database |
| `kSiteWait` / `kAuthWait` | 10 s / 120 s | How long a flooding address waits |
| `kMaxContent` | 120 KB | Landing content JSON |
| `kAdminPathBytes` | 8 (16 hex chars) | Random admin path made at setup |
| username / password | 3..32 / 8..128 | Setup checks |
| `kMaxDocsUrl` | 300 | Docs and heartbeat address |
| `ANSEKAI_STATUS_MINUTE` | 60 s | Length of one "minute" of the status loop |
| `kDownToOpen` | 2 | Down minutes before an outage shows |
| `kGapToCount` | 3 | Minutes of silence before the gap counts as down |
| `kDays` | 90 | Days shown on the status page |
| `kMaxTitle` / `kMaxBody` | 120 / 4000 | Incident text |
| `kHeartbeatSeconds` | 5 | Heartbeat curl timeout |
| `ANSEKAI_OPERATIONS_EVERY` | 21600 s (6 h) | Store check interval |
| `ANSEKAI_COSTS_EVERY` | 86400 s (24 h) | AWS cost ask interval |
| `ANSEKAI_STORE_GRACE` | 86400 s | Time a store may be behind before an alert |
| `ANSEKAI_OPERATIONS_URL` | empty | Test server that answers all outside calls |
| `ANSEKAI_AWS_ACCESS_KEY_ID` / `_SECRET_ACCESS_KEY` | empty | Read-only key for Cost Explorer; empty switches costs off |
| `kCostsByHandSeconds` | 3600 | Minimum age of the last AWS ask for a hand check |
| `kTick` | 30 s | Operations loop wake-up |
| `kTimeoutSeconds` | 20 | Operations curl timeout |
| `kPageSize` (plan requests, pre-registrations) | 50 | Rows per page |
| plan request limits | name/company 120, purpose 500, message 2000 | `ask` checks |
| `kUsersPerPage` | 50 | Accounts per page |
| `kMaxHoldDays` | 3650 | Longest timed hold |
| `kMaxReason` | 300 | Hold reason length |
| `billing::kMaxGiftMonths` | 120 | Longest gift |
| `kAdminHeader` | `X-Ansekai-Admin` | Carries the hidden admin path |
| `kConfirmHeader` | `X-Ansekai-Confirm` | `<ticket>.<code>` of a critical action |
| `auth::kAdminHours` | 8 | How long one session keeps the admin side open |
| `kLifeMinutes` (`critical.cpp`) | 10 | Life of a ticket and its code |
| `kTries`, `kMails` (`critical.cpp`) | 5, 5 | Wrong codes a ticket takes, mails an admin gets in ten minutes |
| `kMostLetters` (`critical.cpp`) | 200 | Of a text of the request in the words |
| `kMaxFails`, `kFailWindowMinutes` (`second_factor.cpp`) | 10, 15 | Wrong passwords and codes on the admin side, then it waits |

## Things that bite

- Never forget `site::load(database)` after you write `site_settings`. Readers use the memory copy; without it nothing changes until a restart.
- `admin_of` needs both the right header path and an admin session. Any new admin route must call it first and answer 404 (not 401/403) to hide the route.
- `gate` order matters. Flood limit is before the node check, so a node's game paths skip it by being "game" paths; new game-style routes must be added to `kGamePaths` or they will be flood-limited and, on a private site, hidden.
- `/api/site` must never be refused by the flood limit or the frontend would show a closed-site page to a real visitor.
- `is_local` needs the frontend secret; a plain loopback call (for example a test with curl) is not local.
- `check_costs` marks the ask as done even when it failed, so a failed ask is not retried for a whole interval. `check_now` can retry after an hour.
- `check_stores` and `check_costs` share one mutex and make blocking curl calls; the "look now" button can block a request thread for a long time.
- Costs use fixed region `us-east-1` and service `ce` in the signature; changing the host means changing the signature scope.
- `ask` relies on `xmax = 0` in the `RETURNING` clause (PostgreSQL internal) to tell a new row from an update. It also needs the partial unique index on `plan_requests(user_id) WHERE status = 'pending'`.
- Pre-registration approve and plan-request approve do their two writes without a visible shared transaction here; a crash in the middle can leave an account made but the request still `pending`.
- Migrations are append-only: when you add a column for these tables, add a new migration, never edit an old one.
- `admin_settings` with a changed `unlimited` walks every user; it can be slow on a big database.
- `down_for` in `run_status` lives only in memory; after a restart a region that was down starts counting from 1 again (the open incident row is reused because of the `NOT EXISTS` guard).
- Helpers such as `text_field` and `trimmed` are copied in several files (anonymous namespaces) and not shared; a fix in one does not reach the others. Also `operations.cpp`'s `trimmed` differs from `plan_requests.cpp`'s.
- An admin without a second step gets 404 from every admin route except `admin_state` and the second-factor routes. A test or a local server that signs in as admin with a password alone needs `ANSEKAI_ADMIN_SECOND_STEP=false`.
- The same for a session that didn't open the admin side: only `admin_state`, `unlock`, `unlock/code` and `lock` answer it. A new route that has to work before uses `admin_before_unlock`, and tells nothing about the server.
- The digest is over the body as `nlohmann` writes it again. A handler that reads something else of the request, like a header, has to know that no code stands for it.

## How to change it

1. **Add a new admin route** (for example in users): write a handler in the anonymous namespace of the right file; begin with `admin_of(request)` and return `error_response(404, "not_found")` if missing; parse JSON with `core::parse_json(request.body)` and check `auth::is_json(request)`; register it in the `add_*_routes` function at the bottom with `RouteMode::Blocking`. A POST route also needs its line in `kTable` of `critical.cpp`, with words when it is critical, else the server doesn't start. Return JSON with `.dump()` in `Response{.body = ...}`.
2. **Add a new store kind to Operations**: add the kind in `version_api` (return the API address, or a marker like `"unity"` if there is none), read its answer in `store_version`, give it a name in `store_name`, and add it to the allowed kinds in `save_listing`. If the database has a CHECK on `kind`, add a new migration (never edit an old one).
3. **Add a new site setting**: add a migration for the `site_settings` column, add the field to `struct Settings` in `include/ansekai/site/site.hpp`, add it at the end of the SELECT in `site::load` and read it from the row (keep the column order), include it in `settings_json` if the frontend needs it, and read it in `admin_settings` (use "left out keeps current" like `docsUrl`). Add a CHANGELOG line under Unreleased.
4. **Open a game-style route to clients on a private site or on nodes**: add its path prefix to `kGamePaths` in `site.cpp` (and increase the array size in the type).
5. **Change how fast the status page reacts**: change `kDownToOpen` (minutes before an outage shows) or `ANSEKAI_STATUS_MINUTE`; `kGapToCount` controls when a restart gap counts as down.
