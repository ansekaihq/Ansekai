# backend-site — part 1: alerts, notifications, legal, docs, numbers, hero, observe and the site headers

## What this part is

This part is the first half of the `site` module of the Ansekai backend. Ansekai is the game backend (accounts, games, rooms, plugins, storage). The `site` module is everything that is about the website and the admin side itself, not about games. Words you need:

- **main**: the one server that has the website, the admin side, and the database of accounts. It is the boss of the network.
- **node**: any other server of the network. A node has games and the network, but no site. It tells the main what it sees.
- **member**: a main or a node, anyone in the network (table `network_members`).
- **admin**: a user with `is_admin` on the account. The admin side is a hidden path of the site.
- **gossip**: the way members tell each other "I am alive". `network::gossip::health()` returns what this server heard.
- **home**: the member that runs a game. A game's `home` column holds the member name.
- **room**: a live match of players; **Kumi/Luau plugin** is a game's script. Not used much here.
- **Tsunagi** is the io_uring network engine under all of this; this part only sits on top of it (HTTP routes).

What is in this chunk:

1. `alerts` — problems of the servers (disk full, database down, member dead...) go to the admins by email, Telegram and Discord.
2. `notify` — events of one developer account (balance low, top-up...) go to that developer by email and Telegram. Includes the Telegram bot that links a chat to an account.
3. `legal` — keeps a record that someone accepted the terms.
4. `docs` — the pages of the docs site, written in the admin side and read by the public.
5. `numbers` — the strip under the landing hero: players online, matches, games, uptime.
6. `observe` — the admin "observation" page: health of members, calls, counts.
7. `hero`: the scenes behind the headline of the landing, with the videos and pictures an admin adds.
8. Headers (`site.hpp`, `operations.hpp`): the shared `Settings` struct and the declarations of functions whose bodies live in other files of the module (`site.cpp`, `status.cpp`, `pre_registrations.cpp`, `plan_requests.cpp`, `users.cpp`, `operations.cpp`). Those other files belong to part 2; here they are only described from their declarations.

Everything is plain C++ functions plus HTTP routes registered on the `Router`. Routes are mostly `RouteMode::Blocking`, which means the handler may block (database, curl) and runs where blocking is allowed.

## How it works from start to finish

Start of the program (`src/main.cpp`):

```
main():
  alerts::configure(config)      // remember disks, test env vars
  alerts::started()              // tell "started after crash" if the marker file was left
  operations::configure(config)
  router.set_gate(site::gate)
  add_doc_routes / add_numbers_routes / add_observe_routes
  alerts::add_routes / notify::add_routes / operations::add_routes
  threads:
     alerts::run            (every 5 s: send, every 30 s: look)
     notify::run_telegram   (long polling of the bot, main only)
     status thread -> run_status -> count_numbers (every minute, main)
  on shutdown: alerts::stopping()   // remove the marker
```

The alert flow:

```
any code:  alerts::raise(key,title,detail) / clear(key) / tell(title,detail)
              |  put an Event in the in-memory queue `events`
              v
alerts::run loop (every 5 s)
   check()   (every check_every = 30 s) -> raise/clear for disk, os updates, backup, database,
                                           scylla, 5xx errors, slow requests, dead members
   deliver() -> on the main: take(event)      -> active map or send() for "tell"
                on a node:   POST /api/network/alert to the main (from_member -> take)
   remind()  -> on the main: send "Problem" / "Still a problem" (every 30 min) / "Resolved"
   send()    -> mail to every admin + Telegram chat + Discord webhook
```

The notification flow for a developer:

```
billing code -> notify::tell(db, user, event, title, text, once)
     -> settings_of(user) says which channels: email? telegram?
     -> mail::send_to_user(... kNotice ...)    and/or   Telegram sendMessage to the linked chat

Account page -> POST /api/account/telegram/link -> a code (10 min) in telegram_codes -> a t.me link
user opens the link, bot gets "/start CODE" -> run_telegram() -> hear() -> user_telegram row
```

The docs flow: the admin creates/saves/moves/deletes docs with `POST /api/admin/docs/*`; the docs site reads `GET /api/docs` (menu) and `GET /api/docs/page?slug=...`. AI assistants ask the same pages through `/mcp` and `/mcp/docs`: `docs_search.cpp` finds the sections that answer a question.

The numbers flow: every minute the main calls `count_numbers`, which asks every alive node `GET /api/network/numbers` with a short ticket, adds up the answers into `last_numbers`; the landing reads `GET /api/site/numbers`.

The flow of a new video behind the headline of the landing:

```
admin side -> POST /api/admin/hero/upload?kind=picture|video   (bytes)
     -> open_upload: admin, kind, size, number of files, room on the disk
     -> Upload collects the bytes -> keep(): kind by the first bytes -> row in hero_files -> bucket "site" of the file store
     <- 201 { id }                 nobody gets the file yet
admin side -> POST /api/admin/hero { order, scenes }
     -> read() checks every field -> every file has to be there -> site_settings.hero -> load()
     -> files no scene has any more are deleted
visitor    -> GET /api/site  -> "hero": the order and the shown scenes
           -> GET /api/site/hero?id=<id>  -> the bytes, or a part of them
```

## Files

### `include/ansekai/site/alerts.hpp` — public face of the alerts module

Declares namespace `ansekai::site::alerts`. The comment at the top is the rule of the module: a problem is told when it starts, again every half hour while it holds, and once when it is over; a node tells the main, the main tells the admins.

#### `configure(const core::Config &config)`
Called once at start from `main.cpp`. Reads where the disks are and test settings. Defined in `alerts.cpp`.

#### `raise(key, title, detail)`
"This problem holds now." `key` names the problem on this server; calling again with the same key and same title does nothing; the same key with another title changes the words and goes again. Called from many places, for example `rooms/remote_data.cpp` (key `"trips home"`), `billing/billing.cpp` (key `"paddle webhook"`), `site/operations.cpp` (one key per SDK store that is behind), and by `check()` inside `alerts.cpp`.

#### `clear(key)`
"The problem is over." Does nothing if the key was not raised.

#### `tell(title, detail)`
Something that happened once (a chargeback, a crash, a second-factor change of an admin). Callers: `auth/second_factor.cpp`, `data/leases.cpp`, `billing/billing.cpp`.

#### `started()` and `stopping()`
Crash detection. `started()` is called at boot; `stopping()` is called at a clean shutdown.

#### `run(std::stop_token stop)`
The worker loop. Runs on the calling thread until `stop`. `main.cpp` starts it in a `std::jthread`.

#### `add_routes(http::Router &router)`
Registers `/api/health`, `/api/admin/alerts` (GET, POST), `/api/admin/alerts/test` and `/api/network/alert`.

### `include/ansekai/site/legal.hpp` — terms acceptance

#### `kTermsVersion`
`inline constexpr std::string_view` = `"2026-12-29"`. The day the legal pages (terms, privacy, refund) last changed. The pages themselves live in the frontend; only the acceptance is stored here. Every acceptance row keeps the version it took. To make users accept a new text you change this date.

#### `accepted_terms(const nlohmann::json &body)`
Returns true only if the body has a boolean `acceptTerms` that is `true`. Callers: `auth/routes.cpp` (sign up) and `billing/billing.cpp` (two purchase routes).

#### `record_acceptance(database, user_id, email, kind, detail, ip)`
Writes a row in `terms_acceptances`. Callers: sign up (`kind` `"sign_up"`, detail `""`, `"google"`, `"pre-registration"` or `"jam"` for who came in with the code of a game jam) and purchases (`kind` `"purchase"`, detail like `"balance:500"` or `"plan:interval"`).

