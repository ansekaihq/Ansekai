# backend-migrations — part 2: migrations 128 to 227 (Content, member keys, billing fixes, worlds, sync, codes and mails, limits, counters, mails of games)

## What this part is

Ansekai is the game backend of this project: accounts, saves, a realtime database, files, rooms and more. Its main database is PostgreSQL. Every change to the database shape is a small `.sql` file in `Ansekai/backend/migrations/`, named with a number, for example `128_content.sql`. This part covers files 128 to 219, in number order.

Most files here are of two kinds. The first kind changes the database: new tables, columns, triggers. The second kind, the ones ending in `_docs.sql`, only change the text of pages in the `docs` table (the Docs site that is written in the admin Docs tab). Docs pages are data, so changing them is a migration too. Those files use `UPDATE docs SET body = replace(body, old, new) WHERE slug = '...'`: if the old text is not found, nothing changes and nothing fails.

Some words used below. A "main" is the central server of a cluster, a "member" or "node" is any server in the cluster (gossip is how members tell each other who is alive). A "room" is one running match of a game, a "room template" is the saved setup rooms are made from. A "world" is the still collision of a level (floors, walls) that a room uses to check moves. "Synced objects" (AnsekaiSync) are objects a player moves that every client in the room sees the same. "Kura" is the object store, "Kumi" is the visual scripting that compiles to Luau, "Paddle" is the payment provider.

## How it works from start to finish

The runner is in `Ansekai/backend/src/db/migrations.cpp`. It lists the `.sql` files that aren't in `schema_migrations`, sorted by name, and for each it runs `BEGIN`, executes the file, inserts the name, and commits. So one file is one transaction and runs once, whole or not at all. It runs at the start of the server, and with `ansekai --migrate` before a release takes over from the server that runs; the details are in [backend-db](../backend-db/part-1.md#srcdbmigrationscpp--the-migration-runner).

```
start -> list *.sql -> sort by name -> skip names already in schema_migrations
      -> BEGIN -> run file -> INSERT name -> COMMIT
```

Because the sort is by file name, the number prefix decides the order (three digits, so 128 comes before 129).

## Files

### `128_content.sql` — tables for Content (texts in many languages and remote config)

Creates the draft, the versions and the ready answers of the Content module. The panel edits a draft; a publish freezes it into a version that never changes; the game reads the live version.

#### Tables
- `content_settings`: one row per game (`game_id`, cascade delete). Holds `languages` (default `{en}`), `default_language`, `live_version` (0 while nothing was published) and `changed` (draft edited since the last publish).
- `content_texts`: one text of the draft, key `(game_id, key)`, `"values"` JSONB like `{"en":"Play","tr":"Oyna"}`.
- `content_config`: one remote config value, `type` checked to `bool`, `int`, `float`, `string`, `json`, and `value` JSONB.
- `content_versions`: what a publish froze: `default_language`, counts `texts` and `config` (for the panel list). A rollback makes an older one live again.
- `content_bundles`: the answer a game gets for one language of one version, built once at publish: `body`, `etag`. Key `(game_id, version, language)`, foreign key to `content_versions` with cascade. A text missing in a language already holds the default language's text.

Code that uses them: `Ansekai/backend/src/content/content.cpp`.

### `129_content_docs.sql` — the Content docs page

Inserts the `content` page (section Modules, position 160) with `ON CONFLICT (slug) DO NOTHING`, so an existing page is not overwritten. It explains the panel, language fallback, SDK examples (Web, Godot, Unity, C), ETag/304 starts, the HTTP route `GET /api/content?language=` with header `X-Ansekai-Key`, and the MCP tools. It also adds a row for `read_content, save_content, publish_content` into the `ai-assistants` page table.

### `130_seo_description.sql` — new link-preview description

