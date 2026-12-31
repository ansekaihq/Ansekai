# ARCHITECTURE of the `site` module

This page shows how the `site` module is built. For each function and route read the part files: [part 1](../../../guide/en/backend-site/part-1.md) and [part 2](../../../guide/en/backend-site/part-2.md). The index is [`README.md`](../../../guide/en/backend-site/README.md). A Turkish version is [`ARCHITECTURE.tr.md`](ARCHITECTURE.tr.md).

Short words: **Ansekai** is the game backend. **Tsunagi** is its io_uring network engine. **main** is the one server with the site, the admin side and the account database. A **node** is another server of the network with games but no site. A **member** is a main or a node. **gossip** is how members tell each other they are alive. An **admin** is an account with `is_admin`.

## 1. The parts and how they talk

Headers are in `backend/include/ansekai/site/` (`alerts.hpp`, `aws.hpp`, `critical.hpp`, `docs_search.hpp`, `hero.hpp`, `legal.hpp`, `notify.hpp`, `operations.hpp`, `secrets.hpp`, `site.hpp`). Sources are in this folder.

```
                          +----------------------------+
                          |  site.cpp                  |
   every request -------> |  gate, Settings (memory),  | <---- site::load(db)  (called after any write
                          |  admin_of, is_local,       |        to site_settings, from many modules)
                          |  setup wizard, admin       |
                          |  settings/legal/content    |
                          +-------------+--------------+
                                        | settings(), admin_of()  (used by every file below)
   +-----------+-----------+------------+-----------+-----------+-----------+
   |           |           |            |           |           |           |
 alerts.cpp  notify.cpp  status.cpp  numbers.cpp  observe.cpp docs.cpp   operations.cpp
 problems    developer   uptime,     landing      admin      docs       store versions,
 -> admins   events,     incidents   strip        health     pages      AWS costs, servers
   |         Telegram        |           ^                      
   |         bot             +-----------+ count_numbers (called by run_status)
   |             
   +--- operations.cpp calls alerts::raise/clear (store behind)
 hero.cpp: the scenes behind the headline of the landing, with a memory copy of its own that site::load fills;
 their files are in the file store of the storage module.
 docs_search.cpp: the search over the published pages for AI assistants, the tools of mcp.cpp call it; an index in memory,
 made from the table docs when a page changed.
 aws.cpp: signs a call to AWS (Signature Version 4). operations.cpp asks for costs with it, game_mail/ses.cpp sends mails.
 critical.cpp: opens the admin side, and holds a critical request until it brings its code. The router asks it before every handler.
 users.cpp, plan_requests.cpp, pre_registrations.cpp, legal.cpp: admin or sign-up helpers,
 they call auth, billing and mail; legal.cpp only writes one table.
```

Talks to other modules:

- `auth`: `request_user` (inside `admin_of`), `create_admin`, `send_code`, `random_token`, `verify_password`, `google_user`, `set_everyone_unlimited`, `hmac_sha256_hex`, `encrypt_text` and `decrypt_text` (only `secrets.cpp` calls these two).
- `storage`: `store()` and `has_room` for the files of the scenes, in the bucket `site`.
- `billing`: `give_plan`, `cancel_plan`, `kMaxGiftMonths`; billing calls back `notify::tell/clear/settings_of`, `legal`, `alerts`.
- `network` and `rooms::network`: `gossip::health()`, `homes::call_member`, `homes::read_ticket`, `homes::call_stats`, `homes::games_differ`, `homes::misdirected`, `homes::push_user`, `regions`, `caller`, `call`, `create`, `setup_node`, `peers::set_transport`, `protocol::*`.
- `game_mail`: `ses.cpp` calls `aws::signed_headers` for its calls to Amazon SES.
- `mail`: `send_to_user` and templates (`kAlert`, `kNotice`, `kPlanRequested`, `kPlanRequestRejected`, `kPreRegistered`, `kPreApproved`, `kPreRejected`, `kAccountHeld`, `kAccountReleased`).
- `mcp`: calls `docs::current()`, `Index::search`, `Index::find`, `docs::below` and `docs::parts_of` for `search_docs` and `read_doc`.
- `db`: `thread_connection`, `Transaction`. `scylla`/`usage`: only read in `observe.cpp`.
- `http`: `Router`, `set_gate`, `limits::Limiter`, `take_counts`, `from_frontend`, `parse_range`, stream routes (`Exchange`).
- `games`, `loops`, `players`: `enforce_game_limit`, `apply_plan`, `stop_games_of`, `follow_hold`.
- Outside, with libcurl: Telegram, Discord webhook, heartbeat URL, GitHub, npm, Godot stores, AWS Cost Explorer.