### `include/ansekai/site/notify.hpp` — notifications for developers

Namespace `ansekai::site::notify`. The top comment: what reaches a developer about its account, by email and in its own Telegram, each event on the channels it picked.

#### Event name constants
`kBalanceLow = "balance_low"`, `kSpendFast = "spend_fast"`, `kTopup = "topup"`, `kRegionsStopped = "regions_stopped"`, `kGameStopped = "game_stopped"`. These are both the JSON keys of the user's settings and the `event` argument of `tell`. Meanings are in the table below.

#### `settings_of(database, user_id)`
Returns the user's settings JSON with defaults filled in.

#### `tell(database, user_id, event, title, text, once = false)`
Send one event on the channels the user picked. `once = true` keeps the same event quiet until `clear` is called.

#### `clear(database, user_id, event)`
Makes the event tellable again.

#### `run_telegram(std::stop_token stop)`
The bot listener, main only.

#### `add_routes(router)`
Account page routes.

### `include/ansekai/site/operations.hpp` — the Operations admin page

Namespace `ansekai::site::operations`: `configure(config)`, `run(stop)` and `add_routes(router)`. The comment says: the main looks at every SDK store (the places the SDKs are published) against the latest release on GitHub, tells the admins of one that stays behind, and asks AWS once a day what EC2 cost. The bodies are in `src/site/operations.cpp`, which is not in this part. `main.cpp` calls `configure` at start, `add_routes`, and runs `run` in a thread.

### `include/ansekai/site/site.hpp` — settings of the server and the rest of the site API

#### `struct Settings`
A copy of the row of `site_settings`, kept in memory so a request never waits for the database to learn it. Fields, in order (all defaults are in the struct):
- `setup_done` (false): the setup wizard finished.
- `language` ("en").
- `is_public` (false): the site is shown to the public. `landing` (false): the landing page is on.
- `sign_in` (true), `sign_up` (true): the doors.
- `admin_path`: the hidden path of the admin side.
- `content` ("{}"): JSON of the landing content.
- `role` ("main"): "main" or "node". A node has no site.
- `network_id`, `network_secret`, `node_name`, `gossip_key`, `region`: network identity of this server. `network_secret` and `gossip_key` are locked in the database (`enc1:`).
- `ticket_public`, `ticket_private` (only the main has the private one): keys for signed tickets. `ticket_private` is locked (`enc1:`).
- `certificate`: JSON signed by the main.
- `member_secret`: only on a node; proves to the main who it is. Locked (`enc1:`).
- `member_private`, `member_public`: the key this server signs gossip and member calls with; the public part is in its certificate. `member_private` is locked (`enc1:`); the rows above are opened by `site::load` with `secrets::open`.
- `scylla_user`, `scylla_password` (""): the login of ScyllaDB typed on the Network page, a node has it from the main. It counts before the one of `.env`. `scylla_password` is locked (`enc1:`).
- `unlimited` (false): everyone has the unlimited plan, nobody pays.
- `pre_registration` (false): a sign up waits for the admin, unless it comes with the code of a game jam.
- `peer_transport` ("tcp"): how members call each other: http, tcp or quic.
- `docs_url`: docs site address; empty hides the link on the landing.
- `heartbeat_url`: an outside service hears this server every minute here.
- `legal` ("{}"): JSON name, address, email, country of who sells; legal pages name it.
- `paddle_environment`: "sandbox" or "production", empty keeps the env file value.
- `payments_enabled` (true), `payments_note`.
- `plan_requests` (false): accounts may ask the admin for a plan by a form.
- `alerts` ("{}"): JSON `email`, `telegramToken`, `telegramChat`, `discordWebhook`. Read by `alerts.cpp` and `notify.cpp`. `telegramToken` and `discordWebhook` are locked inside the JSON (`secrets::seal_alerts`).
- `trials` ("{}"), `prices` ("{}"): JSON for trials and Paddle prices.

#### Functions declared here
- `load(database)`: read settings from the database; runs at start and after every change (`alerts::admin_set` calls it). Body in `site.cpp`.
- `settings()`: returns a `shared_ptr<const Settings>` of the in-memory copy. Cheap, safe from any thread.
- `is_local(request)`: did the request come from this machine; the frontend puts the client address in a header only it can set. Used by `auth/routes.cpp` and `metrics/metrics.cpp`.
- `admin_of(request)`: returns the admin user if the request knows the admin path and is an admin; every admin route in this part starts with it and answers 404 `not_found` when it is empty (a 404 so the hidden path stays hidden). It also returns nothing for an admin without TOTP and for a session that didn't open the admin side yet (`admin_before_second_step` and `admin_before_unlock` do).
- `admin_before_second_step(request)`: the same admin whether or not it has a second step. Only the routes that set the second step up and `/api/admin/state` (which tells the panel to ask for it) use it.
- `set_second_step_required(required)`: turns the second step rule on or off. `main.cpp` calls it with `config.admin_second_step` (default on); the e2e tests turn it off.
- `gate(request)`: answers a request this server does not show; empty means go on. Registered with `router.set_gate`; also called in `storage/routes.cpp`.
- `add_routes(router, config)`: `/api/site`, `/api/setup`, `/api/admin` routes; config must outlive the router.
- `pre_register`, `pre_register_google`, `turned_away`, `close_request`, `pre_registration_state`, `add_pre_registration_routes`: pre-registration (sign up waits for the admin). Bodies in `pre_registrations.cpp`.
- `add_plan_request_routes`: plan request form and admin decisions (`plan_requests.cpp`).
- `add_doc_routes`: defined in `docs.cpp`, described below.
- `add_user_routes`: accounts list, suspend, ban (`users.cpp`).
- `add_observe_routes`: defined in `observe.cpp`.
- `run_status(stop, minute)`: the status thread of the main; every minute counts answering regions, opens and closes outages, calls `count_numbers`, beats the heartbeat. `minute` is shorter in tests (`config.status_minute_seconds`).
- `add_status_routes`: `/api/site/status`.
- `count_numbers(database)`: defined in `numbers.cpp`.
- `add_numbers_routes`: defined in `numbers.cpp`.

### `src/site/legal.cpp` — bodies of the legal helpers

Two functions, described in the header section above. Details:

#### `accepted_terms`
Checks `body.is_object()` first; a body that is an array or string returns false. Uses `find("acceptTerms")`, requires boolean and true. The string `"true"` is not accepted.

#### `record_acceptance`
One `INSERT INTO terms_acceptances (user_id, email, kind, version, detail, ip)`. `user_id` is cast `$1::uuid`; an empty `user_id` is stored as a NULL `db::Value()` (this is used for a pre-registration, where no account exists yet). The version stored is `kTermsVersion`. It throws a database error if the query fails; callers do not catch it here.

### `src/site/observe.cpp` — the admin observation page

One route, `GET /api/admin/observe`, which gives the health of the network as this server sees it.

#### anonymous-namespace `started`
A `steady_clock` time taken at program load; the server `uptime` is now minus this.

#### `count(sql, values = {})`
Runs a query on the thread's database connection (`db::thread_connection()`) and returns the first column of the first row as `int64_t` (`std::stoll`). Assumes the query always returns a row (a `count(*)`).