Updates `site_settings.content` (the landing editor's JSON) for `en` and `tr`: sets `seo.description` to a new text, only where no description exists (`IS NULL`). The old default described only one browser SDK.

### `131_content_last_version.sql` — never reuse a deleted version number

Adds `content_settings.last_version` (default 0), fills it from the larger of `live_version` and the highest existing version, and adds one sentence to the `content` docs page: a version that is not live can be deleted and its number is never used again.

### `132_content_everywhere_docs.sql` — Content in the module lists and SDK pages

Only docs. Adds Content to the module lists of `introduction` and `how-it-works`, the word "content" to `sdks`, the `no_content` error to `errors`, a Content section to `web-sdk`, `godot-sdk`, `unity-sdk` and `native-sdk` (before Rooms / Realtime Database / Files headings), and rewrites parts of the `content` page about the new panel (language chips, side by side table, "Only missing", starter config values, "Show all" versions).

### `133_content_module_docs.sql` — Content is HTTP only

Only docs. `connections` and `limits-and-access` mention Content. The `content` page gets "Why HTTP" (the ETag and 304 cache is part of HTTP), "Settings" (tabs Connection, Security, Rate limit, Access) and "What is public" (the game key ships inside the game, so everything is public).

### `134_seo_description_saved.sql` — fix old saved default description

The landing editor saved every field, so the old default description stayed as if the admin wrote it, and 130 skipped it. This updates `en` and `tr` descriptions only when they equal the old default word for word. A description the admin wrote stays.

### `135_member_keys.sql` — every member signs with its own key

Adds `site_settings.member_private` and `member_public` (text, default empty) and `network_members.member_key` (text). The main signs the public half into a member's certificate. Reason: one broken-into member can no longer speak for another; the gossip key only keeps strangers out. All use `IF NOT EXISTS`. Used by `Ansekai/backend/src/network/` (peers, gossip, network).

### `136_member_keys_docs.sql` — cluster page about member keys

Only docs, on the `cluster` page: certificate wording, signed gossip, per-member keys, rotation gives new gossip and network keys, protocol format 2 (used once the certificate carries the key; older members speak 1 until updated).

### `137_forget_member_docs.sql` — forgetting a member

Docs: the admin can forget a member whose disk is gone; its name stays free so a fresh install can join under it.

### `138_room_home_docs.sql` — rooms on other servers

Docs: a member may open a room on another server only for a game it is the home of (home = the server a game lives on); the server asks the main.

### `139_billing_fixes.sql` — plan history and an "unsure" charge status

- Creates `plan_history (user_id, plan, since)` with index `plan_history_user`. Use above a plan is charged against the plan of its month, not the current plan.
- Backfills one row per user that has none, from `users.created_at`.
- `keep_plan_history()` trigger function plus trigger `users_plan_history` (after insert or update of `plan` on `users`): writes a row on insert or when the plan really changed. Every way a plan changes goes through it. It is dropped and recreated, so it is safe to re-run.
- `overage_charges`: the status check now allows `waiting`, `charged`, `failed`, `uncollectible`, `unsure`, and a new column `sent_at`. Why: Paddle has no idempotency keys, so a charge whose answer never came is not sent again until Paddle's transactions show it did not happen. Code: `Ansekai/backend/src/billing/billing.cpp`.

### `140_trials.sql` — free trial switches

Adds `site_settings.trials` JSONB default `{}`. The admin turns the trial of each paid plan on or off; a plan not named keeps the trial its Paddle price has.

### `141_prices.sql` — Paddle prices per environment

Adds `site_settings.prices` JSONB default `{}`, shape `{"sandbox": {"sell": [...], "old": [...]}}`. Since 1.25.0 every price stands here, the env file is read once. Old ones are not sold, but a subscription on one keeps its plan.

### `142_google_link_docs.sql` — Google sign in and password registrations

Docs on `authentication`: a registration never proved its email, so once Google signs in the same email, the player signs in with Google and the password of the registration is lost.

### `143_content_storage.sql` — Content counts in storage

Why: 5000 texts in 50 languages and 50 versions of 2 MB bundles could put gigabytes in PostgreSQL that no plan paid for.
- `game_storage.content_bytes` column.
- `add_content_storage(game, change)`: finds the game owner; if the game is gone or change is 0 it returns; otherwise adds to `game_storage.content_bytes` (upsert) and to `users.storage_bytes`.
- `count_content_texts()`, `count_content_config()`, `count_content_bundles()`: trigger functions that compute added minus removed octets (key plus value, or the bundle body) for insert, update or delete, and call `add_content_storage`.
- Three `AFTER INSERT OR UPDATE OR DELETE` row triggers `content_texts_storage`, `content_config_storage`, `content_bundles_storage` (dropped first, so re-runnable). `177` replaced them and their functions with triggers for each statement.
- `leave_storage()` is replaced: when a game goes, the owner loses `data_bytes + realtime_bytes + content_bytes` of storage and its `file_bytes`.
- Backfill: computes the current content bytes of every game and then recomputes every user's `storage_bytes`.

### `144_login_devices.sql` — known browsers

Creates `login_devices (token_hash PK, user_id, created_at)` with an index on `(user_id, created_at)`. Fifty wrong passwords from strangers make an account wait, but the owner's own browser (known by a cookie) goes on. The cookie only lets a sign-in try; password and code are still asked. Code: `Ansekai/backend/src/auth/routes.cpp`.

### `145_physics_limits_docs.sql` — physics page limits

Docs on `physics`: a 2D world has 65536 divided by `maxBodies` sensors (at least 4); vectors and options are read as plain tables, no `__index` runs.

### `146_room_ended_heard.sql` — hear a room's end once

Adds `rooms.ended_heard` BOOLEAN default false. The member that ran a room on another server repeated its end and each time its use was billed to the game. The flag makes the end count once. Code: `Ansekai/backend/src/rooms/`.

### `147_signed_link_docs.sql` — signed links follow the game

Docs on `files`: a signed link still obeys a stopped game, the overage limit, and addresses and rates set for files.

### `148_link_bytes_docs.sql` — what ends signed links

Docs on `files`: deleting the file, new bytes, another access, or a new token secret ends every earlier link.

### `149_hardening_docs.sql` — three small docs limits

Docs: `rooms` (a step sends at most 1000 messages and 4 MB, a broadcast counts once per player), `physics` (`moveTo` seconds between 1/240 and 3600), `native-sdk` (`insecure_tls` only skips the check for localhost and 127.x).

### `150_worlds.sql` — worlds tables

- `worlds`: id, `game_id`, `name`, `engine` (checked: `panel`, `unity`, `godot`), `version` (newest, 0 before the first), timestamps, unique `(game_id, name)`. One from an engine is locked; a new export is a new version.
- `world_versions`: key `(world_id, version)`, `hash`, `size`, `bodies`, `triangles`, `source` JSONB. A version is one file in Kura at `worlds/<game>/<hash>`; equal bytes share it. Index `world_versions_hash`.
- `world_file_gone()` plus trigger `world_versions_gone` (after delete): if no other version of that game uses the hash, it inserts the object path into `storage_trash` (or resets `due_at` to now). The trash sweep then removes it from Kura. Code: `Ansekai/backend/src/worlds/`.

### `151_room_worlds.sql` — templates name a world

Adds `room_templates.world_id` (FK to `worlds`, `ON DELETE SET NULL`) and, on `room_template_versions`, `world_id`, `world_version`, `world_hash`, plus a partial index on `(world_id, world_version)`. Publishing keeps the version the world has then, so a running room never changes level.

### `152_kick_suspicion.sql` — kick threshold

Adds `room_templates.kick_suspicion` REAL, NULL or strictly between 0 and 1. NULL means nobody is kicked.

### `153_worlds_docs.sql` — Worlds and Synced objects pages

Inserts two pages in section "Server code": `worlds` (position 252: Unity and Godot export, panel, templates, room code, your own exporter, limits) and `sync` (position 254: Unity, Godot, as calls, what the room checks, cheats, lag, limits). Then updates `physics` (`world:castShape`), `rooms` (World row, `cheat` handler, `ansekai.room.world`), `unity-sdk`, `godot-sdk` and `native-sdk` (sync section with `ansekai_sync_*` calls).

### `154_unity_sdk_1_3_0.sql` — Unity install tag

Replaces `#upm/v1.1.0` with `#upm/v1.3.0` on `unity-sdk`.

### `155_world_objects_docs.sql` — moving objects of the world

Docs: objects that move (`world:object(key)` and its calls), the `objects` list in the exporter JSON (key 1 to 64 letters, digits, `-`, `_`; `motion` dynamic or kinematic; `mass`), "Objects of the server" on `sync`, limits (objects of the world count toward 8 per player and 256 per room; 30 m/s when held), and the native event wording.

### `156_cheat_logs.sql` — cheat reports table

Creates `cheat_logs (id BIGSERIAL, game_id, template_name, failed, message, created_at)` and index `(game_id, id DESC)`. Used on servers without ScyllaDB, like their log lines; the panel lists them. Code: `Ansekai/backend/src/logs/logs.cpp`.

### `157_interest_radius.sql` — interest radius

Adds `room_templates.interest_radius` REAL, NULL or between 1 and 10000 meters. NULL sends every object to everyone.

### `158_sync_part3_docs.sql` — sync in Web and WebGL, interest, cheats

Docs: Web row in the sync call table, Web events, cheat list in the Rooms tab, an "Interest" section, a "Synced objects" section in `web-sdk`.

### `159_world_editor_docs.sql` — world editor

Docs on `worlds`: the panel editor (add shapes, gizmo).

### `160_room_sync_docs.sql` — read synced positions in room code

Docs on `sync`: `ansekai.room.sync.position(player)` (Kumi: "Synced position") with a pickup example.

### `161_cube_party_docs.sql` — Cube Party demo

Docs on `godot-sdk`: the demo's cubes are synced bodies.

### `162_unity_sdk_1_4_0.sql` — Unity install tag

Replaces `#upm/v1.3.0` with `#upm/v1.4.0`. Must come after 154.

### `163_sync_holding_docs.sql` — audit of the sync

Docs: a held ball still falls (new report kind `float`, suspicion 0.25), kinematic wall delay uses the lowest round trip (300 ms at most) plus 200 ms, deploy key cheats route omits emails, `setPosition` lets a holder go first.

### `164_email_checks_docs.sql` — email check rate and ball glue

Docs: `email_taken` is rate limited to 100 per hour per address in a game; a held object that keeps pushing into its holder is taken back.

### `165_oauth_redirects.sql` — redirect addresses

Deletes waiting `oauth_requests` whose `redirect_uri` is no address (a scheme like `javascript:`, or a space, a control letter, a quote, a brace or a backslash in it) and every program in `oauth_clients` that has one in its `redirect_uris`, with all that belongs to it. Such a program registers again.

### `166_codes_and_mail_order.sql` — codes of an email, order of mails, used Google tokens

- `email_codes.mailed` BOOLEAN: which rows sent a mail and hold a code. A code belongs to its email now, so all waiting codes are deleted once.
- `mail_outbox.priority` SMALLINT (0 codes of accounts, 1 sign ups, 2 the rest, the default) and `expires_at` (a code that ran out isn't sent). The partial index `mail_outbox_waiting` is made again on `(priority, id)`.
- Table `google_tokens_used` (`token_hash` primary key, `used_at`, `expires_at`, index on `expires_at`): the ID tokens of Google players signed in with, until they run out.

### `167_purged_games.sql` — what purged games left

For every game with `purged_at`: deletes its rows in `content_versions` (its bundles go with them), `content_texts`, `content_config`, `content_settings`, `deploy_keys` and `data_leases`. `purge_game` does the same from now on; the triggers take the bytes of the content off the cloud saves of the account.

### `168_limits_docs.sql` — limits in the docs

Docs. `worlds`: totals of vertices, hull points and samples, memory of the shapes, uploads of a game. `files`: how many files a game keeps. `errors`: `too_many_files`, and `rate_limited` for wrong passwords. `authentication`: a section "Wrong passwords", and that an ID token of Google signs in once. `configuration`: codes of eight letters and five mails. `installing`: the setup code.

### `169_connection_limits_docs.sql` — how long a connection lives

Docs. `configuration`: `ANSEKAI_ADDRESS_LIMIT` and `ANSEKAI_SOCKET_QUIET`. `connections`: a section "How long a connection lives" (the ping of a WebSocket that says nothing, a client that reads nothing, an upload that stops, 256 connections of one address on each port).

### `170_shares_docs.sql` — the time a game has on the server

Docs. `plugins`: 256 rpcs and 64 timers of a plugin, how long a run and one of its calls may take. `loops`: the waits of all loops of a game, ten times their code time in a second. `rooms`: the time all rooms of a game share on a server, and that their ticks come late when they take more.

### `171_sync_objects.sql` — the template says what a synced prefab is

`room_templates.sync_objects` (JSONB, not null, `[]`): the shape, the center, the speed, the step and the skin a room checks each prefab with, read by `rooms::read_prefabs`. It came from the client that made the object before.

Docs. `sync`: a section "What the template says", how time, speed, interest and the number of objects are counted, that a template with entries needs one for every prefab, and that one without any only checks the speed. Every page with `ansekai.room.kick`: that a kicked player waits a few seconds, and `ansekai.room.spectate`. `rooms`, `web-sdk`, `native-sdk`, `unity-sdk`, `godot-sdk`: where the shape and the speed are set now. `errors`: `kicked`, `line_full`, `too_many_spawns`, `too_soon`, `unknown_prefab`.

### `172_billing_floors.sql` — what was used under a higher limit stays owed

New table `overage_floors` (`user_id`, `month` as `YYYY-MM`, `cents` >= 0, primary key on user and month, goes with the user): what an account used above its plan in a month under a limit it lowered later. `keep_used` in `billing.cpp` writes it when a limit goes down, `used_above` reads it.

Docs. `plans-and-billing`: a section "When a card is refused", how often a charge is tried, that use above the plan stops after the second refusal, where the open amount and **Try again** are, that a payment taken back through the bank stops it until the bank gives it back, and that a lower limit holds only what comes after it.

### `173_join_codes.sql` — join codes, forgotten keys, the login of ScyllaDB

New table `network_invites` (`code_hash` as primary key, `name`, `created_at`, `expires_at`, `used_at`, `used_by`): the codes the admin made for new servers, only the SHA-256 of their secret. `name` empty lets any server use it. New table `network_forgotten` (`member_key` as primary key, `name`, `forgotten_at`): the keys of members the admin forgot, a certificate with one of them isn't good anymore though the name is free, and the months signed with it stay on the bill.

`network_removed.member_key` (text, empty by default): what a member that is out signed its use with, its months stay on the bill. `network_members.signs_keys` (boolean, false): a member that signed its question for the keys once always has to. `site_settings.scylla_user` and `scylla_password` (text, empty): the login of ScyllaDB from the Network page, the password locked with `site::secrets::seal`.

### `174_join_docs.sql` — the docs of the network

`cluster`: how a server joins with a code, that only the main admits and its key comes with the code, what happens to a name, the login and TLS of ScyllaDB, signed rows, which databases the Network page shows, calls that are for one member and good once, format 3. `configuration`: `ANSEKAI_NETWORK_KEY` takes a join code, `ANSEKAI_NETWORK_SEEDS` is gone, `ANSEKAI_SCYLLA_USER`, `ANSEKAI_SCYLLA_PASSWORD` and `ANSEKAI_SCYLLA_CA`. `installing`: a game node joins with a code.

### `175_gossip_incarnation.sql` — the number a server says it is alive with

`site_settings.gossip_incarnation` (bigint, 0): the last incarnation this server told the others. The next start goes on above it, also when the clock was ahead before and went back.

### `176_infrastructure_docs.sql` — the docs of deleted files, sums and servers that are away

`files`: an upload brings what it named and ends within 12 hours, bytes of a deleted file stay two days. `cache`: a deleted player takes its keys along, a smaller limit drops the keys nobody used for the longest. `player-data` and `errors`: a sum no number can hold, `upload_too_slow`, the depth of JSON, ids in small letters. `rooms`: what happens while the home is away and who has the last word on a key. `configuration`: `ANSEKAI_KEEP_DELETED`, `ANSEKAI_FILE_CHECK`. `cluster`: the time and size of a call to a member, slow name servers, a home that was taken out.

### `177_count_by_statement.sql` — counters by statement, and sizes in the trash

`storage_trash` gets `bytes` (the size of an object, empty until somebody looked in the store) and `game` (made from the name of the object). So a game can only have so much waiting there, and the biggest go first when the disk is short.

Every game has its row in `game_storage` from its first moment: the trigger `games_counters` with `start_counters()` makes it with the game, and the games that had none get it here. Whoever writes takes this row before any other (`data::line_up`), and a row that isn't there yet can't be taken.

What a game takes is counted once for each statement and not once for each row. A statement that deleted many rows changed the same two counters for every one of them, each change a little slower than the one before: 18,000 rows took 13 seconds and take 0.03 now. The triggers read the changed rows of the statement (`REFERENCING OLD TABLE AS removed NEW TABLE AS added`), add them up by game and call the helper once.

| Table | Triggers | Helper |
| --- | --- | --- |
| `player_data`, `realtime_nodes` | the old one for each row stays for INSERT and UPDATE, where one row is written at a time; `player_data_removed`, `realtime_nodes_removed` for DELETE | `add_storage` |
| `content_texts`, `content_config`, `content_bundles` | `<table>_added`, `<table>_changed`, `<table>_removed` | `add_content_storage` |
| `storage_files` | `storage_files_added`, `storage_files_changed`, `storage_files_removed`; the last two also put the old object into `storage_trash` with its size | `add_file_storage`, new here |

### `178_access_ends_at_once.sql` — one number for everything that opens an account
`users.access_epoch` goes up when the password or the e-mail of an account changes; `email_codes` and `second_factor_tickets` carry the number they were made with. What waits when the migration runs has 0 like its account and goes on. `oauth_tokens.names_family` tells refresh tokens that name their family from older ones. An index finds the codes of an account.

### `179_billing_starts.sql` — use is only paid for while payments run
`billing_spans` keeps when payments ran and in which environment of Paddle: `started_at` in milliseconds is empty until every account was measured once and 0 for payments that ran before this was kept, `ended_at` is empty for the one that runs (one at most, by its index). `overage_use` keeps for each account, month and server the numbers that were seen last (`seen`, `seen_at`) and how much of them has a price in each environment (`counted`); the server of the main is the empty name. `billing_servers` keeps until when each server told everything. Written by `billing/counted.cpp`. The page `plans-and-billing` says that use without payments is free.

### `180_rooms_elsewhere_docs.sql` — the docs of rooms that code opens and of rooms on other servers
Changes the page `rooms` of the docs with `replace` on its text: a room that code opens starts once its run is saved, a call that waits for the home ends after ten seconds, and 32 MB of a game may wait on another server.

### `181_limits_docs.sql` — the docs of limits
Changes sentences on the pages `cache`, `cluster`, `configuration`, `files`, `errors`, `player-data`, `luau`, `physics`, `worlds` and `lag-compensation` with `replace`: what a key of the cache takes in memory, the slowest upload, `player_not_found`, `database_unavailable` and `connection_lost`, and how code, a step of a world and a crash end.

### `182_cache_parts_docs.sql` — the docs of the parts of the cache
Changes a sentence on the page `cluster`: only what an account uses of its part counts, the parts get smaller when the accounts use more of them than there is.

### `183_use_by_membership.sql` — a server that joins again counts from nothing
`overage_use.joined` says when the membership of the server began that the kept numbers are of, in milliseconds, 0 for one that is over and for the main itself. `joined_for` is the `seen_at` it was written with: a main that goes back to an older build changes `seen_at` alone, and `joined` counts no more then. Rows from before are empty, the next look of `billing/counted.cpp` fills them in.

### `184_room_writes.sql` — what a home did for rooms on other servers
`room_writes` keeps for each game and server of its rooms the number of the last write that is done, under the name the server gave its side of the game, saved in the transaction of the writes. It is a table of its own because nobody else locks its rows. `rooms.told_use` is what a room on another server used in all when its home counted it last, and `told_at` the moment of the beat that said it: a main on an older build moves `beat_at` alone, the total counts no more then. Both are for an answer that got lost: what comes again counts once, also after a start of the home. Written by `rooms/network.cpp`.

### `185_files_counted.sql` — the files of a game are counted
`game_storage.files` counts the files of a game beside their bytes, the triggers of `storage_files` keep it (`add_files`). An empty file takes no bytes, and the limit of an account needs the number for all of its games. The second lock has 300 ms: an older server beside it takes the two tables in either order, and the migration goes back before PostgreSQL ends an upload for it.

### `186_resting_code_docs.sql` — the docs of code that rests
Changes a sentence on the pages `luau` and `files`: the code of a game the server ended with rests, and the files of an account count together.

### `187_unity_sdk_1_4_2.sql` — Unity install tag
Replaces `#upm/v1.4.0` with `#upm/v1.4.2` on `unity-sdk`. Must come after 162.

### `188_game_mail.sql`: the mail accounts of games and their mails
Table `game_mail_accounts`: one mail address a developer connected to a game, with `host`, `port` (465, 587 or 2525), `username`, `password` (locked with the key of the server), `per_day` (what the provider takes in a day) and `is_main` (one of a game, by an index). `tested_at` is empty until a test came through, players get nothing before. `rest_until`, `rests`, `texts_refused`, `slow_until`, `served_at`, `last_stage` and `last_code` are the memory of the sender about the account.

Table `game_mails`: a mail that waits and what became of the others. `type` is `reset`, `verify`, `change`, `move`, `custom` or `test`, `state` is `waiting`, `sent`, `unsure` or `failed`. `priority` puts codes first, `next_at` and `expires_at` say from when and until when it goes out, `dedupe_key` is the key code gave it (one of a player, but for failed ones). `to_address` is only there for a test: every other mail reads the address when it goes out. `player_id` has no foreign key on purpose, a mail written in the transaction of server code would make others wait for the player.

Code: `backend/src/game_mail/`, see [backend-game-mail](../backend-game-mail/README.md).

### `189_player_codes.sql`: a proven email and the codes for it
`players.email_verified_at` is when a player proved the email. Players of Google with an address of `gmail.com` count as proven at once. `players.access_epoch` goes up whenever the old ways into an account close, like `users.access_epoch` of 178 does for accounts of the panel. Table `player_codes`: a ticket (its SHA-256) for a code, with its `purpose` (`reset`, `verify`, `change`), the address the code goes to, `from_address` and `both_codes` for a change, the `access_epoch` it was made with, `mailed`, `tries` and `expires_at`. The code itself isn't there, it is made from the ticket with a key on the disk of the server. Written by `players/codes.cpp`.

### `190_mail_templates.sql`: what the mails of a game look like
Tables `mail_templates` (the name code calls it, the newest `version`), `mail_template_versions` (`content` as JSONB, a save is a new row and none ever changes), `mail_images` (a PNG as bytes) and `mail_looks` (the color and the logo of the mails with codes). `game_mails` gets `template_id`, `template_version` and `params`, the values of the mail, which are emptied when it is done.

### `191_mail_refusals.sql`: what a player doesn't want
Table `mail_refusals`: a player said no to one template or to everything from one address, by their name and not by their id. Table `mail_links`: what the link below a mail stands for, under a random key of 256 bits. It has the mailbox the mail went to, so an old mailbox of a player changes nothing for the new one. `player_id` has no foreign key, the sender would wait for whoever holds the player.

### `192_mail_template_images.sql`: which pictures a version shows
`mail_template_versions.images` lists the pictures of a version, so the cleaning finds the ones no version has without reading texts. `mail_refusals.template_id` keeps the id beside the name and is part of the primary key: a no counts for this template whatever it is called later. Indexes for the cleaning and for the mails that wait with a version.

### `193_mail_queue.sql`: the queue of the mails of games
Done mails stay when their account is removed, so the key of a mail that went out and the ten a day of a player count on. `game_mail_accounts.texts_rest_until`: until when what code sends rests after refused texts, codes go on. Table `mail_template_names`: the names a template had. Indexes for the tests that wait and for old mails.

### `194_mail_accounts_apart.sql`: a mail keeps the id of a removed account
Drops the foreign key of `game_mails.account_id` and its index. Taking the id out of a month of mails would hold up everybody who waits for one of them.

### `195_hero_scenes.sql`: the scenes of the landing
`site_settings.hero` (JSONB, `{}`): the scenes behind the headline of the landing as the admin set them, with their order and texts. Empty shows the ones that come with the server. Table `hero_files`: the videos and pictures of new scenes (`kind`, `content_type`, `size`, `etag`), their bytes are in the file store under the same id. Code: `site/hero.cpp`.

### `196_mail_docs.sql`: the docs of Mail
Inserts the page `mail` (section Modules, position 170) with `ON CONFLICT (slug) DO NOTHING`. Changes `authentication`, `luau`, `plugins`, `kumi`, `web-sdk`, `godot-sdk`, `unity-sdk`, `native-sdk`, `errors`, `introduction` and `plans-and-billing` with `replace`: codes by mail, `ansekai.mail`, the hook `player.verified`, the calls of each SDK, the new error codes and the addresses of each plan. `unity-sdk` and `connections` also get a clearer example of rooms and how a browser joins a room.

### `197_mail_languages.sql`: designs of the mails with codes, languages of templates
Table `mail_code_designs`: how the mails with codes of a game look, one row for each `kind` (`reset`, `verify`, `change`), with `content` as JSONB and `images`, the pictures the cleaning keeps. The words of these mails are of the server and stand in no row. A kind without a row has the color and the logo of `mail_looks` (190).

The languages of a template need no column: its texts stand in the `content` of a version. Versions from before stay as they are, the server reads both forms. The language a mail goes out in is `game_mails.locale` of 188.

### `198_mail_languages_docs.sql`: the docs of languages, the editor and the looks
Changes `mail` with `replace`: where addresses are connected (the settings of a game, tab Mail), the editor and its parts, languages and what happens with one that is missing, preview and test, the mails with codes, `language` and `no_language` of `ansekai.mail.send`, and Kumi. `authentication` and `errors` say too that the address is in the settings. Must come after 196.

### `199_mail_pictures_docs.sql`: the docs of QR codes, fonts and pictures
Changes `mail` with `replace`: the QR code in the list of parts, fonts for the whole mail and for a part, what a QR code holds and how it looks, a picture in the mail or from a URL, its own height, and the parameter **Address of a picture**. No table changes: a font, a QR code, an address and a height of a picture stand in the `content` of a template or a design. Must come after 198.

### `200_usage_days.sql`: what a game used on each day
Creates `usage_days` with a row for each game and day (UTC): the numbers of the four monthly tables, and the part of rooms apart from the one of loops. The meter writes it beside the months in one transaction. An index by day helps to delete old ones. Nothing is filled in for the time before: that use has no day.

### `201_costs_docs.sql`: the docs of Costs
Changes `plans-and-billing` with `replace`: a section **Costs** below the bill, with what each service counts and what the page can't tell.

### `202_jams.sql`: game jams
Creates `jams` (name, link, code, the four limits, places, end), `jam_members` (who joined, how, with which itch.io account, and `game_id`, the game in the place the jam gives; a game is in one place at most) and `itch_accounts` (one itch.io account for one account here). Adds `games.extra_limits`, what the jam of a game adds to the plan with the second it ends, `users.jams_unsettled`, the mark of an account whose loops and other servers don't follow yet, and `site_settings.itch_client_id`.

### `203_jams_docs.sql`: the docs of game jams
Changes `plans-and-billing` and `admin-side` with `replace`: what participants get, how they join and pick the game for a jam, and how the admin adds a jam.

### `204_jams_by_hand_docs.sql`: jams typed by hand
Adds to `admin-side` what to do when itch.io keeps the server off its pages.

### `205_jams_by_code_docs.sql`: jams with the code alone
Changes `plans-and-billing` and `admin-side`: nobody signs in with itch.io any more, the code is the only way in and its link may stand on the page of the jam.

### `206_ready_mail.sql`: addresses of ours for the mails of games
Gives `game_mail_accounts` a `kind` (`own` or `ready`) and an address for replies. On the main: `ready_names` (the part before the @, with its game), `ready_mails` (every mail handed to Amazon for a month, without its address), `ready_blocked`, `mail_testers` and `mail_limit_requests`. Accounts get the approved number of mails a day and what stops them, the settings of the site the switch and its check. `mail_usage` and `usage_days.mails` count them for the bill. `players.email_sure_at` says when a mail from one of these addresses or Google proved the address of a player, and `player_codes.ours` that a code went out from one. Nothing is filled in for the players there are: nobody can tell which way their codes went, so the next sign in with Google or one more code brings it.

### `207_jam_gifts.sql`: gifts for the people of a game jam
Creates `jam_gifts` (a plan and months, or cents; for everybody, those with a game or one person; now or at the end; when it began, was done or cancelled) and `jam_gift_people` (what became of a gift for each person, once for both). Adds `plan_gifts.source`, unique: what a plan was given for, so nothing is given twice. The kind of a balance entry may be `gift`. `jams.let_in` stays, nothing reads it any more.

### `208_docs_mcp_docs.sql`: the docs over MCP
Changes `ai-assistants` with `replace`: a section **Ask the docs** above **Connect**, with the address `/mcp/docs` that needs no account and how to add it to Claude Code, Cursor, VS Code and others. No table changes, the search over the docs has its index in memory.

### `209_jam_gifts_docs.sql`: the docs of the gifts
Changes `admin-side` (how the admin gives a gift, and who is in at once) and `plans-and-billing` (who signs up with the link is in, and what a gift is) with `replace`.

### `210_ready_mail_docs.sql`: the docs of addresses from Ansekai
Changes four pages with `replace`: `mail` (how a game gets an address, testers, the mails of a day, what keeps the address good, which proof of an email counts, what code hears), `plans-and-billing` (the numbers of the plans, the price, what stops at a limit, and that a plan that was given goes on from the balance), `admin-side` (the page **Mail**) and `configuration` (the six settings of Amazon SES). No table changes, those are in 206.

### `211_plans.sql`: the plans in the database
Makes the table `plans`: the id that is there for good, name and notes in both languages, the price in cents, every limit with its range as a CHECK, and when a plan was stopped and deleted. Solo is the only one without a price and is never stopped or deleted. Solo, Studio and Live are written with the numbers the build had. The CHECK of 002 on `users.plan` goes, an account may have any plan of the table. A node gets the other plans with the accounts that have them. See [`plans.cpp`](../backend-auth/part-1.md#srcauthplanscpp--the-plan-table).

### `212_admin_gate.sql`: opening the admin side, and critical actions
`sessions.admin_until` (until when this session may use the admin side) and `sessions.admin_ready_at` (when a sign in with the password and the second step made it). `second_factor_tickets.with_password`: the first step was the password. `users.admin_fails` and `admin_fails_since`: wrong passwords and codes on the admin side, apart from those of the sign in. Table `admin_confirms`: what waits for the code of a mail, one row for each ticket with hashes, the digest of the request, its words, the tries, and when it was used or runs out.

### `213_plan_prices.sql`: what a subscription pays
`billing_subscriptions` gets `price_id`, `price_cents` and `currency`, written with every event of Paddle. A plan gets other prices over time and a subscription keeps its own: the panel shows it, and the expected revenue counts with it. Rows from before are empty until the hourly check asked Paddle about them once, those in a free trial until the event that ends it. The prices of the plans stay in `site_settings.prices` of 141, the file says which fields their entries have now.

### `214_plans_docs.sql`: the docs of plans, the codes of the admin side and the prices
The page `admin-side` gets the page Plans, opening the admin side with password, app and mail, what asks again, and what to do when no mail arrives. `plans-and-billing` says that the three plans are what a new server starts with, that a plan somebody has never changes, and what it means that one isn't sold any more. `configuration` gets the settings of Paddle, where the prices went and `ansekai --admin-code`. Small changes in `installing`, `balance`, `mail`, `cluster`, `errors` and `rooms`.

### `215_refused_trials.sql`: a trial that must end
One column on `billing_subscriptions`: `trial_refused`. It is true for a trial that began while the admin had the trial of its plan turned off. The server decides it once, when it first keeps the subscription, so a trial that runs already is never ended by the switch. The billing thread ends the refused ones, also an hour later when Paddle was away.

### `216_usage_told.sql`: use over the main
For a network without ScyllaDB, filled on its main. On a node `usage_told` only has the rows the main gave it, for a start while the main is away. `usage_told` has the newest row of each account, kind (`saves`, a month like `2026-12`, `told`) and server, as the server signed it, with when it told it and when the main had it. `most`, `used_until` and `rate` belong to the brake of `usage/brake.cpp`, and the limits count `most` when the row says less by now. `thrown` and `good` are what the admin threw away last and the largest numbers before that. `usage_apart` has rows that say more than they should until the admin decided, with until when the server had told everything before the first of them (`heard`), `usage_left` the months of servers that left. `billing_servers.counts_from` is since when the use on a server counts. `usage/member_store.cpp` writes the first three, `billing/counted.cpp` the last one.

### `217_usage_docs.sql`: the docs of the use over many servers
Changes the pages `cluster` (without ScyllaDB), `configuration` (`ANSEKAI_USAGE_DOLLARS_AN_HOUR`), `installing`, `plans-and-billing` (one space for all servers, and what happens when it is full) and `admin-side` (the card on the Network page) with `replace`.

### `218_new_games.sql`: which servers take new games, and where a member answers
Two columns on `network_members`. `takes_games` is true unless the admin or the setup of the server said no; only the main reads it, when it picks the home of a new game. Gossip never changes it, and a row gossip has to write itself takes none until the admin says so. `addresses` says where a member answered a ping of this server in the last day, with a mark of the gossip key it answered under (`{"key": ..., "at": {ip: seconds}}`): gossip writes it, the list for the firewall and the next start of gossip read it.

### `219_network_docs.sql`: the docs of new games, payment links and locked copies
Changes the pages `cluster` (which servers take new games, where a member is, copies on other servers), `configuration` (the default payment link of Paddle), `installing` and `admin-side` with `replace`. A `replace` that finds nothing says nothing: when two files change the same line, the later one has to look for what the earlier one left there.

### `220_office.sql`: which machine is the main, and what it catches up on
The schema `office`, about this one server and never taken over from another. `papers` has every paper this server saw, `private_key` is filled only for its own one. `here` is one row: the number of a main without a root key, its last starts, how often something of money happened, whether charges are held, when the copy was made and which restore it went through. `told` says which members know the paper of this main. `parts` has what is looked up after a restore with its state, why it waits and the lines for the page. `apart` has accounts another server knows in another way, until the admin chose.

### `221_charges_known.sql`: the number of a charge
`overage_charges.office` is the number of the office a charge was sent under. One that got no answer under an earlier number isn't sent again by itself. An index finds a charge by the transaction of Paddle.

### `222_office_log.sql`: the log of changes
The schema `office` and the tables of the log: `log_word`, `log_fresh`, `log_lines`, `log_batches`, `log_shadow`, `log_armed` and the sequence `log_lost`, see [backend-office](../backend-office/README.md). No trigger is made here: only a main needs them, and the server makes them from the list in `office/tables.cpp`, one table at a time. A migration that made them all at once would hold every table of the main together.

### `223_came_from.sql`: where an account came from
`came_from` on `users`, `email_codes` and `pre_registrations`, with a `CHECK` for 1 to 32 letters a to z, digits and minus. The label waits beside the code of a sign up or beside a request and goes to the account when it is made.

### `224_life.sql`: which life of a server this is
One column on `site_settings`, the second a server was brought to its machine out of a copy or by a move, 0 while it never left the first one. `ansekai --after-restore` writes it (`office/restore.cpp`), `network/life.cpp` reads it.

### `225_way_back_docs.sql`: the docs of coming back and moving
Changes the pages `cluster`, `installing` and `configuration` with `replace`: files of players in the locked copies and how much room they get, how long a copy stays, bringing a server back, moving one, and the later life.

### `226_office_docs.sql`: the docs of the number and the restore
Changes the pages `cluster` (which machine is the main) and `admin-side` (the card After the restore) with `replace`. It looks for the headings `219` and `217` left there.

### `227_log_docs.sql`: the docs of the log and of the labels
Changes the pages `admin-side` (taking back a mistake, where accounts come from) and `configuration` (the settings of the log) with `replace`.

## Settings, constants and limits

| Name | Value | Meaning |
| --- | --- | --- |
| `content_settings.default_language` | `en` | Default language of a game |
| `content_config.type` | bool, int, float, string, json | Allowed types |
| overage status | waiting, charged, failed, uncollectible, unsure | Charge states |
| `worlds.engine` | panel, unity, godot | Where a world came from |
| `kick_suspicion` | 0 < x < 1 or NULL | Kick threshold |
| `interest_radius` | 1 to 10000 or NULL | Meters |
| `game_mail_accounts.port` | 465, 587, 2525 | Ports of a mail server |
| `game_mail_accounts.per_day` | 1 to 10000000 | Mails the provider takes in a day |
| `game_mails.state` | waiting, sent, unsure, failed | What became of a mail |
| `game_mail_accounts.kind` | own, ready | A mail account of the developer, or an address of ours. A game has one `ready` at most |
| `ready_mails.kind` | text, code, test, check | What the main handed to Amazon: a mail of code, a code, a test, or a check of the admin |
| `ready_mails.state` | sending, sent, later, unsure, refused | How far it came |
| `users.mail_stopped` | texts, all or NULL | What of the mails from our addresses is held back |
| `balance_entries.kind` | topup, use, refund, gift | What a row of the balance is |
| `player_codes.purpose` | reset, verify, change | What a code is for |
| `mail_code_designs.kind` | reset, verify, change | Which mail with a code a design is for |
| `mail_templates.name` | small letters, digits and `-`, 40 at most | What code calls a template |
| Content limits (docs) | 5000 texts of 4 KB, 500 configs of 16 KB, 2 MB per language, last 50 versions | From the `content` page text, enforced in code (unclear: not checked here) |

## Things that bite

- Never edit a migration that already ran (project rule): add the next number.
- Docs migrations match exact old text; if a page was edited in the admin, the replace silently does nothing.
- 129 uses `ON CONFLICT (slug) DO NOTHING`, so a later text change must be a new migration.
- 143 replaces `leave_storage()`; any later change to it must copy the whole function.
- 139's trigger is the only place plan history is written; do not insert by hand.
- 134 only touches descriptions equal to the old default.
- 154 and 162 depend on the docs text containing the tag.
- 198 depends on the text of the page `mail` from 196, and 199 on the text from 198. 210 depends on the texts these left in `mail`, and on 203 in `admin-side`. 214 depends on the texts of 210 in `mail` and `admin-side`, and on 209.

## How to change it

1. Add a table or column: create the next file, e.g. `228_name.sql`, use `IF NOT EXISTS` where possible, update the C++ in the matching `src/` module.
2. Change a docs page: new `NNN_name_docs.sql` with `UPDATE docs SET body = replace(body, $old$...$old$, $new$...$new$) WHERE slug = '...'`; copy the old text exactly.
3. Add a docs page: `INSERT INTO docs (slug, title, section, position, body, published) ... ON CONFLICT (slug) DO NOTHING`.
4. Count new stored bytes for a plan: a bytes column and a helper like in 143, triggers for each statement like in 177, a backfill, and update `leave_storage()`.
