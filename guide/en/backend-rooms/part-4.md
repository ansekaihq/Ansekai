# backend-rooms — part 4: routes.cpp, sync.cpp, watch.cpp (HTTP routes, object sync with anti-cheat, change watching)

## What this part is

This part has three files of `Ansekai/backend/src/rooms/`. Together they are the "outside edge" and two helpers of the rooms feature.

First, some words. **Ansekai** is the game backend (the whole project). A **game** is one customer game that runs on it. A **room** is one live session of a game (for example one match of 8 players). A **template** is the recipe of a room: a Luau script (Luau is the small scripting language the project uses; **Kumi** is the visual way of making such scripts, saved as a "graph") plus numbers such as tick rate and max players. A **tick** is one step of a room's loop; the **tick rate** is how many per second. A **plugin** is customer Luau code that runs on the server. **main** is the central server with the database; a **node** is an extra server in another region; the **home** of a game is the server that keeps that game's data. A **world** is a level exported from Unity/Godot (walls, doors, balls) that the server can run physics on. **Sync** is the feature that makes objects look the same on every client. **Tsunagi** is the io_uring network engine under the HTTP server.

1. `routes.cpp` holds the HTTP side of rooms. It has two groups of routes: the **panel** routes (the website admin tab for a game owner: list rooms, create/save/publish/rollback/delete templates, open and close rooms, choose regions, see cheat reports), and the **client** routes (what the game SDK calls: join a room, ask which room I am in, enter the matching line, cancel, create, list, list regions). It validates input, reads and writes the database, and calls the real work in `rooms.cpp` (`open`, `join`, `close`, `describe`) and `matching.cpp`.
2. `sync.cpp` is the class `Sync`: the object-sync engine of one room. Players spawn objects (a character, a ball) and send their moves. The server does not trust the moves, and the template of the room, not the client, says how big and how fast each prefab is. It checks each move for speed, teleporting, walking through walls, standing inside walls and floating, and sends a correction when a rule is broken. It also gives "server objects" of the world (a ball, a door) to the player that touches them, and takes them back. It builds the snapshot packets each player receives.
3. `watch.cpp` is a small push service. Servers that keep copies of a game's data (Realtime Database paths, Player Data, Cache keys) say "I keep a copy of this topic". When the home changes that data, `watch` collects the changes and sends them to those servers every 20 ms, instead of the servers asking all the time.

## How it works from start to finish

Panel flow (a game owner edits a template):

```
browser panel -> POST /api/game/rooms/templates/save   -> panel_save   (DB: room_templates)
              -> POST /api/game/rooms/templates/publish -> panel_publish -> put_live
                      compile Luau, dry-run in a Draft room, copy source into room_template_versions,
                      set live_version
              -> POST /api/game/rooms/open  -> panel_open -> rooms::open (rooms.cpp)
```

Client flow (the game SDK):

```
SDK -> POST /api/rooms/<name> -> http_call -> request_access (key) -> check_gate
    -> rooms::client_call (also called by the players module for its own channel)
    -> session_player (token must be signed in)
    -> join_room / match_room / match_state / create_room / list_rooms / room_regions
```

Sync flow (inside one running room, driven by `rooms.cpp`, under the room lock):

```
sync.spawn / sync.move   (from client messages)  -> stored, moves wait in object.waiting
every tick: Sync::step -> check each waiting move -> accept or report + correction
                       -> world physics step -> give/take_back objects of the world
            Sync::view per player -> spawned / despawned / snapshot packets
            Sync::sent            -> clears "changed" flags
```

Watch flow:

```
data/cache/realtime code changes a value -> watch::changed / data_changed / cache_changed
      -> tell(): put the change in member.waiting for every member whose topic matches
watch::run (every 20 ms): take all waiting changes -> each member on a thread of its own -> network::call(member, "/api/network/rooms/changed")
member reads again -> network.cpp calls watch::want (renews the topic for 30 s) and watch::stamp
```

## Files

### `Ansekai/backend/src/rooms/routes.cpp` — the HTTP routes of rooms: panel for owners, client calls for players

This file is one big translation unit. Most helpers sit in an anonymous namespace (private to the file). The only public symbols are `ansekai::rooms::client_call` and `ansekai::rooms::add_routes`. Every route is registered as `RouteMode::Blocking` (client routes through `players::add_client_route`, which also adds CORS and an OPTIONS preflight route), meaning the handler may block on the database (it runs on a worker thread, not on the network loop). Database access uses `ansekai::db::thread_connection()`, the connection of the current thread.

Error answers use `error_response(status, code)`: the code is a short string like `game_not_found` that the panel and SDK read.

#### Constants at the top

- `kMaxSourceSize` = 64 KiB: the most code a template may have.
- `kMaxNameSize` = 64: longest template name.
- `kMaxTemplatesInGame` = 50: templates per game.
- `kKeptVersions` = 30: how many published versions are kept (older are deleted on publish).
- `kRecentRooms` = 20: how many closed rooms the panel list shows.
- `kMaxSyncObjects` = 64 KiB: the text of what a template says about its synced prefabs.

#### `class Draft` (inherits `ansekai::plugins::RoomLink`)

A fake room. `RoomLink` is the interface that Luau code uses to talk to its room (`ansekai.room.*`). When you publish a template, the server loads the code once to see that it at least loads without error. Nothing real must be touched, so `Draft` answers everything with empty values: `room_id` returns "", `room_data` returns "null", `room_players` returns an empty list, `room_send` and `room_kick` return false, `room_broadcast` and `room_close` do nothing, `room_time` returns 0, `room_ping` returns no value. Only `room_history` returns a real `History` object (capacity 1, member `history_`), so code that uses `ansekai.history` at load time works as in a real room. Used only by `put_live`.

#### `text_field(body, name)`

Reads a string field from a JSON object. Returns the empty string if the field is missing or not a string. Never throws. Example: `{"name": 5}` gives "".

#### `plan_of(database, game_id)`

Finds the plan of the game's owner (a join of `games` and `users`) and returns the `Plan` struct from `ansekai::auth::find_plan`. It dereferences the result of `find_plan` directly and `.front()` of the query, so it assumes the game and a valid plan name exist (unclear: no guard; a game that vanished would crash/throw). Callers always checked the game before.

#### `panel_game(request, game_id)`

The panel's access check. Gets the logged-in user from the request (`auth::request_user`), checks the id looks like a UUID, and checks the game belongs to that user (`games::find_game`). Returns the game id, or nothing. All panel routes answer 404 `game_not_found` when it returns nothing (so a stranger cannot tell if the game exists).

#### `plan_json(plan)`

Makes `{maxTickRate, maxRooms}` from the plan, for the panel.

#### `code_error(message)`

Makes a 400 response `{"error":"code_error","message":...}` for Luau compile or load errors, so the panel can show the message to the author.