#### `observe(request)`
Admin only (404 otherwise). Builds JSON:
- `members`: one entry per row of `network_members` (ordered by role, joined_at, name): `name`, `role`, `region`, `self` (name equals this server's `node_name`), `status` and `software` from `gossip::health()` (`"unknown"` and `""` if gossip never heard it), `games` (not deleted games whose `home` is this member). If `homes::call_stats()` has the member, also `calls`: `total`, `failed`, `averageMs`, `inFlight`, `leftAlone`, `lastFailure`.
- `server`: `name`, `role`, `region`, `software` (`network::protocol::software()`), `format` (`protocol::sending()`), `uptime` seconds.
- `games`: `active` (state ready), `pending`, `deleted` (deleted but not purged), `purged`, `held` (stopped by the `ANSEKAI_GAME_STOPPED("g","u")` macro: a game stopped because of its owner's limits), `homeNotTold` (deleted games whose home was not yet told to stop: `NOT home_stopped`).
- `accounts`: `total`, `suspended`, `banned` (status active only if `status_until` is null or in the future).
- `scylla`: `enabled`, `connected`, `lastShared` (`usage::last_shared()`).
Many counts mean many queries per call; the page asks "every few seconds". It runs one `count` per member, so cost grows with network size.

#### `add_observe_routes(router)`
Registers the route as Blocking.

### `src/site/numbers.cpp` — the live numbers of the landing

#### `kMaxMemberNumber = 10'000'000`
A member's answer is clamped to `[0, 10 000 000]` so a lying or broken member cannot take from the others or overflow the sum.

#### `struct Numbers { online, matches }`
What the main heard at the last minute.

#### `numbers_mutex`, `last_numbers`
`std::optional<Numbers>` guarded by the mutex. Empty until `count_numbers` ran once.

#### `count(database, sql)`
Same helper as in observe: first column of first row as integer.

#### `own(database)`
Numbers of this server alone: `realtime::hub().open()` (live clients now) and rooms created in the last day (`rooms` table, `created_at > now() - 1 day`) wherever they ran. Note the rooms query counts the rows in this server's database, not only rooms hosted here.

#### `member_numbers(request)`
Route `GET /api/network/numbers`, for the main to ask a node. Accepts only if this server is a `node` and the request has a valid ticket (`homes::read_ticket`) whose `user` and `game` are both `"-"` (a member-to-member ticket with no user or game). Otherwise 404. Returns `{online, matches}`.

#### `site_numbers(request)`
Route `GET /api/site/numbers`, public. Returns `online` and `matches` (null until the main counted once), `games` (count of games ready and not deleted) and `uptime`: over the last 90 days of `status_days` rows, `(checked - down) / checked`, or null if nothing was checked.

#### `admin_games(request)`
Route `GET /api/admin/games`, admin only: ready games `id`, `name`, ordered by lower name, max 500, so the admin can pick games to show on the landing.

#### `count_numbers(database)` (public)
Main only (called from `status.cpp`, `run_status`). Starts from `own`, then for each `network_members` row with role `node` it skips members gossip does not call `"alive"` (so it never waits on a dead one). It calls `homes::call_member(name, "GET", "/api/network/numbers", ..., ticket("-", "-", name, 60 s))`. A bad answer (not status 200, not an object, missing or non-integer fields) is logged to `std::cerr` as "didn't tell its numbers" and skipped. Good numbers are clamped and added. At the end it stores the total in `last_numbers` under the lock. Note: nodes count their own rooms but the rooms count includes the whole database rows, so an overlap is possible (unclear: whether rooms are replicated to every database).

#### `add_numbers_routes(router)`
Registers the three routes above.

### `include/ansekai/site/hero.hpp` and `src/site/hero.cpp`: the scenes behind the headline of the landing

A scene is a picture and the video that starts on it. Some come with the frontend, an admin adds others with files of their own. This file keeps the list (column `hero` of `site_settings`), the rows of the files (table `hero_files`) and the bytes (bucket `site` of the file store, apart from the files of games, so no plan and no sweep of theirs counts them). Everything is in the namespace `ansekai::site::hero`. The migration is `195_hero_scenes.sql`.

#### Constants
`kSiteBucket` `"site"`, `kMaxVideo` 16 MiB, `kMaxPicture` 2 MiB, `kMaxScenes` 20, `kMaxAlt` 300 (letters), `kMaxFiles` 100 (with the ones no scene has yet), `kPiece` 256 KiB (how much of a file is read at once), `kFileFields` (`wide`, `wideStill`, `tall`, `tallStill`).

#### `struct Stored`, `struct State`, `state()`
`Stored` is what is known of a file: type, size and etag. `State` holds `scenes` (everything the admin saved), `shown` (what a visitor gets) and `files` (the files that a saved scene names). It is a `shared_ptr<const State>` under a mutex, like the settings: readers copy the pointer and never wait for the database.

#### `text_field`, `files_of(scenes)`, `is_built_in(id)`, `is_color(text)`
`files_of` collects the ids of all files that the scenes name. `is_built_in` is true for a name of small letters, 20 at most: that is a scene of the frontend. `is_color` wants `#` and six small hex letters.

#### `video_type(bytes)` and `picture_type(bytes)` (public)
The kind of a file by its first bytes, what the sender claims counts for nothing. A video is an MP4 (a box named `ftyp` with one of twelve known brands) or WebM, a picture is PNG, JPEG or WebP. Anything else gives nothing: QuickTime, HEIC, plain Matroska, SVG, HTML.

#### `read(body, wrong)` (public)
Reads what the admin saves and gives back only the fields it knows. Empty means refused, `wrong` then holds the word for it.

- `order` is `turn` or `random`, `scenes` a list of 20 at most (`too_many_scenes`). Every scene has an `id` that no other one has and a boolean `shown`.
- A scene of the frontend keeps only `id` and `shown`, everything else about it is there.
- An added one has a UUID as its id, `words` (`light` or `dark`), `sky` (a color), `focus` (a whole number from 0 to 100), `alt` with `en` and `tr` (`alt_too_long` above 300 letters, counted as letters and not as bytes, and `alt_missing` when both are empty: who can't see the video hears what it shows) and its files. `wide` and `wideStill` are needed, `tall` and `tallStill` come together or not at all.
- At least one scene is shown (`nothing_shown`). Everything else that is wrong is `invalid_request`.

These values go into a style and a script of the page, that is why each of them is checked and the rest is dropped.

#### `load(database)` (public)
Reads the column and the rows of the files the scenes name into a new `State` and puts it in place. Rows without an etag are left out, their bytes never arrived. One load runs after the other, so a look from before a change never replaces the one from after it. `site::load` calls it, so it runs at start and after every change of the settings, and `admin_save` calls it.

#### `shown()` (public)
The order and the shown scenes, `{}` while the admin changed nothing. `settings_json` in `site.cpp` puts it into `/api/site` as `hero`.

#### `admin_list(request)`
`GET /api/admin/hero`, admin only. `{hero, limits: {video, picture, scenes}}`: everything that was saved, also the hidden scenes.

#### `admin_save(request)`
`POST /api/admin/hero`, admin only. The body goes through `read` (400 with its word). In one transaction, one save at a time (`line_up`): every file has to exist and to be what the scene shows it as, a video or a picture (400 `file_not_found`), then the column is written. After the commit it loads the state and deletes the files that a scene had before and none has now, and those that lie there for more than a day without a scene. What can't be deleted is logged and stays for the next save, the scenes are saved whatever becomes of it. Returns `{hero}`.

#### `forget(database, ids)`
Deletes files: the bytes first, then the row. A file whose bytes can't be deleted keeps its row, so it is tried again.

#### `open_upload(request, size, context)`, `class Upload`
`POST /api/admin/hero/upload?kind=video|picture`, a stream route. Before a byte is read: admin (404), a known kind and a size (400 `invalid_request`), not too large (413 `file_too_large`), fewer than 100 files (403 `too_many_files`), room on the disk (507 `disk_full`).

`Upload` collects the bytes in memory, they are few enough for that, and looks at the whole before anything is kept. `keep()` runs on the thread pool: the kind by the first bytes (400 `invalid_video` or `invalid_picture`), an id from the database, the bucket when it isn't there yet, then the row with an empty etag, then the bytes, then the etag. The row comes first because bytes without one would lie there for good, while a row without bytes goes with a later save. A failed write takes the row back and answers 507 `disk_full` or 500 `storage_failed`. Success is 201 `{id, type, size}`.

#### `open_download(request, size, context)`, `class Download`
`GET /api/site/hero?id=<id>`, a stream route for everybody the gate lets through. Only a file that a saved scene names is known, everything else is 404 `file_not_found`; a file that was only uploaded is nobody's. `If-None-Match` with the same etag gives 304. A `Range` header gets a part with 206, one beyond the end 416 `invalid_range`: Safari plays no video without that. `http::parse_range` reads the header, files of games use it too.

Another file gets another id, so an answer may be kept for a year (`max-age=31536000, immutable`), `public` on a public site and `private` otherwise. The type is the one the server found out, with `X-Content-Type-Options: nosniff`, a `Content-Security-Policy` that allows nothing (`default-src 'none'; sandbox`) and `Cross-Origin-Resource-Policy: same-origin`.

#### `add_routes(router)` (public)
Registers the four routes. `site::add_routes` calls it.

### `src/site/docs.cpp` — docs pages stored in the database

Constants: `kMaxTitle = 120`, `kMaxSection = 60`, `kMaxSlug = 80`, `kMaxBody = 120*1024` bytes, `kMaxDocs = 500`, `kStep = 10` (positions leave gaps so a new document goes between two). Macros: `ANSEKAI_DOC_TIME(column)` makes a SQL `to_char` that prints a column as UTC ISO time `YYYY-MM-DDTHH24:MI:SSZ`; `ANSEKAI_DOC_COLUMNS` is the select list `id, slug, title, section, position, published, updated_at`.

#### `text_field(body, name)`
Returns the string value or `""` if missing or not a string.

#### `valid_slug(slug)`
Non-empty, at most 80, not starting or ending with `-`, no `--`, only `a-z`, `0-9`, `-`. The slug is the address of a page.

#### `summary_json(row)`
Row to JSON: `id, slug, title, section, position (int), published (bool, "t"), updatedAt`.

#### `public_list(request)`
`GET /api/docs`. Published docs ordered by position then title, with `id` and `published` removed. The docs site builds its menu from it.

#### `public_page(request)`
`GET /api/docs/page?slug=...`. One published doc with its `body`; 404 `doc_not_found` otherwise (an unpublished doc is not found).

#### `admin_list(request)`
`GET /api/admin/docs`. All docs, published or not. Admin only.

#### `admin_detail(request)`
`GET /api/admin/doc?id=...`. One doc with `body`. A non-uuid id gives 404 `doc_not_found`.

#### `read_change(request, body, needs_doc)`
Shared start of every POST. Parses the JSON, checks admin (404), checks JSON content type and object body (400 `invalid_request`), and if `needs_doc` checks that `id` is a uuid that exists (404 `doc_not_found`). Returns an optional Response: empty means go on. Note that it parses the body before checking admin, a harmless order.

#### `check_fields(slug, title, section)`
Errors: 400 `invalid_slug`, `invalid_title` (empty or over 120), `invalid_section` (over 60).

#### `admin_create(request)`
`POST /api/admin/docs/create`. Validates, refuses at 500 docs (403 `too_many_docs`), inserts with body `"# <title>\n\n"`, position = max position of the same section, else max of all, else 0, plus 1; then renumbers all docs to `place * 10` using `row_number()` over (position, created_at) so the new one sits right after its section. Returns 201 `{id}`. A duplicate slug (unique violation on the slug) gives 409 `slug_taken`; other database errors are rethrown. The insert and the renumbering are two statements, not in a transaction, so a crash between them leaves positions slightly uneven but harmless.

#### `admin_save(request)`
`POST /api/admin/docs/save`. Needs `id`, `slug`, `title`, `section`, `body`, boolean `published`. Body over 120 KiB gives 413 `body_too_large`; missing or non-boolean `published` gives 400. Updates the row and `updated_at`. 409 on duplicate slug. Changing a slug breaks old links (no redirect).

#### `admin_move(request)`
`POST /api/admin/docs/move` with `direction` `"up"` or `"down"` (else 400 `invalid_direction`). In a `db::Transaction`, loads the whole order, swaps the doc with its neighbour, rewrites all positions as `(place+1)*10`, commits. Because the list is global, a doc moving past a doc of another section just swaps places with it. The code never changes the doc's `section` text, although the comment above the function says a document that crosses into another section "takes its name" (the comment and the code disagree; the code is what runs). At the edges nothing moves. If anything throws before `transaction.commit()`, the `db::Transaction` destructor rolls the whole work back (its header says leaving the scope without commit undoes the work).

#### `admin_delete(request)`
`POST /api/admin/docs/delete`. Deletes the row; no undo.

#### `add_doc_routes(router)`
Registers the eight routes: `GET /api/docs`, `GET /api/docs/page`, `GET /api/admin/docs`, `GET /api/admin/doc`, `POST /api/admin/docs/create|save|move|delete`.

### `src/site/docs_search.cpp` — the search over the docs

With its header `include/ansekai/site/docs_search.hpp`, namespace `ansekai::site::docs`. AI assistants ask the docs through the tools `search_docs` and `read_doc` of [backend-mcp](../backend-mcp/part-1.md#stdvectortool-make_docs_tools), this file finds the answer. It looks at the sections of the pages and not at whole pages: "room tick rate" should lead to the table with the tick rates, not to 14 KB about rooms.

The docs are a few hundred kilobytes, so the index lives in memory and there is no table and no search engine for it. PostgreSQL gives two things that it has anyway: the stems of English words, and the version of every row.

#### `struct Page`, `struct Part`, `struct Passage`, `struct Hit`
`Page`: slug, title, section (its group in the menu) and body. `Part`: one section of a page with its `heading`, the `##` heading `above` it, its `anchor`, `level` (2, 3, or 0 for the start of a page) and where it begins and ends in the body. `Passage`: heading, anchor and Markdown of one heading. `Hit`: a page, a part and a piece of its text; both pointers lead into the index, so whoever has a hit keeps the index.

#### `parts_of(page)` (public)
Splits a page at its `##` and `###` headings. What stands before the first one is a part without a heading. A line inside a code block (three or more backticks or `~`) is never a heading. The anchors are the ones the docs site makes: small letters and digits with single dashes between them, `-1`, `-2` for a heading that comes again, and none for a first `#` heading that says the title. Change them together with `idOf` in `src/lib/markdown.ts` of the docs site.

#### `below(page, heading)` (public)
The passage of a heading: for `##` with its `###` ones, for `###` up to the next heading. Upper and lower case don't matter, `## ` in front of it neither, and its anchor finds it too. Empty when the page has no such heading.

#### `words_of(text)`
Cuts a text into words in small letters, with the place of each:
- A name of code gives itself (`ansekai.mail.send`), its ends (`mail.send`) and each word in it (`ansekai`, `mail`, `send`). `AnsekaiClient` gives `ansekaiclient`, `ansekai` and `client`.
- `player's` gives `player`, `isn't` gives nothing.
- Words over 64 bytes are left out, they are keys and hashes.

#### `stems_of(words)`
One query with `ts_lexize('english_stem', ...)`: "saving" and "saves" become "save", words like "how" and "the" become empty. The dictionary comes with every PostgreSQL.

#### `class Index`
Made once from the pages, only read after it, so all threads share it.
- The constructor takes the pages and a function for the stems (`Stems`), the unit test gives its own. For each word in each part it keeps a weight: 2.5 when it is in the heading, 2 in the title, 1 in the `##` heading above, 0.3 in the group of the menu, and up to 2.2 for the text, where a word that comes often counts more and a long text counts it less (BM25). The start of a page has the title as its heading. Two words behind each other are a term of their own.
- `asked(question)`: the terms of a question and what each counts, by how few parts have it: `log(1 + (N - n + 0.5) / (n + 0.5))`. A word of at least 3 letters also stands for the longer words it begins, for half. Two words that stand side by side in the question and in the text count 0.4 extra. Words like "want" or "please" count a tenth. The first 32 words count.
- `search(question, most)`: adds that up for every part. No word has to be there. The best parts first, at most 3 of one page.
- `piece_of(...)`: the 600 bytes of a part with the most of the words, from the beginning of a line where one is near, with whole letters at both ends.
- `find(slug)` and `pages()`: a page and all of them.

#### `current()` (public)
The index of the published pages. It asks for `id` and `xmin` of the published rows: PostgreSQL gives a row another `xmin` with every write, so a page that was saved, moved, hidden or deleted is seen at once, also when a migration or a person with `psql` did it. When nothing changed the index that is there comes back, else one thread makes a new one (about 40 ms) and the others wait for it.

### `src/site/notify.cpp` — notifications and the Telegram bot

Constants: `kSendSeconds = 10` (curl timeout), `kPollSeconds = 25` (Telegram holds a read this long), `kCodeMinutes = 10` (life of a link code), `kMaxCents = 10 000 000` ($100 000, upper limit for amounts), `kCurvePoints = 5` (start of month, quarters, end).

#### `kDefaults`
A JSON object with every event and its default channels. `balance_low`: email on, telegram on, `cents` 500. `spend_fast`: email, telegram on, `curve` an empty array (empty means "follow the month before"). `topup`: email off, telegram on. `regions_stopped` and `game_stopped`: both on.

#### `api()`
Telegram API base: env `ANSEKAI_TELEGRAM_API` or `https://api.telegram.org` (tests point it to a fake server).

#### `collect(...)`
The curl write callback; appends data to a string.

#### `call_bot(token, method, body, seconds = kSendSeconds)`
POSTs JSON to `<api>/bot<token>/<method>` with libcurl, only http/https protocols, `CURLOPT_NOSIGNAL`. Returns the `result` field of the answer, or JSON null if curl failed, the answer is not JSON, `ok` is not true or there is no `result`. It blocks up to `seconds`. Never throws for network errors.

#### `bot_token(database)`
Reads the `alerts` JSON of `site_settings`, opens it with `secrets::open_alerts` and takes `telegramToken` from it; empty if none. This is the same bot the admin alerts use.

#### `bot_mutex`, `known_token`, `known_name`, `bot_name(token)`
Asks `getMe` once per token and keeps the bot `username` in memory (under the mutex) for the link `https://t.me/<name>`. If `getMe` fails the name stays empty and it asks again next time. Note the mutex is held during the network call.

#### `say(token, chat, text)`
Sends a message with `sendMessage`; ignores failure.

#### `hear(database, token, message)`
Handles one message sent to the bot. Ignores messages that are not objects with `chat` and string `text`. The chat id is the JSON dump of `chat.id`. Cases:
- text starts with `/start ` : takes the rest as code, in one SQL statement deletes the code from `telegram_codes` if not expired, and upserts `user_telegram (user_id, chat_id, username)`. Answers "Linked..." or "That link is old or was used already...". A code is single use.
- text `/stop`: deletes the row of `user_telegram` for this chat; answers whether it was linked.
- anything else: sends an instruction to use the Account page.
Plain `/start` without a code falls in the last case.

#### `merged(stored)`
Starts with `kDefaults` and copies a stored field only when the stored value has the same kind as the default (boolean for boolean, integer for integer, array for array). Unknown events and fields are dropped. This is how stored settings are cleaned.

#### `telegram_state(request)`
`GET /api/account/telegram`. Needs sign in (401 `not_signed_in`). Returns `available` (a bot token is set), `linked`, `username`, `linkedAt`.

#### `telegram_link(request)`
`POST /api/account/telegram/link`. JSON required (400), sign in (401). If there is no token or the bot name cannot be asked: 503 `telegram_unavailable`. Makes `auth::random_token(18)` as code, deletes this user's old codes and expired ones, inserts a new code valid 10 minutes, and returns `{url: "https://t.me/<bot>?start=<code>"}`.

#### `telegram_unlink(request)`
`POST /api/account/telegram/unlink`. Needs a JSON request (400 `invalid_request`) and sign in (401 `not_signed_in`). Deletes the user's link; if there was one and a bot exists, sends the chat a goodbye message. Returns `{}`.

#### `notifications(request)`
`GET /api/account/notifications`. Returns the merged settings under `notifications`.

#### `save_notifications(request)`
`POST /api/account/notifications`. Body `{notifications: {...}}`. Order of checks: JSON and shape (400 `invalid_request`), then sign in (401). `balance_low.cents` present and not an integer gives 400 `invalid_amount` (not silently the default). Then `merged` cleans the input; `cents` must be within `0..kMaxCents` else 400 `invalid_amount`. The `spend_fast.curve` may be empty or exactly 5 integers, each `0..kMaxCents` and not going down; otherwise 400 `invalid_curve`. Saves to `users.notifications` as jsonb and returns the cleaned settings.

#### `settings_of(database, user_id)` (public)
Reads `users.notifications::text`, parses it (a parse failure becomes JSON that `merged` ignores), and returns `merged`. A missing user returns defaults. Used by billing (for the curve and cents).

#### `tell(...)` (public)
If `once`, first tries `INSERT INTO notices_told ... ON CONFLICT DO NOTHING RETURNING`; if nothing came back the event was already told and it returns. Then reads the user's channels for `event` (`settings_of(...)[event]`; an unknown event name gives null JSON and `value()` on null would not work: callers must pass one of the five constants — (the lookup gives a null json and `wanted.value(...)` on a non-object json throws in nlohmann, so the call would throw instead of doing nothing)). Email: `mail::send_to_user(... kNotice, {title, text})`. Telegram: looks up the chat in `user_telegram`, needs a bot token, sends `title + "\n" + text`. The `once` row is written before sending, so a failed send is not retried until `clear`.

#### `clear(database, user_id, event)` (public)
Deletes the `notices_told` row. Billing calls it when the condition ends (balance recovers etc.).

#### `run_telegram(stop)` (public)
Loop until stop. Each round: takes settings; only if setup is done and role is `main` does it use the bot token; calls `getUpdates` with `offset`, a 25 s Telegram timeout (`kPollSeconds`, the curl timeout is 35 s = `kPollSeconds + kSendSeconds`) and `allowed_updates ["message"]`; for each update moves `offset` to `update_id + 1` and calls `hear`. Exceptions are logged to `std::cerr` ("the telegram bot failed") and the loop goes on. If nothing was heard it sleeps 1 s (ten 100 ms steps, so stop reacts fast). The offset is only in memory, so after a restart Telegram may send old unconfirmed updates again (a `/start` code is single-use so that is safe).

#### `add_routes(router)` (public)
Registers: `GET /api/account/telegram`, `POST /api/account/telegram/link`, `POST /api/account/telegram/unlink`, `GET` and `POST /api/account/notifications`.

### `src/site/alerts.cpp` — problems of the servers to the admins

Constants: `kSendEvery = 5 s` (loop step), `kRemindEvery = 30 min`, `kDiskFull = 0.85`, `kSecurityWaits = 7 days` in seconds, `kBackupOld = 50 h` (two nights without a good backup), `kSendAgain = 1 min` (a message no channel took goes again after this), `kNoticeTries = 12`, `kDiskBroken = 0.95` (health fails), `kFailedRequests = 10` (5xx in half a minute), `kSlowRequests = 15`, `kSendSeconds = 10`, `kProblemsOfMember = 20` (open problems of one node), `kNoticesOfMember = 20` (its notices and its new problems in an hour, each).

State (all behind one `mutex`): `events` (queue, max 1000), `raised` (key to title, the keys of this server that hold now, so the same problem goes once), `active` (on the main: every problem of the network, with `told_at`, `told`, `failed`, `over`), `telegram_api`, `check_every` (30 s by default), `folders`, `marker`, `os_updates`, `backup`. `wait_mutex` inside `run` is separate.

#### `struct Event { action, key, title, detail }`
`action` is `raise`, `clear` or `tell`.

#### `struct Active { title, detail, told_at, told, failed, over }`
A problem the main knows of. `told_at` is the last try, also one that failed; `failed` says that no channel took it.

#### `server_name()`
`node_name` or `"this server"`.

#### `collect(...)`
curl write callback.

#### `post_json(url, body)`
POST JSON with libcurl, 10 s timeout. Returns true if curl worked and the status is 2xx. No protocol restriction here (unlike notify's `call_bot`), the URL comes from admin settings that were validated.

#### `channels()`
Parses `settings()->alerts` into an object; `{}` if broken.

#### `send(state, title, detail)`
One message to every channel set. Returns JSON with what each channel answered. Text is `state: title\ndetail\nnodeName`. Email: default on (`set.value("email", true)`), sends `mail::templates::kAlert` to every admin user that has an email; the mail goes to a PostgreSQL queue, so a missing database is caught and logged ("the mail of an alert failed") and `email` is false. Telegram: needs `telegramToken` and `telegramChat`. Discord: `discordWebhook`, body `{content}`. Blocks up to 10 s per channel; it is only called from the worker thread or the test route.

#### `reached(sent)`
`reached`: whether at least one channel took a message, or there is none it could go to.

#### `take(event)`
On the main: `tell` goes out at once as state "Notice", and false comes back when no channel took it. `raise` creates or updates the entry in `active` and sets `over = false`; `clear` marks an existing entry `over`. Takes the lock.

#### `queue(event)`
Adds to `events` unless 1000 are waiting (then the event is dropped silently).

#### `told()`, `main_name()`, `deliver()`
`told` takes the first event out of the queue. `main_name` is the name of the main (`network_members` where role `main`, 2 s at most) as the database told it last: while the database of a node is away the name from before counts, or the node could never say that its database is away.
`deliver` takes a copy of the first event, tells it and only then removes it, so whatever goes wrong on the way, an exception too, loses nothing. On the main the event goes to `take`; a notice no channel took stays for the next rounds, `kNoticeTries` at most, then the ones behind it go on. On a node it POSTs `/api/network/alert` to the main with `rooms::network::call` (5 s); a failure ends the round, order is kept and the next round tries again. Without a main row that is a failure as well. An answer 429 means the main has enough of this server for now: that event is let go and the next one is sent.

#### `remind()`
On the main only. Walks `active`: an `over` problem that was told gives "Resolved" (one never told is erased silently); a problem not told yet, or told 30 min ago, gives "Problem" or "Still a problem". Messages are collected under the lock and sent after it is released (sending blocks). When a channel took one, the problem counts as told and a resolved one is erased; when none did, `failed` is set and the same message goes again after `kSendAgain`.

#### `used_of(folder)`
Share of a disk in use via `filesystem::space`; 0 on error.

#### `database_answers()`
`SELECT 1` with a 2 s limit; false on any exception. Short on purpose: systemd asks `/api/health` and waits only so long.

#### `check_backup(self, now)`
Reads `backup.json`, where `ansekai-backup` writes how it ended (`ok`, `good` = when the last good one was, `message`). Raises `backup` when the last one failed, with the reason and the age of the last good one, or when the last good one is older than `kBackupOld`; clears it otherwise. A file that isn't what `ansekai-backup` writes is raised too: nobody knows then how the last one ended. No file, nothing to tell: a server on a developer's machine has none, `install.sh` makes the first one.

#### `check_copies(self, now)`
Reads `copies.json`, where `ansekai-copies` writes how the locked copies of other servers stand that this one keeps (`at`, and `server`, `newest` and `problem` for each). Raises `copies` with the first three names and their reasons when something is wrong, when nobody asked for `kCopiesOld`, or when the file can't be read. A server that keeps none has no file. The locked copy of this server itself is the field `copy` of `backup.json`: `check_backup` raises `copy` with its reason, apart from `backup`, because the backup on the disk is good all the same.

#### `check(scylla_misses)`
Every 30 s. Raises or clears: `disk <folder>` at 85 %; `security updates` when the file at `os_updates` (JSON `security` count, `since` epoch seconds) says updates wait 7 days or more, or can't be read; `backup` through `check_backup`; `database`; `scylla` (only when `scylla::enabled()`; needs two misses in a row; `scylla_misses` is kept by the caller); `errors` (from `http::take_counts()`: at least 10 failed and at least 5 % of requests; cleared when none failed or under 5 %); `slow` (15 or more over a second). A node returns here. The main also looks at `gossip::health()`: a member `dead` for at least `2 * check_every` (kept in a static `dead_since` map) raises `member <name>`; `alive` clears it; other states (suspect...) leave it as is. `take_counts` resets counters, so only this function should call it.

#### `health(request)`
`GET /api/health`, public, for outside watchers. 200 `{status:"ok"}` or 503 `{status:"failing", failing:[...]}` where the list can contain `database`, `scylla` (enabled but not connected), `disk` (a folder at 95 %).

#### `admin_view()`
The JSON of the admin card: `email` (bool, default true), `telegram` (token set, the token itself is never shown), `telegramChat`, `discord` (webhook set), `problems` (active, not over: title and detail).

#### `admin_get(request)`
`GET /api/admin/alerts`, admin only.

#### `good_webhook(url)`
Regex check: https on discord.com, discordapp.com, ptb. or canary. discord.com at `/api/webhooks/<digits>/<token>`, or `http://127.0.0.1` / `localhost` for tests. This is the guard against the admin settings being used for server-side requests to other hosts.

#### `admin_set(request)`
`POST /api/admin/alerts`, admin only, JSON. Fields that come set the value; left out stays; empty string removes. `email` is a boolean (any non-boolean value that is sent becomes false). `telegramToken` must match `^\d{5,15}:[A-Za-z0-9_\-]{30,60}$`, `telegramChat` must match a number (optional minus, 1 to 20 digits) or `@name` (5 to 32 letters, digits or underscore after the @), webhook must pass `good_webhook`. Errors: 400 `invalid_telegram_token`, `invalid_telegram_chat`, `invalid_discord_webhook`. Writes `site_settings.alerts` and calls `site::load`, returns `admin_view`. Note: fields before a failing field are not saved (nothing is written until all pass).

#### `admin_test(request)`
`POST /api/admin/alerts/test`, sends "Test" to all channels, returns `{sent: {...}}`.

#### `may_alert(member, action, key)`
May this node raise or tell one more thing. A `raise` is fine for a problem that is open already. A new one needs fewer than `kProblemsOfMember` open ones of the node and fewer than `kNoticesOfMember` new ones in the last hour, because a problem that comes and goes is a message each time. A `tell` needs fewer than `kNoticesOfMember` in the last hour, counted apart; a `clear` is always fine. So one node that goes wrong doesn't bury the alerts of the others.

#### `from_member(request)`
`POST /api/network/alert`, for nodes. `rooms::network::caller(request)` must identify a member (signed call) and this server must not be a node; else 404. `action` must be `raise|clear|tell` (400). Calls `take` with key `"<member> <key>"` (so equal keys on different nodes stay separate), title cut at 300 bytes and detail at 1000 with `core::start_of`. The title starts with `<member> says: `, so the admin reads which server the words are from. 429 `too_many_alerts` when `may_alert` says no.

#### `configure(config)` (public)
Collects `config.storage_path` (default `"storage"`) and `config.cache_path` (default `"cache"`) via `weakly_canonical`, deduplicated, into `folders`. `marker` = `<first folder>/.running`. `os_updates` = `config.os_updates_path`, `backup` = `backup.json` in `config.release_state_path`. Env `ANSEKAI_TELEGRAM_API` overrides the Telegram address; env `ANSEKAI_ALERTS_EVERY` (seconds, at least 1) sets `check_every` (for tests). Not thread safe; call before the threads start.

#### `raise`, `clear`, `tell` (public)
See the header. `raise` records `raised[key] = title` and queues only if new or the title changed. `clear` queues only if the key was raised. `tell` always queues. Safe from any thread; they never block on the network.

#### `started()` (public)
If the `.running` marker exists, the last run did not shut down cleanly: queues a `tell` "<server> started again after it stopped without a shutdown". Then writes the marker.

#### `stopping()` (public)
Removes the marker. If the process is killed, the marker stays and the next start tells.

#### `run(stop)` (public)
Loop with `condition_variable_any::wait_for(lock, stop, 5 s, ...)` that ends when stop is requested. The first `check` happens about `min(check_every, 10 s)` after start (so the start settles). Each round: `check` if due, `deliver`, and on the main `remind`. An exception is logged "alerts failed" and the loop goes on.

#### `add_routes(router)` (public)
Registers the five routes.
### `include/ansekai/site/secrets.hpp` and `src/site/secrets.cpp` — secrets locked in the database

The secrets of `site_settings`, the secrets the main keeps for its nodes and the authenticator secrets of admins are kept in the database only locked, with AES-256-GCM, under a key that lives in a file on this server. A copy of the database alone tells nothing. Everything is in the namespace `ansekai::site::secrets`.

Locked values: `network_secret`, `gossip_key`, `ticket_private`, `member_secret`, `member_private`, `scylla_password` (the columns of `kColumns`), `telegramToken` and `discordWebhook` inside the `alerts` JSON, `secret` of `network_members` (on the main, one per node) and `totp_secret` and `totp_pending` of `users`. A locked value is `enc1:` followed by the hex text that `auth::encrypt_text` makes (the nonce comes first). A plain value from before the lock is read as it is and is locked at the next start.

#### `configure(key_path)`
Reads the key file: 64 hex letters. If the file is not there and the path is not empty, it makes one (32 random bytes as hex, `O_CREAT | O_EXCL`, mode 0640), so the first start of a server from before the lock just works; a failed write removes the file again. If there is still no valid key (wrong length, folder that does not allow the file), it logs `no secret key in <path>: ...` and the server keeps its secrets as plain text. The key is kept in memory under a mutex. `main.cpp` calls it with `config.secret_key_path` (env `ANSEKAI_SECRET_KEY_FILE`, default `/etc/ansekai/secret.key`).

#### `seal(value)`
An empty value, a value that already starts with `enc1:`, or no key at all: the value comes back as it is. Otherwise `enc1:` plus `auth::encrypt_text(key, value)`.

#### `open(value)`
A value that does not start with `enc1:` comes back as it is (a plain value from before the lock). Otherwise `auth::decrypt_text`; if that fails (the key file is not the one that locked it, or the value was changed) it logs the problem and returns an empty string.

#### `derived(purpose)`
A key of its own for one purpose: the HMAC-SHA256 of the purpose under the key of this server, as hex. What one of these keys signs or hides says nothing to another. Empty without a key file, whoever needs it then has to refuse its work. Used for the codes of players (`players/codes.cpp`) and for the mail of games (`game_mail/`).

#### `seal_alerts(alerts)` and `open_alerts(alerts)`
Take the JSON text of `alerts`, lock or open its string fields `telegramToken` and `discordWebhook` (`kAlertSecrets`) and give the JSON back. A text that is not a JSON object comes back unchanged.

#### `seal_stored(database)`
First it checks every locked column: one that the key in the file cannot open throws (`"<column> of site_settings is locked with another key ..."`), so the start fails. Without this an unopenable `ticket_private` or `member_private` would read as empty and `network::start` would make a new pair over it, which loses the old key for good. The same goes for the secrets of the nodes and the admins: it tries one locked `network_members.secret` and one locked `users.totp_secret`, and throws (`"the secrets of the nodes or the admins are locked with another key ..."`) when the key can't open it, because a server that can't would refuse its own nodes and its own admin. Then, without a key, it stops. With one it locks each of `network_secret`, `gossip_key`, `ticket_private`, `member_secret` and `member_private` that is still plain and not empty (`seal_column`), every non-empty `network_members.secret` that does not start with `enc1:`, every `users.totp_secret` and `users.totp_pending` that is not NULL and does not start with `enc1:`, and writes `alerts` back if locking changed it. `main.cpp` calls it right after `configure`, before `site::load`.

Who calls what: `main.cpp` (`configure`, `seal_stored`), `site::load` (`open`, `open_alerts`), `alerts.cpp` (`admin_set` writes with `seal_alerts`), `notify.cpp` (reads the bot token through `open_alerts`), `network.cpp` (every write of the network secret, the gossip key, the ticket key, the member key, the member secret and the password of ScyllaDB uses `seal`, so does the INSERT of a node secret into `network_members` in `join`; the `/api/network/key` handler `open`s that secret before `proof_of`), `auth/second_factor.cpp` (`admin_start` writes `totp_pending` with `seal`, `check` opens the secret before `right_step`; confirming copies `totp_pending` into `totp_secret` in SQL, so it stays locked).

Backup: the locked copies for other servers have the key file beside the database, only the key of the owner opens them. Never keep it beside a plain backup, one that leaks with its key gives both. A database copied to another server needs the same key file there, otherwise the secrets open as empty text. `deploy/install.sh` makes the file (see the deploy guide).

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kTermsVersion` | `"2026-12-29"` | Version of the legal pages stored with each acceptance |
| alerts `kSendEvery` | 5 s | Step of the alerts loop (send/deliver) |
| alerts `check_every` | 30 s (env `ANSEKAI_ALERTS_EVERY`) | How often servers look at themselves |
| alerts `kRemindEvery` | 30 min | Repeat of a problem that holds |
| alerts `kDiskFull` | 0.85 | Disk problem raised |
| alerts `kDiskBroken` | 0.95 | `/api/health` fails |
| alerts `kSecurityWaits` | 7 days | Old security updates become a problem |
| alerts `kBackupOld` | 50 h | No good backup for this long is a problem |
| alerts `kCopiesOld` | 6 h | `ansekai-copies` runs every hour, longer than this without it is a problem |
| alerts `kSendAgain` / `kNoticeTries` | 1 min / 12 rounds | A message no channel took goes again; a notice waits this long at most |
| alerts `kFailedRequests` | 10 | 5xx per window (and 5 % of requests) to raise `errors` |
| alerts `kSlowRequests` | 15 | Requests over a second per window |
| alerts queue size | 1000 | Events beyond are dropped |
| alerts title/detail from a node | 300 / 1000 chars | Cut in `from_member` |
| alerts of one node | 20 open problems, 20 new ones and 20 notices in an hour | `may_alert`, more is 429 |
| alerts `kSendSeconds` | 10 s | curl timeout; call to the main is 5 s |
| env `ANSEKAI_TELEGRAM_API` | `https://api.telegram.org` | Telegram address (alerts and notify), for tests |
| notify `kSendSeconds` | 10 s | Bot call timeout |
| notify `kPollSeconds` | 25 s | Long poll of `getUpdates` |
| notify `kCodeMinutes` | 10 | Life of a Telegram link code |
| notify `kMaxCents` | 10 000 000 | Max for amounts and curve points |
| notify `kCurvePoints` | 5 | Points of the spend curve |
| notify default `balance_low.cents` | 500 | $5.00 |
| event `balance_low` | | What was added is down to an amount |
| event `spend_fast` | | The last hour cost more times the hours before |
| event `topup` | | A top-up was paid |
| event `regions_stopped` | | Solo plan: more regions stopped at their amount |
| event `game_stopped` | | Solo plan: the game stopped at its amount |
| docs `kMaxTitle/kMaxSection/kMaxSlug` | 120 / 60 / 80 | Field limits |
| docs `kMaxBody` | 120 KiB | Body of one page |
| docs `kMaxDocs` | 500 | Documents in total |
| docs `kStep` | 10 | Gap between positions |
| docs search `kPieceSize` / `kPieceLead` | 600 / 120 bytes | The piece of a section, and how far before the best word it may begin |
| docs search `kMostOfPage` / `kMaxAsked` | 3 / 32 | Sections of one page in an answer, words of a question that count |
| docs search `kMaxWordSize` / `kMinBeginning` | 64 bytes / 3 letters | The longest word, and the shortest that stands for the ones it begins |
| numbers `kMaxMemberNumber` | 10 000 000 | Clamp of a member's answer |
| numbers ticket life | 60 s | Ticket the main sends to nodes |
| hero `kMaxVideo` / `kMaxPicture` | 16 MiB / 2 MiB | Largest file of a scene |
| hero `kMaxScenes` / `kMaxFiles` | 20 / 100 | Scenes in the list, files with the ones that wait |
| hero `kMaxAlt` | 300 letters | Text of a scene, for each language |
| hero waiting files | 1 day | After that the next save deletes what no scene has |
| `admin_games` limit | 500 | Games listed for the landing |
| `Settings` | see struct | Defaults listed in the file section |

## Things that bite

- Admin routes answer 404, not 403, when you are not the admin: the hidden path must not be guessable. Keep that for any new admin route (`admin_of` first).
- `alerts::raise` dedupes by key and title together. If the title carries a changing number (like the disk percent) every change goes out as a new event, and each is told at once. Keep titles stable if you do not want that.
- `http::take_counts()` resets the counters; only `check()` should call it, or the error and slow alerts go blind.
- The queue drops events after 1000; a node that cannot reach the main for a long time loses the rest silently.
- On a node, `deliver` retries forever without logging. An event leaves the queue only after it was told.
- `raise` on a node prefixes the key with the node's name on the main (`from_member`); a `clear` from the node must use the same key.
- `send` blocks for up to 10 s per channel. Never call it from a request thread; use `raise` or `tell`, which only queue.
- `notify::tell` with `once = true` marks the event as told before sending; a failed send is not retried. You must call `clear` when the condition ends or the user will never hear of it again.
- `notify::tell` must get one of the five event constants; `settings_of(...)[event]` of an unknown name is null (see the unclear note above).
- `settings.alerts` JSON holds the Telegram token and the Discord webhook; in the database they are locked (`enc1:`), `site::load` opens them, so `settings()` holds plain text in memory. `admin_view` hides them, never put the full settings in a response. Any new code that writes `network_secret`, `gossip_key`, `ticket_private`, `member_secret`, `member_private`, `scylla_password`, `alerts`, `network_members.secret`, `users.totp_secret` or `users.totp_pending` must lock the value with `secrets::seal` or `seal_alerts` first.
- The marker file lives in the storage folder; if the storage path changes, a crash is not noticed once, and a clean run on a new path is fine.
- `hero::read` drops every field it doesn't know without a word. A new setting of a scene needs its line there.
- The bytes of a scene are in the file store and not in the database: a copy of the database alone has the list, but no files for it.
- `docs` ids from the client must pass `is_uuid` before reaching PostgreSQL, otherwise a bad cast throws a 500.
- `docs` slug change breaks public links; the docs site has no redirects here.
- The anchors of `docs_search.cpp` are a copy of what the docs site does. When the two differ, the address in an answer opens the page at its top.
- `count_numbers` calls nodes one by one with blocking calls; one slow alive node delays the others and the status thread of the main. A dead node is skipped by gossip health.
- `observe` does one `count(*)` per member plus about a dozen others; do not make the page poll faster.
- `record_acceptance` throws on a database failure; the sign up or purchase that calls it fails with it. That is intended (no purchase without a record), but keep that in mind when you move it.

## How to change it

1. **Add a new alert (a new kind of problem on a server).** In `alerts.cpp`, inside `check()`, add the test and call `alerts::raise("my key", "short stable title", "what to do")` when bad, `alerts::clear("my key")` when fine. A node's alert reaches the main by itself. If it is a one-off happening, call `alerts::tell(title, detail)` from the place where it happens (include `ansekai/site/alerts.hpp`). Add a constant for any threshold at the top of `alerts.cpp`.
2. **Add a new alert channel (for example Slack).** In `alerts.cpp` add a validator next to `good_webhook`, a field in `admin_set`, the sending in `send()` with `post_json`, and the flag in `admin_view()`. The `alerts` JSON in `site_settings` takes new keys without a migration (it is jsonb), but the admin frontend needs a field.
3. **Add a new developer notification event.** In `notify.hpp` add `inline constexpr const char *kMyEvent = "my_event";`. In `notify.cpp` add its defaults to `kDefaults` (channels and any number; remember `merged` only keeps fields that exist in the defaults and have the same type). If it has a number, add its range check in `save_notifications`. Then call `notify::tell(database, user_id, notify::kMyEvent, title, text, once)` from the billing or usage code, and `notify::clear` when the condition ends. The frontend panel needs the new box.
4. **Change the terms.** Edit the legal pages in the frontend, then change `kTermsVersion` in `legal.hpp` to the new date. Old rows keep their old version. (Whether sign up forces a new acceptance is not in this part: unclear.)
5. **Add a setting to a scene of the landing.** Check it in `hero::read` in `hero.cpp` and put it into `kept`; for a new file add its field to `kFileFields` (a name that ends in `Still` is a picture). The database needs nothing, the column is JSON. Then `lib/hero.ts` and `admin-hero.tsx` in the frontend, and a line in `test_hero` of `backend/tests/e2e/website.py`.
6. **Add a new field to the numbers strip or a new admin docs rule.** For numbers: add the value to `Numbers`, to `own()`, to the JSON of `member_numbers` and `site_numbers`, to the validation and sum in `count_numbers` (keep the clamp), all in `numbers.cpp`. Old nodes that do not send the field will be skipped by the current validation (the loop `continue`s), so make the new field optional first. For docs: put limits in the constants at the top of `docs.cpp` and check them in `check_fields` or `admin_save`.
