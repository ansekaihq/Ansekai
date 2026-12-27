# backend-plugins — part 4: the Luau virtual machine (vm.cpp)

## What this part is

This part is `backend/src/plugins/vm.cpp`, and at the end the small `code_cache.cpp` that keeps what it compiles. The public declarations of the machine live in `backend/include/ansekai/plugins/vm.hpp`. It is the engine room of plugins. Everything else in the module (routes, loops, rooms) hands it some code and gets a result back.

Some words first. **Ansekai** is the game backend. A **game** is one customer game. A **plugin** is a small Luau script that a game developer writes to run code on the server. **Luau** is the Lua dialect (made by Roblox) that Ansekai uses. **Bytecode** is the compiled form of the source; Luau does not check bytecode, so bytecode must only ever come from `compile` below. A **handler** is a function the script registers: `rpc` (a client calls it by name), `hook` (runs when something happens, like `player.signed_in`) or `job` (runs every N seconds). A **loop** is a script that keeps its variables between steps and has the phases `start`, `tick` and `stop`. A **room** is a live match (a loop with players); room code also hears `join`, `leave`, `message` and `cheat`. A **home** is the server that owns a game's data. A **remote room** is a room running on a different server than its game's home, so its data calls must travel to the home. **Player Data** is the per-player key/value store (`ansekai.data`). A **sandbox** is a locked Luau machine that cannot reach files, network or other runs. **Kumi** is the visual scripting; its graphs are turned into Luau before they get here.

The file does four things. It builds a sandboxed Luau machine (`open_machine`) and gives it a table called `ansekai` with the server API: data, realtime, storage, cache, rooms, mail, physics, the room itself, and registration functions. It enforces limits on memory, time, number of API calls, logs and message volume. It offers three public entry points: `compile` (source to bytecode), `inspect` (run the top of the code to learn which handlers it offers) and `run` (run one handler in a fresh machine). And it holds `LoopMachine`, a machine that stays alive between steps for loops and rooms, including the special logic that lets a remote room's handler wait for its home without stopping the room.

## How it works from start to finish

```
source text --compile--> bytecode (or an error message)
bytecode --inspect--> run the TOP of the code only -> list of handlers
                      (ansekai.rpc / on / every register them)

one-shot run (rpc, hook, job):
  run(request)
    Context + open_machine  -> new Luau state, libraries, ansekai table, sandbox
    load_code               -> new thread, run the top (registers handlers)
    find "kind:name" in context.references
    call it with (ctx{player, plugin}, params), pcall
    pick the outcome: Failed > TimedOut > DB failed > OOM > Crashed > Done
    read the returned value as JSON (max 64 KB)
    machine closed by ~Machine

loop / room:
  LoopMachine(access, name, bytecode, room)   -> same machine, kept alive
  step(tick) x many                           -> calls "start", "tick", "stop", "join"...
  ~LoopMachine                                -> lua_close

every ansekai.data / realtime / storage / cache / rooms / mail call:
  Lua -> api_call<Function> -> counts calls, runs before_data once,
         calls Function, turns ApiError into a Lua error,
         adds the waiting time back to the deadline
```

Callers (checked by grep): `plugins/routes.cpp` calls `compile`, `inspect` and `run`. `loops/loops.cpp` calls `compile` and builds `LoopMachine`. `rooms/routes.cpp` calls `compile`; it and `rooms/rooms.cpp` build `LoopMachine` with a `RoomLink`. Published code comes to all of them from `plugins::compiled`. `rooms/network.cpp` calls `compile` and `run` for two small built-in scripts (a bridge and a reader of calls) used for remote rooms.

## Files

### `backend/src/plugins/vm.cpp` — the sandboxed Luau machine, its server API, and the loop machine

Includes pull in the Luau compiler (`Luau/Compiler.h`), the Lua C API (`lua.h`, `lualib.h`) and the Ansekai modules the API talks to: data, db, cache, realtime, rooms, storage, game_mail, physics, replica, history and CPU usage metering.

Aliases at the top: `Clock` is `std::chrono::steady_clock`, `json` is `nlohmann::json`, and a few `using` lines bring names from `ansekai::plugins` and `ansekai::db`.

#### `ANSEKAI_SLOWDOWN` macro and `kSlowdown`
If the build uses ThreadSanitizer or AddressSanitizer (detected with `__has_feature`), `ANSEKAI_SLOWDOWN` is 10, otherwise 1. `kSlowdown` is that value as a constant. All time limits are multiplied by it, because sanitizer builds run code many times slower and tests would otherwise time out. In a normal release build it is 1 and changes nothing.

