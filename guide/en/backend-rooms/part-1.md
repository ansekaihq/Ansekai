# backend-rooms — part 1: room headers, matching and the member-to-member network calls

## What this part is

Some words first. **Ansekai** is a game backend: a server that game clients (Unity, Godot, web) talk to. A **room** is one running match of a game, for example one 8-player round. A room is made from a **template** (a saved recipe: its code, its tick rate, how many players it needs). A **tick** is one step of the room's loop; a room "ticks" 1 to 128 times a second. A **plugin** is the Luau script code a game owner uploads; rooms run plugin code. A **world** is a level file (colliders, doors, balls) that the server uses to check player moves. **Sync** is the feature that makes objects of a room look the same to every client.

Ansekai runs on many servers. The **main** is the server that knows the whole network. A **node** is any other server. Together they are **members** of the network. Every game has a **home**: the one server that owns the game's database data. A room of a game can run on the home or on another member (to be near the players, in a chosen **region**). **Tsunagi** is the io_uring network engine under the HTTP server, and **Kura** is the object store (files); this part only touches Kura through `storage`.

This part has eight files. Six are headers that describe the API of the rooms module: `rooms.hpp` (the central API: open, close, join a room), `matching.hpp` (the waiting line), `network.hpp` (signed calls between members), `remote_data.hpp` (copies of game data on a room server), `watch.hpp` (the home tells copy-holders what changed) and `sync.hpp` (synced objects and anti-cheat of a room). Two are real code: `src/rooms/matching.cpp` (the matchmaking queue) and `src/rooms/network.cpp` (everything members say to each other about rooms). The implementations of `rooms.hpp`, `sync.hpp`, `remote_data.hpp` and `watch.hpp` live in other `.cpp` files of the same module (`rooms.cpp`, `routes.cpp`, `sync.cpp`, `remote_data.cpp`, `watch.cpp`), which belong to the other parts of this module's guide. Here they are described only as contracts.

## How it works from start to finish

Matchmaking and a remote room, in order:

```
player client
   | POST rooms.join / queue            (routes.cpp, other part)
   v
matching::enter  -- puts the player in a line in memory (game, template, region)
   ...
rooms thread: network::run  (every 250 ms)
   |-- matching::run  -- a line is ready? its group goes to a thread that opens rooms
   |        |
   |        v
   |     rooms::open (rooms.cpp)
   |        |-- the room's region is another server?
   |        |      network::pick   -> choose a healthy member of the region
   |        |      network::call "/api/network/rooms/start"  --signed-->  member: room_start -> rooms::start_remote
   |        v
   |     players get a ticket (rooms::join) and connect to the room's socket
   |-- every 20th round (5 s): rooms whose server went quiet 30 s are marked closed
   |
beat thread (started by network::run)
   |-- every second, each home on a thread of its own:
   |        collect_beats -> network::call "/api/network/rooms/beat" -> home: home_beat
   |        the home answers {"close":[...]} -> close_here on the room server, for rooms of that home
```

While a remote room runs, its server also calls the home for data: `/api/network/rooms/batch` (home_batch) carries writes, calls, reads, data leases; the home calls back `/api/network/rooms/changed`, `/api/network/data/take` and `/api/network/data/apply`. A world file is fetched in 8 MB pieces with `/api/network/worlds/piece`.

How a call is secured: every call has the headers `X-Ansekai-Member` (who), `X-Ansekai-Member-Time` (when), `X-Ansekai-Receiver` (for whom), `X-Ansekai-Nonce` (a number used once), and a signature over all of them, the path and the body. The receiver checks the time (60 s window), that the call is for it, the signature, and that the number is new (`caller`). Anything wrong gives 404 `not_found`, so a stranger learns nothing.

## Files

### `backend/include/ansekai/rooms/matching.hpp` — API of the waiting line

Declares the matchmaking functions in `ansekai::rooms::matching`. The line is in the memory of the game's home; after a restart the SDK asks again.

#### `matching::enter(database, game_id, player_id, template_name, region)`
Puts a player in line. Returns the region the player waits in, or an error code string. Implemented in `matching.cpp`. Called from `routes.cpp` (the queue route for game clients).

#### `matching::leave(game_id, player_id)`
Takes the player out of line. Returns true if the player was waiting. Called from `routes.cpp` (leave route).

#### `matching::waiting(game_id, player_id)`
Is the player in a line now. Called from `routes.cpp` to put a `waiting` flag in an answer.

#### `matching::run(database)`
Gives the rooms the lines are ready for to the threads that open them. Called by `network::run` four times a second, it waits for no room.

### `backend/include/ansekai/rooms/network.hpp` — API of member-to-member calls

Declares `ansekai::rooms::network`: signing and sending calls, checking who called, picking a server for a room, listing regions, and adding the routes. It includes the database, the HTTP request and router, and nlohmann json.

#### `struct Failure`
The answer of a member that said no. Fields: `status` (HTTP status; 0 means no answer at all, for example timeout or network down), `body` (the JSON the member sent, or null) and `may_have_run` (the member had the call and only the answer is missing, so it may have done it). It is the error type of `call`.

#### `network::call(member, path, body, timeout = 10 s)`
Signs a call and sends it. Returns the JSON body on 2xx, else `Failure`. The timeout is for the whole call: the network transport and HTTP after it share it. A call runs once at most: HTTP takes it only when the member never had it, or when it does nothing the second time (`repeatable`); a trip that goes the second way has the next number (`second_way`), with its own the home would take it for a late one. `Failure::may_have_run` says that the member had the call and only its answer is missing: whoever gets that doesn't do a counting write again and tells nothing bad about the member for others. Callers: `rooms.cpp` (start, join, add, close of remote rooms), `remote_data.cpp`, `watch.cpp`, `data/leases.cpp`, `site/alerts.cpp`, and inside `network.cpp` (`is_home_of`, `send_beat`, `fetch_world`).

#### `network::parts(list)` and `kMaxCallList`
A call over HTTP carries 640 KB, the least of all ways a call can go, and it is the way that is left when the others fail. So a list of writes or changes takes at most `kMaxCallList` (400 KB) of one call. `parts` cuts a longer list into parts that fit, in their order; one entry that is bigger alone is a part of its own. Used by `remote_data::take` and `watch::run`; `remote_data::trip` counts for itself.

#### `network::caller(request)`
Returns the name of the member that signed a request, or nothing when the signature is wrong or too old, or the call was for another member or came before. A member that speaks format 3 in gossip has to name the receiver, one that went back to the release before signs like that release again; while gossip knows nothing of it, what it did before counts (`addresses`). Every handler in this file starts with it. Also used by `site/alerts.cpp`.

#### `network::pick(database, region, game)`
Picks a healthy member in a region that is not this server for a room of a game. One that missed a ping or is quiet for this game (`is_quiet`) is taken only when there is no other. Empty when there is none. Used by `rooms.cpp` when opening a room.

#### `network::set_quiet(member, quiet, game = "")`, `network::is_quiet(member, game = "")`
A member that gave no answer to the start of a room is quiet for `kQuietFor` (10 s): no other start goes there. An answer of any kind ends it. With a game it is quiet only for the rooms of that one: a start with a big world that takes too long says nothing about the server.

