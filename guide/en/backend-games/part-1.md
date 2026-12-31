# backend-games — part 1: games, modules, limits and the /api/game routes

## What this part is

Ansekai is a backend for game developers. Tsunagi is its io_uring network engine. Kura is its object store (files). Kumi is its visual/Luau scripting. A **game** is one project of a developer inside Ansekai. It has players, saved data, rooms, files, plugins (scripts that run on the server) and loops (scripts that run on a timer). The developer who owns the game is called the **owner** (a row in the `users` table). The owner works in the web panel, and the panel talks to the backend through the HTTP routes in this part.

This module (`backend-games`) does four things. First, it creates, lists, locks and deletes games, and it applies the *game limit* of the owner's plan. Second, it stores the settings of each game **module** (auth, data, realtime, plugins, storage, cache, content; each is one feature area with its own connection settings). Third, it exposes these as HTTP routes under `/api/games`, `/api/game/...` and `/api/plan`. Fourth, it gives other modules small helpers such as the `ANSEKAI_GAME_STOPPED` SQL macro and `plugin_key`.

Words used below. **main** is the central server that holds the account database. A **node** is any server in the fleet. The **home** of a game is the one node that runs it, chosen once at creation by region and kept for life. A game on a node other than the one handling the request is **remote**. A **plan** is the pricing level of an account (it has a game limit and a storage limit). **Locked** means the game is over the plan's game limit: it is stopped and its settings can't change. **Held** (a hold) means the whole account is suspended or limited.

## How it works from start to finish

```
Panel (browser)
   |  POST /api/games {name, region}
   v
routes.cpp  create()
   |-- clean_name, homes::place (pick the home node)
   |-- Transaction
   |      games.cpp create_game():  lock the user row, count games, INSERT
   |      UPDATE games SET home, region, state
   |-- commit
   |-- if remote: homes::open_remote (it writes the game on the home; if it fails, the state stays "pending")
   +-- mail "game created"

Panel changes a module setting
   POST /api/game/module -> change_module() -> validators in modules.cpp
        -> set_module() -> INSERT ... ON CONFLICT UPDATE into game_modules

Plan changes
   POST /api/plan -> set_plan() -> change_plan() (checks game count and data size)
        -> loops::apply_plan, billing::refresh_limits, homes::push_user, mail
   (game limit then enforced by enforce_game_limit: from billing.cpp and site.cpp too)
```

Every route handler follows the same pattern: parse JSON, check `is_json`, find the signed-in user with `auth::request_user`, validate each field, call a function in `games.cpp` or `modules.cpp`, and answer with JSON. Errors are `error_response(status, "code")`. Every query goes through `db::thread_connection()`, the database connection of the current worker thread. All routes are registered with `RouteMode::Blocking`, meaning they may block the thread on the database (so they run off the network loop).

Ownership rule: every function in `modules.cpp` that changes something takes `owner_id` and refuses (returns false or nullopt) if that account does not own a non-deleted game with that id. A game of someone else and a missing game give the same answer, so nobody can probe ids.

## Files

### `Ansekai/backend/include/ansekai/games/games.hpp` — header of the game life cycle

Declares the `Game` struct, two result enums and the functions of `games.cpp` and `limit.cpp`. It includes only the database header and standard types.

#### `ANSEKAI_GAME_STOPPED(game, user)` (macro)
Builds an SQL text. The two arguments are the *aliases* of the `games` and `users` tables in the query. It expands to: the game is deleted, or locked, or its account status is not `active` and the hold has no end (`status_until IS NULL`) or the end is still in the future. A hold whose time passed counts as active again. Used by `players/players.cpp` (the access query and the guest cleanup), `loops/loops.cpp` (which loops may run), `site/observe.cpp` (count of held games). Example: `"... WHERE NOT " ANSEKAI_GAME_STOPPED("g", "u")`. It is string-literal concatenation, so the arguments must be literals.