#### Macros `ANSEKAI_TEMPLATE_COLUMNS` and `ANSEKAI_TIME(column)`

`ANSEKAI_TEMPLATE_COLUMNS` is a string of the 15 columns of `room_templates` that `template_json` reads, in fixed order (id, name, tick_rate, max_players, empty_close, lifetime, live_version, updated_at as ISO UTC text, mode, delivery, encryption, key_exchange, match_size, match_wait, players_open). `template_json` depends on that order. `ANSEKAI_TIME(column)` wraps a column in `to_char(... AT TIME ZONE 'UTC', 'YYYY-MM-DD"T"HH24:MI:SS"Z"')` so times leave the database as ISO text.

#### `template_json(row)`

Turns a row of those columns into JSON: id, name, tickRate, maxPlayers, emptyClose (null if empty), lifetime, liveVersion (null if never published), updatedAt, a `connection` object (mode, delivery, encryption, keyExchange), matchSize, matchWait, playersOpen. Uses `std::stoi` so a non-number would throw; the database guarantees numbers.

#### `room_json(row)`

JSON of a room row: id, template, node, region, tickRate, players, createdAt, closesAt, closedAt (null while open), closeReason (null while open). Column order is fixed by `kRoomColumns` in `panel_list`.

#### `struct Settings`

The numbers of a template with defaults: tick_rate 8, max_players 16, empty_close (optional, none), lifetime `kDefaultLifetimeSeconds` (1 hour), a `Connection`, match_size 2, match_wait 10, players_open false. For a save, it is first filled with the stored values, so fields missing from the request keep their value.

#### `read_connection(body, connection)`

Reads the optional `connection` object ("how players reach the rooms"). If absent, returns no error and changes nothing. If present but not an object: 400 `invalid_connection`. Takes `mode`, `delivery`, `encryption`, `keyExchange`, each defaulting to the current value. Allowed mode: websocket, webtransport, tcp, udp. Allowed delivery: reliable, reliable_unordered, sequenced, unreliable. Encryption and key exchange are checked by `games::known_encryption` and `games::known_key_exchange`. Errors: `invalid_mode`, `invalid_delivery`, `invalid_encryption`, `invalid_key_exchange`. On success writes the four values into the `Connection`. Returns `std::optional<Response>`: a value means "stop with this error".

#### `read_settings(body, plan, settings)`

Reads the number fields and validates each (only integer JSON numbers count; other types are treated as "not given"):

- `tickRate`: must be in `rooms::kTickRates` (else 400 `invalid_tick_rate`) and not above `plan.max_room_tick_rate` (else 403 `tick_rate_over_plan`).
- `maxPlayers`: 1 to `kMaxPlayers` (1000), else `invalid_max_players`.
- `emptyClose`: if the key exists, null clears it; otherwise 1 to `kMaxLifetimeSeconds` (24 h), else `invalid_empty_close`. Note a non-integer non-null value also fails.
- `lifetime`: 10 to `kMaxLifetimeSeconds`, else `invalid_lifetime`.
- `matchSize`: 1 to `kMaxPlayers`, else `invalid_match_size`.
- `matchWait`: 0 to 600 seconds, else `invalid_match_wait`.
- `playersOpen`: must be boolean, else `invalid_players_open`.

Then calls `read_connection`. Returns the first error or none.

#### `optional_text(value)`

Converts an optional int to an optional string, for SQL parameters (null when empty).

#### `panel_list(request)` — GET `/api/game/rooms`

Query `id` = game id. Returns the whole rooms tab in one JSON: `templates` (all, by name), `open` (open rooms, newest first), `recent` (the last `kRecentRooms` closed rooms), `logs` (from `logs::recent(database, "room", game)`, with the field `name` renamed `template`), `tickRates`, `regions` (from `rooms::regions_of`), `plan`, and the two prices `dollarsPerMegabyteMinute` and `dollarsPerMillionTicks` from `usage`. Read-only.

#### `panel_cheats(request)` — GET `/api/game/rooms/cheats`

Returns cheat reports of the game. Each log line of type "cheat" holds a JSON message (written by the room code when `Sync` reports a broken rule). Lines that are not objects with a string `player` are skipped. Each report gets `template` and `at` added. It collects player ids and, only for a person in the panel (no `Authorization` header, and on a node a ticket of the main whose `person` is true; not a deploy key or program token), looks up emails from the `players` table and returns a `players` map id to email (or null for guests). Reason in the code comment: email is personal data a CI tool does not need. The ids are put into a Postgres array literal `{id,id}`; only ids that passed `is_uuid` are added, so there is no injection.

#### `panel_detail(request)` — GET `/api/game/room-template`

Query `id` (game) and `templateId`. 404 `template_not_found` if the game or template is not found. Returns one template with `source`, the Kumi `graph` (via `kumi::graph_json`), `savedIsLive` (true when the saved source equals the source of the live version; lets tools like the CLI publish only what changed), `versions` list (version, createdAt, kumi = has a graph), the bound `world` (id, name, version, liveVersion or null), `kickSuspicion`, `interestRadius`, `syncObjects`, plus `tickRates` and `plan`. The world's `liveVersion` is the world version that the live template version opens with; a newer world version only reaches rooms with the next publish.

#### `struct PanelCall`

Holds the parsed `body`, the checked `game` id and the checked `item` (template id).

#### `read_call(request, call, needs_template)`

Common start of every POST panel route. Parses the JSON body (no throw: `parse(..., nullptr, false)`), requires JSON content type (`auth::is_json`) and an object, else 400 `invalid_request`. Checks `gameId` with `panel_game` (404 `game_not_found`). When `needs_template` is true, checks `templateId` is a UUID and belongs to the game (404 `template_not_found`). Returns an error response to return, or nothing on success.

#### `panel_create(request)` — POST `/api/game/rooms/templates/create`

Makes a template. Checks: name length at most 64 and `data::valid_key(name)` (else 400 `invalid_name`); source at most 64 KiB (413 `source_too_large`); Kumi graph valid (`kumi::read_graph`, else 400 `invalid_graph`). Default tick rate is the smaller of 8 and the plan's maximum. Then `read_settings`. Limit 50 templates per game (403 `too_many_templates`). Inserts the row and returns 201 `{id}`. A unique violation (same name in the game) becomes 409 `name_taken`; other database errors are rethrown. Counting and inserting are one transaction after `db::line_up("templates:" + game)`, so the limit holds when many requests come at once.

#### `panel_save(request)` — POST `/api/game/rooms/templates/save`

Saves code and numbers together. Loads the stored settings, caps the tick rate to the plan (a plan that went down does not block saving code, only asking for a higher rate is refused), applies `read_settings`, uses the new `source` if given or the old one, checks size and graph. Then four optional fields, each its own UPDATE before the main one:

- `kickSuspicion`: null or a number strictly between 0 and 1 (else `invalid_kick_suspicion`). A player whose suspicion passes this is kicked by the room; null kicks nobody.
- `interestRadius`: null or 1 to 10000 meters (else `invalid_interest_radius`). Null sends every object to everyone.
- `syncObjects`: the list of `rooms::read_prefabs`, the shape and the speed of each synced prefab. Only the fields a room reads are kept, the text is at most `kMaxSyncObjects` (else `invalid_sync_objects`). It is on the template and not on a version: new rooms take it without a publish.
- `worldId`: null removes the world; a string must be a UUID of a world of the same game (404 `world_not_found`).

Then one UPDATE of all columns; the graph is only replaced if the request had one (`graph.present`). `updated_at` is set. Important: these updates are not wrapped in one transaction, so an error after `kickSuspicion` was written leaves that part saved. Rooms that are already open keep what they started with (the code is in memory). Saving does not publish; publish is separate.

#### `put_live(database, call, name, source, version)`

The core of publish and rollback. Steps:
1. `plugins::compile(source)`; on error answer `code_error`.
2. Make a `Draft` and a `LoopMachine` (the plugin VM) using the game's "plugins" access (`players::find_access_by_id`); if it reports an error loading, `code_error`. This is the dry run: the code must at least load.
3. Open a `Transaction`. If `version` is empty (a publish): read the bound world and its current version hash; if a world is bound but has no version yet, answer 409 `world_empty`. New version = max version + 1. Insert into `room_template_versions` with source, the template's current graph, and the world id/version/hash. Delete versions older than `live - kKeptVersions`.
4. Set `live_version` and `updated_at`, commit. Return `{liveVersion}`.

For a rollback `version` is given, so no new row is added; only `live_version` moves. New rooms use the live version; open rooms finish with the code they started with.

#### `panel_publish(request)` — POST `/api/game/rooms/templates/publish`

Reads the template's saved name and source and calls `put_live` with no version (make a new version).

#### `panel_rollback(request)` — POST `/api/game/rooms/templates/rollback`

Body `version` must be an integer (400 `invalid_version`). 404 `version_not_found` if that version is not there. 409 `world_gone` if the version used a world whose version was deleted since. Then `put_live` with that version. Note `version->get<int>()` narrows an int64 to int; a huge number would already have failed the lookup.

#### `panel_delete(request)` — POST `/api/game/rooms/templates/delete`

Deletes the template row (versions go by the database, unclear: assumed by foreign key cascade, not visible here). Open rooms keep running because their code is in memory.

#### `open_status(code)`

Maps an error code of `rooms::open` or matching to an HTTP status: `template_not_found` and `player_not_found` 404; `too_many_rooms`, `region_not_allowed`, `players_cant_open` 403; `template_not_published` 409; `line_full` 429; `region_unavailable`, `region_updating` 503; anything else 400.

#### `panel_open(request)` — POST `/api/game/rooms/open`

The owner opens a room by hand. Optional `lifetime` (integer or null, else 400 `invalid_lifetime`), optional `data` (any JSON that `data::storable` accepts and whose dump is at most `data::kMaxValueSize`, else 400 `invalid_data`), `region`, and `template` (the name). Calls `rooms::open`. Returns 201 `{id}` or the mapped error.

#### `panel_regions(request)` — GET `/api/game/rooms/regions`

Returns the regions picture: `selected` (the array stored in `games.room_regions`), `active` (what `regions_of` really uses), `available` (all regions from `network::regions`), `home` (the region of this server, from site settings), `max` (how many the plan lets the game pick; when `extra_regions` is on, all of them) and `extraRegions`.

#### `panel_save_regions(request)` — POST `/api/game/rooms/regions`

Body `regions` must be an array (400 `invalid_regions`); each must be a string naming a known region (400 `unknown_region`); duplicates are dropped. Unless the game has extra regions, more than the plan's `max_room_regions` gives 403 `too_many_regions`. Writes the array to `games.room_regions` and returns the new `active` list.

#### `panel_close(request)` — POST `/api/game/rooms/close`

Body `roomId`. Calls `rooms::close(game, room, "panel")`. If not a UUID or no such open room: 404 `room_not_found`.

#### `current_room(access, player)`

The newest open room this player was sent to (the last 5 `room_players` rows by `added_at`, joined to open rooms of the game). The first one `rooms::describe` can describe is returned as `{"room": <json>}`, else `{"room": null}`. The describe result is a string of JSON placed into the body by text.

#### `join_room(access, player, params)`

Param `room`. Not a UUID gives 404 `room_not_found`. Calls `rooms::join`. On error: `room_not_found` 404, `room_full` 409, `room_unavailable` 503, anything else 403. On success returns `{ticket, url, room, webtransport}`: the ticket is the one-time pass the client shows when it opens the socket, the url tells where to connect.

#### `match_room(access, player, params)`

Enters the matching line (`matching::enter`) for a template and region. Returns `{waiting:true, region}` or an error mapped by `open_status`. The player waits until matching opens a room for it.

#### `match_state(access, player)`

Where the player stands: `current_room` plus `waiting` from `matching::waiting`. Used for method `rooms.current`.

#### `create_room(access, player, params)`

Players may open a room only if the template has `players_open` (404 `template_not_found` if missing, 403 `players_cant_open` otherwise). Reads `region` and `data` (same checks as panel_open). Calls `rooms::open`. Inserts the creator into `room_players` with `invited = false` (so it finds the room like a sent code), ignoring a conflict. Returns 201 `{room}`.

#### `list_rooms(access, player, params)`

Lists up to 50 open rooms of the game, newest first, optionally filtered by `template` and `region`, only rooms that are not full (`players < max_players`, 1000 if the template was deleted), and only rooms that have no invited players at all, or where this player has a `room_players` row (the query checks `p.player_id`, not the `invited` flag, for the second case). Each is turned to JSON by `describe`; rooms that cannot be described are dropped.

#### `room_regions(access)`

For the SDK: the regions this game allows, that have at least one open server (`open > 0`, so a region whose servers all update is left out), each as `{name, probe}` where `probe` is a server to ping. Also `default`, the first allowed region (`allowed.front()`, assumes the list is never empty).

#### `http_call(request, method)`

The HTTP wrapper for client calls. Parses the body (empty means `{}`), requires an object (400 `invalid_request`). `players::request_access(request, "plugins")` identifies the game by its key (401 `invalid_key`). `players::check_gate` applies per-game gates (rate/IP rules) using the peer address. Then runs `client_call` with the bearer token from `players::request_token`. Both outcomes go through `players::name_protocol` (adds the protocol name header for the game).

#### `ansekai::rooms::client_call(access, method, params, token)` (public)