## 2. Main data flows

### 2.1 A request through the gate

```
request
  |
  v
gate() -- /metrics ---------------------------------------> let go
  | -- cookie + foreign Origin on a changing method -------> 403 foreign_origin
  | -- /api/game with two game names ----------------------> 400 game_mismatch
  | -- not game/network/local//api/site: limited() ---------> 429-style + Retry-After
  | -- member call with unreadable protocol ---------------> 426
  | -- node: only game, network, ticketed panel, /api/site,
  |      /api/mail/choices, /api/mail/tester --------------> else 404
  | -- game homed elsewhere -------------------------------> misdirected answer
  | -- public set-up site / local / /api/site -------------> let go
  | -- else 404 (or let go for game/network paths and the two /api/mail/ links)
  v
router -> critical::guard() (2.8) -> handler -> (admin) admin_of(): header X-Ansekai-Admin == admin_path (constant time)
                                         + signed-in + is_admin + second step + sessions.admin_until   else 404 not_found
```

### 2.2 Alerts

```
any thread: alerts::raise/clear/tell  -> events queue (max 1000, in memory)
                    |
alerts::run thread, every 5 s
   check()   each 30 s: disk, os updates, backup, copies of others, database, scylla, 5xx, slow, dead members (main)
   deliver():  main -> take(event)       node -> POST /api/network/alert to the main
                                                 (an event leaves the queue once it was told)
   remind():   main only  "Problem" / "Still a problem" (30 min) / "Resolved"
   send():     e-mail to every admin + Telegram + Discord
```

### 2.3 Developer notifications and the Telegram bot

```
billing -> notify::tell(db,user,event,title,text,once)
             once? INSERT notices_told ... ON CONFLICT DO NOTHING (no row back = already told)
             settings_of(user) -> channels -> mail::send_to_user  and/or  Telegram sendMessage

panel -> POST /account/telegram/link -> code (10 min) in telegram_codes -> https://t.me/<bot>?start=<code>
user taps -> Telegram -> getUpdates (run_telegram) -> hear() -> user_telegram row, code deleted
```

### 2.4 Numbers and status (main, every minute)

```
run_status loop (60 s)            check(): count_gap if silent > 3 min; per region:
   check()  ---------------------->    status_days +1 checked (+1 down), incidents open/close
   count_numbers() --> own() + GET /api/network/numbers on every "alive" node (ticket 60 s)
   beat(heartbeat_url)                 -> last_numbers (mutex)
landing  --> GET /api/site/numbers, GET /api/site/status (public)
```

### 2.5 Operations (main)

```
operations::run (tick 30 s)
  every 6 h : check_stores: GitHub latest release + each store API -> store_listings
                            -> alerts::raise/clear("store <id>")
  every 24 h: check_costs : AWS Cost Explorer (signed by aws.cpp) -> aws_costs, site_settings
admin buttons: POST routes edit rows and return overview(); "check" runs both on demand
```

### 2.6 Sign-up waiting list and plan requests