#### `struct Game`
One game as the list shows it. Fields: `id`, `name`, `created_at` (ISO 8601 UTC), `home` (name of the node that holds it for life), `region`, `state` (`pending` until the home of a game on another server also wrote it, then `ready`), `locked` (over the plan's game limit), `jam` (the name of the game jam whose place it is in, empty for a game of the plan).

#### `enum class CreateGame { Done, NameTaken, LimitReached, UnknownJam, JamPlaceTaken }`
Result of `create_game`. The last two only come with the name of a jam: the account isn't in it or it is over, or another game is in its place.

#### `enum class ChangePlan { Done, UnknownPlan, TooManyGames, TooMuchData }`
Result of `change_plan`. `UnknownPlan`: there is no such plan, or the admin deleted it a moment ago. `TooManyGames`: the account has more games than the new plan allows, those of its jams aren't counted. `TooMuchData`: the saved values are bigger than the new plan's storage.

#### `list_games`, `create_game`, `purge_game`, `apply_game_limit`, `enforce_game_limit`, `refuse_stopped`, `change_plan`
Declarations, explained under `games.cpp` and `limit.cpp`.

### `Ansekai/backend/include/ansekai/games/modules.hpp` — header of module settings

#### `struct ModuleConfig`
The settings of one module of one game. `mode` (connection mode: http, websocket, webtransport, tcp, udp), `delivery` (delivery guarantee), `encryption`, `key_exchange`, `limits` (JSON text of rate-limit rules and IP lists), `settings` (JSON text, what only this module has), `sdk_access` (default true), `exclusive` (true when "Only this connection answers" is active now), `exclusive_from` (when that starts, empty when off), `browser_modes` (what a browser tries instead of TCP or UDP; default `webtransport` then `websocket`).

#### `struct GameDetail`
Everything the panel shows about a game: `id`, `name`, `created_at`, `api_key`, one `ModuleConfig` each for `auth`, `data`, `realtime`, `plugins`, `storage`, `cache`, `content`; `token_type`, `token_days`, `token_public_key` (hex); `email_password` (bool), `sdks`, `guest` (players may start without an account), `guest_days` (guests not seen this long are deleted, 0 keeps them), `google` (bool) and `google_clients` (Google OAuth client ids whose tokens count).

#### Function declarations
`known_module`, `http_only`, `plugin_key`, `module_in_game`, `find_module`, `known_mode`, `allowed_mode`, `allowed_delivery`, `known_encryption`, `known_key_exchange`, `browser_modes_of`, `known_auth_method`, `find_game`, `set_module`, `set_module_limits`, `set_token_settings`, `set_guest_days`, `count_idle_guests`, `known_sdk`, `engine_sdk`, `set_sdks`, `set_module_settings`, `set_google_clients`, `set_auth_method`. Details under `modules.cpp`. `set_module` has a default `browser_modes = {}`, which means "keep the current ones". `set_google_clients` documents that the caller must check the ids because they go into an array as they are.

### `Ansekai/backend/include/ansekai/games/routes.hpp` — header of the HTTP routes

#### `add_routes(http::Router &)`
Registers the routes. Called once from `main.cpp` at start-up.

#### `module_json(const ModuleConfig &)`
Turns a `ModuleConfig` into the JSON the panel sees. Also used by `plugins/routes.cpp` for the own settings of a plugin.

### `Ansekai/backend/src/games/games.cpp` — create, list, limit, plan change, purge

Uses `db::Database`, `Transaction` (RAII: it rolls back unless `commit()` is called), `auth::plan_or_free`, `auth::plan_store::hold` and `usage::account_totals`.

#### `ANSEKAI_GAME_COLUMNS` (macro)
The column list `id, name, created_at (UTC text), home, region, state, locked_at IS NOT NULL` and the name of the running game jam whose place the game is in. It matches the order `game_from` reads.

#### `game_from(row)` (private)
Builds a `Game` from a row in that column order. The column of `locked` is `"t"` or `"f"` from Postgres, so it checks for `"t"`. The last one is the name of the jam, NULL for a game of the plan, which becomes an empty `jam`.

#### `plan_game_count(database, owner_id)`
The games the plan of an account has to hold: those not deleted, without the ones in the place of a running game jam (`ANSEKAI_GAME_OF_A_JAM`). Everything that compares games with the game limit counts with it.

#### `locked_game_count(database, owner_id, plan_id)`
Runs `SELECT plan FROM users WHERE id = $1 FOR UPDATE`, which **locks the user row** until the transaction ends. Writes the plan id into `plan_id`, then returns `plan_game_count`. Why: two requests can't both take the last free place, because the second waits on the lock. Must be called inside a `Transaction`. If the user does not exist, `.front()` on an empty result is a bug (unclear: callers always pass a signed-in user, so this is not expected).

#### `list_games`
Returns the non-deleted games of an owner, newest first. Read only. Called by the `list` route.

#### `create_game`
Opens a transaction and locks the account. With the short name of a jam the game goes into the place that jam gives (`jams::place_of`, `jams::put`) and has its limits from the start, whatever the plan has room for. Without one it refuses with `LimitReached` if the plan has a game limit and the count already reached it (`plan_or_free(plan_id).game_limit` is an optional; no value means unlimited). Otherwise inserts the game with `INSERT ... RETURNING`, and fills `game`. A unique violation (same name for the same owner) gives `NameTaken`; any other database error is rethrown. Commits at the end. Note: the `create` route also opens its own outer `Transaction` around this call, so this one is nested (see Things that bite).

#### `change_plan`
Moves the account to a plan. Inside a transaction it holds the plan (`plan_store::hold`, `UnknownPlan` when it is gone), locks the account, refuses with `TooManyGames` if the count is above the new limit (note: `>`, not `>=`), then sums the usage with `usage::account_totals` (this includes games on other servers, with what their servers reported last) and refuses with `TooMuchData` if the total is more than `storage_bytes` of the new plan. Else it updates `users.plan` and raises `account_revision` by one (so homes notice the change), commits. Returns `Done`.

#### `apply_game_limit`
Locks the account, reads all non-deleted games ordered by `preferred_at DESC NULLS LAST, created_at, id`. The first `limit` of them stay open; the rest get `locked_at = now()`. A game that fits again gets `locked_at = NULL`. A game in the place of a running game jam stays open and takes no place of the plan. So the order is: games the owner picked (`preferred_at`, set by `keep_open`), then the oldest. If anything changed it bumps `account_revision`. Returns whether a lock changed. With no limit, nothing is locked and all locks are released. For a plan this server doesn't know nothing changes at all. It does not cut clients: that is `enforce_game_limit`.

#### `purge_game`
Deletes everything a game kept, 1000 rows (`kPurgeStep`) at a time and each step on its own: a big game in one statement would hold the row of its account for minutes, and one that didn't end in time would start over. It goes on until the time it was given and gives false when something is left; what is gone stays gone and a later call goes on from there. It loops over a fixed list of 38 tables (`kTables`): `storage_files`, `storage_folders`, `room_logs`, `cheat_logs`, `rooms`, `room_templates`, `worlds`, `player_data`, `player_codes`, `mail_refusals`, `mail_links`, `players`, `realtime_changes`, `realtime_nodes`, `realtime_games`, `plugin_handlers`, `plugin_logs`, `plugins`, `loop_logs`, `loops`, `game_modules`, `game_auth_methods`, `game_tokens`, `content_versions`, `content_texts`, `content_config`, `content_settings`, `deploy_keys`, `data_leases`, `room_writes`, `game_mails`, `game_mail_accounts`, `mail_template_versions`, `mail_template_names`, `mail_looks`, `mail_code_designs`, `mail_templates`, `mail_images`, deleting from each until nothing of the game is left (children first). Then sets `games.purged_at` and gives true. The game record and the usage counters stay for the bills. File rows are removed and the files go to the trash of Storage; the sweep later removes the bytes from Kura. Called from `network/homes.cpp`, after the 60 day wait. The table names are inserted with `std::format`, which is safe only because they come from the constant list.

#### `refuse_stopped(database, game_id)`
Nothing new goes into a stopped game: one query with `ANSEKAI_GAME_STOPPED`. Empty means go on (or no such game, the caller asks that first). A locked game gives 423 `game_locked`, one whose account is held 403 `account_suspended` with `until` (null when it is for good), like `refuse_held`. For roads that the forward hook with `auth::refuse_held` doesn't cover: `worlds/routes.cpp` (`upload_ticket`, `keep_upload`) and the panel upload in `storage/routes.cpp`.

### `Ansekai/backend/src/games/limit.cpp` — apply the game limit on this server

#### `enforce_game_limit`
Calls `apply_game_limit`. If nothing changed, returns. Otherwise it calls `stop_locked_games`: for every locked non-deleted game of the owner `loops::stop_game(id)` (stops its loops here), then `players::follow_hold(database, owner_id)` (cuts the clients of games that are now stopped, and lets back the ones that fit again). Callers: `site.cpp` (account job), `billing.cpp` (after a plan change from payment), and the routes `keep_open`, `delete_game`. Side effects: database writes, stopping loops and network clients on this node only. Other nodes learn through the new `account_revision`.

### `Ansekai/backend/src/games/modules.cpp` — module settings and who owns what

#### Constants
`kModules` (7 names: auth, data, realtime, plugins, storage, cache, content). `kSafeDeliveries` (`reliable`, `reliable_unordered`: a lost login or save can't be fixed by the next message). `kAuthMethods` (`email_password`, `google`, `guest`). `kSdks` (`web`, `native`, `godot`, `unity`, `unity-webgl`; Unreal later). `kEngineSdks` (`godot`, `unity`, `unity-webgl`: engine plugins say their name in every call, so the owner can turn them off). `kModes` (`http`, `websocket`, `webtransport`, `tcp`, `udp`). `kEncryptions` (`chacha20_poly1305`, `aes_256_gcm`, `aes_128_gcm`, `aes_256_gcm_siv`, `aes_128_gcm_siv`, `aria_256_gcm`). `kKeyExchanges` (`tls`, `ml_kem_512`, `ml_kem_768`, `ml_kem_1024`). `kOwnedGame`: the one query that checks ownership of a non-deleted game.

#### `owns_game` (private)
True if the owner owns that non-deleted game. Used by almost every setter.

#### `list_of` (private)
Splits a comma separated text (what `array_to_string(..., ',')` gave) into a vector, skipping empty parts.

#### `array_of` (private)
Builds a Postgres array literal like `{a,b}` from a vector. It does **no escaping**, so values must be checked before (the SDK names and browser modes are from fixed lists; Google ids are checked by the route).

#### `module_config` (private)
Reads one `game_modules` row for (game, module) and builds a `ModuleConfig`. `exclusive` is `exclusive_from <= now()`, so it turns true by itself when time comes. If there is no row, it returns defaults: mode `http`, delivery `reliable`, encryption `chacha20_poly1305`, key exchange `tls`, limits `{"rules":[],"allow":[],"block":[]}`, settings `{}`, sdk_access true, exclusive false, no time, default browser modes.

#### `known_module`
True if the name is in `kModules`.

#### `http_only`
True only for `content`: a client opens no socket for it. Used by `players/routes.cpp`.

#### `known_mode`
True if the mode is in `kModes`.

#### `allowed_mode(module, mode)`
For `content` only `http` is allowed (its answer is cached with an etag). Otherwise the mode must be known, and `storage` may not use `tcp` or `udp` (files stream and packets carry calls).

#### `known_encryption`, `known_key_exchange`
Membership checks in `kEncryptions` and `kKeyExchanges`.

#### `browser_modes_of(modes)`
Checks the browser list for TCP or UDP modules: one or two items, only `webtransport` and `websocket`, no duplicates. Returns them in the fixed order (webtransport first, since a network that blocks UDP still has WebSocket). Returns empty when wrong. Example: `{"websocket","webtransport"}` gives `{"webtransport","websocket"}`; `{"tcp"}` gives `{}`.

#### `allowed_delivery(module, delivery)`
The module must be a known module or a plugin key, and the delivery must be in `kSafeDeliveries`.

#### `plugin_key`
True if the name looks like `plugin:<uuid>` (prefix plus exactly 36 characters, dashes at positions 8, 13, 18, 23, hex elsewhere). Only the shape is checked; it does not check the database. Used by `players/routes.cpp` and `plugins/routes.cpp`.

#### `module_in_game`
True for a known module. For a plugin key it checks that a plugin with that uuid exists in the game and has `own_settings` on. Uses `module.substr(7)` (the part after `plugin:`).

#### `find_module`
Public wrapper of `module_config`. Callers: `plugins/routes.cpp` (own settings of a plugin), `cache/routes.cpp` (the `cache` settings JSON).

#### `known_auth_method`
Membership check in `kAuthMethods`.

#### `find_game`
Reads one game of the owner (with joins on `game_auth_methods` for `email_password`, `guest`, `google`), then token settings from `players::token_settings`, the public key in hex, and each module's config. Returns `nullopt` if no such game. Besides the panel route, it works as the "does this owner own this game" check in `data/routes.cpp`, `storage/routes.cpp`, `realtime/routes.cpp`, `cache/routes.cpp`, `plugins/routes.cpp`, `loops/loops.cpp`, `rooms/routes.cpp`, `worlds/routes.cpp`, `content/routes.cpp`, `metrics/metrics.cpp`, `billing/billing.cpp`, `usage/usage.cpp`, `auth/deploy_keys.cpp` and in this module's `player_list` and `player_action`. It is rather heavy (about 9 queries) for a simple check.

#### `set_module`
Upserts a row in `game_modules`. Returns false if the owner does not own the game. `exclusive_in`: negative = turn off (`exclusive_from` becomes NULL), a number = turn on after that many seconds, empty = keep. Empty `browser_modes` keeps the current ones (`COALESCE`). It does not check the values: the route does.

#### `set_module_limits`
Upserts only the `limits` JSON column (cast `::jsonb`). The route already checked the policy.

#### `known_sdk`, `engine_sdk`
Membership checks in `kSdks` and `kEngineSdks`.

#### `set_sdks`
Updates `games.sdks`. Returns whether a row changed (`RETURNING id`). No `owns_game` call: the `WHERE` has owner and not-deleted.

#### `set_module_settings`
Upserts the `settings` JSON of a module (cast `::jsonb`), after `owns_game`. Returns false if the owner does not own the game. Not called inside `src/games`; callers are the settings routes of `data/routes.cpp`, `realtime/routes.cpp`, `storage/routes.cpp` and `cache/routes.cpp`.

#### `set_token_settings`
After the ownership check, forwards to `players::set_token_settings` (token type and days).

#### `set_guest_days`
After the ownership check, forwards to `players::set_guest_days`.

#### `count_idle_guests`
After the ownership check, forwards to `players::count_idle_guests`. Returns `nullopt` when the game is not the owner's.

#### `set_google_clients`
Builds the array literal by hand (same as `array_of`) and upserts the `google` row of `game_auth_methods`. On a new row `enabled` is false; on conflict it only changes `client_ids`.

#### `set_auth_method`
Upserts `enabled` for a method.

### `Ansekai/backend/src/games/routes.cpp` — the HTTP routes

#### Constants
See the table below.

#### `game_json`
List entry of a game: `id`, `name`, `createdAt`, `region`, `pending` (state is `pending`), `locked`, `down`. `down` is true when the game is remote and gossip lost its home (`homes::down`), so its pages wait.

#### `text_field(body, name)`
A string field of a JSON object, or `""` when missing or not a string.

#### `clean_name`
Trims leading and trailing spaces. Returns `""` for an empty result or when any control character (below 32 or 127) is present.

#### `list` (GET `/api/games`)
401 `not_signed_in` if no user. Else `{games: [...]}`.

#### `tell_security_change`
Reads the game name and mails the owner (`mail::templates::kSecurityChanged`) with the given values. Used when token, guest cleanup, Google clients or auth method settings change.

#### `create` (POST `/api/games`)
Body `{name, region, jam}`, `jam` is the short name of a game jam or missing. Errors: 400 `invalid_request`, 401, 400 `invalid_name` (empty or over 60), whatever `homes::place` gives (no server in that region, 409 `region_closed` or `new_games_closed` when none takes new games), 409 `name_taken`, 403 `game_limit`, 404 `unknown_jam`, 409 `jam_place_taken`. Success: opens a transaction, calls `create_game`, asks with `homes::hold` whether the server still takes new games (it was picked before the game waited for its account; if not, another one is picked), writes `home`, `region`, `state` (`pending` if the home is another node, else `ready`), commits (so the account lock is free before the remote call), then for a remote home calls `homes::open_remote`. `open_remote` returns `std::optional<Response>`: empty means it worked (it then also sets the row to `ready` in the database), a value means it failed. So when it worked the answer says `ready` (201). When it failed, the state stays `pending` in the row and in the answer (202); the main retries for a while and drops the game if the home never comes (comment in `homes.hpp`). Mails `kGameCreated`.

#### `detail` (GET `/api/game?id=`)
Returns the full game: modules (the `auth` one also has a `token` block with `type`, `days`, `publicKey`), `authMethods` (`emailPassword`, `guest`, `guestDays`, `google`, `googleClients`), `sdks`, `apiKey`, `region`, `locked`. Extra queries read `region` and `locked`. 404 `game_not_found`.

#### `keep_open` (POST `/api/games/keep`)
(The comment block above it is about delete; it is a leftover.) Body `{gameId}`. The owner picks a locked game to stay open: sets `preferred_at = now()` then `enforce_game_limit`, so the last open game is locked instead. 403 `account_suspended` if the hold is `suspended`. 404 `game_not_found` if the game is not the owner's, is deleted, or is not locked (or the id is not a uuid).

#### `delete_game` (POST `/api/game/delete`)
Body `{gameId, name}`; the name must match (400 `name_mismatch`). Soft delete: `deleted_at = now()`, and `home_stopped` is true for local, false for remote. Remote: `homes::stop_remote`. Local: `loops::stop_game`, `players::stop_clients`, `cache::drop_game`, `game_mail::forget_logins` (the passwords of its mail accounts go at once). Wherever the game lived, the main then gives up its address of ours with `game_mail::post::release_name`: the name is free at once when nobody ever got a mail from it, else it rests for 90 days. The place of a game jam it was in is free again. Then `enforce_game_limit` (a place opened, the oldest locked game is let go), mail `kGameDeleted`, answer `{deletedAt, purgeAt}`. Players, data and files go after 60 days (via `purge_game`); the record and usage stay.

#### `change_module` (POST `/api/game/module`)
Body: `gameId`, `module`, `mode`, `delivery`, `encryption`, `keyExchange`, optional `sdkAccess` (bool), `exclusive` (bool), `exclusiveIn` (integer seconds, 0 to 30 days), `browser` (array). Checks in order: module (known, or a plugin key that the game has), mode, delivery, encryption, key exchange, then the optionals; 400 codes `invalid_module`, `invalid_mode`, `invalid_delivery`, `invalid_encryption`, `invalid_key_exchange`, `invalid_sdk_access`, `invalid_exclusive`, `invalid_exclusive_in`, `invalid_browser`. `exclusive:false` gives -1 (off); `exclusive:true` without `exclusiveIn` gives 0 (now). `sdkAccess` missing means true (this resets it to true on every save that omits it). Then `set_module`; 404 `game_not_found`.

#### `change_limits` (POST `/api/game/limits`)
Body `{gameId, module, limits}`. The `limits` must pass `limits::parse_policy`, else 400 `invalid_limits`. Stores `limits->dump()`.

#### `player_list` (GET `/api/game/players?id=&search=&page=`)
Ownership via `find_game`. `search` up to 254 chars, `page` from 1 to 1,000,000, else 400 `invalid_request`. Calls `players::list_players` with offset and 25 per page. Each row: `id`, `email` (null for guests), `guest`, `google`, `verified` (proved the email), `createdAt`, `lastSignInAt`, `activeSessions`. Also `total`, `page`, `perPage`, `stats {players, signedIn, newThisWeek}`.

#### `player_action`
Shared checks of the four player actions: JSON body, user, `gameId` owned (404 `game_not_found`), `playerId` a uuid and the callback `run` returns true (else 404 `player_not_found`). Answer `{}`.

#### `change_player_email` (POST `/api/game/player/email`)
Puts a player on another address, for one who lost the mailbox or typed it wrong. The email is normalized first (400 `invalid_email`), then `player_action` with `players::set_email`. Nobody proved the new address, and every session of the player is closed. 409 `email_taken` when another player of the game has it. The owner can set any password already, so this gives no new power over an account.

#### `change_player_password` (POST `/api/game/player/reset-password`)
Checks the password length (8 to 128, else 400 `invalid_password`) *before* the auth checks, then calls `player_action` with `players::reset_password`. The two other player routes (`/player/delete` with `players::delete_player`, `/player/reset-sessions` with `players::reset_sessions`) are lambdas in `add_routes`.

#### `change_tokens` (POST `/api/game/tokens`)
Body `{gameId, type, days}`. `players::known_token_type`, days integer 0 to 3650, else 400 `invalid_token_settings`. Mails the owner.

#### `guest_days_valid`
0 (off) or 30 to 3650. A short time would delete players that only paused.

#### `change_guest_cleanup` (POST `/api/game/guest-cleanup`)
Body `{gameId, days}`. 400 `invalid_guest_days`. Mails the owner.

#### `idle_guests` (GET `/api/game/idle-guests?id=&days=`)
Counts guests a cleanup would delete now (days must be a whole number, valid and not 0, else 400 `invalid_guest_days`; 404 `game_not_found` if the game is not the owner's). Result `{guests: n}`. The panel shows it before turning cleanup on.

#### `google_client_valid`
The id must end with `.apps.googleusercontent.com`, have something before it, be at most 200 chars, and only use letters, digits, `-`, `.`, `_`. This matters because the text goes into a Postgres array literal unescaped.

#### `change_google_clients` (POST `/api/game/google-clients`)
Body `{gameId, clientIds}`; an array of up to 10 valid ids, duplicates removed. 400 `invalid_google_clients`. Mails the owner.

#### `change_auth_method` (POST `/api/game/auth-method`)
Body `{gameId, method, enabled}`. 400 `invalid_method`. Mails the owner.

#### `change_sdks` (POST `/api/game/sdks`)
Body `{gameId, sdks}`; each must be a known SDK; duplicates removed. 400 `invalid_sdks`. Answers `{sdks}`. No mail.

#### `set_plan` (POST `/api/plan`)
Body `{plan}`. Order of checks: `auth::sellable_plan` (400 `invalid_plan`, also for a plan that exists and isn't sold), `auth::everyone_unlimited` (403 `plans_off`), `billing::subscribed` (409 `subscription_active`: Paddle changes it), a dearer plan (402 `payment_required`: bought on the payment page; only the same or cheaper changes here), then `change_plan` (400 `invalid_plan`, 409 `too_many_games` or `too_much_data`). After success: `loops::apply_plan`, `billing::refresh_limits`, `homes::push_user`, mail `kPlanChanged`. It does not call `enforce_game_limit` itself (the game count was checked to fit, so nothing needs locking).

#### `module_json` (public)
Builds the JSON of a module: `mode`, `delivery`, `encryption`, `keyExchange`, `sdkAccess`, `exclusive`, `exclusiveFrom` (null when empty), `browser`, `limits` and `settings` (parsed JSON). `json::parse` without the no-throw flag: bad stored JSON would throw.

#### `add_routes` (public)
Registers: GET `/api/games`, POST `/api/games`, POST `/api/games/keep`, GET `/api/game`, GET `/api/game/players`, POST `/api/game/module`, `/api/game/delete`, `/api/game/sdks`, `/api/game/limits`, `/api/game/player/delete`, `/api/game/player/reset-sessions`, `/api/game/player/email`, `/api/game/player/reset-password`, `/api/game/tokens`, `/api/game/guest-cleanup`, GET `/api/game/idle-guests`, POST `/api/game/auth-method`, `/api/game/google-clients`, `/api/plan`. All `RouteMode::Blocking`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kMaxNameSize` | 60 | Longest game name |
| `kMaxTokenDays` | 3650 | Longest token life in days |
| `kMinGuestDays` / `kMaxGuestDays` | 30 / 3650 | Range of guest cleanup (0 = off) |
| `kPlayersPerPage` | 25 | Page size of the player list |
| `kMinPlayerPassword` / `kMaxPlayerPassword` | 8 / 128 | Password length when the owner resets one |
| `kMaxGoogleClients` | 10 | Google OAuth clients per game |
| `kMaxGoogleClientSize` | 200 | Longest Google client id |
| `kGoogleClientEnd` | `.apps.googleusercontent.com` | Required end of a client id |
| `kMaxPlayerPage` | 1,000,000 | Highest page number |
| `kMaxSearchSize` | 254 | Longest player search text |
| `kMaxExclusiveDelay` | 30 days in seconds | Longest delay of "Only this connection" |
| delete wait | 60 days (in the SQL) | Time from delete to purge |
| `kModules` | auth, data, realtime, plugins, storage, cache, content | Module names |
| `kSdks` | web, native, godot, unity, unity-webgl | SDKs a game can turn on |
| `kModes` | http, websocket, webtransport, tcp, udp | Connection modes |
| `kSafeDeliveries` | reliable, reliable_unordered | Only deliveries a module may ask for |
| `kEncryptions` / `kKeyExchanges` | see above | Allowed crypto names |
| `kTables` (in `purge_game`) | 38 tables | What a purge deletes |
| `kPurgeStep` | 1000 | Rows one statement of a purge deletes |

## Things that bite

- `locked_game_count` takes `FOR UPDATE` on the user row. Call it only inside a `Transaction`, and keep the transaction short. The `create` route holds an outer transaction and the nested `create_game` one; `Transaction` (in `db/database.cpp`) nests safely: the outer one sends `BEGIN`, an inner one uses a `SAVEPOINT`. The row lock lasts until the outer commit. If `create_game` returns early (`LimitReached`), its savepoint is rolled back and the route returns, so the outer one rolls back too.
- Locking order: `apply_game_limit` sorts by `preferred_at DESC NULLS LAST, created_at, id`. Changing this changes which games stop.
- `array_of` and `set_google_clients` do not escape. Always validate before (`google_client_valid`, `known_sdk`, `browser_modes_of`).
- `purge_game` table order matters (children first), and a new table that has a `game_id` must be added to `kTables`, or its rows stay forever. `test_room_worlds` in `e2e/worlds.py` looks at every table with a `game_id` and fails for one that is neither here nor in its list of usage tables.
- `change_plan` uses `>` for games but `apply_game_limit` uses `>=`-style index; both mean "up to the limit is fine".
- `enforce_game_limit` cuts clients only on this node. `apply_game_limit` alone does not stop anything.
- `change_module` resets `sdkAccess` to true when the body omits it.
- `set_plan` and `create` rely on the caller's message codes; the panel matches those strings, so renaming a code breaks the panel.
- `find_game` is expensive (many queries); don't use it in a hot path just for an ownership check.
- Migrations are append-only: never edit a written one; add the next number when a column here changes.
- The `keep_open` comment block describes delete, not keep.

## How to change it

1. **Add a module (for example "chat"):** add its name to `kModules` in `modules.cpp`; add a `ModuleConfig chat;` field to `GameDetail` in `modules.hpp`; fill it in `find_game`; add `{"chat", module_json(game->chat)}` in `detail` in `routes.cpp`; check `allowed_mode` if it has restrictions; add a migration only if a new column is needed (the `game_modules` table is keyed by `module` text).
2. **Add an SDK:** add it to `kSdks` (and to `kEngineSdks` if it is an engine plugin that sends its name). Check `players/routes.cpp` where `engine_sdk` is used.
3. **Add a new encryption or key exchange:** add the name to `kEncryptions` or `kKeyExchanges`; the real support must exist in the transport code first, because this list only gates what the panel can save.
4. **Add a new per-game table:** add it to `kTables` in `purge_game`, before the tables it depends on.
5. **Add a new panel route:** write a handler in the anonymous namespace of `routes.cpp` following `change_sdks` (JSON check, `request_user`, validate, call a setter with `user->id`), the setter in `modules.cpp` starting with `owns_game`, and register it in `add_routes`.