The dispatcher. First resolves the session: `players::session_player`; `Missing` gives 401 `not_signed_in`, `Expired` 401 `token_expired`. Then by method: `rooms.join`, `rooms.current`, `rooms.match`, `rooms.cancel` (returns `{waiting:false, was: <matching::leave result>}`), `rooms.create`, `rooms.list`, `rooms.regions`; anything else 404 `unknown_method`. Callers: `http_call` here, and `players/routes.cpp` (the same methods over the player's own channel).

#### `ansekai::rooms::add_routes(router, config, sessions)` (public)

Called from `main.cpp`. First calls `watch_sessions(sessions)` (hooks the session table; defined in rooms.cpp). Then registers: client routes `/api/rooms/join|current|match|cancel|create|list|regions` through `players::add_client_route`, plus `/api/rooms/link` bound to `open_link(config, request)` (rooms.cpp); panel GET routes `/api/game/rooms`, `/api/game/room-template`, `/api/game/rooms/cheats`, `/api/game/rooms/regions`; panel POST routes `/api/game/rooms/templates/create|save|publish|rollback|delete`, `/api/game/rooms/open`, `/api/game/rooms/close`, `/api/game/rooms/regions`. Last it calls `network::add_routes(router)` (the server-to-server routes in network.cpp).

### `Ansekai/backend/src/rooms/sync.cpp` — the object-sync engine with anti-cheat (`class Sync`)

The header is `include/ansekai/rooms/sync.hpp`. One `Sync` belongs to one room. Only the job that holds the room touches it, under the room's lock, so the class has no locks of its own. Callers are all in `rooms.cpp`: `spawn`, `despawn`, `move`, `forget`, `everything` from client messages; `step`, `view`, `sent`, `sees`, `holder`, `reclaim`, `listing`, `idle`, `add_world`, `set_interest`, `set_prefabs`, `take_unknown`, `spectate` (`Sync::suspicion` has no caller in the code; the kick rule in rooms.cpp uses the `suspicion` field of each `Report`) from the room loop and the room's Luau API.

Two kinds of objects exist. A **player object** is spawned by a player, owned by it, moved by it (`authority = "player"`). A **server object** (`server = true`) comes from the world (a ball, a door); the server moves it with physics, unless a player is "holding" it, meaning the player touched it and now sends its moves, which are checked like any player's.

Every accepted state has an **epoch** and a **seq**. When a move breaks a rule, the epoch goes up, the server sends a **correction** (the last good place) and ignores moves of the old epoch until the client confirms the new epoch by sending moves with it.

#### Constants (cpp) and header constants

In the cpp:

- `kCorrectAgain` 0.5 s: minimum wait before a correction is sent again to a client still moving from the refused place.
- `kFarewellSeconds` 5: full snapshots keep going this long after the last object went (its despawn may have been lost).
- `kDistanceSlack` 0.25 m: how far an object may be past its speed; the next moves pay it back.
- `kSpeedSlack` 1.1: plus 10 percent of the speed.
- `kTeleport` 3.0: a move this many times past its limit (plus 1 m) is called a "teleport", not "speed".
- `kFadeSeconds` 30: suspicion fades with this time constant.
- `kMaxPrefab` 128: longest prefab name. `kMaxData` 1024: biggest `data` JSON text of an object. `kMaxSize` 20: biggest shape size/radius. `kMaxCoordinate` 100000: biggest coordinate. `kMaxSpeed` 1000: biggest `maxSpeed` of a prefab.
- `kMaxMakers` 2000: players whose last place is kept. `kMaxUnknown` 64: prefabs without rules the developer hears of, their names come from clients.

In the header (`ansekai::rooms`): `kMaxObjectsOfPlayer` 8, `kMaxObjects` 256, `kMovesInStep` 8 (moves of one object taken per step; more wait), `kMaxPrefabs` 64 (of a template), `kSpawnsAtOnce` 16 and `kSpawnsInSecond` 2, `kRelocateAfter` 5 s, `kNearOwn` 5 m, `kMaxSources` 4, `kTimeAhead` 0.25 s, `kTimeSaved` 2 s, `kMaxSnapshotSize` 1000 bytes (fits a WebTransport datagram), `kTouchMargin` 0.1 m, `kHoldSeconds` 1.0, `kTakeAfter` 0.25, `kTakeBelow` 2 m/s, `kHeldSpeed` 30 m/s, `kSettled` 0.2, `kWallRtt` 0.3, `kAirMost` 2.0, `kHoldRest` 1.0, `kGravity` 9.81, `kFloatSlack` 0.3, `kKickUp` 10, `kPullNear` 0.5, `kPullMost` 1.0, `kPullFade` 0.5. Their meanings are in the table below.

#### Header types: `Move`, `Report`, `Prefab`, `SyncOutput`, `View`, `Sync::Object`, `Sync::Maker`, `Sync::Suspicion`

- `Move`: one move from the binary packet 0x85: object id, epoch, seq, client `time`, position (3 floats), rotation (quaternion, 4 floats), velocity, and `came` (when the server received it).
- `Report`: a broken rule: player, object, `kind` (speed, teleport, wall, inside, float), `by` (meters past the limit), `suspicion` (0 to 1 after this report).
- `Prefab`: what the room checks an object with: `shape`, `center`, `max_speed`, `step`, `skin`. It comes from the template by the name of the prefab; missing fields are those of a capsule of 0.4 by 1 m at 10 m/s. A template that names some prefabs names them all, players can't make another. Of a template that names none only that speed is checked (`Object::ruled` is false): nobody said how big its objects are or where their places are on them, so a wall in the way proves nothing.
- `SyncOutput`: what a step leaves to send: `owner_events` (corrections to one player), `spawned` and `despawned` (to everyone), `authority` (who holds server objects now), `reports`.
- `View`: what one player gets: `spawned`, `despawned`, `packets` (snapshot bytes).
- `Object`: all per-object state (owner, key, index in the world, flags, its `rules` (a `Prefab`) and `ruled` (the template names it), `made_at` (when it was made or a player got hold of it), `from` (the `Source`s it may have come from, each a `place` and what the time of the object would be then, until the next step checks the ways), position, rotation, velocity, accepted seq/epoch, the clock of its moves `time` and `came` with the seconds it has left, `claimed` and `passed`, last correction, the queue `waiting`, plus bookkeeping for holding: `touched_at`, `air_since`, `last_holder`, `rest_player`, `rest_until`, `lift_*`, `pull`, `pull_from`, `step_from` and `went` (how fast it really goes), `moved_at`, `changed`).
- `Maker`: how a player made objects lately: `spawns` it has left, `relocations` it has left, the time `at` of the last one, and the place `last`, the time `gone_at` and the time left `passed` of the last object that went.
- `Suspicion`: `score` and the time `at` of the last update.

#### `plus(first, second)` (private helper)

Adds two 3-float vectors.

#### `distance(first, second)` (private helper)

Euclidean distance between two 3D points.

#### `number(data, name, low, high, fallback)` (private helper)

Reads one float from a JSON object. Missing gives `fallback`. Present but not a finite number, or outside `[low, high]`, gives no value (the caller turns that into `invalid_object`). Example: `number(shape, "radius", 0.01, 20, 0.4)`.

#### `numbers<Count>(data, name, limit, fallback)` (private template)

Reads an array of exactly `Count` floats, each finite and with absolute value at most `limit`. Missing gives the fallback; wrong size or bad item gives no value. Used for position (3), rotation (4), size (3), center (3).

#### `checked_shape(shape, skin, step, lift)` (private helper)

Builds the shape the server uses to test a move. It is smaller by the **skin** (so just touching a wall is not a hit) and lifted by the **step** (so stairs are not hits). For a capsule: lift is half of the smaller of step and the capsule height; radius minus skin (at least 0.01); half-height minus lift. For a box: lift is half of the smaller of step and the box half-height (y); x and z half-extents lose the skin, y loses lift and skin (each at least 0.01). For a sphere: radius minus skin. It writes the lift into the `lift` out parameter and returns the changed copy.

#### `slower(velocity, most)` (private helper)

A velocity no longer than `most`, in the same direction. A client may say any velocity with a move, so what is kept of it is cut to the limit of the object.

#### `vector_json(value)` (private helper)

3 floats to a JSON array.

#### `read_prefabs(list)` (public)

Reads what a template says about its prefabs: `[{"prefab", "shape": {"kind", "radius", "height", "size"}, "center", "maxSpeed", "step", "skin"}]`. Gives a map from the name to a `Prefab`, or nothing when one entry can't be: no list, more than `kMaxPrefabs`, a name that is missing, empty, longer than 128 or there twice, an unknown kind, `radius` or a side of `size` below 0.01, a value past its range (`radius`, `height`, `size` and `center` 20, `maxSpeed` 0.1 to 1000, `step` 2, `skin` 0.5). Missing fields take the defaults of `Prefab`. Called by `panel_save` to check, and by `rooms::open` and `start_remote` for the room.

#### `Sync::set_prefabs(prefabs)`

Keeps the rules of the template, once when the room opens.

#### `Sync::take_unknown()`

The names of prefabs that players made since the last call and that have no entry, each once in the life of the room (`kMaxUnknown` at most). `Host::tell_unknown` writes them to the log.

#### `Sync::names_prefabs()` (const)

Whether the template names any prefab. Then players make no others.

#### `Sync::time_left(object, now)` (private, static)

The seconds of movement an object has now, `kTimeSaved` at most. What went by since its last move, or since it was made, is added to `passed` and the clock moves on, so it counts once.

#### `Sync::remember_place(object, now)` (private)

Notes in the `Maker` of the owner where an object that goes now was and how much time it had left. One whose own way wasn't checked yet (`from` isn't empty) changes nothing, the place before it stays the last one. With `kMaxMakers` players kept, those that did nothing for a minute go first.

