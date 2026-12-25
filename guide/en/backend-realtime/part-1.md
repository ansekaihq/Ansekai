# backend-realtime — part 1: the realtime database (hub, store, routes)

## What this part is

Ansekai is a backend for games. A game developer makes a game in the panel (the admin website), turns on "modules" (features), and the game client talks to the server through an SDK. The **realtime** module is a small tree database: values (JSON) live at paths like `config/version` or `lobby/news`. Clients can read them, write them (if the rules allow), and **subscribe** to a path so they hear every change at once, over a live connection (WebSocket, WebTransport or "link").

The part has three layers:

1. **Hub** (`hub.hpp`, `hub.cpp`): memory only. It knows which live connections ("channels") listen to which path. It does no database work. It just pushes text to listeners.
2. **Store** (`realtime.hpp`, `realtime.cpp`): the PostgreSQL side. Tables `realtime_games`, `realtime_nodes`, `realtime_changes`. Functions to read, write, delete, and ask "what did I miss since revision N". Also path validation and access rules.
3. **Routes** (`routes.hpp`, `routes.cpp`): the HTTP routes for game clients (`/api/realtime/...`) and for the panel (`/api/game/realtime...`), the shared `client_call` used by sockets too, `server_call` used by plugins (Luau scripts that run on the server), and the "held changes" tool that delays listener messages until a database transaction is safe.

Words used here. **Game** = one game project in Ansekai. **Module** = a feature switch per game (here "realtime"); its settings JSON holds the access rules. **Path** = text like `a/b/c`. **Node** = one value stored at a path. **Revision** = a per-game counter that goes up by one on every write or delete. **Version** of a node = the revision at which it was last written. **Channel** = one live client connection inside the hub. **Plugin** = server-side Luau code of a game. **Room** = a live match instance (handled elsewhere). **Loop** = a scheduled job (elsewhere). **Tsunagi** is the io_uring network engine that serves the connections; **Kura** is the object store (not used here).

## How it works from start to finish

Write by a client (HTTP or socket):

```
client -> players::add_client_route / socket_message
       -> realtime::client_call(access, method, params, token, channel)
            parse_rules(access.settings)          (who may do what)
            session_player(token)                 (is the player signed in)
            open_call  (get/list/sync/set/delete)  or  live_call (subscribe/unsubscribe/ping)
              set -> write_value -> set_node (transaction, row lock on the game)
                       -> announce(...) -> tell lambda
                              (held? queue it : run now)
                              usage meter write, rooms::watch::changed,
                              hub().publish(...) -> each channel push_(text)
```

Subscribe:

```
client sends realtime.subscribe {path}
  live_call: channel.subscribe(path)  (first!)
             revision = current_revision
             page = read_page(...)     -> client gets the current data + revision
  later a write on that path or below -> hub.publish -> push_ -> client
```

Subscribe first, then read: a write that lands in between is heard twice but never lost. A client that reconnects uses `realtime.sync {since: revision}` to get the missed changes (or `reset: true` meaning "read everything again").

Transactions: code that writes several things in one database transaction (rooms, loops, plugins) creates a `HeldChanges` object. While it lives on the thread, the "tell listeners" lambdas are queued. After `commit()` the code calls `release()`. If the transaction fails, the destructor drops the queue and nobody hears something that never became true.

## Files

### `backend/include/ansekai/realtime/hub.hpp` — header of the listener registry

Declares `Reader`, `Channel`, `Hub` and the function `hub()`. Includes only what it needs.

#### `enum class Reader`
Who hears a change. `Anyone` = every channel. `Players` = only channels whose client showed a good token lately (see `Channel::is_player`). `Nobody` = nobody. Produced by `reader_of(Access)` in the store and consumed by `Hub::publish`.