#### `network::regions(database)`
JSON list of the regions of the network: name, server count, healthy count, how many are open for new rooms, and a "probe" address clients can ping. Used by `rooms.cpp`, `routes.cpp`, `site/site.cpp`, `site/status.cpp`.

#### `network::address(member)`
Where clients reach a member (its public URL).

#### `network::run(stop)`
The loop of the rooms thread: matching, beats, lost rooms. Started from `main.cpp` in a `std::jthread` (`rooms_thread`).

#### `network::fetch_world(home, game_id, hash)`
Downloads a world file from the home, in pieces. Used by `rooms.cpp` when a room server needs the level.

#### `network::send_beats_now()`
Sends the beats immediately, each home on a thread of its own, and waits for them. `main.cpp` calls it at shutdown after `stop_all`, so homes hear that rooms ended, and once more after the last writes, for a home that started again at the same moment.

#### `network::add_routes(router)`
Registers the eleven member-to-member routes. Called by `routes.cpp` (inside `rooms::add_routes`).

### `backend/include/ansekai/rooms/remote_data.hpp` — API of the data copies of a remote room

A room on another server than its game cannot reach the game's data fast (a trip home takes longer than a tick). So the room's server keeps copies. Writes answer at once and go home in order a moment later. Reads answer from a copy that this server keeps fresh. Only a call that really needs the home's answer waits. Data of a player in a room here is held here as a whole while the room uses it (a "lease"): increments and versions answer at once too.

#### `struct Answer`
Result of a call: `value` (`{"n": count, "values": {"1": ...}}` or `{"error": text}`, the shape the bridge script produces), `waited_micros` (time spent waiting for the home, 0 when a copy answered), `later` (a `shared_future` set instead of the value when the answer comes later).

#### `remote_data::call(home, game_id, room_id, module, name, arguments, later = false)`
Runs `ansekai.<module>.<name>` of a room for its game on the home. With `later`, a call that needs a trip returns a future at once and the room code continues; it waits only in the code that made the call.

#### `remote_data::take(home, game_id, player, token, release, with_answer)`
The home takes back a player's data (or only the changes made here). The changes go to the home before this returns, or in `changes` of the answer for a home that writes them itself. Called from the `take_data` route handler. Returns JSON; an `error` field means failure.

#### `remote_data::apply(home, game_id, player, token, name, arguments)`
A write the home asked for, on data held here. Done here like a room call; returns the value and version of the key after it (a JSON with an `answer` field on success). Called from `apply_data`.

#### `remote_data::changed(home, game_id, changes)`
The home sent changes of paths this server keeps copies of, each with a revision. Called from the `changed` handler.

#### `remote_data::report()`
Text for the log: how many copies, waiting writes and trips. Empty when nothing happened.

#### `remote_data::flush_all()`
At shutdown: sends everything waiting and gives player data back, so the home writes it before leases end; for 30 seconds at most. Called from `main.cpp`.

#### `remote_data::run(stop)`
A loop on the current thread: sends waiting writes and keeps copies fresh until stop. Started from `main.cpp` in its own `std::jthread`.

### `backend/include/ansekai/rooms/watch.hpp` — API of "what changed" messages from the home

The home tells servers that keep copies what changed, so they do not poll. Three kinds of things: paths of the Realtime Database, Player Data of players who are not in a room, and keys of the Cache.

#### `watch::want(member, game_id, topic)`
A member says it keeps a copy of a topic: `"realtime <path>"` (the path and everything below), `"data <player>"`, or `"cache <key> <player>"`. It must say so again with every read; a topic it stops reading is forgotten. Called from `home_batch` for each read.

#### `watch::stamp()`
A number that only grows on this server. A copy of Player Data or Cache keeps the stamp of what it holds, so an old change cannot overwrite newer data. `home_batch` puts it in the reply as `stamp`.

#### `watch::changed(game_id, change)`
A Realtime path changed (call after its transaction ended). Called from `realtime/routes.cpp`.

#### `watch::data_changed(game_id, player, key, value)`
A Player Data key changed; an empty `optional` means deleted. It waits for the transaction of the calling thread to end. Called from `data/data.cpp`.

#### `watch::cache_changed(game_id, player, key, value)`
A Cache key changed; a player key names its player. Called from `cache/cache.cpp`.

#### `watch::run(stop)`
Sends the changes to the members that want them, on the current thread until stop. Started from `main.cpp` in its own `std::jthread`.

### `backend/include/ansekai/rooms/rooms.hpp` — the central API of rooms

The biggest header. It includes config, database, router, link sessions (TCP/UDP "link" connections), and players. It forward-declares `realtime::Channel` (a WebSocket-like channel).

#### `kTickRates`
Array `{1, 2, 4, 8, 16, 32, 64, 128}`: the allowed tick rates. The plan of the game decides how high a room may go.

#### `kMaxPlayers`
1000: most players in one room.

#### `kMaxLifetimeSeconds` and `kDefaultLifetimeSeconds`
86400 (24 hours) and 3600 (1 hour): the longest and the default life of a room.

#### `kSocketPrefix`
`"room:"`. A WebSocket whose game name starts with this belongs to a room, not to the modules of a game (so the socket code knows where to send messages).

#### `struct Connection`
How players reach a room; the template states it like a module's settings. Defaults: `mode = "websocket"` (also `tcp`, `udp`; browsers always take WebSocket), `delivery = "reliable"`, `encryption = "chacha20_poly1305"`, `key_exchange = "tls"`.