#### `Sync::spawn(player, data, now)`

A player makes an object. Returns the new object id or an error string.

- `data` must be an object (`invalid_object`). `authority` may only be "player" (else `invalid_authority`; server-moved player objects are not implemented here).
- At most 8 objects per player (`too_many_objects`) and 256 per room (`room_full_of_objects`).
- Reads `position` and `rotation` (each value up to 2; default identity), `prefab` (a string of at most 128 characters) and `data` (storable JSON of at most 1024 bytes). Any bad value gives `invalid_object`.
- The rules (`Prefab`) come from the template by the name of the prefab. A shape or a speed the client sends counts for nothing. A name without an entry is noted for `take_unknown`. It is `unknown_prefab` when the template names others, and with a template that names none only its speed is checked.
- `kSpawnsAtOnce` objects at once and then `kSpawnsInSecond`, above it `too_many_spawns`.
- The place: the way from an object of the player within `kNearOwn`, or from the place its last one went from, counts like a move. `from` collects those it could have come from in the time they have left (`time_left`), `kMaxSources` at most, the nearest object first and the last place at the end; an object whose own way wasn't checked yet is none of them. The new object carries the cost: it starts with what is left of the time of the first one, `kTimeAhead` at most, and the one beside it keeps its own. So a runner throws as it likes, and a hop from one object to the next pays, the next one starts from the new object. With no such place it takes one of the `relocations`, 8 at first and then one in `kRelocateAfter`; without one it is `too_soon`.
- Notes `made_at`, adds the id to `spawned_` (told at the next step) and returns it (`next_++`).

Called by the `sync.spawn` message in rooms.cpp.

#### `Sync::despawn(player, object, now)`

Removes an object the player owns. Returns false if it does not exist, belongs to someone else, or is a server object. Otherwise remembers its place, erases it and queues its id in `despawned_`. One that was made since the last step is only taken out of `spawned_`: nobody heard of it.

#### `Sync::forget(player, now)`

The player left or was kicked. Erases its `seen_` set and takes it out of the spectators. For each object it owns: a server object it was holding goes into `released_` (the next step gives it back to the server); a normal object is erased, its place remembered and its id queued in `despawned_`, unless nobody heard of it yet.

#### `Sync::move(player, move)`

Queue a move. Ignored if the object does not exist or the owner is not this player. The queue per object keeps at most `2 * kMovesInStep` moves; older ones are dropped (a flooding client keeps its newest). Does no checking yet; that is in `step`.

#### `Sync::check(object, move, world, rtt, wall_rtt, now)` (const)

Judges one move. Returns a `Report` or nothing (the move is fine).