#### `class Channel` (derives `std::enable_shared_from_this<Channel>`)
One live connection. It lives as long as its owner holds the `shared_ptr`; when it dies it leaves the hub (destructor). It is not copyable. Members: `hub_` (reference to the hub), `id_`, `game_id_`, `push_` (the callback that sends data to the client), `paths_` (set of subscribed paths, guarded by the hub's mutex), `player_until_` (atomic millisecond timestamp).

- `using Push = std::function<void(const std::string &data, bool binary)>`: the send callback. It can run on any thread. `binary` is true only for room clients that asked for the binary format.
- `Channel(Hub&, uint64_t id, std::string game_id, Push)`: constructor (details in hub.cpp).
- `~Channel()`, `Channel(const Channel&)=delete`, `operator=(const Channel&)=delete`.
- `bool subscribe(path)`: listen to a path and everything under it. False if the channel already has too many paths.
- `void unsubscribe(path)`, `void clear()`, `void send(text)`, `void send_binary(bytes)`, `void set_player(bool)`, `bool is_player() const`: see hub.cpp.
- `friend class Hub`.

#### `class Hub`
The registry. `channel(game_id, push)` creates a channel, `publish(...)` delivers, `open()` counts all live connections, `open_by_game()` counts per game. Private: `Listeners` (map id to `weak_ptr<Channel>`), `remove(...)` (caller holds the mutex), `mutex_` (guards `games_` and `next_id_`), `games_` (game id to path to listeners), `next_id_`, `open_` (atomic total), `count_mutex_` and `by_game_` (per-game counts, a separate lock).

#### `Hub &hub()`
Returns the one hub of the process.

### `backend/include/ansekai/realtime/realtime.hpp` — header of the store

Declares the access model, the data structs, and the database functions.

#### `enum class Access`
Per-path rule for game clients (the panel owner ignores it): `Public` (anyone with the game key reads), `Players` (signed-in players read), `Shared` (signed-in players read and write), `Server` (clients do not see it).

#### `struct Rules`
`default_access` (starts as `Public`), `paths` (map path to `Access`), and `access_of(path)` which returns the rule of the closest parent.

#### `struct Node`
`path`, `value` (JSON text), `version` (revision when written, never goes back), `updated_at` (UTC ISO text).

#### `struct Child`
One line of the panel tree: `name`, `paths` (how many nodes at or under it), `node` (the value at exactly that path, if any).

#### `struct Change`
`revision`, `path`, `value` (empty optional = deleted).

#### `struct Missed`
Answer to a sync: `revision` (current), `reset` (client must read again), `changes`.

#### `enum class Write`
Result of `set_node`: `Done`, `VersionConflict`, `TooManyPaths`, `StorageFull` (cloud saves of the plan are full).

#### Function declarations
`valid_path`, `known_access`, `parse_rules`, `reader_of`, `change_text`, `get_node`, `list_nodes`, `list_children`, `set_node`, `delete_node`, `current_revision`, `missed_changes`. Each is explained under realtime.cpp.

### `backend/include/ansekai/realtime/routes.hpp` — header of the routes

#### `class HeldChanges`
RAII helper. Constructor starts holding on this thread; `release()` tells the queued listeners; destructor stops holding and drops anything not released. Not copyable. Callers: `rooms/network.cpp`, `rooms/rooms.cpp`, `loops/loops.cpp`, `plugins/routes.cpp` and the delete-tree route in `realtime/routes.cpp`.

#### `void after_commit(std::function<void()>)`
Run a function once changes are safe. Used by `rooms/watch.cpp`, by `data/leases.cpp` and for the rooms that code opens (`rooms/rooms.cpp`).

#### `void after_told(std::function<void()>)`
The same, but it runs once everything of `after_commit` ran. For what this thread waits for: nobody else hears of a change later because of it. Used for the rooms that code opens elsewhere (`rooms/rooms.cpp`).

#### `bool holding()`
Does this thread hold its changes now: what it gives to `after_commit` runs later then, or never when the work is undone.

#### `void add_routes(http::Router&)`
Registers all routes. Called from `src/main.cpp`.

#### `http::Response client_call(access, method, params, token, channel)`
Runs one realtime call for a game client. `channel` is null on plain HTTP. Callers: `players/routes.cpp` (the socket and link message path, which passes a channel) and `http_call` in this file (no channel).

#### `http::Response server_call(access, method, params)`
Runs a call for a plugin (called from `plugins/vm.cpp`). Rules do not apply.

### `backend/src/realtime/hub.cpp` — implementation of the hub

Constants: `kMaxPaths = 32` (paths one channel may subscribe to) and `kPlayerGrace = 60 s` (how long a good token counts). `Clock` is `steady_clock`.

#### `ticks(time_point)` (private helper)
Turns a steady-clock time into milliseconds since its epoch.

#### `Channel::Channel(...)`
Stores fields, increments `hub_.open_`, and under `count_mutex_` increments the per-game count. So every channel counts as one open connection.

#### `Channel::~Channel()`
Calls `clear()` (leave all paths), decrements `open_`, then under `count_mutex_` decrements the game count and erases the entry at zero.

#### `bool Channel::subscribe(path)`
Under the hub mutex: already subscribed returns true; at 32 paths returns false; otherwise adds the path to `paths_` and registers a weak pointer in `games_[game][path]`. The hub holds only weak pointers, so it never keeps a dead connection alive. Called by `live_call`.

#### `void Channel::unsubscribe(path)`
Removes the path if it was there, and removes the registry entry via `Hub::remove`.

#### `void Channel::clear()`
Removes every path of this channel. Used by the destructor.

#### `void Channel::set_player(bool signed_in)`
Sets `player_until_` to now plus 60 s if signed in, or 0. Called on every live call from `live_call`, with the result of the token check. So a revoked token stops hearing `Players` changes within 60 s.

#### `bool Channel::is_player() const`
True while now is before `player_until_`.

#### `Hub::channel(game_id, push)`
Under the mutex creates a channel with the next id. Callers: `http/server.cpp` (WebSocket), `link/server.cpp`, `webtransport/server.cpp`.

#### `Hub::publish(game_id, path, reader, text)`
Returns how many channels got it. `Nobody` returns 0 at once. Under the mutex it collects listeners of: the empty path (root), every parent prefix of `path`, and `path` itself, into a map by id (so a channel subscribed to both `a` and `a/b` gets it once). It locks each weak pointer; dead ones are skipped. Then, outside the lock, it calls `push_(text, false)` for each channel where the reader is `Anyone` or the channel `is_player()`. The push is outside the lock because a channel that dies there would take the lock again in its destructor. Example: change at `a/b/c` reaches subscribers of `""`, `a`, `a/b`, `a/b/c`.

#### `Hub::remove(game, path, id)` (private)
Erases the listener; erases empty path maps and empty game maps. Caller holds the mutex.

#### `Hub &ansekai::realtime::hub()`
A function-local static `Hub`.

#### `Channel::send(text)` / `Channel::send_binary(bytes)`
Calls `push_` with `binary` false or true. `rooms/rooms.cpp` uses these to talk to players (binary when the player asked for the binary format).

#### `Hub::open() const`
Atomic total of live channels. Used by `metrics/metrics.cpp` and `site/numbers.cpp`.

#### `Hub::open_by_game()`
Copy of the per-game counts under `count_mutex_`. Used by `metrics/metrics.cpp`.

### `backend/src/realtime/realtime.cpp` — implementation of the store

Constants: `kMaxPathSize = 256`, `kMaxDepth = 16`, `kMaxPaths = 10000` (nodes per game), `kKeptChanges = 1000`, `kMaxMissed = 200`, `kMaxChildren = 200`. Macro `ANSEKAI_NODE_COLUMNS`: the SELECT column list (path, value as text, version, updated_at as UTC ISO text), which must match `node_from`.

#### `node_from(row)` (private)
Builds a `Node` from a row in the order of the macro.

#### `access_from(name)` (private)
`players`, `shared`, `server` map to their enum; anything else is `Public`.

#### `lock_game(database, game_id, nodes&)` (private)
Locks the counters of the game (`game_storage`) and then its row in `realtime_games`, which it makes when it is missing, and returns the node count. The counters come first like in every other write of the data of a game (`data::line_up`): a run that wrote data of a player holds them already and wants this row next, the other way round the two would wait for each other. Every write goes through this, so writes to one game are serialized, revisions never skip, and the count is right. It must run inside a transaction.

#### `next_revision(database, game_id, nodes_change, path, value)` (private)
Adds 1 to the revision and `nodes_change` to the count, inserts a row in `realtime_changes` (value as jsonb, null for delete), deletes change rows older than the last 1000. Returns the new revision.

#### `Rules::access_of(path)`
Walks up from the path (`a/b/c`, `a/b`, `a`) and returns the first rule found, else `default_access`.

#### `valid_path(path)`
False if empty, longer than 256, starts or ends with `/`, has `//`, has 16 or more slashes, or has a character outside letters, digits, `_ - . : /`. Example: `config/version` good; `/x`, `a//b`, `a b` bad.

#### `known_access(name)`
True for `public`, `players`, `shared`, `server`.

#### `parse_rules(settings)`
Parses the module settings JSON with no exceptions. Non-object gives default rules (public). Reads `defaultAccess` and an object `paths` mapping path to access name; non-string entries are skipped; unknown names fall back to public (not an error).

#### `reader_of(access)`
Public gives `Anyone`, Server gives `Nobody`, Players and Shared give `Players`.

#### `change_text(change)`
The JSON sent to listeners: `{"event":"realtime","path","revision","deleted","value"}`; value is null on delete.

#### `get_node(database, game, path)`
One row or empty.

#### `list_nodes(database, game, prefix, after, limit)`
Nodes at `prefix` or under it, ordered by path, with `path > after`, up to `limit`. Under-prefix range trick: `/` sorts right before `0`, so `path >= prefix + "/" AND path < prefix + "0"` is exactly "starts with prefix/". Empty prefix means the whole game (`low=""`, `high="~"`).

#### `list_children(database, game, prefix)`
For the panel: the next level under prefix. A SQL group by of `split_part(...)` gives each child name and how many nodes are at or under it, sorted in "C" collation, max 200; then `get_node` for each child's own value. Note: one extra query per child.

#### `set_node(database, game, path, value, version, node&)`
Starts a `Transaction`, `lock_game`, reads the current row (version and byte size). If a version was given and differs from the current (0 if absent), returns `VersionConflict` (so version 0 means "must not exist"). If the path is new and the game has 10000 nodes, `TooManyPaths`. Then `next_revision`, upsert into `realtime_nodes` (version = revision), fills `node`. Then `usage::fits_plan(database, game, old_size, new_size)` checks the plan's storage; false gives `StorageFull` and, since no commit happens, the transaction rolls back. Else commit and `Done`. Edge: early returns do not commit, so they roll back.

#### `delete_node(database, game, path, version)`
Transaction, `lock_game`, `DELETE ... RETURNING` with optional version check. Nothing deleted returns empty (missing path, or wrong version). Otherwise `next_revision(-1, null)`, commit, returns the revision.

#### `current_revision(database, game)`
Revision or 0 if the game has no row.

#### `missed_changes(database, game, since)`
Gets the current revision. If `since >= revision`: nothing missed, and `reset` is true only if `since > revision` (client from the future, the game started again). Otherwise reads up to 201 change rows after `since`. If none, or the first is not `since+1` (older ones were trimmed), or more than 200: `reset = true` with no changes. Else returns the changes.

### `backend/src/realtime/routes.cpp` — routes, calls and the held-changes tool

Constants: `kMaxValueSize = 4096` bytes of JSON text, `kMaxRules = 200`, `kDefaultPage = 100`, `kMaxPage = 200`, `kTreePart = 200`, `kScanBatch = 200`, `kMaxScanned = 2000`, `kMaxCursorSize = 1024`. Thread-locals `t_held` (pointer to the queue while holding, else null) and `t_held_changes` (the queue).

#### `access_name(access)`
Enum to text for JSON replies.

#### `text_field(body, name)`
String field or empty string.

#### `node_json(node, access)`
JSON of a node: `path`, `value` (parsed), `version`, `updatedAt`, `access`.

#### `read_version(params, version&)`
Absent or null: ok, no check. A non-integer or negative: false (caller answers `invalid_version`). Else sets the version.

#### `can_read(access, signed_in)`
Public is readable by all; otherwise signed in and not Server.

#### `announce(game, rules, sdk_access, change, written)`
Builds the "tell" lambda and either queues it (if holding) or runs it. The lambda: adds `written` bytes to the usage write meter; calls `rooms::watch::changed` (servers with copies of the game's data for rooms hear it always); and, only if `sdk_access` (module open to clients), builds the text, calls `hub().publish` with the reader of the path's rule, and meters read bytes as size times listeners reached.

#### `write_value(game, rules, sdk_access, path, params)`
Needs `value` that passes `data::storable`; else 400 `invalid_value`. Bad version gives 400 `invalid_version`. Dumped text over 4096 gives 413 `value_too_large`. Calls `set_node` on the thread's connection. Errors: 409 `version_conflict`, 403 `too_many_paths`, 403 `storage_full`. On success announces and returns `{node}`. Used by clients, panel, plugins.

#### `remove_value(...)`
Reads version; calls `delete_node`. Failure: 409 `version_conflict` if a version was given, else 404 `path_not_found`. Success announces (written 0), returns `{}`.

#### `hex_of(bytes)` / `bytes_of(hex)`
Lowercase hex encode; decode (nullopt on odd length or non-lowercase-hex).

#### `cursor_key(access)`
32-byte key: HMAC-SHA256 of the label "realtime cursor" using the game's token secret as key. A new secret kills old cursors along with tokens.

#### `seal_cursor(key, game, prefix, path)`
Used when a page stops on a path the player cannot read; naming it would leak it. Encrypts the path with AES-256-GCM, random 12-byte nonce, game and prefix as authenticated extra data. Returns `"~" + hex(nonce + ciphertext + 16-byte tag)`. Return value starts with `~`, which `valid_path` never allows, so it cannot be confused with a real path.

#### `open_cursor(key, game, prefix, cursor)`
Reverse. Rejects size over 1024, bad hex, too short, wrong tag, or a result that is not a valid path. Returns the path or nullopt. A cursor made for another game or prefix fails.

#### `read_page(access, rules, prefix, after, limit, signed_in)`
The paging engine. Loops: reads batches of 200 (+1 to know if more exists) with `list_nodes`, keeps only readable nodes (`can_read`), stops when `limit` entries are kept or 2000 paths were scanned. Output `{entries, next}`. `next` is null when done; the last entry's path when the page is full (a readable path, safe to name); otherwise a sealed cursor (the bound cut the scan on possibly unreadable path). Note the "more" logic: on a full page, `more` also becomes true if the batch still had nodes after the last kept one.

#### `valid_prefix(prefix)`
Empty or valid path.

#### `live_call(access, rules, method, params, signed_in, channel)`
For `realtime.ping` / `unsubscribe` / `subscribe`. Always calls `channel.set_player(signed_in)` first. Ping returns the revision. Bad path 400 `invalid_path`. Unsubscribe returns `{}`. Subscribe: 403 `too_many_subscriptions` if full; else the current revision, then a page of up to 200 entries from the path (empty path means the whole game), with `revision`. Callers must hold a channel.

#### `open_call(access, rules, method, params, signed_in, no_player)`
Works on plain HTTP or sockets.
- `realtime.sync {since}`: invalid since gives 400 `invalid_revision`; returns `{revision, reset, changes}` filtered by readability.
- `realtime.list {path, after, limit}`: a sealed `after` (starts with `~`) is opened first (400 `invalid_cursor` on failure); bad paths 400 `invalid_path`; bad limit 400 `invalid_limit`; limit capped at 200, default 100; returns a page.
- `realtime.get {path}`: Server paths look absent (404 `path_not_found`); not signed in on non-public path returns `no_player` (401); missing 404.
- `realtime.set` / `realtime.delete`: path must be `Shared` else 403 `read_only_path`; not signed in gives `no_player`; then `write_value` / `remove_value`.
- anything else: 404 `unknown_method`.

#### `http_call(request, method)`
For `/api/realtime/*`: the request must have a JSON content type (`auth::is_json`) and a JSON object body, else 400 `invalid_request`; `players::request_access(request, "realtime")` else 401 `invalid_key`; `players::check_gate` may stop the request; then `client_call` with no channel, wrapped by `players::name_protocol`.

#### `struct PanelGame` and `panel_game(request, game_id)`
Holds id, rules, sdk_access. `panel_game` needs a signed-in panel user and a uuid game id, loads the game with `games::find_game` (ownership check by user id) and parses the module settings. Nullopt means not found.

#### `panel_list(request)`
GET: children of `path` plus the node at the path itself. 404 `game_not_found`, 400 `invalid_path`. The panel sees everything.

#### `panel_write(request, remove)`
POST set or delete from the panel; same checks, no access rule check, calls `write_value` / `remove_value`.

#### `panel_delete_tree(request)`
Deletes up to 200 nodes at and under a path in one transaction with a `HeldChanges`, so listeners hear after commit. Returns `{more}`; the panel repeats until false. Small parts keep the game row lock short.

#### `change_rules(request)`
Saves rules: body must be a JSON object (400 `invalid_request`); no signed-in panel user gives 401 `not_signed_in`; needs valid `defaultAccess`, an object `paths` (max 200), each key a valid path and each value a known access; else 400 `invalid_rules`. Stores via `games::set_module_settings(..., "realtime", ...)`; 404 `game_not_found` if the game is not the user's.

#### `HeldChanges::HeldChanges()` / `~HeldChanges()` / `release()`
Constructor clears the queues and points `t_held` to the first. Destructor clears the pointer and the queues. `release()` first sets `t_held` to null (so tells run directly), runs every queued lambda, then those of `after_told`, clears.

#### `after_commit(tell)`
Queue if holding, else run now.

#### `after_told(last)`
Queue in `t_held_last` if holding, else run now.

#### `server_call(access, method, params)`
For plugins. `realtime.list` uses a fake `Shared` default rule so everything is readable; list path may be empty. Other methods need a valid path. `get` returns the node or 404; any other method name is treated as set if it is `realtime.set`, else as delete (note: an unknown method name becomes a delete, because the last line only tests for `set`; callers must pass only the four known names).

#### `client_call(access, method, params, token, channel)`
Parses rules from `access.settings`; checks the token with `players::session_player` (states: Missing, Active, Expired). `signed_in` means Active. `no_player` is 401 `token_expired` or `not_signed_in`. Live methods without a channel give 400 `live_connection_needed`. After success (status 200) of get / list / sync / subscribe, the response size is added to the read meter (pings and errors are not billed).

#### `add_routes(router)`
Client routes (POST, via `players::add_client_route`): `/api/realtime/get`, `list`, `set`, `delete`, `sync`. Panel routes (`RouteMode::Blocking`): GET `/api/game/realtime`, POST `/api/game/realtime/set`, `/delete`, `/delete-tree`, `/rules`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kMaxPaths` (hub.cpp) | 32 | subscribed paths per channel |
| `kPlayerGrace` | 60 s | how long a good token counts for `Players` changes |
| `kMaxPathSize` | 256 | path length |
| `kMaxDepth` | 16 | slashes must be fewer than this |
| `kMaxPaths` (realtime.cpp) | 10000 | nodes per game |
| `kKeptChanges` | 1000 | change rows kept for sync |
| `kMaxMissed` | 200 | sync gives up (reset) beyond this |
| `kMaxChildren` | 200 | panel children per level |
| `kMaxValueSize` | 4096 | bytes of one value's JSON |
| `kMaxRules` | 200 | path rules per game |
| `kDefaultPage` / `kMaxPage` | 100 / 200 | list page size |
| `kTreePart` | 200 | nodes per delete-tree call |
| `kScanBatch` | 200 | rows per page query |
| `kMaxScanned` | 2000 | paths one page looks through |
| `kMaxCursorSize` | 1024 | chars of a sealed cursor |
| module settings | `defaultAccess`, `paths` | rules JSON |

Tables: `realtime_games` (game_id, revision, nodes), `realtime_nodes` (game_id, path, value jsonb, version, updated_at), `realtime_changes` (game_id, revision, path, value jsonb).

Error codes seen: `invalid_value`, `invalid_version`, `value_too_large`, `version_conflict`, `too_many_paths`, `storage_full`, `path_not_found`, `invalid_path`, `invalid_cursor`, `invalid_limit`, `invalid_revision`, `read_only_path`, `unknown_method`, `too_many_subscriptions`, `live_connection_needed`, `invalid_request`, `invalid_key`, `not_signed_in`, `token_expired`, `game_not_found`, `invalid_rules`.

## Things that bite

- Writes must run in a transaction through `lock_game`; skipping it breaks revisions and node counts.
- Never call `push_` while holding the hub mutex (`publish` is built to avoid this).
- Listeners must only hear committed data: use `HeldChanges` around any outer transaction, and call `release()` after `commit()`. Forgetting `release()` silently drops all notifications.
- `HeldChanges` is thread-local: it works only on the thread that created it, and the constructor clears any previous queue (nesting two is not supported; the inner destructor would stop the outer hold).
- Revoked tokens still hear `Players` changes for up to 60 s.
- Changes to `Server` paths are never published to clients, but `rooms::watch::changed` still hears them.
- If `sdk_access` is off, nothing is published to the hub at all.
- A version of 0 means "must not exist"; a missing version means "no check".
- Sync only remembers the last 1000 changes; older clients must re-read.
- Sealed cursors start with `~`; don't let a real path start with `~` (it cannot pass `valid_path`).
- `server_call` does not check the method name for delete (see its entry).
- The comment in realtime.hpp for `Node::version` says it never goes back: it is the game revision, so deleting and rewriting yields a higher version.

## How to change it

1. **Add a new access level**: add to `Access` in `realtime.hpp`; update `access_from`, `known_access`, `reader_of` in `realtime.cpp`; update `access_name`, `can_read` and the Shared check in `open_call` in `routes.cpp`; update the panel UI.
2. **Add a client method (e.g. `realtime.count`)**: add the branch in `open_call` (or `live_call` if it needs a channel and add its name to the `live` test in `client_call`), add a route line in `add_routes`, add a store function in `realtime.cpp` and declare it in `realtime.hpp`, and decide if it is metered in `client_call`.
3. **Change limits**: edit the constants listed above. If you change `kMaxValueSize`, check the plan storage meter and SDK docs. Never edit old SQL migrations; add a new one for table changes.
4. **Notify from new transactional code**: create `realtime::HeldChanges changes;` before the writes, call the write helpers, `transaction.commit()`, then `changes.release()`. For your own side effects use `after_commit`.
5. **Give a new transport a live connection**: call `hub().channel(game_id, push)` with a push that sends text to that client, keep the `shared_ptr` for the connection's life, and pass it to `client_call`.