```
sign up (pre_registration on) -> pre_register -> pre_registrations(pending) + mail
  with the code of a game jam -> users row at once, not for one the admin turned_away; close_request -> a pending request is approved
admin decide approve -> users row (or auth::google_user) -> approved + mail
user asks plan -> plan_requests(pending, one per user) + mail to admins
admin decide approve -> billing::give_plan -> approved
```

### 2.7 The scenes behind the headline of the landing

```
POST /api/admin/hero/upload  -> checks before the first byte -> Upload (memory) -> kind by the first bytes
                                -> hero_files row (etag empty) -> bytes into bucket "site" -> etag -> id
POST /api/admin/hero         -> read(): only known fields, each checked -> transaction, one save at a time:
                                every file is there -> site_settings.hero -> commit -> load() -> forget() what no scene has
GET /api/site                -> "hero": order + shown scenes, {} while nothing was saved
GET /api/site/hero?id=       -> only files a saved scene names, whole or a range, kept by a browser for a year
```

### 2.8 Opening the admin side, and critical actions

```
GET  /api/admin/state        closed: {locked, needs, email masked, language, adminPath} and nothing else
                             open: the settings, every living plan, and gate: does this server ask for the codes
POST /api/admin/unlock       password + code of the app (second_factor::ask), neither within 10 min of a sign in with both
                               -> open_ticket("unlock"): row in admin_confirms, mail admin_code -> {ticket}
POST /api/admin/unlock/code  take_ticket -> sessions.admin_until = now() + 8 h.  No email: the first step opens it
POST /api/admin/lock         admin_until and admin_ready_at of this session are gone

a request of the panel -> guard(): kTable says Plain -> handler
                                   Critical, or Sometimes and its asks() says yes:
   without X-Ansekai-Confirm -> words_of(): 403 confirm_required + words, or the error of the action (like doc_not_found)
   POST /api/admin/confirm {path, body, password, second}
        words -> room for a mail? (5 in 10 min) -> password + app -> open_ticket("action") -> {ticket, words}
   the same request with X-Ansekai-Confirm: <ticket>.<code>
        take_ticket: a try (committed) -> account, session, access_epoch -> digest -> code -> used_at
                     used before by this very request of this session: 409 confirm_done, it doesn't run twice
        settings, setup: words_of() once more, other ones than in the mail: 409 confirm_changed
        -> handler -> below 300: mail admin_done to every admin
```

The digest is SHA-256 over the ticket, the method, the path, the query, the account, the session and the body as `nlohmann::json` writes it (keys in order), so the panel sends the same values and not the same bytes. An empty body and `{}` are the same.

### A question to the docs

```
search_docs (mcp.cpp)
  docs::current()
     SELECT id, xmin of the published pages -- the same as last time --> the index that is there
        else: read the pages again --> Index(pages, stems_of)
                 parts_of(page): split at ## and ###, never inside a code block, with the anchors of the docs site
                 words_of(text): words, names of code whole and by their parts, stems from PostgreSQL
                 a weight for each word in each part: heading 2.5, title 2, the ## above 1, text up to 2.2 by how often it comes
  index->search(question, 8)
     the stems of its words, words that say nothing fall out
     each word: how rare it is x its weight, half for a longer word it begins, two words side by side count extra
     best parts first, at most 3 of one page, each with a piece of 600 bytes around the best place
```

## 3. State and where it lives

