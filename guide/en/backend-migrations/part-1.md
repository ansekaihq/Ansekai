# backend-migrations — part 1: ScyllaDB schema and PostgreSQL migrations 001 to 127

## What this part is

Ansekai (the game backend: accounts, games, modules, rooms, billing, docs site) keeps its data in two databases. PostgreSQL holds almost everything. ScyllaDB (a Cassandra-compatible database) holds usage numbers and logs that many servers write. The files in this part are the schema of both. Nothing here is C++ code. These are plain SQL and CQL files that the server reads at start.

Some project words used below. A **main** is the one server that owns the network (it signs tickets, hands out plans, knows every game's home). A **node** is a server that joined a main's network. A **home** is the server that holds a game for its whole life. A **region** is a place (like `fra`) where servers live. A **module** is one feature of a game's backend (Authentication, Player Data, Realtime Database, Storage = Files, Cache, Plugins, Content). A **plugin** is Luau code that runs on the server when called. A **loop** is Luau code that runs at a tick rate. A **room** is a short-lived server-side match run by code from a **room template**. **Kumi** is the visual node editor that makes Luau. **Tsunagi** is the io_uring network engine, **Kura** is the object store (files bytes live there). **Paddle** is the payment seller. The docs site (`docs` table) is written in the admin side of Ansekai itself.

Migrations are numbered. Each is one `.sql` file in `backend/migrations`. A migration says what changes and why. A big part of this folder (about 45 of 127 files) does not change the schema at all. It writes or edits pages of the docs site, because the docs live in the database (table `docs`).

## How it works from start to finish

PostgreSQL migrations, run by `ansekai::db::run_migrations` in `backend/src/db/migrations.cpp` (called from `backend/src/main.cpp` at start with `ANSEKAI_SOURCE_DIR "/migrations"`):

```
server starts
  -> take a lock (kLock) so two servers do not migrate at once
  -> CREATE TABLE IF NOT EXISTS schema_migrations
  -> list every *.sql file in the folder, sort by file name
  -> for each file: is its name in schema_migrations?  yes -> skip
                    no  -> BEGIN
                           run the whole file
                           INSERT its name into schema_migrations
                           COMMIT   (any error -> ROLLBACK and the error is thrown)
                           print "migration applied: <name>"
```

So a file runs whole or not at all, in file-name order, once per database. This is why the number prefix matters and why a written migration must never be edited (see "Things that bite").

ScyllaDB files, run by `apply_schema` in `backend/src/scylla/scylla.cpp`:

```
open every *.cql file, sort by name
drop lines starting with "--"
run every statement (they end with ";") one by one
```

There is no table of applied files. Every statement says `IF NOT EXISTS`, so every server can run all of them at every start.

## Files

### `backend/cql/001_usage.cql` — what an account uses on each server (Scylla)

Two tables. Each server writes only its own row (the key includes `node`), so servers never write the same row. A server writes the whole number each time, so a repeated write changes nothing.

#### `account_usage`
Key `(account, node)`. Columns `storage_bytes` (Player Data and Realtime Database), `file_bytes` (Files of Storage), `updated_at`. Used to know how much room an account takes on every server so the plan limit can be checked. Replaces the Postgres tables `account_limits`, `node_usage` (see 028 and 029).

#### `monthly_usage`
Key `((account, month), node)`. Columns `runs`, `read_bytes`, `write_bytes`, `download_bytes`, `upload_bytes`, `loop_byte_seconds`, `updated_at`. The numbers of one month for the bill, one row per node. The bill adds every node. `month` is text.

### `backend/cql/002_logs.cql` — lines printed by plugins and loops (Scylla)

#### `game_logs`
Partition key `(game, source, day)`, clustering `at` (a timeuuid, newest first). `source` is `plugin` or `loop`; `day` is `YYYY-MM-DD` in UTC; other columns `name`, `failed`, `message`. One day of one game is one partition, so a partition never grows without end. `default_time_to_live = 2592000` (30 days) and TimeWindowCompactionStrategy with a 1 day window, so old days drop as a whole file. Needed because a Postgres server with Scylla keeps logs here instead of `plugin_logs`/`loop_logs`/`room_logs`.

### `backend/cql/003_compute.cql` — compute used per month (Scylla)

#### `monthly_compute`
Key `((account, month), node)`. Columns `ticks`, `loop_cpu_micros`, `plugin_cpu_micros`, `plugin_byte_seconds`, `updated_at`. The CPU time and memory-over-time of loops and plugins in a month on one server. It is a separate table because a column added to `monthly_usage` could not say `IF NOT EXISTS`.

### `backend/cql/004_signed.cql` — what a server says about an account, signed (Scylla)

`signed_usage` (`account` uuid, `kind`, `node`, `body`, `signature`, partition by account and kind, one row per node): the use of an account on one server. `kind` is a month like `2026-12`, or `saves` for what it keeps there. `body` is JSON with the numbers and the time `at`, `signature` is made with the member key of the server over the network, the account, the kind, the server and the body. The bill and the limits read these rows (`usage/shared.cpp`); the tables of 001 and 003 stay for members from before them.

### `backend/migrations/001_accounts.sql` — panel accounts
Creates `users` (id, email unique, display_name, password_hash nullable so Google-only users work), `identities` (outside-provider accounts: provider + provider id to user, one user can have many), `sessions` (only `token_hash` is stored, so a leaked table cannot sign anyone in; indexes on user and on `expires_at`).

### `002_games.sql` — plans and games
Adds `users.plan` (`solo`, `studio`, `live`, default `solo`, the free plan) and creates `games` (owner, name, genre, created_at) with a unique index on `(owner_id, lower(name))` so a user cannot have two games with the same name.

### `003_game_modules.sql` — modules, sign-in methods, players
Adds `games.api_key` (says which game is calling, not a secret). Creates `game_modules` (per game per module settings, a missing row means defaults, first column `protocol` tcp/udp), `game_auth_methods` (a missing row means the method is off), `players` (a player belongs to one game, `(game_id, email)` unique, so one email can play many games), `player_sessions` (hashed tokens, expiry).

### `004_module_delivery.sql` — delivery guarantee
Drops the protocol check, renames `protocol` to `delivery`, sets every row to `reliable`, allows `reliable`, `reliable_unordered`, `sequenced`, `unreliable`. Why: the client's connection chooses the protocol; the module only asks for a guarantee.

### `005_module_transport.sql` — mode and encryption
Adds `game_modules.mode` (`http`, `tcp`, `udp`) and `encryption` (`chacha20_poly1305`, `aes_256_gcm`): how the client connects and how messages are sealed.

### `006_module_key_exchange.sql` — more ciphers, key exchange
Replaces the `encryption` check with six ciphers (adds AES-128-GCM, AES-256/128-GCM-SIV, ARIA-256-GCM). Adds `key_exchange` (`tls`, `ml_kem_512`, `ml_kem_768`, `ml_kem_1024`), how the session key is agreed.

### `007_module_limits.sql` — rate rules and IP lists
Adds `game_modules.limits` JSONB, default `{"rules":[],"allow":[],"block":[]}`.

### `008_player_tokens.sql` — token settings per game
Creates `game_tokens` (one row per game): `type` (`opaque`, `jwt_hs256`, `jwt_eddsa`, `paseto_v4_public`), `days` (1 to 3650, default 30), `secret`, `private_key`, `public_key`. Keys stay in the database because the game needs them for every token; only the public key leaves.

### `009_player_list.sql` — player list
Adds `players.last_sign_in_at` (filled from `created_at` for old rows) and an index `players_game_created` so the panel lists players newest first.

### `010_endless_tokens.sql` — tokens that never end
Allows `days = 0` (never expires) and lets `player_sessions.expires_at` be NULL.

### `011_module_sdk_access.sql` — server-only modules
Adds `game_modules.sdk_access` (default true). When false, only server-side code reaches the module.

### `012_player_data.sql` — Player Data
Creates `player_data` (one row per game, player, key; JSONB `value`, `version`, `updated_at`, so a small change does not rewrite everything). Adds `game_modules.settings` JSONB for settings only one module has.

### `013_realtime.sql` — Realtime Database
Creates `realtime_nodes` (one row per path; path uses collation "C" for byte order), `realtime_games` (revision counter and node count; the row is also the lock that orders a game's writes), `realtime_changes` (recent changes, so a returning client asks only for what it missed; NULL `value` means deleted). Allows `mode = 'websocket'`.

### `014_storage_usage.sql` — counting stored bytes
Creates `game_storage` (data and realtime bytes per game), adds `users.storage_bytes` (a plan covers all games of an account; the row also serializes an account's writes), creates `realtime_usage` (monthly read/write bytes). Functions: `add_storage(game, data_change, realtime_change)` (adds to `game_storage` and the owner's `users.storage_bytes`; does nothing if the game is already gone), trigger functions `count_player_data`, `count_realtime_nodes` (size = key/path bytes + value text bytes, new minus old), `leave_storage` (before a game is deleted, takes its bytes off the owner). Triggers `player_data_storage`, `realtime_nodes_storage`, `games_storage`. Backfills from existing rows. Reason: triggers stay right even when a delete cascades. Since `177` a delete counts once for its whole statement.

### `015_plugins.sql` — plugins
Creates `plugins` (draft `source`, `enabled`, `live_version`, unique `(game_id, name)`), `plugin_versions` (every publish is kept so going back is one click), `plugin_handlers` (what the live version offers, read at publish: `kind` rpc/hook/job, `public_call` for an rpc that needs no player, `every_seconds`, `next_run`; unique index for rpc names per game, index for hooks, index on due jobs), `plugin_logs`, `plugin_usage` (month: runs, errors, micros; counted from day one so a price can come later).

### `016_loops.sql` — loops
Creates `loops` (`tick_rate` 1 to 60, `running` = what the owner wants so a restarted server returns to it, `last_error`), `loop_versions`, `loop_logs`, `loop_usage` (ticks, errors, micros).

### `017_loop_memory.sql`
Adds `loop_usage.byte_seconds`: memory held over time is what a loop costs.

### `018_exclusive_connections.sql` — exclusive connection
Adds `game_modules.exclusive` (module refuses every connection but its own). Adds `games.sdks TEXT[]`, default `{web}`; a game with the Web SDK always keeps HTTP open.

### `019_exclusive_from.sql`
Replaces `exclusive` with `exclusive_from` (timestamp). Rows that were exclusive get `now()`. Why: the exclusive mode starts later, so online clients have time to move.

### `020_storage.sql` — Files (Storage module)
Creates `storage_files` (id never changes; bytes live in Kura under `object`, a new key for each new version of the bytes; `access` private/players/public; nullable `owner_id`), `storage_trash` (Kura objects nothing points to; `due_at`; an upload writes its trash row first with a late due time and the commit removes it, so a crash leaves nothing behind), adds `file_bytes` to `game_storage` and `users`, creates `storage_usage` (monthly download/upload bytes). Trigger function `count_storage_files` (puts old bytes into trash right away on delete or object change, updates file bytes of game and owner) with trigger `storage_files_count`, both replaced by `177`. Replaces `leave_storage` to also take file bytes off the owner.

### `021_storage_folders.sql`
Adds `storage_files.folder` (path like `avatars/2026`, root is empty), an index for it, and `storage_folders` (a folder exists while a file is inside, the panel can make an empty one). A file's id stays when it moves.

### `022_plugin_settings.sql`
Adds `plugins.own_settings`. A plugin can keep its own settings in `game_modules` under module name `plugin:<id>`. Function `drop_plugin_settings` plus trigger `plugins_settings` delete that row when the plugin is deleted.

### `023_site.sql` — site settings
Creates `site_settings` (always one row, `id BOOLEAN` pinned to true): `setup_done`, `language` (en/tr), `public`, `landing`, `sign_in`, `sign_up`, `admin_path` (hidden admin URL; a guess gets 404), `content` JSONB. Inserts the row. Makes `users.email` nullable, adds `username` (unique), `is_admin`, and a check that email or username exists.

### `024_network.sql` — main/node network
Adds to `site_settings`: `role` (`main`/`node`), `network_id`, `network_secret` (every member holds it, releases are asked with it; new members join with a code since `173`), `node_name`. Creates `network_members` (name, role, joined_at, last_seen), the servers this one knows.

### `025_gossip.sql`
Adds `site_settings.gossip_key` (signs every gossip UDP packet), `network_members.gossip_port` (0 until told), `network_members.status` (`alive`, `suspect`, `dead`).

### `026_regions.sql`
Adds `region` to `site_settings` and `network_members`; adds `games.home` (name of the member holding it, empty = this server), `games.region`, index `games_home`. The main knows every home; a node holds only its own.

### `027_tickets.sql`
Adds `site_settings.ticket_public` and `ticket_private` (private only on the main, which signs tickets). Adds `games.state` (`pending`, `ready`): a game on another server is pending until its home wrote it. Partial index `games_pending`.

### `028_quotas.sql`
Creates `account_limits`, `node_usage`, `node_monthly` (shares of plan per server and what members reported). All dropped in 029.

### `029_scylla_usage.sql`
Drops the three tables of 028. Usage moved to Scylla (`cql/001_usage.cql`).

### `030_no_genre.sql`
Drops `games.genre`; the panel asks only name and region.

### `031_member_certificates.sql`
Adds `network_members.certificate` (signed by main: name, role, region, time as JSON) and `secret` (only on the main), `site_settings.certificate`, `member_secret`. Creates `network_removed` (names the main took out; nobody admits or hears them again).

### `032_deleted_games_and_holds.sql`
Adds to `games`: `deleted_at`, `purged_at`, `home_stopped` (on main, false until the home heard of the delete). A deleted game keeps record and bills; players, data and files go after 60 days. The unique name index is rebuilt to apply only where `deleted_at IS NULL`; index `games_deleted`. Adds to `users`: `status` (`active`, `suspended`, `banned`), `status_until` (empty while held = for good), `status_reason`.

### `033_account_deliveries.sql`
Adds `users.account_revision` (rises when a plan or hold changes). Creates `account_deliveries` (main only: last revision each home took, so a home that was down gets the rest).

### `034_compute_usage.sql`
Adds `cpu_micros` and `byte_seconds` to `plugin_usage`, `cpu_micros` to `loop_usage`: pay for real CPU time.

### `035_guest_players.sql`
Makes `players.email` and `password_hash` nullable; check `players_guest_or_account` says both are null or both set. A guest can add them later and keep everything.

### `036_unlimited.sql`
Adds `site_settings.unlimited`: a server of its own owner gives everyone the unlimited plan.

### `037_rooms.sql` — rooms
Creates `room_templates` (tick_rate in 1,2,4...128; max_players 1 to 1000; `empty_close` seconds or NULL; `lifetime` 10 to 86400; source; live_version), `room_template_versions`, `rooms` (each opened room: node, region, version, open, players, closes_at, close_reason, result JSONB; open ones live in memory of their server), `room_players` (who a room was opened for or sent to, so a player finds its room). Partial index `rooms_open`.

### `038_room_logs.sql`
Creates `room_logs` for servers without Scylla.

### `039_room_connections.sql`
Adds to `room_templates`: `mode` (`websocket`, `tcp`, `udp`), `delivery`, `encryption`, `key_exchange`, like module settings.

### `040_room_network.sql`
Adds `games.room_regions TEXT[]`; room_templates `match_size`, `match_wait`, `players_open`; rooms `beat_at`, `close_request` (a close the room's server did not hear yet); room_players `invited`. Rooms may run on any server of the network.

### `041_room_invites.sql`
Repeats `room_players.invited` with `IF NOT EXISTS`, because 040 got that column after some servers had already run it.

### `042_docs.sql` — docs table
Creates `docs` (slug with a regex check, title, section, position, markdown body, published). Inserts first pages: `introduction`, `getting-started`, `web-sdk`, `rooms`, `physics`, `cluster`.

### `043_more_docs.sql`
Moves those six pages into the new sections and positions (only if still in the original sections, so admin edits stay). Inserts pages: how-it-works, authentication, player-data, realtime-database, files, cache, luau, plugins, loops, connections, limits-and-access, errors, plans-and-billing, admin-side, writing-docs, installing, configuration, examples.

### `044_pre_registrations.sql`
Adds `site_settings.pre_registration`; creates `pre_registrations` (email unique, display_name, password_hash or google_id, status pending/approved/rejected). A sign-up waits until the admin lets it in.

### `045_pre_registration_docs.sql`
Docs only: the admin-side page tells about pre-registration. Uses `replace`, so text an admin changed by hand stays.

### `046_admin_docs_drafts.sql`
Docs only: sets pages for people who run servers (`admin-side`, `writing-docs`, `installing`, `configuration`, `cluster`) to unpublished; removes links to them from published pages.

### `047_mail_outbox.sql`
Creates `mail_outbox` (to, template, language, values JSONB, attempts, `next_at`, `sent_at`, `last_error`). Mails wait until the mail server takes them; a restart loses none. Partial index on unsent. `166` adds `priority` and `expires_at`.

### `048_mail_docs.sql`
Docs only: Configuration page gets a Mail section (SMTP variables).

### `049_lag_compensation_docs.sql`
Docs only: rooms page gets `room.time`, `room.ping`, `history`; new page `lag-compensation` (Server code, 245).

### `050_room_state_docs.sql`
Docs only: room state calls (`state.set/get/delete/keys`) and binary format in rooms and Web SDK pages.

### `051_room_webtransport.sql`
Allows `room_templates.mode = 'webtransport'`.

### `052_webtransport_docs.sql`
Docs only: WebTransport in rooms, Web SDK and configuration pages.

### `053_peer_transport.sql`
Adds `site_settings.peer_transport` (`http`, `tcp`, `quic`, default `tcp`): how members call each other.

### `054_peer_transport_docs.sql`
Docs only: cluster page, peer port and the call transports.

### `055_module_webtransport.sql`
Allows `game_modules.mode = 'webtransport'`.

### `056_module_webtransport_docs.sql`
Docs only: connections page.

### `057_docs_url.sql`
Adds `site_settings.docs_url`: where the docs live; the landing links there.

### `058_status.sql` — status page
Creates `status_days` (per region per day: checked and down minutes), `incidents` (`kind` outage/maintenance/notice, `cause` region_down/stopped, title, body, region, times). Adds `site_settings.heartbeat_url`, `status_checked_at` (a gap after it is time the server did not run).

### `059_status_docs.sql`, `060_numbers_docs.sql`, `061_sharing_docs.sql`
Docs only: admin-side page (status, incidents, heartbeat; where landing numbers and games come from, heartbeat every minute; search and sharing section, robots.txt).

### `062_module_browser_modes.sql`
Adds `game_modules.browser_modes TEXT[]` (default `{webtransport,websocket}`, 1 to 2 values from those). Why: a browser cannot open TCP or UDP, so the module names what browsers take instead.

### `063_browser_modes_docs.sql`
Docs only: connections page.

### `064_ansekai.sql` — rename
Renames Anteiku to Ansekai, Kagune to Tsunagi, Kakuhou to Kura, Takatsuki to Ansekai Docs, inside every docs title/body (`ANTEIKU_` to `ANSEKAI_`, `X-Anteiku-` to `X-Ansekai-`, and so on). Also rewrites `anteiku.` to `ansekai.` in the Luau source of plugins, plugin_versions, room_templates, room_template_versions, loops, loop_versions.

### `065_kumi.sql`
Adds `graph JSONB` (IF NOT EXISTS) to plugins, plugin_versions, loops, loop_versions, room_templates, room_template_versions. Kumi keeps its node graph here; NULL = code written by hand.

### `066_kumi_docs.sql`
Docs: new page `kumi` (Server code, 215), plus a pointer from the Luau page.

### `067_native_sdk_docs.sql`
Docs: new page `native-sdk`, introduction points at it.

### `068_file_roads_docs.sql`
Docs only: file bytes follow the storage module's connection.

### `069_storage_streams.sql`
Data fix: storage modules on `tcp` become `websocket`, on `udp` become `webtransport`; docs text updated.

### `070_kumi_history_docs.sql`, `071_native_sdk_more_docs.sql`
Docs only: Kumi lag-compensation shots and variable in `if`; native SDK smooth drawing, room hand-off, cancel, resumable downloads.

### `072_email_codes.sql`
Creates `email_codes` (hashed ticket, `purpose` sign_in/sign_up/reset, email, user_id, hashed code, attempts, expires_at, a sign-up keeps its password hash until its code arrives). Index to count codes an email got lately. `166` adds `mailed`.

### `073_sign_in_code_docs.sql`, `074_server_deploy_docs.sql`
Docs only: sign-in codes in Configuration; deploy folder, proxy header, WebTransport ports.

### `075_deploy_keys.sql`
Creates `deploy_keys` (per game; `prefix`, unique `key_hash`, `scopes` of read/write/publish/delete, `last_used_at`). The panel shows a key once.

### `076_cli_docs.sql`, `077_history_2d_docs.sql`
Docs: new page `cli` (Server code, 255); 2D shapes for lag compensation.

### `078_billing.sql` — Paddle billing
Creates `billing_customers`, `billing_subscriptions` (status, plan, interval, period, cancel_at, paid_plan/paid_until, `updated_at` so an older copy arriving late is ignored), `billing_events` (events taken; Paddle resends), `usage_charges` (use above the plan, per user per month).

### `079_account_email.sql`
Allows `email_codes.purpose = 'email'`: a code can prove a new email (Paddle needs one).

### `080_legal.sql`
Adds `site_settings.legal` JSONB; creates `terms_acceptances` (kind sign_up/purchase, version, ip).

### `081_billing_checks.sql`
Adds `started_at`, `period_starts_at`, `checked_at` to subscriptions; creates `billing_replays` (notifications that were sent again).

### `082_paddle_environments.sql`
Adds `site_settings.paddle_environment` (`''`, `sandbox`, `production`); `environment` column on customers and subscriptions; customers' primary key becomes `(user_id, environment)`. Rows from before get the env-file environment when the server starts.

### `083_overage_limits.sql`
Adds `overage_limit_cents` to users and games, `users.spend_rules` JSONB. Creates `overage_charges` (reason week/cancel/end, status waiting/charged/failed/uncollectible, `months` JSONB), `overage_weeks`, `overage_notices` (told once a month).

### `084_data_leases.sql`
Creates `data_leases`: while a player is in a room on another server, that server holds the player's data and the home sends changes there first. Rows outlive a home restart.

### `085_remote_rooms_and_overage_docs.sql`, `086_remote_room_turns_docs.sql`, `088_remote_rooms_distance_docs.sql`
Docs only: data of rooms in other regions (rooms page), included use and overage limits (plans-and-billing page), measured distance result.

### `087_billing_adjustments.sql`
Adds `transaction_id` and `refunded_cents` to `overage_charges`; creates `billing_adjustments` (refund, credit, chargeback...).

### `089_alerts.sql`
Adds `site_settings.alerts` JSONB, default `{"email": true}` (email, Telegram, Discord).

### `090_second_factor.sql`
Adds TOTP columns to `users` (`totp_secret`, `totp_pending`, `totp_last_step` so a code works once, `second_factor_fails`, `second_factor_fails_since`). Creates `recovery_codes` and `second_factor_tickets`.

### `091_metrics.sql`
Creates `metric_server` and `metric_games` (resolution in seconds: minute or hour; `values` JSONB so a new number needs no new column). Each server keeps its own; the main asks them.

### `092_godot_sdk.sql`
Default of `games.sdks` becomes `{web,godot}`; existing games get `godot`.

### `093_account_profile.sql`
Adds `users.avatar` (bytea), `avatar_type`, `avatar_at`.

### `094_docs_address.sql`
Docs only: example addresses replaced with `https://ansekai.dev`.

### `095_oauth.sql` — OAuth 2.1
Creates `oauth_clients`, `oauth_requests` (waiting on consent, PKCE challenge), `oauth_grants` (scopes + games, unique per user and client), `oauth_codes` (used once; second use ends tokens), `oauth_tokens` (access and refresh hashes, family; refresh used twice ends the family). Only hashes are stored.

### `096_ai_assistants_docs.sql`, `098_ai_assistants_tools.sql`
Docs: new page `ai-assistants` (Start, 25) about the MCP server; adds tools (`set_sign_in_methods`, `list_api_routes`).

### `097_oauth_logos.sql`
Adds `oauth_clients.logo_uri`.

### `099_plan_gifts.sql`
Creates `plan_gifts` (plan given by admin for months, `ended` once settled).

### `100_game_locks.sql`
Adds `games.locked_at`: a game over the plan's game limit is locked.

### `101_subscription_failed_payment.sql`
Adds `billing_subscriptions.was_past_due`.

### `102_game_keep_choice.sql`
Adds `games.preferred_at`: the game the owner picked to stay open goes first.

### `103_unity_sdks.sql`
Default of `games.sdks` becomes `{web,godot,unity,unity-webgl}`; existing games get both.

### `104_sdk_docs.sql`, `105_unity_sdk_docs.sql`, `106_unity_sdk_platforms.sql`, `107_unity_sdk_closing.sql`, `110_unity_sdk_1_0_3.sql`
Docs: SDK section renamed `SDKs`; new pages `sdks`, `godot-sdk`, `unity-sdk` (hidden until 105 publishes it); Unity tag bumped (`#upm/v1.0.1`, `v1.0.2`, `v1.0.3`).

### `108_guest_cleanup.sql`
Adds `players.last_seen_at`, `game_tokens.guest_days` (0 keeps guests), `game_tokens.guests_from` (default `-infinity`; moves while a game is stopped so a lock never makes guests look gone); index `players_idle_guests`.

### `109_guest_cleanup_docs.sql`, `111_rooms_memory_docs.sql`, `112_rooms_update_docs.sql`
Docs only: guest cleanup, what a room keeps, rooms end with `stop` on server update.

### `113_rollouts.sql`
Creates `rollouts` (per release sequence: state running/paused/failed/done/replaced, `wave` default 5, `canary_minutes` default 30) and `rollout_members` (position, state, progress, `ask_id`). The main rolls out a release: one canary node first, then waves.

### `114_google_players.sql`, `115_google_players_docs.sql`
Adds `players.google_id` (unique per game), updates `players_guest_or_account` check, adds `game_auth_methods.client_ids`. Docs and Unity tag `v1.1.0`.

### `116_payments_switch.sql`, `118_payments_note.sql`
Adds `site_settings.payments_enabled` (default true) and `payments_note`.

### `117_operations.sql`
Creates `store_listings` (npm, Godot stores, Unity; version shown vs latest GitHub release), `servers` (costs), `aws_costs`; adds AWS check columns on `site_settings`.

### `119_plan_requests.sql`
Adds `site_settings.plan_requests`; creates `plan_requests` (kind individual/company, status). Unique partial index: one pending request per account.

### `120_balance.sql`
Creates `balance_topups` and `balance_entries` (kind topup/use/refund, unique `source`). Adds `users.balance_floor_cents` (removed in 121).

### `121_extra_regions.sql`
Adds `games.extra_regions`; allows overage reason `hour`; adds `users.stop_regions_cents` (default 200) and `stop_game_cents` (default 50) with check `stop_regions_cents >= stop_game_cents`; drops `balance_floor_cents`.

### `122_notifications.sql`
Creates `user_telegram`, `telegram_codes`, `notices_told`, `spend_samples`; adds `users.notifications` JSONB.

### `123_balance_docs.sql`, `125_notifications_docs.sql`, `126_notifications_drawer_docs.sql`
Docs: new page `balance` and a balance section in plans-and-billing, then notices renamed notifications, then the drawer.

### `124_revenue.sql`
Creates `billing_transactions` (kind plan/overage/balance/other) with index on `(environment, completed_at)`.

### `127_incident_hidden.sql`
Adds `incidents.hidden`. Every down region opens an incident; short ones are hidden.

## Settings, constants and limits

| Name | Value | Meaning |
| --- | --- | --- |
| `game_logs` TTL | 2592000 s (30 days) | Scylla logs expire by themselves |
| tick_rate (loops) | 1 to 60 | Loop speed |
| tick_rate (rooms) | 1,2,4,8,16,32,64,128 | Room speed |
| room max_players | 1 to 1000 | |
| room lifetime | 10 to 86400 s | |
| token days | 0 (never) to 3650 | |
| rollouts wave / canary | 5 / 30 min | defaults |
| stop_regions / stop_game | 200 / 50 cents | defaults |
| guests cleanup | `guest_days` 0 | keeps guests for good |

## Things that bite

- Never add to a migration that was written. The dev server may have run it. Use the next number (this happened with 040/041).
- A file runs in one transaction. A single failing statement rolls back the whole file and stops the start.
- Order is by file name, so number prefixes must stay three digits.
- Docs migrations use `replace` on text. If an admin changed that text by hand, the replace does nothing, on purpose.
- Scylla `.cql` files must end every statement with `;` and say `IF NOT EXISTS`, and comment lines must start at the line start with `--`.
- Postgres storage counters are kept by triggers, do not update them in code.
- `schema_migrations` is created by the runner, not by a file.

## How to change it

1. New Postgres table or column: create the next `backend/migrations/NNN_name.sql`. Start with a one-line `--` reason. Do not edit older files.
2. Fix or add a docs page: a new migration with `UPDATE docs SET body = replace(body, $old$...$old$, $new$...$new$) WHERE slug = '...'` or `INSERT INTO docs (...) ... ON CONFLICT (slug) DO NOTHING`.
3. New Scylla table: new `backend/cql/00N_name.cql` with `CREATE TABLE IF NOT EXISTS`. Never alter an old file.
4. Widen a CHECK: drop the constraint and add it again in a new file (see 006, 013, 051, 055, 079, 121).