#### Constants (global scope)
- `kMaxMemory` 8 MiB: memory of one plugin run (Luau plus physics together).
- `kMaxCodeTime` 100 ms: time the code itself may use (waiting for the server does not count, see `api_call`).
- `kMaxTotalTime` 5 s: hard wall-clock limit of a run, to stop a run that only waits.
- `kRunStatement` 3 s and `kStepStatement` 1 s: one statement of the database in a run and in a step of a loop or a room. `kRowWait` 1 s: the wait for a row that another run holds. See `run_limits`.
- `kLastWordTime` 5 s and `kLastWordWait` 4 s: the whole step, and one statement or one row, of a `leave` or a `stop`. They come once, what they save would be lost.
- `kWriteWait` 4.5 s: a statement or a row of the writes of a room on another server. It is below `kMaxTotalTime`, a write that got its row later than that is undone anyway.
- `kNoHome` and `kSlowDatabase`: the texts "the home of the game didn't answer" and "the database took too long", by which `hear_home` knows an absent home and a slow database.
- `kMaxApiCalls` 100: calls into the server API per plugin run.
- `kMaxLoopMemory` 16 MiB: a loop keeps its state, so it gets more.
- `kMaxLoopApiCalls` 50: API calls per loop step.
- `kMaxLoopTotalTime` 1 s: wall-clock limit of one loop step.
- `kMaxLogs` 20: log lines kept per run.
- `kMaxLogSize` 500: bytes per log line. `kMaxErrorSize` 2000: bytes of an error that go on to the logs and the panel.
- `kMaxResultSize` 64 KiB: biggest JSON a handler may return, and the budget for reading any Lua value into JSON.
- `kMaxDepth` 32: deepest nesting of tables when turning them into JSON.
- `kMinEverySeconds` 60 and `kMaxEverySeconds` 30 days: bounds of a job interval.
- `kMaxRoomMessages` 1000 and `kMaxRoomBytes` 4 MiB: what a room may send in one step (a broadcast counts once per player).
- `kMaxJobs` 64: jobs per plugin (each one would take a queue slot every minute).
- `kMaxRpcs` 256: rpcs per plugin, each is a row and a line in the panel. Counted when code is inspected for publishing; a version that is live already keeps what it has.
- `kMaxSafeInteger` 9007199254740992.0 (2^53): numbers that are whole and below this become integers in JSON.
- `kMaxCodeSize` 64: longest name or fail code.
- `kTurnMarker`: a single char whose address is the signal a handler yields while it waits for its turn on Player Data.
- `kTurnWrapper`: a small Luau source (see `wrap_data_calls`) that wraps each Player Data function: while `busy()` is true it yields the marker, then calls the real function.
- `kTurnsInStep` 4: how many turn-waiting handlers may go on in one step.
- `kMaxWaitingHandlers` 1024: how many handlers of one room may wait for the home at once (about eight seconds of ticks at 128 per second); beyond this a call does not yield but waits at the home synchronously.
- `kHooks`: the hook names a plugin may listen to: `player.registered`, `player.signed_in` and `player.verified`.

#### `struct ApiError` (anonymous namespace)
A C++ exception (a `std::runtime_error`) for errors meant for the plugin's code. `api_call` catches it and turns it into a Lua error, which the plugin can catch with `pcall`. Thrown all over the helpers below.