| State | Where | Notes |
|---|---|---|
| Site settings | table `site_settings` (one row) and `current` (`shared_ptr<const Settings>`, mutex) | refresh with `site::load` |
| Secret key | file `secret_key_path` (default `/etc/ansekai/secret.key`, 64 hex letters), read once by `secrets::configure` | made by `install.sh`; never keep it beside a plain backup of the database, a backup that leaks with its key gives both; in a locked copy they lie together |
| Alert queue `events`, `raised`, `active` | memory in `alerts.cpp`, one mutex | lost on restart; a problem that still holds is raised again by `check` |
| Crash marker | file `<storage folder>/.running` | written by `started`, removed by `stopping` |
| Telegram offset, bot name | memory in `notify.cpp` | `bot_mutex` guards the name |
| Notifications of a user | `users.notifications` (jsonb), `notices_told`, `user_telegram`, `telegram_codes` | |
| Terms acceptance | `terms_acceptances` | version `kTermsVersion` |
| Docs | table `docs` (rows with slug, section, position, published, body) | |
| Index of the docs | `made` in `docs_search.cpp` (`shared_ptr<const Index>` and the version of its pages) | made on the first question and again when a page changed, whoever changed it: PostgreSQL gives a row another `xmin` with every write |
| Scenes of the landing | `site_settings.hero` (jsonb), table `hero_files`, bytes in the bucket `site` of the file store; `current` in `hero.cpp` (`shared_ptr<const State>`, mutex) | refresh with `site::load` or `hero::load` |
| Numbers | `last_numbers` (memory, mutex); reads `rooms`, `games`, `status_days` | |
| Status | `status_days`, `incidents`, `site_settings.status_checked_at`; `down_for` map in memory | |
| Operations | `store_listings`, `aws_costs`, `servers`, `site_settings.aws_costs_*` | |
| Waiting list, plan requests | `pre_registrations`, `plan_requests` | |
| Accounts | `users`, `sessions`, `account_revision` | |
| The open admin side | `sessions.admin_until`, `sessions.admin_ready_at` | of one session, `auth/accounts.cpp` writes them |
| Tickets of the admin side | `admin_confirms` | only hashes and the words; a used one stays until it runs out: its mail counts, and the same request learns from it that it was sent before |
| Words of other modules | `described` in `critical.cpp` (memory) | filled by `critical::describe` before the server runs, only read after it |

(unclear: the exact table names of docs and some columns were taken from part files; check the migrations in `backend/migrations` before you rely on a name.)

## 4. Threads and locks

Four `std::jthread`s are started by `main.cpp`:

- `alerts::run`: waits on a `condition_variable_any` with the stop token, 5 s step.
- `notify::run_telegram`: long polling, 25 s Telegram wait, 35 s curl timeout; sleeps 1 s (ten 100 ms steps) when quiet.
- `site::run_status`: one lap per `minute` (60 s). It also calls `count_numbers`.
- `operations::run`: tick `min(30 s, every)`; only on the main.

Request handlers run on the HTTP workers; `RouteMode::Blocking` handlers may use the database and curl.

Locks:

| Lock | Guards | Rule |
|---|---|---|
| `mutex`/`current` in `site.cpp` | the settings pointer | copy the pointer, never hold the lock while you work |
| `mutex`/`current` in `hero.cpp` | the scenes and what is known of their files | copy the pointer, like the settings |
| `loading` in `hero.cpp` | `hero::load` | one load after the other, so a look from before a change never replaces the one from after it |
| `reading` in `docs_search.cpp` | the pointer to the index and its version | copy both, never search under it |
| `making` in `docs_search.cpp` | making the index | one thread makes it, the others that need it wait and find it made; it is held during a query |
| `mutex` in `alerts.cpp` | `events`, `raised`, `active`, settings of the module | `send` runs after the lock is released (it blocks up to 10 s per channel) |
| `numbers_mutex` | `last_numbers` | short |
| `bot_mutex` | bot name cache | held during the `getMe` call (a blocking network call under a lock) |
| `checking` in `operations.cpp` | `check_stores` and `check_costs` | stops the loop and the "check now" button from running together |
| `line_up("hero scenes")` | saving the scenes | a lock in PostgreSQL, held until the transaction ends |
| `db::Transaction` | setup, docs move, saving the scenes, `check_costs` | no commit means rollback in its destructor |

`alerts::raise/clear/tell` never block on the network; they only queue. `http::take_counts()` resets counters, so only `check()` may call it.

## 5. How it fails and recovers