#### `struct Options`
How a room is opened (from code, panel or matching): `lifetime_seconds` (empty means the template's), `data` (JSON text the room code reads as `ansekai.room.data`, default `"null"`), `players` (when not empty only these may join), `region` (empty means the first region the game picked), `give_up` (when the run of code that opens it ends; the wait for a server of the region is no longer than that).

#### `regions_of(database, game_id)`
Regions where the game opens rooms: the ones it picked as far as its plan allows, or the game's own region. Used by `matching::enter`.

#### `extra_regions(database, game_id)`
Does a Solo-plan game open rooms in every region (its owner pays the extras from the balance).

#### `open(database, game_id, template_name, options)`
Opens a room from the live version of a template. Returns the room id or an error code (for example `region_unavailable`, `region_updating`, `too_many_rooms`, `template_not_found`). Called by `matching::run` and the panel/code routes.

#### `add_player(database, game_id, room_id, player_id)`
Lets a player into an open room and tells the player. False if no such open room.

#### `close(game_id, room_id, reason, result = "null")`
Ends a room; `result` is JSON text stored in its record. False if the room was not open.

#### `struct Summary` and `open_rooms(game_id)`
`Summary` fields: `id`, `template_name`, `players`, `region`, `node`. `open_rooms` lists the open rooms of a game.

#### `struct Count`, `counts_here()`
`Count` has `rooms` and `players`. `counts_here` returns a map game to Count of rooms running on this server now, for graphs.

#### `struct Bytes`, `take_bytes()`
`Bytes` has total `sent` and `received`, and a map `games` of `Both{sent, received}`. `take_bytes` returns bytes since the last call (so it resets the counters).

#### `stop_game(game_id)`
Ends every room of a game (game deleted or account held).

#### `forget_lost(database)`
Rooms live only in memory. At start, before the first port opens, records of rooms that were open when the server stopped are marked as lost.

#### `running()`
Number of rooms running on this server, including rooms of games of other servers.

#### `stop_all(at_most)`
At shutdown: no room starts anymore, each room runs its code's `stop` and tells its home, for at most the given time. Called from `main.cpp`.

#### `struct Entry`, `join(game_id, room_id, player_id)`
`Entry`: `ticket`, `url` (address of the room server when not this one), `webtransport` (port and maybe cert hash, or null). `join` checks the player may join an open room and gives a ticket for its socket; error is a code (`room_not_found`, `room_full`, others like `kicked` map to 403 in `room_join`). A room on another server gives its ticket there.

#### `describe(game_id, room_id)`
JSON of an open room for a client, empty if not open.

#### `start_remote(spec, home)`
The other side of a remote room: this server starts a room for a game of another server, from what the home sent. Error is a code for the home. Called by `room_start`.

#### `close_here(room_id, reason)`
Closes a room of this server by id because the home asked. Called by `room_close` and `send_beat`.

#### `homed_by(room_id, home)`
True if a room of this server runs for a game of that home. Only the home may let players in or close it. Used by `from_home` and `send_beat`.

#### `collect_beats(busy = {})`
Map home name to JSON: what every room here tells its home since the last time (players, use, logs, ended rooms). Homes in `busy` are left out, they still work on their last beat; what their rooms did comes with the next one. Used by `beat` and `send_beats_now`.

#### `return_beat(home, beat)`
Puts back a beat the home did not take, so use and ends are not lost.

#### `meter_memory()`, `flush_logs(database)`
Counts the memory of open rooms, writes their logs, and drops TCP/UDP sessions they left. The ticker calls these.

#### `socket_accept`, `socket_message`
WebSocket of a room: the upgrade shows a ticket from `join`. A binary message is a packet of the rooms' binary format; the answer is binary too, empty when none.

#### `socket_accept_quick`, `socket_quick`
Fast path on the network thread: ticket checked in memory; inputs, acks and pongs go to the room without the thread pool. Empty result means "needs the pool" (hello or a call); an empty string answer means nothing goes back.

#### `game_of_socket`
The game a socket counts for: the game of the room for a socket of a room, its own game for one of the modules.

#### `socket_refusal`, `socket_closed`
`socket_refusal` makes a "busy" reply when the server had no room for a message (a reply with the id for a call, nothing for what needs none; text or binary). `socket_closed` tells the room that a socket closed.

#### `session_message`
Same as `socket_message` but over WebTransport: CONNECT shows the ticket to `socket_accept`, then packets are binary and state goes in datagrams.

#### `open_link`, `link_message`, `link_turn`, `link_quick`, `link_refusal`, `watch_sessions`
Same over TCP or UDP: a ticket gets a key over TLS, then the link server brings the messages. `link_turn` says how one stands in line, `link_quick` takes a move, an ack or a pong without the pool, `link_refusal` is the busy answer. `watch_sessions` follows the session table.

#### `client_call(access, method, params, token)`
Runs `rooms.join` or `rooms.current` for a signed-in player, over HTTP or the game socket.

#### `add_routes(router, config, sessions)`
Adds `/api/rooms` for game clients and `/api/game/rooms` for the panel, and (through it) the network routes.

### `backend/include/ansekai/rooms/sync.hpp` — objects every client sees the same, with anti-cheat

One room has one `Sync`. Only the job that holds the room touches it, under the room's lock (so it is not thread-safe on its own). The server checks each move of a player against the room's world. See `docs/worlds.md` (not read here).

Constants (all `inline constexpr`):
- `kMaxObjectsOfPlayer` = 8: objects one player may own.
- `kMaxObjects` = 256: objects in a room; the world's physics system has room for these.
- `kMovesInStep` = 8: moves of one object accepted in one step; a flood waits for the next.
- `kMaxPrefabs` = 64: prefabs a template has rules for.
- `kSpawnsAtOnce` = 16 and `kSpawnsInSecond` = 2: objects a player makes at once, and then in a second.
- `kRelocateAfter` = 5.0: seconds before a player makes an object far from its others and its last place again; the first 8 are free.
- `kNearOwn` = 5.0: meters from another object of the player that count as near, like a crate it throws. The way there is one like any other: it takes time and no wall may be in it.
- `kMaxSources` = 4: places a new object may have come from, one free way is enough.
- `kTimeAhead` = 0.25: seconds of movement a client may be ahead, once.
- `kTimeSaved` = 2.0: the most time that counts after nothing of an object arrived for a while.
- `kMaxSnapshotSize` = 1000: bytes of a snapshot packet; fits a WebTransport datagram.
- `kTouchMargin` = 0.1: a player's body this close to a world object touches it.
- `kHoldSeconds` = 1.0: a player holds a world object this long after its last touch.
- `kTakeAfter` = 0.25: another player may take it if the holder did not touch it this long.
- `kTakeBelow` = 2.0: and only if it goes slower than this (m/s).
- `kHeldSpeed` = 30: fastest a held object goes (a ball thrown at a goal is fast, but no jump).
- `kSettled` = 0.2: a door that stood still for the player's round trip plus this long is a wall to that player.
- `kWallRtt` = 0.3: longest round trip a closing door waits for, by the lowest one the player had.
- `kAirMost` = 2.0: longest a player holds an object in the air with nothing under it (a ball glued to a body falls).
- `kHoldRest` = 1.0: then that player cannot take it again for this long.
- `kGravity` = 9.81: a held object touching nothing falls at least like this after the last touch.
- `kFloatSlack` = 0.3: meters above its fall a held object may be.
- `kKickUp` = 10: most m/s up a touch gives; more is no kick.
- `kPullNear` = 0.5: a holder's body this close pulls a held object that comes toward it.
- `kPullMost` = 1.0: meters a held object may come toward its holder's body (a body only pushes; more is a ball glued to the feet).
- `kPullFade` = 0.5: meters per second the pull fades.

#### `struct Move`
A move of a player's object, from binary packet 0x85: `object` id, `epoch` (corrections the client took; an older epoch came from a refused place), `seq`, `time` (room clock when the client made it), `position` (3 floats), `rotation` (quaternion, default identity), `velocity`, `came` (when it reached the server).

#### `struct Report`
A move that broke the rules: `player`, `object`, `kind` (`speed`, `teleport`, `wall`, `inside`), `by` (meters past the limit), `suspicion`. For the room's code, its log, and the kick.

#### `struct Prefab` and `read_prefabs(list)`
What the room checks an object of a player with: `shape` (a `worlds::CastShape`, a capsule of radius 0.4 and 1 m of straight part unless said), `center`, `max_speed` (10 m/s), `step` (0.3), `skin` (0.08). It comes from the template of the room by the name of the prefab, a client only names the prefab. `read_prefabs` reads the list of a template and gives nothing when an entry can't be.

#### `struct SyncOutput`
What a step leaves to send: `owner_events` (to one player, corrections), `spawned` (to everyone), `despawned`, `authority` (to everyone: who holds a world object now), `reports`.

#### `struct View`
What one player gets in a step: objects that came into view (`spawned`), went out (`despawned`), and the snapshot `packets`.

#### `class Sync` — public methods
- `set_interest(radius)`: a player gets only objects this close to one of its own; 0 sends all to everyone. A player whose objects went sees what is around the last place, one that never had an object sees nothing.
- `spectate(player, on)`: the code of the room lets a player see every object, like someone who only watches.
- `set_prefabs(prefabs)`: what the template says about each prefab. One that names some names them all, players can't make another; of a template that names none only the speed is checked. `names_prefabs()` says which it is. `take_unknown()`: the prefabs made since the last call it doesn't name, each once.
- `view(viewer, greeted, output, now, full)`: what a player gets after a step. `greeted` = just said hello (gets everything it sees); `full` = a snapshot of all.
- `spawn(player, data, now)`: a player makes an object it moves; the object number comes back at once, others hear with the next step. The template decides about its shape and its speed. Returns an error string on failure (for example `too_many_objects`, `unknown_prefab`, `too_many_spawns`, `too_soon`).
- `despawn(player, object, now)`: player removes one of its objects; bool success.
- `forget(player, now)`: a player left, its objects go.
- `move(player, move)`: queue a move for the next step.
- `add_world(world)`: world objects that move become server objects, once when the room opens.
- `step(world, now, seconds, pings, lowest)`: checks queued moves against the world, then steps the world: player objects push, server objects fall and roll. The lowest round trip of each player decides when a moved door becomes a wall for it, so a ping made high on purpose buys no time. Returns `SyncOutput`.
- `reclaim(index, world)`: the room code moved a world object: a holding player lets go at once; the code wins.
- `sees(viewer, object)`: does the player hear about this object (near it with interest, or the one that held it until this step).
- `everything(viewer)`: objects a player sees, for `sync.list`.
- `listing(owner)`: every object with where the room last accepted it, or only one owner's, by id; what the room code reads.
- `sent()`: all snapshots went out; nothing counts as changed and nobody as the last holder.
- `suspicion(player, now)`: 0 to 1 of how much the player's moves broke rules lately.
- `holder(key)`: who holds a world object; empty while the server moves it or no such key.
- `idle(now)`: nothing to check or send (no objects and the last went long enough ago that every client knows; a full empty snapshot tells a client that missed a despawn).

#### `class Sync` — private parts
- `struct Object`: one synced object. Key fields: `id`, `owner` (empty = server), `key` (editor id of a world object), `index` (in the room's physics system), `server`, `kinematic` (only the code moves it, like a door), hold-state fields (`touched_at`, `air_since`, `last_holder`, `rest_player`, `rest_until`, `lift_from`, `lift_speed`, `lift_at`, `pull`, `pull_from`), `moved_at`, `step_from` and `went` (how fast it really goes), `prefab`, `data`, `rules` (its `Prefab`), `ruled` (the template names it), `made_at`, `from`, accepted state (`position`, `rotation`, `velocity`, `seq`, `epoch`), the clock of its moves (`time`, `came`) and the seconds of movement it has left (`claimed`, `passed`), `correction` and `corrected_at` (last correction, resent while old-epoch moves keep coming, since it may be lost), `changed` flag, and `waiting` deque of moves.
- `struct Source`: a place a new object may have come from (`place`) and what its time would be then (`passed`); `Object::from` has them until the next step.
- `struct Maker`: per player, how many objects it may still make (`spawns`, `relocations`, `at`) and where its last one went (`last`, `gone_at`, and `passed`, the time it had left).
- `struct Suspicion`: `score` and `at` per player.
- Helpers: `spawned_json`, `visible`, `snapshot` (packets of what changed for one player; its own objects are not in it), `check` (rules check of one move: returns a `Report` or nothing), `check_speed` (its part about time and speed), `check_way` (its part about walls), `refuse` (a correction), `arrive` (the way of a new object), `time_left`, `remember_place`, `walls` (indexes of doors that count as walls for a given round trip), `give` / `take_back` (hand a world object to a player or back to the server), `authority_json`, `blame` (adds weight to a player's suspicion).
- Members: `objects_`, `prefabs_`, `unknown_` and `unknown_new_`, `makers_`, `spectators_`, `suspicion_`, `spawned_`, `despawned_`, `released_` (world objects whose holder left; next step gives them back), `reclaimed_`, `interest_`, `seen_`, `next_` (next id, starts at 1), `emptied_at_`.

(The function bodies are in `sync.cpp`, another part of this module. Here only the contract is described.)

### `backend/src/rooms/matching.cpp` — the waiting line implementation

All state is in the anonymous namespace: a `std::mutex mutex`, a map `lines` (key = game id, template name, region; value = a `Line`), and `waiting_players` (game + player to a `Place`). All guarded by the one mutex, which is held for no query and no opening. The rooms open on a pool of their own.

#### `kGiveUp`
2 minutes. A player who waited this long without a room leaves the line; the SDK asks again.

#### The other constants
`kMaxInLine` 5000 players in one line and `kMaxOfGame` 10000 in all lines of a game, above it `line_full`. `kOpensOfLine` 4 rooms of one line that open at once. `kRest` 2 seconds before a line whose game has no place tries again. `kOpeners` 16 threads that open rooms, `kOpenersOfGame` 2 of them for one game, one for each of its regions.

#### `struct Waiting`
`player` and `since` (steady-clock time when it joined).

#### `LineKey`
Alias for `tuple<string,string,string>`: game, template, region.

#### `struct Line` and `struct Group`
A `Line` has the players that wait (`waiting`, the first came first), how many of its groups open a room now (`opening`) and until when it rests (`rests_until`). A `Group` is the key of its line and the players whose room opens; they are out of `waiting` but still in `waiting_players`, so they count as waiting until the room is there.

#### `struct Place`
The line a player waits in (`key`) and since when (`since`). A player that left and came back while a room opened for it is another one in line, `since` tells them apart.

#### `remove_player(game_id, player_id)` (private)
Removes a player from its line and from `waiting_players`; erases the line if it becomes empty and opens no room. The caller must hold the mutex. Called by `enter` and `leave`.

#### `of_game(game_id)` (private)
Players that wait in all lines of a game. The caller holds the mutex.

#### `finish(group, opened, again)` (private)
The room of a group is open, or it isn't. When it opened, or failed for good, its players leave `waiting_players`. When it may work later (`again`), they go back into their line by the time they wait since and the line rests for `kRest`. A player that left meanwhile, also one that came back, is left as it is (`since` differs).

#### `open_for(group)` (private)
The job of a group on a thread of `openers`: calls `rooms::open` with its players and its region, then `finish`. `region_unavailable`, `region_updating`, `too_many_rooms` and an exception may work later, any other error is printed to stderr and the players must ask again.

#### `openers()` (private)
The pool that opens rooms: a lane for each region of a game with one thread, a group for the game with `kOpenersOfGame`. A slow region doesn't hold up the others of its game. A room on another server may take many seconds to open, no beat of a room waits for it.

#### `matching::enter`
1. Reads `live_version` of the template from `room_templates`. No row gives `template_not_found`; a null `live_version` gives `template_not_published`.
2. Gets allowed regions (`regions_of`); empty region means the first one; a region not in the list gives `region_not_allowed`.
3. Under the lock: if the player already waits in the same line it returns at once and keeps its place. A line or a game that is full gives `line_full`. Otherwise it removes the player from any other line and appends it with now as `since`.
Returns the region. Database errors would throw (not caught here). Note: `regions.front()` assumes `regions_of` returns at least one region (unclear: not checked here).

#### `matching::leave`
Under the lock, checks if the player waits, removes it, returns the old state.

#### `matching::waiting`
Under the lock, `waiting_players.contains`.

#### `matching::run`
Four steps, the lock is only held in the first and the third.
1. For every line: drop players older than `kGiveUp`, and the line when it is empty and opens no room. Note the templates of the rest.
2. Without the lock: query `match_size` and `match_wait` of each template that is live.
3. For every line with an answer: a template that is gone or back to a draft clears the line. Otherwise, while fewer than `kOpensOfLine` of its groups open, the line doesn't rest, and it has at least `match_size` players or its first one has waited `match_wait` seconds, take up to `match_size` players off the front into a `Group`. A line that came between the first step and this one has its turn in the next round.
4. Without the lock: give every group to `openers` in the lane of its game and its region. When the pool takes no more, `finish` puts its players back.

### `backend/src/rooms/network.cpp` — signed calls between members and their handlers

This file is both the client side (`call`, `fetch_world`, `send_beat`, `beat`) and the server side (the route handlers) of the room protocol between members. It has constants and two Luau scripts, an anonymous namespace of helpers and handlers, and then the public functions.

#### Constants of the file
See the table below. Key ones: header names, `kSignatureLife`, `kRound`, beat and lost rounds.

#### `kBridge` (Luau script)
Registers an rpc named `bridge`. It takes `params.module`, `params.name`, `params.arguments`, `params.count`; finds `ansekai[module][name]`; if it is not a function returns `{error="there is no such call"}`; else calls it with `pcall`. On error returns `{error=text}`. On success returns `{n=count, values={"1"=..., "2"=...}}` (the keys are strings because JSON cannot hold holes). It runs under the rules of a plugin.

#### `kReads` (Luau script)
Registers rpc `calls`. Same as `kBridge` but takes a list `params.calls` and returns `{answers=[...]}`, one answer per call, in order. Used for many calls in one run and one transaction.

#### `kMaxBatch` = 512, `kWritesInRun` = 64
Most calls in one trip (a server with more sends the rest in the next trip); and writes in one run/transaction (a run has a time limit).

#### `kReadCalls` (set)
`realtime.get`, `realtime.list`, `data.get`, `data.list`, `cache.get`: the only calls a copy may keep as reads (they change nothing).

#### `kModules` (set)
`data`, `realtime`, `storage`, `cache`, `rooms`, `mail`: the only modules a remote room's call may use.

#### `now_seconds()`
Unix time in seconds. Used for signing and the age check.

#### `signed_text(member, time, path, body)`
The text that is signed: the four values joined with newlines. The same text is built on both sides.

#### `addressed_text(member, receiver, time, nonce, path, body)`
The text of a call that is for one member and good once: `call`, the receiver, the nonce, then `signed_text`. The member it was sent to can't pass it on as if it was meant for another.

#### `first_time(nonce)`
Remembers the nonces of the calls that came in the last 120 s (two times `kSignatureLife`), in memory under a mutex. False for one that was here already.

#### `addresses(member, now)`
Remembers the members that signed a call for a receiver once. While gossip doesn't know which format such a member speaks, nothing without a receiver is taken in its name.

#### `handle()`
Returns a thread-local curl handle (reset every use), so connections stay open and calls do not pay TLS each time. A handle is never shared between threads.

#### `text_field(body, name)`
Gets a string field of JSON, or an empty string if missing or not a string. Used everywhere to read untrusted bodies safely.

#### `bridge()`, `reads()`
Compile `kBridge` / `kReads` once (function-local static) into Luau bytecode shared by all calls.

#### `run_saved(database, run, limits, with_it)`, `run_one(database, access, plugin, module, name, arguments, limits, with_it)`, `end_of(...)`
`run_saved` is one run in a transaction of its own with these limits. It gives the answer, how it ended (`End`) and whether it was slow itself: `Done`, `Never` (wrong, the next time ends the same), `Later` (something in the way: a held row, a slow database, a deadlock) or `Away` (no database). The code keeps its error to itself, so `end_of` asks `Database::failure()`. `with_it` runs last in the transaction, only when the run finished and its answer has no `error`; then it commits and releases the held realtime changes. A `DatabaseError` on commit gives `{"error":"the database refused the changes"}`, a run that did not finish `{"error": ...}`. What the call wrote to the logs goes along in `logs`, like why a mail didn't go out: it belongs to the room. `run_one` does that for one room call through the bridge. Called by `run_all`.

#### `struct Trips`, `trips_of(member, game)`, `struct TripName`, `name_of(body)`, `number_in(body, name)` (private)
The trips of a member for one game run one after the other (`turn`, a trip waits 3 seconds for it, then it hears 503 and comes again). A trip carries `from`, the name the member gave its side of the game, and its number; `name_of` reads them as a `TripName`. What the home remembers of them is under `mutex`, so a trip looks at it without waiting for its turn. A member from before the numbers names no trip, its trips still run in turn. The list keeps a game for ten minutes after its last trip.

#### `came(trips, name)`, `overtaken(trips, name)` (private)
`came` is told of every named trip as soon as it is there, whatever it carries. It says no to one that is late: a lower number than the last one, or a name from before the member started again; the member gave up on it and sent its writes again since. `overtaken` asks later whether a newer trip came meanwhile. A trip with only leases counts like any other: a call that comes after it must not write what the member holds by then.

#### `written_before(trips, name, number)`, `write_done(trips, name, number)` (private)
`written` is the number of the last write that is done. A write that comes once more with a later trip isn't done twice, so it never goes over a newer value.

#### `gives_up_writes(request)` (private)
Is this a trip of a server of 1.18 or before? Such a server drops the writes of a trip with any answer but a good one, and sends only those of a trip without an answer again. It is known by its calls, they carry no nonce, and by its name (`homes::in_network`). `add_routes` gives this function to `Router::set_unheard`: when the home has no room for such a trip it hears nothing, over HTTP, TCP and QUIC.

#### `home_batch(request)` — route `/api/network/rooms/batch`
The big one: what a member that keeps copies for rooms sends the home in one trip. Body fields: `game`, `writes`, `reads`, `changes`, `calls`, `leases`, `renew` (`renew` is an object, the rest are arrays).
Order of work:
1. Check caller and JSON (else 404; `core::parse_json`, so at most 64 levels). Check that `writes`, `reads` and `changes` are arrays of at most 512 items (else 400 `invalid_request`). `calls` and `leases` are not rejected when too big or not arrays: they are silently skipped.
2. Set the "leases caller" to the member (RAII struct `Caller`), so data the member holds does not call back to it. It is cleared at the end.
3. The member must have an open room of the game, or one closed in the last 10 minutes (writes may still be on their way); else 404 `room_not_found`. The game's plugin access must exist (`find_access_by_id`).
4. `came` says whether the trip is late, a CPU scope for the game (usage) begins. Then `changes` are written (`leases::write_changes`), those of a late trip too: they have numbers of their own. Failures become log lines. Tokens of leases that take nothing anymore come back in `gone`, the member drops those copies at once.
5. A trip with writes, calls or, when it has a name, leases takes its turn. It hears 503 when it is late, doesn't get the turn or was overtaken while it waited. One with only changes never waits: the home may be about to take the data of a player and hold what the trip before this one waits for.
6. Writes a trip before this one did already (`written_before`) are left out. `run_all` writes in runs of 64, each run one transaction through `kReads`; if a run does not commit, each call is repeated alone with `run_one` so one bad call cannot take the others. Before each run it looks whether the trip was overtaken: then it stops and the answer is 503, what is done stays done. The highest number that is done is saved in `room_writes` in the transaction of the writes themselves (`keep_written`), and read after a start of the home or when the database went away at the end of a transaction (`look_up_written`): the same writes come again then, and count once. `usable` only accepts calls with a known room (found by `template_of`, cached), a module in `kModules` and an array `arguments`. Failed writes are logged to the room's logs ("didn't reach the data of the game").
   A write that ends with `Later` depends on the member. One that takes parts (`trip.parts`, `TripName::parts`) hears in `written` how far its writes got, brings the others again, and the rest of the trip goes on without them. After a run that something held up its writes go one by one for `kAloneFor` (1 min) and mostly wait `kLookForRow` (half a second) for a row, every third time (`kPatientTry`) as long as at first (`lock_of`). `stuck_too_long` gives one up after `kStuckFor` (30 s), after `kCallWaitsFor` (7 s) when a call of the trip has to see it or one behind it (`waited_for`), which then also is what it waits for its row, and one that is only slow itself at its second try. `held_since` begins with the first try and is gone once the write is done. A member that takes no parts would send all of its writes again: there the write is told in the logs at its second try and the others go on. With `Away` the answer is 503 for everybody.
7. `calls` (calls that wait for an answer) run next, in order, giving `answers` at their places; unusable ones keep `{"error":"room_not_found"}`. They run before leases so a call made earlier is in the data a lease lends.
8. `leases`: `leases::grant` for each player with the name of the trip as the start of the member, answers in `leases` (null when not granted).
9. `renew`: `leases::renew(member, keep, release)` gives `kept`.
10. Reads: each must be in `kReadCalls` else the whole request is 400. Each read and each call that is a read registers `watch::want`. Note: a read that is not in `kReadCalls` (or has no `arguments` array) makes the whole request 400, but this check comes after the writes, calls, leases and renew already ran, so those were done even though the member gets an error. Then the reads run in one transaction; `revision` (realtime revision) and `stamp` are taken before the reads, so a later change reaching the member is newer than what it reads. The reply holds `reads` (null if the run failed).
Things that bite: the reads transaction is never committed (only rolled back by destructor), which is fine because they change nothing.

#### `changed(request)` — route `/api/network/rooms/changed`
The home tells this server what changed. Needs a member and an array `changes`; passes to `remote_data::changed`. Answers `{}`.

#### `take_data(request)` — route `/api/network/data/take`
The home takes back a player's data held here. Calls `remote_data::take`; an `error` in the answer gives 502 `changes_not_taken`. `release` defaults to true.

#### `apply_data(request)` — route `/api/network/data/apply`
The home writes data held here. Needs array `arguments`. Calls `remote_data::apply`; if there is no `answer` field gives 409 `not_held`.

#### `time_of_room(room, seconds, usage, rate, ended)`
How many seconds of use a room may bill with this word of it. It is the time that passed since the last one, and what is left of ten seconds (`kBeatSlack`) for words that come late. Those ten seconds are there once for the whole life of a room: what a word uses of them is gone until time that wasn't used brings it back. `usage` says how many seconds the numbers need (ticks by the rate, micros, bytes by their limits). Kept in memory per room under a mutex, for an hour after its last word or until the room ended; the map is cleaned once a minute.

#### `home_beat(request)` — route `/api/network/rooms/beat`
What a server running rooms of this home's games says every second. Body: `rooms` (each: `id`, `players`, `usage`, `logs`, `cheats`) and `ended` (each: `id`, `reason`, `result`, plus usage, logs).
- For each room entry (a room counts once in a beat, a second entry of it is skipped): an SQL `UPDATE rooms ... FROM before` (locks the row with FOR UPDATE) sets `players` and `beat_at = now()` only when the room is open and on that member. If no row: the home says the room must close (`"the home closed it"`). If the row has a `close_request`, the member is told to close with that reason.
- The inner lambda `take` adds usage to the meters: ticks, errors, micros, cpu micros, loop memory, remote ticks, room bytes. Each number is clamped between 0 and a maximum: the seconds of `time_of_room` times a limit, so a member cannot bill an account for more than the clock allows. Logs (max `kMaxBeatLogs` lines of `kMaxBeatLogSize` chars) and cheat reports (only if the message is valid JSON object text) are collected.
- For each ended room: an `UPDATE` closes it once (`NOT ended_heard`), keeps the home's own result and close time if the home closed it first, and sets `ended_heard`. Its last usage comes with it.
- Logs go to `logs::write(database, "room", ...)` and cheats to `"cheat"`.
- Answer: `{"close": [{id, reason}, ...]}`.
Edge cases: `std::stod` / `std::stoll` of database values; a room that disappears between steps is simply skipped.

Inside `home_batch` there are four small lambdas: `template_of(room)` (finds and caches the template name of a room of this member and game, empty if the room is not theirs), `run_all(list, of_writes, ran)` (runs calls in runs of `kWritesInRun`, `ran` hears each one that is done; a write may come again, a call hears its error; calls of the cache have a run each that is never repeated, the cache undoes nothing: when only the end of the transaction failed, its answer still counts; a call of `mail` has a run of its own too, so its `logs` reach the room that asked and no other), `usable(call)` (the check described in step 6) and `watch(call)` (registers `watch::want` for a read call).

#### `home_of_game(database, game)`
Reads `games.home` for an id; empty string when not found or on a `DatabaseError`.

#### `is_home_of(member, game)`
Is this member the home of this game? Cached forever in a static map under a static mutex (a home never changes). On a main: reads its own database. On a node: asks the main (`/api/network/rooms/home`) using `call`. Empty answers are not cached and return false. It protects against a member that falsely says it is a home and would run its own code here.

#### `game_home(request)` — route `/api/network/rooms/home`
Only a main answers: returns `{"home": name}` or 404 `game_not_found`; others get 404 `not_found`.

#### `kWorldPiece`
8 MiB (8*1024*1024). One piece of a world in one call; base64 makes it a third bigger and a call carries 32 MB.

#### `to_base64(bytes)`, `from_base64(text)`
OpenSSL `EVP_EncodeBlock` / `EVP_DecodeBlock` wrappers. `from_base64` returns nothing if the length is not a multiple of 4 or the decoder fails; it removes the zero bytes that padding (`=`, `==`) adds.

#### `world_piece(request)` — route `/api/network/worlds/piece`
Gives a piece of a world file. Needs `offset` (unsigned number), `game` (must be a UUID), `hash`. Only a member that has an open room of this game using a template version with that `world_hash` gets it (SQL join of `rooms` and `room_template_versions`); others get 404, so they learn nothing of the level. Reads the object with `storage::object_size` and `storage::get_object` (range), returns `{"size", "bytes"(base64)}`. 404 if the offset is beyond the size; 500 `storage_failed` when the read fails.

#### `room_start(request)` — route `/api/network/rooms/start`
The home opens a room here. Needs the caller to be the home of the game (`is_home_of`). Calls `rooms::start_remote`; 201 on success, 400 with the error code on failure.

#### `from_home(request, body)`
True when the caller is the member that homes the room (`rooms::homed_by`). Used by join, add and close.

#### `room_join(request)` — route `/api/network/rooms/join`
Gives a join ticket: calls `rooms::join`; maps errors: `room_not_found` 404, `room_full` 409, anything else 403. The answer holds `ticket` and `webtransport`.

#### `room_add(request)` — route `/api/network/rooms/add`
Calls `rooms::add_player`; 404 `room_not_found` when false.

#### `room_close(request)` — route `/api/network/rooms/close`
Calls `rooms::close_here`; always `{}`.

#### `send_beat(home, beat)`
Sends one beat to `/api/network/rooms/beat`. A beat the home didn't take goes back with `return_beat`. On success it closes the rooms the answer names in `close`, but only rooms that run for this home (`homed_by`). A home that rests after calls without an answer (`network::homes::may_ask`) is still told, or it would close the rooms meanwhile; the first beat that arrives ends the rest (`asked`).

#### `beat(stop)`
The loop of the beat thread. Every second (`kBeatEvery`) it collects the beats and gives each to a pool of 16 threads (`kBeatThreads`). A home whose last beat is still on its way is in `busy` and gets none meanwhile. So a home that is slow or gone holds up no other home, and matching holds up no beat: a home that hears nothing from a room for 30 seconds closes it.

#### `total_of(entry)`, `fresh_use(entry, total, before)` (private)
What a room used since this home counted it last. A beat whose answer got lost comes again: beside the use since the last beat (`usage`) it says what the room used in all (`total`), and the home counts what is above the last total it knows. That stands in `rooms.told_use` and is written with the beat, each field at its highest (`kTotalKept`), so it outlives a start of the home and a late beat. It is only taken when the last beat wrote it (`told_at` is `beat_at`, `kTotalBefore`): a main that was on 1.19.0 in between counted beats without it. A member from before this only sends `usage`, that counts as it is.

#### `follows(call, write)`, `alike(one, other)`, `player_in(call)` (private)
Has a call to see what a write does: both are about the same player, or of the same module when they are about none (`alike`). A call of `rooms` follows every write, a room that opens may read anything its code wrote before. Such a call waits with a write that comes again, and the data of that player isn't lent meanwhile (`lend_and_read`).

#### `repeatable(path, body)` (private)
Does the call do nothing the second time: asking for the home of a game, joining, adding a player, closing, pieces of worlds, pushed changes, taking data back, and a trip without writes and calls. Trips with them, beats, new rooms and writes on lent data aren't among them.

#### `finish(status, answer)`
Turns a status and body text into either the parsed JSON (2xx; an empty body gives `{}`) or `Failure{status, parsed or null}`. Everybody here reads the fields of an answer, so a 2xx answer that is no JSON object is a `Failure` too, with status 502 (`kNotAnAnswer`). Same for HTTP and the network transport.

#### `network::call`
1. Builds the body text (`json::dump` with `replace` error handler so bad UTF-8 does not throw), the time, and two signatures: the old HMAC with the gossip key (only if `protocol::readable(1)`, i.e. old members are still allowed) and the Ed25519 signature with this node's private key (if it has one). For each way the call goes, `address_to` adds the receiver, a new nonce of 16 bytes and the signature over `addressed_text`: a call that failed half way may have arrived, so HTTP after the transport gets a number of its own.
2. Tries the network's own transport first (`peers::call`). If it answers, `finish`.
3. Otherwise HTTP with libcurl for the time that is left (fails with `Failure{0}` when under 100 ms is left). Sets connect timeout (min of 3 s and the time left), total timeout, no signals, and the body. A curl error gives `Failure{0, null}`.
Side effects: network traffic. The thread-local curl handle is reused.

#### `network::caller`
Checks in order: the member header is not empty, a gossip key exists, the time parses; the time is within 60 s (`kSignatureLife`); the name is not this server's own (a call naming us came from someone else); if the member has a registered public key (`member_key`), it signs with it (no fallback to HMAC, so a keyed member cannot be impersonated with the shared gossip key): the receiver must be this server, the nonce 32 letters and new (`first_time`), and `X-Ansekai-Addressed` a good signature over `addressed_text`. A call without a receiver and a nonce is only taken from a member that never sent one and whose newest format is below 3, with a good signature over `signed_text`. Otherwise the member must be `known_member`, the old protocol must be readable, and the HMAC must match (constant-time `same_text`). Returns the member name or nothing.

#### `network::pick`
Reads members of the region (not this server) with the count of open rooms of each, ordered by `joined_at`. A member that is updating (`update != 0`) is skipped. Of the `alive` ones the one with the fewest open rooms wins (the count is all open rooms of that node in this database, which the code comment calls "the rooms of this home"). If none is alive, the first `suspect` member is used. Unknown status is never picked.

#### `network::regions`
Builds one entry per region from `network_members` (rows with non-empty region) plus gossip health. Counts servers, healthy ones, and ones that are open (healthy and not updating). `probe`: for this server an empty string (the client already has its address); for others the first healthy member's address. If this server's own region is missing it is added (even a nameless one), open unless this server is updating.

#### `network::send_beats_now`
Collects the beats and sends each on a thread of its own, then waits for all of them.

#### `network::address`
Delegates to `network::url_of`.

#### `network::run`
Starts the beat thread. Then a loop with a `condition_variable_any` wait of `kRound` (250 ms) that wakes on stop. Each round (errors go to stderr as "rooms failed: ..."): `matching::run`; every `kLostRounds` (20) rounds one `UPDATE` that closes open rooms on other nodes whose `beat_at` is older than `kLostAfter` (30 seconds), with the reason "the server of the room stopped answering" and `players = 0`. A room that never told anything has 90 seconds (`kNeverTold`), its server may still load a big world. The search for lost rooms starts only after this server listened for 30 seconds: `listening_since` is the start, or the last moment the database was away. Nobody could be heard before that, so the rooms get their time again.

#### `network::fetch_world`
Loops calling `/api/network/worlds/piece` with the current offset (20 s timeout each) until the file is whole. Rejects: a missing field, `size` bigger than `worlds::kMaxFileSize`, invalid base64, or an empty piece before the end. Returns the file or nothing; the final size must equal the told size.

#### `network::add_routes`
Registers all handlers as POST with `RouteMode::Blocking` (they run on a worker thread because they use the database):
`/api/network/rooms/batch`, `/api/network/data/take`, `/api/network/rooms/changed`, `/api/network/data/apply`, `/api/network/rooms/beat`, `/api/network/rooms/start`, `/api/network/rooms/home`, `/api/network/rooms/join`, `/api/network/rooms/add`, `/api/network/rooms/close`, `/api/network/worlds/piece`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kTickRates` | 1,2,4,8,16,32,64,128 | allowed ticks per second |
| `kMaxPlayers` | 1000 | players in a room |
| `kMaxLifetimeSeconds` | 86400 | longest room life |
| `kDefaultLifetimeSeconds` | 3600 | default room life |
| `kSocketPrefix` | `room:` | game name prefix of room sockets |
| `kGiveUp` (matching) | 2 min | a waiting player leaves the line |
| `kMaxInLine` / `kMaxOfGame` | 5000 / 10000 | players in one line, in all lines of a game |
| `kOpensOfLine` / `kRest` | 4 / 2 s | rooms of a line that open at once, its rest after one found no place |
| `kOpeners` / `kOpenersOfGame` | 16 / 2 | threads that open rooms, those of one game, one for each region |
| `kBeatSlack` | 10 s | time for words of a room that come late, once for its whole life |
| `kMaxStepsInSecond` | 128*257 | most tick errors per second a beat may claim |
| `kMaxRoomBytes` | 32 MiB | memory of one room in a beat (code, history, replica) |
| `kMaxRoomBytesInSecond` | 125e6 | one gigabit, most bytes per second a beat may claim |
| `kMaxBeatLogs` | 1000 | log lines per beat |
| `kMaxBeatLogSize` | 2000 | chars per log line |
| `kSignatureLife` | 60 s | age of a signed call that is still good |
| `kConnectSeconds` | 3 | HTTP connect timeout cap |
| `kRound` | 250 ms | step of the rooms thread |
| `kBeatEvery` | 1 s | time between two beats to a home |
| `kBeatThreads` | 16 | homes that are told at once |
| `kLostRounds` | 20 | lost-room check every five seconds |
| `kLostAfter` | 30 seconds | a node room with no beat this long is lost, and this long the server listens before it looks |
| `kNeverTold` | 90 seconds | the same for a room that never sent a beat |
| `kMaxCallList` | 400 KB | a list of writes or changes in one call |
| `kNotAnAnswer` | 502 | status of a good answer that is no JSON object |
| `kMaxBatch` | 512 | calls per array in one batch |
| `kWritesInRun` | 64 | writes per run/transaction |
| `kTurnWait` | 3 s | a trip waits this long for the one before it |
| `kQuietFor` | 10 s | a member that didn't answer the start of a room gets no other start |
| `kKeepTrips` | 10 min | the numbers of a member's trips for a game are kept after the last one |
| `kMaxNamesBefore`, `kMaxTripName` | 8, 64 | names a member had before its last start, letters of one |
| `kWorldPiece` | 8 MiB | bytes of a world per call |
| default `call` timeout | 10 s | whole call; `fetch_world` uses 20 s per piece |
| header names | `X-Ansekai-Member`, `-Time`, `-Sign` (HMAC), `-Signature` (Ed25519), `X-Ansekai-Receiver`, `X-Ansekai-Nonce`, `X-Ansekai-Addressed` (Ed25519 over receiver and nonce too) | identity of a call |
| `kNonceBytes` | 16 | random bytes of a nonce |
| `kAddressedFormat` | 3 | members of this format sign every call for its receiver |
| `Sync` constants | see the `sync.hpp` section | anti-cheat limits |

## Things that bite

- Every member handler must call `caller` first and answer 404 `not_found` for strangers. Do not return a different error (it would leak that the route exists).
- A member with a registered key can never fall back to the gossip HMAC. Do not weaken that order in `caller`.
- The signed text uses `request.path` on the receiving side and the `path` given to `call` on the sending side. They must be equal, so do not add a query string or rewrite the route.
- `home_batch` order matters: leases changes, writes, calls (waiting), leases grant, renew, reads (the last three in `lend_and_read`, which lends for `kLendFor`, 5 s, at most and stops where the trip was overtaken). Reads must come last and take `revision` and `stamp` just before they run.
- The leases `Caller` RAII sets a thread-local caller; do not return in a way that skips its destructor (it is a destructor so it is safe).
- `matching.cpp` never holds its mutex during a database query or `rooms::open` (which may call another server). Keep it so, `enter`, `leave` and `waiting` wait for it.
- Players whose room opens stay in `waiting_players`, only `finish` takes them out. If `open` fails with an error that won't go away, they are gone and the client must ask again.
- Usage in beats is clamped: when you add a new field to the beat, clamp it with `bounded` or a member could bill a game for anything.
- `home_beat` uses `FOR UPDATE` row locks inside a CTE; keep the id and node conditions or one member could touch rooms of another.
- Curl handles are thread-local; never pass `handle()` result to another thread.
- Matching lines live only in memory. A restart of the home empties them.
- `network::pick` excludes this server on purpose: a room on this server does not go through `pick`.
- Handlers are `RouteMode::Blocking` because they use `thread_connection()`; a non-blocking route would do database work on the network thread.
- A beat may close rooms, but only rooms of the home it went to. Keep the `homed_by` check in `send_beat`.

## How to change it

1. **Add a new member-to-member route.** In `network.cpp`, write a handler `Response my_route(const Request &request)` in the anonymous namespace: call `caller`, parse the body with `core::parse_json(request.body)`, check `is_object`, read fields with `text_field`, answer with `error_response(404, "not_found")` for bad callers. Register it in `network::add_routes` with `add("/api/network/<area>/<name>", my_route)`. Call it from the other side with `network::call(member, "/api/network/<area>/<name>", body)`. If only the room's home may call it, use `from_home` or `is_home_of`.
2. **Allow one more read call to be copied on a room server.** Add its `module.name` to `kReadCalls`. In the `watch` lambda of `home_batch` add the topic text the `watch::want` must get (today: `realtime <path>`, `data <player>`, `cache <key> <player>`). Make sure the home calls the right `watch::*_changed` when that data changes, and `remote_data.cpp` can hold the copy.
3. **Let remote rooms use a new module.** Add the module name to `kModules`. Check that `kBridge` and `kReads` find `ansekai.<module>.<name>` (they look the function up by name, so the module must be exposed to the plugin VM).
4. **Add a new field to the beat.** Producer: `rooms::collect_beats` and `return_beat` in `rooms.cpp`. Consumer: `home_beat` in `network.cpp` (inside `take`, with `bounded`). Keep the field optional so old members still work.
5. **Change how matching decides.** Edit the third step of `matching::run` (`size`/`wait` come from the `match_size` and `match_wait` columns of `room_templates`). To add a new retryable error, add it to `again` in `open_for`. To change the give-up time, edit `kGiveUp`.
6. **Add a rule of sync anti-cheat.** Add a constant to `sync.hpp`, a new `kind` in `Report`, and the check in `Sync::check` (in `sync.cpp`, other part). Update the panel reader of the `cheat` logs if it lists kinds.