#### `struct Context`
All state of one machine, reached from Lua callbacks through `lua_callbacks(state)->userdata`. Fields in plain words: `access` (the game's access record; null while the top of the code runs, which is why data calls fail there), `loop` (true for loops and rooms), `room` (the `RoomLink`, if any), `before_data` (a callback to run before the first data call, so a step that never touches data opens no transaction), `max_api_calls`, `max_memory`, `memory` (bytes Luau holds now), `peak` (most that Luau plus physics held; used for billing), `deadline` and `give_up` (soft and hard time points), `waited` (time spent inside server calls), `timed_out`, `database_failed`, `database_problem` (why, for the logs of the game), `waited_for_data` (the database was slow or away), `inspecting` (the code is about to be published), `api_calls`, `room_messages`, `room_bytes`, `failure` (the code passed to `ansekai.fail`), `handlers` (what the top registered), `references` (Lua registry references of the handler functions, keyed like `rpc:name`, `hook:name`, `job:name`, or `start`, `tick`, `stop`, `join`...), `realtime` and `storage` (access records read lazily once), `logs`, `physics` (a `physics::Host` that owns the worlds and shares the memory budget), and three fields for remote rooms: `yieldable` (the one coroutine allowed to wait for the home), `yielded` (the future it waits for) and `data_turn` (the coroutine currently holding the turn on Player Data).

#### `context_of(state)`
Returns the `Context` stored in the Luau state's callbacks userdata. Used by every Lua-facing function.

#### `allocate(data, pointer, old_size, new_size)`
The memory allocator given to `lua_newstate`: every byte Luau uses passes here. With `new_size` 0 it frees and subtracts. Otherwise it refuses (returns null, which Luau reports as out-of-memory) if Luau's memory (after removing the old block size and adding the new one) plus the physics host's bytes would pass `max_memory`. On success it updates `memory` and `peak`. Effect: a runaway table gets an error, not the whole server.

#### `interrupt(state, garbage_collector)`
Luau calls this in every loop and every function call. If it was called by the garbage collector (value is 0 or higher) it does nothing (errors are not safe there). Otherwise, if the time is past `deadline` or `give_up`, it sets `timed_out` and raises the Lua error "the plugin ran out of time". This is what stops `while true do end`. Installed at the end of `open_machine`.

#### `valid_name(name)`
True if the name is at most `kMaxCodeSize` and passes `ansekai::data::valid_key`. Used for rpc and job names.

#### `valid_code(code)`
True if the fail code is 1 to 64 characters of `a-z`, `0-9` or `_`. Used by `stop_with`.

#### `spend(left, size)`
Part of reading JSON. Subtracts `size` from the remaining budget `left`, throws `ApiError("this value is too big")` if it would go below zero. Reason: one table can contain the same table many times, so the size is counted while copying, not after.

#### `read_table(state, index, depth, left)`
Turns a Lua table into JSON. Fails if deeper than `kMaxDepth`. Asks for the time at every table (`interrupt`): one that was big once takes long to walk even when it is empty, and the same one can be in a value many times. Walks with `lua_next`; keys must be strings or numbers (number keys become text, a trailing `.0` is removed), else `ApiError("only strings and numbers can be keys")`. Each value is read by `read_json`. If the number of entries equals the table's length (`lua_objlen`), it is returned as a JSON array, else as an object. An empty table becomes an empty array (a list is the safer guess for a save). Example: `{1, 2, 3}` becomes `[1,2,3]`, `{a=1}` becomes `{"a":1}`.

#### `read_json(state, index, depth, left)` (recursive form)
Turns one Lua value into JSON, spending budget. nil is null; booleans; strings (copied with their size, so any bytes work); numbers (NaN or infinity throw "this number can't be saved"; a whole number below 2^53 becomes an integer, else a double); tables go to `read_table`; a vector throws a message telling to use a table of x, y and z; functions and threads throw "functions and threads can't be saved".

#### `read_json(state, index, limit = kMaxResultSize)` (short form)
Starts the recursive form with depth 0 and the given budget. Used by most API functions.

#### `push_json(state, value)`
The other way: pushes a JSON value onto the Lua stack as a Lua value (booleans, numbers as doubles, strings, arrays as 1-based tables, objects as tables, anything else as nil). Checks stack space first.

#### `text_argument(state, index)`
Reads a string argument (raising a Lua type error if it is not one) and returns it as `std::string`, bytes preserved.

#### `version_argument(state, index)`
Optional version number argument for compare-and-set writes. Missing or nil gives `nullopt`. Otherwise the number must be finite, at least 0 and at most 9e15, else Lua error "a version is a whole number". Used by `data_set` and `realtime_set`.

#### `player_argument(state, context, index)`
Reads a player id and checks it exists in this game: the query `SELECT 1 FROM players WHERE id = $1 AND game_id = $2` must find it. The text goes through `db::id` and the function returns that: one that isn't an id finds nobody instead of an error of PostgreSQL that breaks the transaction, and one in capital letters goes on in small ones, as leases and rooms know the player. Otherwise `ApiError("no such player in this game")`. Why: a plugin must not reach a player of another game. Side effect: one database query per call.

#### `key_argument(state, index)`
Reads a key name and checks `data::valid_key`, else `ApiError("invalid_key_name")`.

#### `check_write(result)`
Turns a `data::Write` result into an error: `VersionConflict` to "version_conflict", `TooManyKeys` to "too_many_keys", `NotANumber` to "not_a_number", `StorageFull` to "storage_full", `NoPlayer` to "player_not_found". `Done` passes.

#### `data_get(state, context)`
`ansekai.data.get(player, key)`. Returns the stored value or nil. Reads one entry with `data::get_entry` on the thread's database connection.

#### `data_list(state, context)`
`ansekai.data.list(player)`. Returns a table of every key and value of that player.

#### `data_set(state, context)`
`ansekai.data.set(player, key, value, version?)`. Reads the value as JSON, dumps it, refuses if not `data::storable` or longer than `data::kMaxValueSize` ("value_too_large"). Calls `data::set_entry` with the optional version and checks the result. Returns nothing.

#### `data_delete(state, context)`
`ansekai.data.delete(player, key)`. Returns true if something was deleted.

#### `data_increment(state, context)`
`ansekai.data.increment(player, key, amount = 1)`. The amount must be finite ("invalid_amount"). Calls `data::increment_entry` and returns the new value.

#### `cache_key(state, context, key_index, player)`
Builds a `cache::Key` of (game id, player id or empty, name). A null player means the whole game; a string player is checked through `player_argument` (it is pushed on the stack temporarily so that function can read it); any other type throws "player must be an id".

#### `options_argument(state, index)`
Reads an optional options table as JSON; missing gives an empty object; a non-object throws "options must be a table".

#### `cache_write(options)`
Builds a `cache::Write` from options: `tier` (default "memory", looked up with `cache::tier_named`), `ttl` (integer seconds, 0 to `cache::kMaxTtlSeconds`), `onlyIfAbsent`. Bad tier, negative or too big ttl or non-integer ttl throw "invalid_options".

#### `check_cache(result)`
`NotANumber` to "not_a_number", `Full` to "cache_full", `Failed` to "cache_unavailable". `Exists` and `Done` pass.

#### `cache_get(state, context)`
`ansekai.cache.get(name, player?)`. Returns the value or nil.

#### `cache_set(state, context)`
`ansekai.cache.set(name, value, options?)`. Options may include `player`, `tier`, `ttl`, `onlyIfAbsent`. Checks size (`cache::kMaxValueSize`, "value_too_large"), picks the owner with `cache::owner_of` for the tier, and calls `cache::set`. Returns true if written, false if `onlyIfAbsent` was asked and the key existed.

#### `parameter_text(value, name)`
A value of a parameter of a mail as a text. A whole number has no point and a boolean is `true` or `false`. A table or nil throws "the parameter ... must be a text or a number".

#### `mail_send(state, context)`
`ansekai.mail.send(player, { from, template, language, params, key })`. Puts a mail to a player in line with `game_mail::place`, inside of the transaction of the run. `language` is a text like `tr`, the first language of the template without it. Any other option throws "mail.send takes from, template, language, params and key". Returns true, true and `already_sent`, or false and the word for why not. It breaks nothing when a mail can't go out: the reason also stands in the logs of the game, the same line once in a run. For `no_language` it is a warning, and the template can turn it off. The words are in the [guide of game_mail](../backend-game-mail/part-2.md#orderhpp-and-ordercpp-a-mail-of-server-code).

#### `cache_delete(state, context)`
`ansekai.cache.delete(name, player?)`. Returns true if removed.

#### `cache_increment(state, context)`
`ansekai.cache.increment(name, amount = 1, options?)`. Amount must be finite. Always uses the Disk tier owner. Returns the new value.

#### `room_of(state)`
Returns the `RoomLink` of the context. Only registered when a room exists, so the pointer is valid.

#### `room_players(state)`
`ansekai.room.players()`. Returns a list of player ids.

#### `message_argument(state, index)`
Reads a message as JSON; must be storable and at most `data::kMaxValueSize` (12 KB per the error text), else Lua error "a message is JSON of 12 KB at most" (the limit is `data::kMaxValueSize`, 12 * 1024 bytes). Returns the dumped text.

#### `counted_message(state, index, players)`
Reads a message with `message_argument` and adds to the step counters: one message, and `size * max(players, 1)` bytes. If more than `kMaxRoomMessages` or `kMaxRoomBytes`, Lua error ("a room sends 1000 messages and 4 MB in one step at most"). Why: a step that sends without end would fill the server's write memory.

#### `room_send(state)`
`ansekai.room.send(player, message)`. Counts the message for one player, asks the room to send; returns false if the player is not there.

#### `room_broadcast(state)`
`ansekai.room.broadcast(message)`. Counted once per player in the room.

#### `room_kick(state)`
`ansekai.room.kick(player)`. Returns whether the room kicked it.

#### `room_spectate(state)`
`ansekai.room.spectate(player, on?)`. Lets a player see every synced object of a room with an interest radius, `false` takes it back (without `on` it is true). Returns whether the player is there.

#### `room_time(state)`
`ansekai.room.time()`. Room clock, seconds since 1970.

#### `room_ping(state)`
`ansekai.room.ping(player)`. Round trip in seconds or nil before the first ping came back.

#### `room_close(state)`
`ansekai.room.close(result?)`. Ends the room after the step; the result (default `"null"`) goes to the room's record.

#### `rooms_create(state, context)`
`ansekai.rooms.create(name, options?)`. Options: `lifetime` (integer seconds, else "invalid_lifetime"), `data`, `players` (list of strings, else "players must be a list of ids"), `region`. Gives `rooms::open` the time the run ends at (`give_up`), so the wait for a room on another server isn't longer than the run. Calls `rooms::open`; on failure throws its error text. Returns the new room id. Note: player ids here are not checked against the game by this function (that happens inside `rooms::open`: (unclear: not visible in this file)).

#### `rooms_add(state, context)`
`ansekai.rooms.add(room, player)`. Checks the player with `player_argument`, then `rooms::add_player`. Returns a boolean.

#### `rooms_close(state, context)`
`ansekai.rooms.close(room, result?)`. Calls `rooms::close(game, room, "code", result)`. Returns a boolean.

#### `rooms_list(state, context)`
`ansekai.rooms.list()`. Returns a list of tables `{id, template, players, region}` from `rooms::open_rooms`.

#### `realtime_call(context, method, params)`
Calls the realtime module as the game. Reads the realtime access record once (`players::find_access_by_id(..., "realtime")`) and caches it in the context. Calls `realtime::server_call`, parses the JSON answer, and throws `ApiError` with its error text if status is 400 or more, except `path_not_found` which is returned as a normal body.

#### `realtime_get(state, context)`
`ansekai.realtime.get(path)`. Returns the node's value or nil.

#### `realtime_list(state, context)`
`ansekai.realtime.list(path = "")`. Returns a table path to value.

#### `realtime_set(state, context)`
`ansekai.realtime.set(path, value, version?)`. Returns nothing.

#### `realtime_delete(state, context)`
`ansekai.realtime.delete(path)`. Returns true unless the answer had an error.

#### `storage_call(context, method, params, missing_is_nil)`
Same idea for storage: lazily reads the "storage" access record, calls `storage::server_call`, throws on status 400 or more, except `file_not_found` when `missing_is_nil` is true.

#### `storage_info(state, context)`
`ansekai.storage.info(id)`. The file record or nil.

#### `storage_list(state, context)`
`ansekai.storage.list(playerId?, after?, folder?)`. Optional string arguments become `playerId`, `after`, `folder`. Returns the answer as a table.

#### `storage_read(state, context)`
`ansekai.storage.read(id)`. Gets info first; nil if missing; error "file_too_large" over `storage::kMaxReadSize` (1 MiB); then `storage::find_file` and `storage::read_bytes`; a failure throws "storage_failed". Returns the bytes as a Lua string (a string holds any bytes).

#### `storage_url(state, context)`
`ansekai.storage.url(id, expiresIn?)`. Seconds default `storage::kDefaultUrlSeconds` (one hour), must be between 1 and `storage::kMaxUrlSeconds` (a week) and finite, else Lua error. Returns the signed URL text.

#### `storage_set_access(state, context)`
`ansekai.storage.setAccess(id, access)`. Calls `storage.update`. Returns nothing.

#### `storage_delete(state, context)`
`ansekai.storage.delete(id)`. Returns true unless the answer had an error; a missing file counts as not-found (false).

#### `api_call<Function>(state)` (template)
The wrapper of every server call. Steps: fail if `context.access` is null ("data can only be used inside a handler", which happens at the top of the code); count the call and fail beyond `max_api_calls` ("too many calls in one run"); start none after a call the database refused ("the database refused a call of this run before"): nothing of the run is kept anymore, whatever a `pcall` around that call did; start no call once `give_up` has passed ("the plugin ran out of time", `timed_out`); run `before_data` once if set (and clear it); call `Function`. `ApiError` becomes a Lua error with its text. `DatabaseError` sets `database_failed` (so a `pcall` in the code can not hide that the transaction is broken) and gives "the database refused this", or "the database took too long" when the limits of the transaction ended it; `database_problem` keeps the reason for the logs, `waited_for_data` whether the database was slow or away. Finally it adds the time spent to both `deadline` and `waited`, so waiting for the database is not counted against the code's 100 ms.

#### `hear_home(context, answer)`
Looks at an error a home answered. When the home didn't answer, was busy or its database was away or took too long, it sets `context.waited_for_data`: a room on another server hears that as an error of its call, but it is no bug of its code. Called by `push_answer` and for each handler that waited.

#### `push_answer(state, answer)`
Used for answers from the home. The answer is an object with `n` (count) and `values` (map "1", "2"... to values), or contains `error`. An error (or a non-object) throws `ApiError`. Lines in `logs`, like why a mail didn't go out, go into the logs of this run, each once and cut with `readable_start`. Then it pushes `n` values (missing or null as nil) and returns `n`.

#### `home_call(state, context)`
The replacement of a data function in a remote room. The module and name are the closure's two upvalues. It reads all arguments to JSON (budget `kMaxResultSize`) and calls `room->call_home`. If the code may wait (`context.yieldable == state` and the state is yieldable) the call may return a future: then, if the module is `data` and nobody holds the turn, this coroutine takes `data_turn`; it stores the future in `context.yielded` and `lua_yield`s. Otherwise the answer comes back at once and `push_answer` pushes it.

#### `plugin_only(state, context)`
Raises a Lua error if the code is a loop ("a loop can't use this, it only has start, tick and stop"). Guards `rpc`, `on`, `every`.

#### `add_phase(state, phase)`
Common body of `start`, `tick`, `stop`. Only loops may use it. The argument must be a function; registering a phase twice errors ("... is there twice"). Stores a registry reference in `references[phase]`.

#### `add_start`, `add_tick`, `add_stop`
`ansekai.start(fn)`, `ansekai.tick(fn)`, `ansekai.stop(fn)`: call `add_phase` with their name.

#### `add_rpc(state)`
`ansekai.rpc(name, fn, options?)`. Plugin only. `options.public` true allows the call without a signed-in player. Name must pass `valid_name`; while the code is inspected, `kMaxRpcs` rpcs at most ("a plugin has at most 256 rpcs"). Pushes a `Handler{"rpc", name, public, 0}` and stores the reference under `rpc:<name>`.

#### `add_hook(state)`
`ansekai.on(event, fn)`. In a room: the event must be `join`, `leave`, `message` or `cheat`, each once, stored under the event name. In a plugin: the event must be in `kHooks`, else "there is no hook with this name"; stored as a `hook` handler and under `hook:<name>`. Loops are refused.

#### `add_job(state)`
`ansekai.every(name, seconds, fn)`. Plugin only. Name valid; seconds between `kMinEverySeconds` and `kMaxEverySeconds`; at most `kMaxJobs` jobs. Stores a `job` handler with the seconds (cast to int) and a reference under `job:<name>`. (Note: the error text says "every 60 seconds at most and every 30 days at least", which is the wrong way round: the real rule is at least 60 seconds and at most 30 days.)

#### `stop_with(state)`
`ansekai.fail(code)`. Validates the code, stores it in `context.failure`, then raises a Lua error "fail: code". Since `failure` is checked first by the run, a `pcall` in the code cannot turn it into a success.

#### `write_log(state)`
`print` and `ansekai.log`. Joins all arguments with spaces (using `luaL_tolstring`) up to `kMaxLogSize` and appends to `logs`; once 20 lines exist further calls do nothing. The line is capped while building because Luau holds a big text once for each copy, and `readable_start` makes it text.

#### `readable_start(text, most)`
The start of a text of the code that the logs, the databases and JSON all take: `core::readable` for what isn't text, `core::start_of` for the size.

#### `add_function(state, name, function)`
Pushes a C function and sets it as a field of the table on top of the stack.

#### `add_api(state, context, module, name, function)`
Registers a data-like function. In a normal machine it just adds `function`. In a remote room it adds a closure of `api_call<home_call>` with `module` and `name` as upvalues, so the call goes to the home. This applies to every group that uses `add_api` (data, realtime, storage, cache, mail, rooms), not only Player Data; only `data` also gets the turn wrapper.

#### `data_busy(state)`
Returns true when another handler holds the Player Data turn, and this state is the one handler that may wait. Used by the turn wrapper.

#### `wrap_data_calls(state)`
For a remote room: replaces each of `get`, `list`, `set`, `delete`, `increment` on the table at the top of the stack with a wrapper made from `kTurnWrapper` (compiled once, in a function-local static). The wrapper yields `kTurnMarker` while `busy()` is true, then calls the real function. Reason: when one handler waits for Player Data at the home, other handlers must not read or write in between, or they could miss its write.

#### `open_machine(context)`
Builds a machine. Steps in order: `lua_newstate` with `allocate` (throws `bad_alloc` if null); store the context; `luaL_openlibs`; remove `debug`; make `print` the log function; create the table `ansekai` with `rpc`, `on`, `every`, `start`, `tick`, `stop`, `fail`, `log`; subtables `data` (5 functions, wrapped for remote rooms, read-only), `realtime` (4), `storage` (6), `physics` and `physics2d` (opened by the physics module, which also gets pointers to the memory counters), `cache` (4), `mail` (1), `rooms` (4); and, only for room code, `ansekai.room` (`id`, `data`, `players`, `send`, `broadcast`, `kick`, `spectate`, `close`, `time`, `ping`, plus `state` if the room has a replica, `world` if it has a world, always `sync`) and `ansekai.history` if the room has history. Then `lua_setglobal "ansekai"`, `luaL_sandbox` (locks all built-in libraries and the globals), and installs `interrupt`. It gives the machine back as a `Machine`, so one that fails half way is closed too. Each subtable is made read-only by hand because the sandbox only locks the first level.

#### `struct Machine`
Holds the Luau state and calls `lua_close` in its destructor, so the machine is closed whatever happens (exceptions included). It can be moved, not copied. Used by `open_machine`, `inspect`, `run` and `LoopMachineState`.

#### `error_text(state)`
The text of what the code threw, the first `kMaxErrorSize` (2000) bytes of it and always UTF-8 (`readable_start`). A number becomes its text, any other value and an empty text "the code failed": whoever reads an error takes an empty one for none. It takes no memory of the machine: that can be full, and outside of a `pcall` nothing would catch the error of it.

#### `load_code(state, context, name, bytecode, error)`
Makes a new thread, gives it its own globals (`luaL_sandboxthread`), sets the time limits for the top of the code (`kMaxCodeTime` and `kMaxTotalTime`, times `kSlowdown`), loads the bytecode with chunk name `=<name>` and runs the top with `lua_pcall`. On a load or run error it puts the message in `error` (`error_text`) and returns null, also when the machine has no memory for the code itself ("the code needs more memory than it has"); on success returns the thread (where handler references live).

#### `struct WaitingHandler`
A remote-room handler that waits for its home: `reference` (registry reference that keeps the coroutine alive), `coroutine`, `answer` (shared future of the answer), `api_calls` (calls it has already made, so the limit holds across steps).

#### `struct LoopMachineState`
The private data behind `LoopMachine`: the game's access record, the name, a `Context`, the `Machine` after it so it is closed before the context it writes to goes, the main `thread`, the load `error`, `waiting` (a vector of handlers waiting for the home) and `turn_waiting` (a deque of handlers waiting for the Player Data turn, in arrival order). `LoopMachine::State` inherits it (the pimpl pattern, so the header needs no Luau includes).

#### `LoopMachine::LoopMachine(access, name, bytecode, room)`
Builds the loop machine. The code of a game that rests (`core::crashes`) doesn't load, the error says so (`crashes::kRests`). Otherwise it stores access and name, tells physics the game id, marks the context as loop, sets the room, loop memory (16 MiB) and API call limit (50), opens the machine and loads the code. After loading: if the top timed out the error is "the top of the code ran out of time"; if loading was fine, there is no room and no `tick` phase, the error is "a loop needs ansekai.tick(function(ctx, seconds) ... end)". Callers check `error()`.

#### `LoopMachine::~LoopMachine()`
Frees the machine and the worlds of the code, in the name of the game (`crashes::Running`): what the code broke may show only here.

#### `LoopMachine::error()`
Returns the loading error (empty if good).

#### `LoopMachine::has(phase)`
True if the code registered that phase (looks in `references`). Used also by the constructor.

#### `LoopMachine::waiting()`
True while handlers of a room on another server wait for the home, for an answer or for their turn on Player Data. A room without a tick asks it (`Host::work` in `rooms.cpp`), so it steps for them.

#### `LoopMachine::memory()`
Bytes now held: Luau's plus physics's. Used by owners to meter memory.

#### `LoopMachine::step(tick)`
Runs one step. Returns a `TickResult` (outcome, code, error, logs, micros, cpu_micros). A phase the code does not offer returns `Done` and does nothing, except that handlers which wait for the home go on (`waiting`). When the top of the code failed there is nothing to run, the answer is its error.
1. Reset per-step counters of the context (deadline = now + `tick.budget` times slowdown, give-up = now + 1 s, or + 5 s for the last word of a player or a room, `leave` and `stop` (`last_word`), waited, flags, api calls, room counters, failure, logs) and set `access` and `before_data`.
2. `push_arguments`: pushes the handler and a context table `{room or loop = id/name, tick, rate}`. For `join` or `leave` it adds the player id (2 arguments); for `message` or `cheat` it adds the player and the message parsed from JSON (3 arguments); otherwise it adds `seconds` (2 arguments).
3. `settle` (a lambda) finishes a resumed coroutine: if it yielded with a pending home future it goes to `waiting`; if it yielded with the turn marker it goes to `turn_waiting`; any other yield is an error ("a handler can't yield, only the calls of the server wait"); an ended handler gives up the data turn; the first error of the step is kept; the registry reference is released. `resume` (another lambda) goes on with a handler and calls `settle`: what a handler is given takes memory of the machine, and without any left that handler ends, gives up its turn, and the ones after it still get theirs.
4. For a remote room: first resume handlers whose answers are ready (with the answer values, or by `lua_resumeerror` for an error answer); then, while nobody holds the turn, resume up to `kTurnsInStep` handlers from `turn_waiting`; then run this step's handler in its own coroutine (it may yield only if fewer than `kMaxWaitingHandlers` already wait). Otherwise (not remote) it is a plain `lua_pcall`.
5. Pick the outcome, in this order: `failure` set (Failed, with code), `timed_out` (TimedOut; when the code's own time was over its budget the error says the ms it ran and the ms it had, and when it was within it the waits took the rest: `waited_for_data` is set and the error says how long it waited for its data), `database_failed` (error `database_problem`: "the database refused a call", or "the database took too long, another run may hold the same data"; `waited_for_data` goes into the result; outcome stays the default Crashed), `LUA_ERRMEM` (OutOfMemory), other error (error text, outcome Crashed by default; `waited_for_data` when `hear_home` set it), else Done. `bad_alloc` gives OutOfMemory; other exceptions give an error text.
6. Clear `access` and `before_data`, compute `micros` (time minus waits), `cpu_micros` (thread CPU time via `usage::cpu::thread_micros`) and move the logs out.

#### `ansekai::plugins::compile(source)`
Calls `Luau::compile`. Luau reports a failure by returning bytecode whose first byte is zero followed by the message; this function turns that into `{"", message}`. On success returns `{bytecode, ""}`. Never throws for bad source. `wrap_data_calls` also uses it to compile `kTurnWrapper`, and `rooms/network.cpp` uses it for its two built-in scripts.

#### `ansekai::plugins::inspect(name, bytecode, game_id, account)`
The code of a game that rests (`core::crashes`) gives an error and doesn't run. Runs only the top of the code in a fresh machine marked `inspecting`, with no access (so data calls fail), and returns the handlers it registered. Errors: load error; "the top of the code ran out of time"; "the top of the code ran out of memory" (when memory reaches 8 MiB); and "<name> is there twice" when two handlers have the same kind and name. The `game_id` is given to physics so worlds made at the top count for the game. Caller: `plugins/routes.cpp` when saving or publishing.

#### `ansekai::plugins::run(request)`
Runs one handler in a fresh machine; nothing stays behind. The code of a game that rests (`core::crashes`) doesn't run (Crashed). Steps: new `Context` (physics game id set), open machine, load code. If loading failed: TimedOut or Crashed with the error. If the code does not offer `kind:name`: Crashed with "the code doesn't offer <name>". Otherwise sets `access`, calls the handler with two arguments, a context table (`player` if given, `plugin`) and the params as a Lua value, with `lua_pcall` expecting one result. Outcome order: Failed, TimedOut, database failed (Crashed), out of memory, other error (Crashed with the message), else the result is read with `read_json` and, if its dump is over 64 KB, Crashed "the result is too large"; otherwise Done. `bad_alloc` gives OutOfMemory; other exceptions give Crashed. Then fills `micros` (minus waits), `cpu_micros`, `byte_seconds` (peak memory times seconds the run took, for billing) and `logs`.

#### `ansekai::plugins::run_limits()` / `step_limits(phase)` / `write_limits()`
The `db::Limits` of a run (`kRunStatement`, `kRowWait`), of a step (`kStepStatement`, `kRowWait`; `kLastWordWait` for both in a `leave` or a `stop`) and of the writes of a room on another server (`kWriteWait` for both), times `kSlowdown`. The callers give them to the `Transaction` they open around the machine.

### `backend/src/plugins/code_cache.cpp` — the cache of compiled code

#### Constants
`kServerCode` 128 MB: compiled code of every game together (a version is a few kilobytes and 320 KB at most). `kEntryCost` 256: what an entry holds next to its code; it counts too, so many tiny versions have a price.

#### `CodeCache::find(key)`
Under the mutex: looks the key up, moves its entry to the front of the list (`splice`, nothing is copied) and returns the code. `nullptr` when it isn't there.

#### `CodeCache::keep(key, code)`
Does nothing for code bigger than the whole limit or a key that is there already (two threads may compile the same version at once). Lets go entries from the end of the list until the new one fits, then puts it in front. `places_` is keyed by views into the entries of the list, whose addresses never move.

#### `CodeCache::bytes()`
The bytes it holds, code, keys and `kEntryCost` together. Used by the test.

#### `ansekai::plugins::compiled(key, source)`
Holds the one `CodeCache` of the server (function-local static). Asks it first; else calls `source`, compiles and keeps the result. The query and the compile run outside the lock. Code that doesn't compile is not kept. Keys: `plugin <id> <version>`, `loop <id> <version>`, `room <template> <version>`, and `source <sha256>` for the code another server sent with a room.

#### `ansekai::plugins::compile_for(database, game_id, source)`
Compiles what the owner of a game sent, in the name of the game (`crashes::Running`). Code of a game that rests on this server isn't compiled, the error says why. The publish and test routes of plugins, loops and rooms call it.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kSlowdown` | 1 (10 with a sanitizer) | multiplies every time limit |
| `kMaxMemory` | 8 MiB | memory of one run, Luau plus physics |
| `kMaxLoopMemory` | 16 MiB | memory of a loop or room machine |
| `kMaxCodeTime` | 100 ms | code time of a plugin run, and of the top of any code |
| `kMaxTotalTime` | 5 s | wall-clock cap of a plugin run |
| `kMaxLoopTotalTime` | 1 s | wall-clock cap of one loop step |
| `kRunStatement` / `kStepStatement` | 3 s / 1 s | one database statement of a run, of a step |
| `kRowWait` | 1 s | wait for a row another run holds |
| `kLastWordTime` / `kLastWordWait` | 5 s / 4 s | a `leave` or a `stop`, one statement or row of it |
| `kWriteWait` | 4.5 s | a statement or row of the writes of a remote room |
| `kMaxApiCalls` | 100 | server calls per plugin run |
| `kMaxLoopApiCalls` | 50 | server calls per loop step |
| `kMaxLogs` / `kMaxLogSize` | 20 / 500 bytes | log lines and their length |
| `kMaxResultSize` | 64 KiB | handler result and JSON reading budget |
| `kMaxDepth` | 32 | table nesting when reading |
| `kMinEverySeconds` / `kMaxEverySeconds` | 60 / 30 days | job interval |
| `kMaxJobs` | 64 | jobs per plugin |
| `kMaxRpcs` | 256 | rpcs per plugin, counted when it is published |
| `kServerCode` / `kEntryCost` | 128 MB / 256 bytes | compiled code of the server, cost of one entry |
| `kMaxRoomMessages` / `kMaxRoomBytes` | 1000 / 4 MiB | room sends per step |
| `kMaxSafeInteger` | 2^53 | limit for whole numbers read as integers |
| `kMaxCodeSize` | 64 | length of names and fail codes |
| `kTurnsInStep` | 4 | turn-waiting handlers resumed per step |
| `kMaxWaitingHandlers` | 1024 | handlers of a room waiting for its home |
| `kHooks` | `player.registered`, `player.signed_in`, `player.verified` | hook names |
| message size | `data::kMaxValueSize` (error text says 12 KB) | one JSON message |

## Things that bite

- Bytecode must only come from `compile`. Luau does not verify bytecode; loading foreign bytes is unsafe.
- The top of the code runs with `access == nullptr`. Any `ansekai.data/realtime/storage/cache/rooms` call at the top fails. Registration only.
- The `interrupt` hook cannot act during garbage collection; the next check catches the overrun.
- Time spent in server calls is added back to `deadline`, so the 100 ms is code time only. Only the 5 s (plugin) or 1 s (loop) wall-clock caps bound waiting.
- Outcome order matters: `ansekai.fail`, timeout and database failure are decided before the Lua error status, so a `pcall` in plugin code cannot hide them. In `LoopMachine::step` a database failure sets only an error text (outcome stays the default Crashed), in `run` it is set explicitly as Crashed.
- The data API subtables are read-only by hand. If you add a new subtable, call `lua_setreadonly` yourself, because `luaL_sandbox` locks only the first level.
- `api_call` counts calls per run; a remote handler's count is saved in `WaitingHandler::api_calls` so yielding does not reset it.
- In remote rooms, only the one coroutine in `context.yieldable` may yield. Plugin code that yields on its own gets "a handler can't yield...".
- `data_turn` ordering: the first handler that waits for the home on `data` holds the turn; others wait in `turn_waiting` and are resumed in order, at most `kTurnsInStep` per step.
- `kTurnWrapper` is compiled once (a function-local static) and used for every remote room machine.
- `player_argument` needs a database query per call.
- The `add_job` error text states the interval limits backwards (see the entry).
- `read_json` turns an empty Lua table into an empty array, not an object.
- Memory counts Luau plus physics together; `allocate` includes `physics->bytes`.
- `Context` holds raw pointers (`access`, `before_data`, `room`); they must outlive the step. `LoopMachine::step` clears `access` and `before_data` at the end.

## How to change it

1. To add a new server API function (for example `ansekai.data.exists`): write a function `int data_exists(lua_State *state, Context &context)` in `vm.cpp` next to the other `data_*` functions, throw `ApiError` for user errors, then register it in `open_machine` with `add_api(state, context, "data", "exists", api_call<data_exists>)` inside the `data` table before `lua_setreadonly`. Remember the remote-room wrapper list in `wrap_data_calls` if it is a Player Data function, and that the home must understand module and name in `call_home`.
2. To add a new API group (a new subtable): create the table with `lua_createtable`, add functions with `add_api`, call `lua_setreadonly(state, -1, 1)`, then `lua_setfield(state, -2, "name")` in `open_machine` before `lua_setglobal(state, "ansekai")`.
3. To add a new hook name: add it to `kHooks`, and make the code that fires it (`fire` in `plugins/routes.cpp`) use the same name.
4. To add a new room event: extend the allowed names in the room branch of `add_hook`, and in `LoopMachine::step` extend the two `tick.phase` checks in `push_arguments` if it takes a player or a message. The rooms module must produce the `Tick` with that phase.
5. To change a limit: edit the constant at the top of `vm.cpp`. Check the texts of Lua error messages and the Docs that mention it, and re-run the plugin tests.