- **Database down**: `database_answers()` (2 s) fails, `database` alert is raised, `/api/health` answers 503. `record_acceptance` throws, so sign up or purchase fails (intended).
- **Node cannot reach main**: the events stay in the queue and `deliver` retries every round forever, silently. The name of the main is kept in memory, so a node whose database is away still tells it that. After 1000 queued events new ones are dropped.
- **Crash**: the marker file is left; the next `started()` queues a "started again" notice.
- **Alerts memory**: a restart forgets `raised` and `active`; still-true problems are raised again by `check`.
- **Telegram**: network errors give null from `call_bot`; the loop logs ("the telegram bot failed") and goes on. A restart may re-deliver old updates; link codes are single use.
- **Status**: a restart gap longer than 3 minutes is counted as down (`count_gap`) with a `stopped` incident. `down_for` is lost at restart but the open incident row is reused.
- **Operations**: errors are caught and printed so the loop lives. A failed AWS ask still sets `aws_costs_checked_at` (no retry for one interval; the button can retry after one hour).
- **Two-step writes** (pre-registration approve, plan request approve, doc create plus renumber) are not in one visible transaction; a crash between them can leave a half result (account made but request `pending`, uneven positions).
- **A scene of the landing**: an upload that breaks off leaves nothing, or a row without an etag that nobody is served and a later save deletes. The bytes of an old file go before its row, so what couldn't be deleted is tried again. A problem with old files never undoes a save.
- **Setup code**: with `ANSEKAI_SETUP_TOKEN` set, `POST /api/setup` answers 403 `wrong_setup_token` without it. It is in `/etc/ansekai/ansekai.env`, `install.sh` shows it.
- **Setup race**: `UPDATE ... WHERE setup_done = false RETURNING` lets only one setup win.
- **Secret key missing**: the server keeps the secrets (below) as plain text and logs it; with a key it locks them at the next start (`secrets::seal_stored`). **Wrong key** (a database copied to another server without its key file): `secrets::seal_stored` throws and the server does not start until the right key file is back. An empty secret would otherwise make the start replace the ticket or member key for good. The secrets of the nodes (`network_members.secret`) and of the admins (`users.totp_secret`) are tried the same way.

## 6. Security boundaries

What it trusts:

- The frontend, only when `http::from_frontend` proves it with a secret; this makes `is_local` and the client address believable.
- Signed member calls: `rooms::network::caller(request)` for `/api/network/alert` (the title says which node speaks, 20 open problems, 20 new ones and 20 notices in an hour for each), `homes::read_ticket` (user `"-"`, game `"-"`) for `/api/network/numbers`.

What it checks:

- Admin routes: `admin_of` first, answer 404. The header is compared with `CRYPTO_memcmp`.  An admin without a second step gets nothing from `admin_of` (so 404 everywhere) until it sets one up; only `/api/admin/state` and the second-factor routes use `admin_before_second_step`, so the panel can ask for the setup. `set_second_step_required` (from `config.admin_second_step`, default on) turns the rule off, and the unlock and the codes of critical actions with it, the e2e tests do.
- The open admin side: `admin_of` also wants `sessions.admin_until` in the future. `admin_before_unlock` is the same check without it, only the state, the unlock and the lock use it.
- Critical actions: `kTable` in `critical.cpp` has every POST route below `/api/admin/`. `check_routes` ends the start for one that isn't there, that runs on the network thread, or that is critical and streams its body or has no words. The guard answers 404 to a closed session itself: the handler asks again a moment later, and a session that opened in between would pass.
- The words of an action: made on the server from the database, texts of the request go through `in_quotes` (one line, 200 letters, no quotes, no signs that turn text around). Passwords, tokens and webhooks never stand in them.
- Cross-site: a session cookie with a foreign `Origin` on a changing method gives 403.
- Flood: per IP limit (`site_limit`, stricter `auth_limit` on `kAuthPaths`).
- Private site and nodes: 404 for anything not allowed, so nothing shows.
- Files of the scenes: only an admin sends them, the size is checked before and while they arrive, and the server finds out the kind from the first bytes: MP4, WebM, PNG, JPEG or WebP, nothing a browser would run. They are served with `nosniff`, a `Content-Security-Policy` that allows nothing and for the own site only, and not before a saved scene names them.
- Fields of the scenes go into a style and a script of the landing: ids are UUIDs or names of small letters, the color is `#` and six hex letters, the focus a number, unknown fields are dropped.
- Input: JSON content type and object shape, lengths (docs, incident, plan request, hold reason), enum values, `is_uuid` before any uuid cast, regexes for Telegram token, chat and Discord webhook (`good_webhook` stops server-side requests to other hosts), `web_address` for docs and heartbeat URLs, `github_repo`/`version_api` for store URLs (https only, known hosts).
- Numbers from a member are clamped to `kMaxMemberNumber`.
- Secrets: `network_secret`, `gossip_key`, `ticket_private`, `member_secret`, `member_private`, `scylla_password` and the `telegramToken` and `discordWebhook` inside `site_settings.alerts` are locked in the database with AES-256-GCM (`secrets.cpp`, values start with `enc1:`). The same lock covers two columns outside `site_settings`: `network_members.secret` (the secret the main keeps for each node, written by `network.cpp`) and `users.totp_secret` and `users.totp_pending` (the authenticator secret of an admin, written by `auth/second_factor.cpp`). The start checks the six `site_settings` columns, and one secret of a node and one of an admin, for a wrong key. The key is in a file on the server (`secret_key_path`, `ANSEKAI_SECRET_KEY_FILE`), so a copy of the database alone tells nothing. `site::load`, the Telegram reader, the network key route and the second step open them (`secrets::open`, `open_alerts`); every writer locks them first (`seal`, `seal_alerts`). Values from before the lock are read as they are and locked at the next start (`seal_stored`, all the columns above). Responses only show booleans. Settings JSON for the public never has secrets. `secrets::derived` makes a key for one purpose from the same file (codes of players, mail of games), so what one of them signs says nothing to another.
- Pre-registration: only someone who knows the password learns the state (`pre_registration_state`).
- Setup needs a local request and is single use.
- Behaviour notes: `users::list` search treats `%` and `_` as wildcards; a bad `role` in set up gives `invalid_region`.

## 7. Performance limits

- `observe` does one `count` per member plus about a dozen other queries per call; do not poll fast.
- `count_numbers` calls alive nodes one by one with blocking calls; one slow node delays the status thread.
- `check_stores` calls GitHub once per repo and each store, one by one, 20 s timeout each.
- `admin_settings` with a changed `unlimited` loops over every user (revision, game limit, loops).
- A file of a scene has 16 MiB (video) or 2 MiB (picture) at most and is held in memory while it arrives, 100 files in all. A visitor gets it in pieces of 256 KiB; the scenes themselves come from memory.
- The index of the docs takes about 40 ms for 40 pages with 240 KB and a few megabytes, a question well below a millisecond. Every question asks the database for the ids of the pages and for the stems of its words.
- Alert queue max 1000; docs max 500 pages of 120 KiB; users per page 50; plan and pre-registration pages 50.
- Flood limit defaults 3000 per minute per IP (site) and 30 (auth paths).

## 8. How it is tested

`backend/tests/docs_search_test.cpp` tests the search over the docs without a database: the parts and anchors of a page, code blocks, one heading, questions, names of code, the beginning of a word and the pieces. The rest is tested end to end, with Python tests in `backend/tests/e2e/`:

- `website.py`: `test_setup`, `test_site`, `test_hero` (who may send, what is no video or picture, every field, ranges, a private site, what is deleted), `test_docs`, `test_status`, `test_pre_registration` (also covers plan requests), `test_numbers`.
- `oauth.py` `test_docs_mcp`: the search with the real pages and the stems of PostgreSQL, over `/mcp/docs`.
- `admin_gate.py`, on servers of its own that ask for everything: `test_admin_unlock`, `test_admin_confirm`, `test_admin_guesses`, `test_admin_lost_things` (no email, no mails with `--admin-code`, no phone), `test_admin_table` (every critical route of `kTable`, read from the source, waits for its code and names its thing in both languages), `test_every_mail`. `backend/tests/critical_test.cpp` tests `check_routes` and `in_quotes`.
- `alerts.py`: `test_alerts`, `test_database_alert`, `test_watchdog`, `test_telegram` (a fake Telegram and Discord receiver; env `ANSEKAI_TELEGRAM_API`, `ANSEKAI_ALERTS_EVERY`).
- `operations.py`: `test_operations` with `FakeOutside` (env `ANSEKAI_OPERATIONS_URL`).
- `network.py`: member side (gossip, numbers, alerts from nodes); `billing.py`, `oauth.py`, `native.py`, `faults.py` touch the gate and settings. Entry point: `__main__.py`.
- `ANSEKAI_STATUS_MINUTE` makes the status loop fast in tests.
- `backend/tests/auth_test.cpp` `secrets_lock_and_open` tests the AES-256-GCM part (`encrypt_text`, `decrypt_text`). `security.py` `test_secrets_locked` checks that `network_secret`, `gossip_key`, `ticket_private`, `member_private` and every `network_members.secret` start with `enc1:` in the database while the network tests still work; `test_second_factor` checks the same for `users.totp_secret`. The e2e server runs with `ANSEKAI_SECRET_KEY_FILE` in a temp folder and `ANSEKAI_ADMIN_SECOND_STEP=false`.

## 9. How to add or change

1. **A new alert**: in `alerts.cpp` `check()`, add the test with a constant threshold; call `raise(key, stable title, detail)` or `clear(key)`. One-off events: `alerts::tell`. Keep the title stable.
2. **A new alert channel**: validator beside `good_webhook`, field in `admin_set`, send in `send()` with `post_json`, flag in `admin_view()`.
3. **A new developer event**: add a constant in `notify.hpp`, defaults in `kDefaults`, a range check in `save_notifications` if it has a number, call `tell` and `clear` from the caller, add the box in the frontend.
4. **A new admin route**: handler in the right file, start with `admin_of` and 404, parse JSON, register in the `add_*_routes` function with `RouteMode::Blocking`. Only a route that sets up the second step uses `admin_before_second_step` instead. A POST route also needs a line in `kTable` of `critical.cpp`, the server doesn't start without it: Critical when it takes something away from people, moves money, opens a way in or closes a way to notice one, and then a function for its words in both languages. A module that knows its things better gives the words with `critical::describe` in its `add_routes`. Add a body for it to `walk_bodies` in `admin_gate.py`.
5. **A new site setting**: new migration (never edit an old one), field in `Settings`, end of the SELECT in `site::load`, `settings_json`, `admin_settings`; then a CHANGELOG line under Unreleased.
6. **A new game-style route**: add its prefix to `kGamePaths` in `site.cpp`.
7. **A new store kind**: `version_api`, `store_version`, `store_name`, allowed kinds in `save_listing` (and a migration if the column has a CHECK).
8. **Change terms**: change the legal pages in the frontend and `kTermsVersion`.
9. **Status speed**: `kDownToOpen`, `kGapToCount`, `ANSEKAI_STATUS_MINUTE`.
10. **A new setting of a scene of the landing**: `hero::read` in `hero.cpp`, `lib/hero.ts` and `admin-hero.tsx` in the frontend, `test_hero`. No migration, the column is JSON.
11. After any change to `site_settings`: call `site::load(database)`.
12. **How the docs are searched**: the weights are constants at the top of `docs_search.cpp`. Try a change with real questions, `test_docs_mcp` has a list of them. The anchors have to stay the ones `idOf` of the docs site makes (`src/lib/markdown.ts` there).