1. Time and speed: `check_speed`, a report from it is the answer.
2. If there is no world, the move is accepted.
3. Otherwise it takes the list of `walls` (doors that stood still long enough for this player's round trip). For a held **server object**: a cast of its own shape from the old to the new position; a hit strictly inside the path is "wall". Then a tiny upward cast at the new position; already inside deeper than the skin is "inside". Then the **float** check: since the last touch, an object that is not kinematic can only be as high as a ball thrown up at the last touch with gravity (`lift_from.y + lift_speed*t - 0.5*g*t*t + kFloatSlack`). If it is higher and has nothing under it (a 6 cm down cast finds nothing), it is "float". The time `t` is reduced by round trip and 0.1 s to be fair to the client.
4. For a **player object** whose prefab the template names (`ruled`): `check_way`.

Edge cases: `float` check is skipped when `lift_at` is 0 (never touched).

#### `Sync::check_way(object, from, to, rotation, world, wall_rtt, now)` (const)

Is a wall in the way of an object of a player, or its end inside of one. Shape from `checked_shape` with the rules of its prefab, moved by center and lift. A cast from one place to the other: a hit with fraction strictly between 0 and 1 is "wall" (fraction 0 means the start already touched, so only the end counts). Then the end check: deeper than skin is "inside". Used for a move and by `arrive`.

#### `Sync::check_speed(object, move, went)` (const)

Did the object have the time to go this far. Two accounts in seconds go along with it, and a move needs both: `claimed`, the time its client says went by (`move.time`), and `passed`, the time that really did (`move.came`). Every move adds what went by since the one before, a time that goes back adds nothing (with its first ping a client learns the clock of the room). A move that passes takes `went / speed` from both, and what it doesn't use stays for the next ones. Before a move adds to it, `claimed` keeps at most `kTimeAhead`; `passed` holds at most `kTimeSaved`, so after a pause of the network the moves that come together have the time of the pause. The limit is `kHeldSpeed` for a held server object, else the `max_speed` of its rules, ten percent more. A move may take `kDistanceSlack` more than there is, the next ones pay it back: many small moves go no further than one long one. Over it gives "teleport" when the way is more than three times what was allowed and a meter, else "speed", with `by` the meters past it.

#### `Sync::refuse(object, seq, now, output)` (private)

The owner goes back to the last accepted place and drops what it sent after: epoch++, seq set, velocity zero, queue cleared, the correction JSON (object, epoch, seq, position, rotation, velocity) kept in the object and pushed to `owner_events`.

#### `Sync::arrive(object, world, now, output)` (private)

The ways to a new object that was made near other places of its player, checked at the first step after it with `check_way`; the world is only touched there. The first source in `from` with a free way is where it came from, and it goes on with the time that was left there. With a wall in all of them it takes one of the free `relocations` when there is one. Otherwise the object stands at the first source, with a report, 0.35 of suspicion and a correction. Without a world, or with a template that names no prefabs, nothing is checked.

#### `Sync::blame(report, weight, now)`

Adds to the player's suspicion. The old score decays by `exp(-(now - at)/30)`, then `weight` is added; `report.suspicion = 1 - exp(-score)`, so it is always in [0,1). Weights are chosen in `step`.

#### `Sync::add_world(world)`

Called once when a room with a world opens. Each world object (up to `kMaxObjects` in total) becomes a server object: key from the editor, index, kinematic flag, skin 0.05, starting position/rotation/velocity from the world state. Each is added to `spawned_`.

#### `Sync::step(world, now, seconds, pings, lowest)`

The heart. One call per tick. `pings` is each player's round trip, `lowest` the lowest round trip each had (used for doors so a fake high ping buys no time).

1. For each id in `spawned_`: `arrive` when it came from a place near it (`from` isn't empty), then its description goes into the output. Moves `despawned_` and `reclaimed_` into the output (`std::exchange` empties them).
2. If there is a world: bodies of despawned objects leave the world (`drop_player`); objects in `released_` (holder left) are taken back with `take_back`.
3. If the last object just went, remember `emptied_at_`.
4. For each object that a player moves (skip server objects with no owner): take up to 8 waiting moves. For each: if its epoch is older than the object's and a correction exists, resend the correction at most every `max(0.5 s, 2*ping)` (a UDP push is not repeated, so a lost correction must be resent). Skip moves with another epoch or a `seq` not newer. The clock of an object runs from `made_at`: the way of its first move had the time since then, whatever the client says. Call `check`. If fine: accept (position, rotation, velocity cut by `slower`, seq, `changed = true`) and for held server objects tell the world with `hold`. If a rule is broken: weight is 0.5 teleport, 0.35 wall, 0.25 inside or float, else `0.05 + 0.15*min(by,1)`; `blame`; `refuse`; push to `reports`; stop taking moves of this object this step.
5. No world: return now.
6. Put each player object's body into the world (`put_player`), step physics by `seconds`, then read back each ownerless server object's state; if position, rotation or velocity changed beyond small thresholds, update it, set `moved_at` and `changed`.
7. Holding logic for non-kinematic server objects. First `went`, how fast it really moved since the step before, whatever its client says:
   - If held: if nothing is under it for more than `kAirMost` (2 s), the server takes it back and the holder rests for `kHoldRest` (so a ball glued to a body falls). Also track `pull`: how far the object came toward the holder's body horizontally; it fades by `kPullFade` per second; above `kPullMost` the server takes it back (a ball glued to the feet).
   - Find touchers: player bodies within `kTouchMargin` of the object (not the resting one).
   - Ownerless: the first toucher gets it (`give`).
   - Held: if the holder still touches, refresh `touched_at` and the lift data; else if someone else touches and the holder has not touched for `kTakeAfter` and the object is slower than `kTakeBelow`, by its velocity or by `went`, give it to the other; else after `kHoldSeconds` without touch, the server takes it back.

Returns the `SyncOutput`.

#### `Sync::give(object, player, now, output, world)`

A player starts holding a server object. Remembers the previous holder, sets the owner, resets air/pull/lift data, epoch++, seq/time/came to 0, `made_at` to now with `kTimeAhead` of time, clears correction and queue, calls `world.hold`, and pushes an authority message.

#### `Sync::take_back(object, output, world)`

The server moves it again: previous holder remembered, owner cleared, epoch++, correction and queue cleared, `changed = true`, `world.let_go(index, velocity)` (the physics continues with the last speed), authority message pushed.

#### `Sync::reclaim(index, world)`

The room's Luau code moved a world object, so any holder lets go at once ("the code wins"). For each held server object with that world index: `take_back` into a temporary output, and keep the authority messages in `reclaimed_` so the next step tells everyone. Called from the room API in rooms.cpp.

#### `Sync::sees(viewer, id)` (const)

True if the object exists and the viewer owns it, held it until this step (`last_holder`, so it hears that it let go; `sent` clears it), or has it in its `seen_` set. Used before sending authority messages.

#### `Sync::authority_json(object)` (const)

JSON `{object, owner (or null), epoch, position, rotation, velocity}` for an authority change.

#### `Sync::walls(rtt, now)` (const)

Indexes of kinematic server objects (doors) that nobody holds and that have not moved for `min(rtt, kWallRtt) + kSettled` seconds. Those count as walls for the checks. A door that just moved is not yet a wall, because the client's view is a round trip behind.

#### `Sync::holder(key)` (const)

The owner of the server object with this editor key. Empty if the server moves it or the key does not exist. Used by the Luau API.

#### `Sync::set_interest(radius)`

Sets the interest radius; negative becomes 0. 0 means everyone sees everything. Called when a room opens (from the template's `interest_radius`) and when the spec says so.

#### `Sync::spectate(player, on)`

Lets a player see every object of a room with an interest radius, or takes that back. The code of the room calls it through `ansekai.room.spectate`, `forget` takes a player that leaves out.

#### `Sync::visible(viewer)` (const)

The set of object ids a player should see. Every object but its own. With an interest radius, only objects within the radius of one of its own objects, and all of them for a spectator; an object it already saw gets a 10 percent wider reach (hysteresis so an object on the edge does not flicker). A player whose objects went sees what is around the place of the last one (`Maker::last`), one that never had an object sees nothing.

#### `Sync::view(viewer, greeted, output, now, full)`

Builds what one player gets after a step. If `greeted` (it just said hello) it gets a spawn for every visible object. Otherwise it gets the spawns of the step that it can see, plus spawns for objects that newly came near (not in `seen_`). `despawned` has those of the output that it had seen, plus objects that left the view (not shown, not held, still existing). An object of the world the player holds isn't in the shown set. If the player never heard of it, because it touched it in the step it came in, or if it is `greeted`, it gets a spawn for it too, with an empty owner; the `sync.authority` event after it says that the player holds it. Then `seen_` is replaced by the new shown set plus held ones. Packets come from `snapshot` (full when `full` or `greeted`). Note: `objects_.at(id)` is used, which would throw if an id is not in the map; ids come from `visible`, which only lists existing ones.

#### `Sync::listing(owner)` (const)

JSON list of all objects (or only those of one owner) with id, owner, prefab, position, rotation, velocity, and `key` for server objects. For the room's Luau code.

#### `Sync::everything(viewer)` (const)

Spawn JSON of all objects visible to a player (for the `sync.list` message).

#### `Sync::snapshot(viewer, now, full, shown, entering)` (const)

Builds binary packets. Each packet: byte `replica::kSync`, f64 `now`, byte full flag, (if full) varint total, varint count, then entries: varint id, 3 position floats, 4 rotation floats, 3 velocity floats (at most 45 bytes each). Skips the viewer's own objects, objects not shown, and (when not full) objects that did not change unless entering. A packet closes when `count*45 + 20 > kMaxSnapshotSize`. A full snapshot with nothing in it still goes (once) so a client that missed the last despawn learns it. In a full snapshot each packet carries the total, so a client that got all parts drops objects the room does not have, and one that missed a part drops nothing.

#### `Sync::sent()`

Clears `changed` and `last_holder` on all objects after all snapshots went out.

#### `Sync::suspicion(player, now)` (const)

Current suspicion 0 to 1: `1 - exp(-score * exp(-(now-at)/30))`. 0 for an unknown player. No code calls it now (unclear: kept for the Luau API or future use). The kick rule in rooms.cpp compares `report.suspicion` with the template's `kickSuspicion` (kick when it is greater than or equal).

#### `Sync::idle(now)` (const)

True when there are no objects, nothing queued, and the last object went at least 5 s ago. Lets the room skip work and become "quiet".

#### `Sync::spawned_json(object)` (const)

The spawn JSON: object, owner, prefab, data, `authority` ("server" or "player"), position, rotation, and `key` for world objects (the client finds the scene object by that key).

### `Ansekai/backend/src/rooms/watch.cpp` — push of data changes to servers that keep copies

The header is `include/ansekai/rooms/watch.hpp`. A **member** is another server (a node) that keeps copies of data owned by the home. Without this, members would have to ask again and again. With it, the home pushes. If a push gets lost, nothing breaks: "a change that didn't arrive is found by the next read of the copy".

State (anonymous namespace): `struct Member` with `paths` (by game, then topic, to an expiry time) and `waiting` (by game, a JSON array of changes to send); the global `mutex`; `members` map; atomic `last_stamp`.

Topics are strings: `realtime <path>` (a Realtime Database path and everything below it), `data <player>`, `cache <key> <player>`.

#### Constants

- `kRound` 20 ms: how often `run` sends.
- `kWantedFor` 30 s: a topic is forgotten if the member does not renew it (a member renews with every read).
- `kMaxWaiting` 4096: changes waiting per member per game; beyond that new changes are dropped and the member's next read finds them.

#### `tell(game_id, matches, change)` (private template)

Under the mutex, for each member that watches this game: look through its topics; for the first non-expired topic that `matches` accepts, append the change to its `waiting[game]` (if below 4096) and move to the next member (`break`, so a member gets a change once even if two topics match).

#### `related(path, other)` (private helper)

True when one path is the same as or under the other. "Under" means the child starts with the parent followed by `/`; an empty parent matches everything. So `a/b` relates to `a` and `a/b/c`, not to `a/bc`.

#### `watch::want(member, game_id, topic)`

Registers or renews a topic for 30 seconds. Called from `network.cpp` when a member reads data (realtime, data or cache module). Locks the mutex.

#### `watch::stamp()`

Returns a number that only grows: the microsecond wall clock, or last+1 if the clock did not move or went back. Uses a compare-exchange loop on `last_stamp`. Because it is based on the clock, a home that restarts goes on above the earlier numbers. Used for data/cache change messages and in network.cpp replies (`reply["stamp"]`). (A small detail: the function returns `max(last+1, now)` computed from the `last` value left after the loop; this equals the stored value.)

#### `watch::changed(game_id, change)`

A Realtime Database path changed. Builds `{kind:"realtime", revision, path, value (parsed JSON or null), deleted}` and tells every member with a `realtime <topic>` that is related to the path. Called from `realtime/routes.cpp` after the transaction ended.

#### `watch::data_changed(game_id, player, key, value)`

A Player Data key changed (empty value means deleted). It does not tell at once: it uses `realtime::after_commit` so the message is built and sent only after the database transaction of the thread commits; a write that was rolled back never reaches a copy. The message has `kind:"data"`, a fresh `stamp`, player, key, value, deleted. Matches topic `data <player>`. Called from `data/data.cpp`.

#### `watch::cache_changed(game_id, player, key, value)`

A Cache key changed. Immediate (the cache has no transaction). Message kind "cache". Matches topic `cache <key> <player>`. Called from `cache/cache.cpp` on write, set and delete.

#### `watch::run(stop)`

The sender loop, started as a `jthread` in `main.cpp`. Every 20 ms (a `condition_variable_any` wait that also wakes on stop): under the mutex, for every member, move all `waiting` changes into a local list `sends`, clear them, remove expired topics, remove empty games and remove members with no topics. Then, outside the lock, each non-empty entry goes to a pool of 8 threads (`kThreads`), where one member has one thread at a time: a slow one holds up no other, and its changes stay in their order. There it goes out with `network::call(member, "/api/network/rooms/changed", {game, changes})`, cut by `network::parts` when it is long. A member that rests after calls without an answer (`network::homes::may_ask`) gets nothing meanwhile, and 64 entries wait for one at most. A change that didn't arrive is found by the next read of the copy.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kMaxSourceSize` (routes) | 64 KiB | Biggest template code |
| `kMaxNameSize` (routes) | 64 | Longest template name |
| `kMaxTemplatesInGame` | 50 | Templates per game |
| `kKeptVersions` | 30 | Published versions kept per template |
| `kRecentRooms` | 20 | Closed rooms shown in the panel |
| lifetime range | 10 to 86400 s | Room lifetime of a template |
| emptyClose range | 1 to 86400 s or null | Close a room this long after it is empty |
| matchWait range | 0 to 600 s | How long matching waits |
| kickSuspicion | (0,1) or null | Suspicion that kicks a player |
| interestRadius | 1 to 10000 m or null | How far a player sees synced objects |
| syncObjects | 64 prefabs, 64 KiB | The shape and the speed of each synced prefab |
| rooms listed to players | 50 | Limit in `list_rooms` |
| `kMaxObjectsOfPlayer` | 8 | Objects per player |
| `kMaxObjects` | 256 | Objects per room |
| `kMovesInStep` | 8 | Moves taken per object per step |
| `kMaxSnapshotSize` | 1000 bytes | Packet size limit (one datagram) |
| `kTimeAhead` | 0.25 s | Movement a client may be ahead, once and not with every move |
| `kTimeSaved` | 2 s | The most time that counts after a pause of the network |
| `kSpawnsAtOnce` / `kSpawnsInSecond` | 16 / 2 | Objects a player makes |
| `kRelocateAfter` / `kNearOwn` | 5 s / 5 m | An object far from the others and the last place, and what counts as near: the way there takes time and no wall may be in it |
| `kMaxSources` | 4 | Places a new object may have come from, one free way is enough |
| `kMaxPrefabs` / `kMaxUnknown` | 64 / 64 | Prefabs of a template, names without an entry that are told |
| `kCorrectAgain` | 0.5 s | Minimum time before a correction is resent |
| `kDistanceSlack` / `kSpeedSlack` | 0.25 m / 1.1 | Slack on the speed limit |
| `kTeleport` | 3.0 | Excess factor for a teleport |
| `kFadeSeconds` | 30 s | Suspicion fade time |
| `kFarewellSeconds` | 5 s | Full snapshots continue after last object left |
| `kMaxPrefab` / `kMaxData` | 128 / 1024 | Prefab name and data size of an object |
| `kMaxSize` / `kMaxCoordinate` | 20 / 100000 | Shape size and position limits |
| `kTouchMargin` | 0.1 m | Distance that counts as touching |
| `kHoldSeconds` | 1.0 s | Hold after last touch |
| `kTakeAfter` / `kTakeBelow` | 0.25 s / 2 m/s | When another player may take a held object |
| `kHeldSpeed` | 30 m/s | Speed limit of a held object |
| `kSettled` / `kWallRtt` | 0.2 s / 0.3 s | When a moved door counts as a wall |
| `kAirMost` / `kHoldRest` | 2 s / 1 s | Longest hold in the air / rest after |
| `kGravity` / `kFloatSlack` / `kKickUp` | 9.81 / 0.3 / 10 | Float check numbers |
| `kPullNear` / `kPullMost` / `kPullFade` | 0.5 / 1.0 / 0.5 | Glue-to-feet check |
| `kRound` (watch) | 20 ms | Send period |
| `kWantedFor` (watch) | 30 s | Topic lifetime without renewal |
| `kMaxWaiting` (watch) | 4096 | Waiting changes per member per game |

## Things that bite

- `Sync` has no lock. Only touch it under the room lock, from the room's job. Never call it from an HTTP thread.
- `ANSEKAI_TEMPLATE_COLUMNS` and `template_json` must keep the same column order. `panel_detail` appends `source` and `graph::text` as columns 15 and 16 after them.
- `panel_save` makes several separate UPDATEs (`kickSuspicion`, `interestRadius`, `syncObjects`, `worldId`, then the main one) without a transaction. A failure in the middle leaves a partial save.
- `put_live` must keep the dry run in a `Draft`: it protects against code that crashes on load. Publish is where the world is frozen into the version (id, version, hash); a world with no version gives 409 `world_empty`.
- Rollback to a version whose world version was deleted gives 409 `world_gone`.
- Panel routes must answer 404 `game_not_found` for games the user does not own, never 403, so ids are not revealed.
- Emails in `panel_cheats` are only shown to a person (no `Authorization` header, and a ticket of a person on a node). Keep that rule.
- In `Sync::step`, a broken move ends the loop for that object (`break`) and clears its queue; the epoch change is what makes old moves harmless. If you change epoch handling, the client's correction logic must change too.
- `Sync::take_back` and `give` both bump the epoch and reset seq; the client must follow the authority message.
- `watch::data_changed` is deferred until after commit; `cache_changed` and `changed` are not deferred here (`changed` is called by the realtime code after its transaction, per the header comment).
- `watch::tell` holds the global mutex while looping all members; keep the `matches` callbacks cheap.
- Wall-clock `stamp()` assumes the clock does not jump far back; the compare-exchange only protects against small backward steps.
- `room_regions` uses `allowed.front()`; `regions_of` must never return an empty list.
- Time zone of all times from the database is UTC text through `ANSEKAI_TIME`.

## How to change it

1. **Add a new client room method** (for example `rooms.leave`): write a handler `static`-style in the anonymous namespace of `routes.cpp` (signature like `join_room(access, player, params)`), add an `if (method == "rooms.leave")` branch in `client_call`, and add one `add_client_route(router, "POST", "/api/rooms/leave", ...)` line calling `http_call(request, "rooms.leave")` in `add_routes`. If the real work belongs in rooms.cpp, add the function to `rooms.hpp` and call it. Add its error codes to `open_status` if they need a non-400 status.
2. **Add a new template setting** (for example a number): add a column by a new migration (never edit an old one), add it to `ANSEKAI_TEMPLATE_COLUMNS` (at the end of the 15 and shift `panel_detail` indexes 15 and 16), to `template_json`, to `Settings`, to `read_settings`, to the INSERT in `panel_create` and the SELECT/UPDATE in `panel_save`. Then have `rooms.cpp` read it when it opens a room.
3. **Add a new cheat rule to the anti-cheat**: add the check in `Sync::check` (or `Sync::check_speed` for time and speed) and return a `Report` with a new `kind`; choose its weight in the `weight` expression in `Sync::step`; update the comment of `Report::kind` in `sync.hpp`. Add any constant to `sync.hpp` (and to the table above).
4. **Add a field to a synced object** (for example a color): read and validate it in `Sync::spawn`, store it in `Object` (`sync.hpp`), and add it to `spawned_json` (and to `listing` if Luau should read it). Keep the size limits. Something the server checks with belongs into `Prefab` and `read_prefabs` instead, a client must not decide it.
5. **Watch a new kind of data**: add a function in `watch.cpp` like `cache_changed` (build the JSON with a `kind`, call `tell` with a matcher for your topic string), declare it in `watch.hpp`, call it from the module that changes the data (after commit if it uses transactions, via `realtime::after_commit`), and make `network.cpp` call `watch::want` with your topic string when members read it. The member side must also understand the new `kind` (unclear: member side is not in these files).
