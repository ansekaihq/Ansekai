# backend-rooms — part 2: remote_data.cpp (the room-side cache and trip engine for games on other servers)

## What this part is

Words first.

- **Ansekai** is the game backend (this project). **Tsunagi** is the io_uring network engine under it. **Kura** is the object store.
- A **game** is one customer game. Every game has a **home**: the server (a "member" of the cluster, called main or node) that owns the game's data. The data is the Realtime Database (paths like `players/1/x`), Player Data (`ansekai.data`, per player keys) and the Cache.
- A **room** is one running match of a game (a Luau plugin/loop runs inside it, ticking many times a second). A room can run on a different server than the home of its game. That server is the "room server".
- A **plugin** is the Luau code of a game. It calls `ansekai.realtime.set(...)`, `ansekai.data.get(...)`, `ansekai.cache.get(...)` and so on. Each call has a **module** (`realtime`, `data`, `cache`), a **name** (`get`, `set`, ...) and **arguments** (a JSON array).

When the room runs on another server than the home, each such call would need a network trip to the home. A trip is slower than a tick. So `remote_data.cpp` is the layer that hides the trip. It does four things:

1. **Writes answer at once** and go to the home a moment later, in order, in batches.
2. **Reads answer from a local copy** that this server keeps fresh (reads the home again every so often, and the home also pushes changes).
3. **Data of one player is "held"**: the room server takes a *lease* of that player's whole data from the home and then answers every `ansekai.data` call in memory, including `increment` and versions. Changes go back to the home as "changes", each numbered.
4. Only a call that really needs the home's answer waits. The writes before it travel in the same trip, so the home sees them first.

This file is only the room-server side. The home side (the route `/api/network/rooms/batch`, the lease owner in `ansekai/data/leases.hpp`) lives elsewhere.

## How it works from start to finish

```
Luau in a room  ->  rooms.cpp call_home(...)  ->  remote_data::call(home, game, room, module, name, args, later)
                                                       |
                       immediate()  (held data, copy)  --- hit -->  answer now
                                                       |
                  later==false or answer_now()  ----> run_call()  (inline, caller thread)
                  other write/cache/etc, later  ----> ask_later()  (future, next trip)
                  read or data, later           ----> waiting_pool() thread runs run_call()

run_call():
  module=="data"  -> held? run_held()      else take_lease() (one trip) then run_held()
  read            -> copy? return it       else ask() (trip) then store a copy
  simple write    -> apply() to copies, push into game.waiting (merge_set may fold it)
  anything else   -> ask() (trip with all writes before it)

background thread remote_data::run():  every 20 ms
  per game: trip(refresh) = send waiting writes + asked calls + leases + re-read copies
            every 10 s: renew leases ("keep"), release idle ones
            every 60 s: log report(), raise/clear an alert

home -> this server:
  /api/network/rooms/changed   -> remote_data::changed()  (update copies)
  /api/network/data/take       -> remote_data::take()     (home takes a lease back)
  /api/network/data/apply      -> remote_data::apply()    (home writes on held data)
shutdown (main.cpp): flush_all()
```

Callers (checked by grep): `rooms.cpp` (`call_home` in the room class calls `call`), `network.cpp` (routes call `changed`, `take`, `apply`; the home side sends to those routes from `data/leases.cpp` for take and apply and from `rooms/watch.cpp` for changed), `main.cpp` (a `std::jthread` runs `run`; on shutdown `flush_all`).

All state is in a global map `games` (key = home + newline + game id). One `Game` object per (home, game). Locks, from outer to inner: `games_mutex`, then `Game::mutex`. `Game::trip` is a separate mutex that serializes trips and is taken before `Game::mutex` inside `trip`.

## Files

### `Ansekai/backend/src/rooms/remote_data.cpp` — copies, held data and trips to the home

The public header is `Ansekai/backend/include/ansekai/rooms/remote_data.hpp` (namespace `ansekai::rooms::remote_data`). It declares `Answer`, `call`, `take`, `apply`, `changed`, `report`, `flush_all`, `run`. Everything else is private in an anonymous namespace. The file ends with the public functions defined out of the anonymous namespace.

#### Usings: `Answer`, `json`, `Clock`
`Answer` is the header struct (fields: `value` = what the home would answer as `{"n": count, "values": {"1": ...}}` or `{"error": text}`; `waited_micros` = time spent waiting for the home, 0 if a copy answered; `later` = a `shared_future<json>` set instead of the value when the answer comes later). `json` is nlohmann json. `Clock` is `steady_clock`.

#### Constants (top of file)
See the table below. They are `kRound`, `kFresh`, `kPushedFresh`, `kForgetAfter`, `kMaxCopies`, `kMaxWaiting`, `kMaxBatch`, `kRenewEvery`, `kIdleLease`, `kCooldown`, `kMaxHeldBytes`.

#### `struct Copy`
One cached read answer. Fields: `answer` (the json answer), `read_at` (last time a room read it, used for forgetting and for evicting), `written` (number of the last write of this server that touched it; an answer from the home that is older than that write must not overwrite it), `revision` (Realtime Database revision or Cache/Data stamp when the copy was made; a pushed change is newer only if above it), `pulled_at` (last time it was re-read from the home). Created by `apply`, `run_call`; changed by `trip`, `changed`.

#### `struct Write`
A write waiting for the home. Fields: `number` (global order number in this game, starts at 1), `room`, `module`, `name`, `arguments`. Lives in `Game::waiting`. A held-data change is also a `Write` (module `data`, name `change`), see `add_change`.

#### `struct Held`
The data of one player that this server holds. `token` (lease id from the home), `entries` (key -> (value, version)), `used_at` (last touch), `next_change` (counter, the home writes each change once and in order by it), `bytes` (size of its entries).

#### `held_bytes` (atomic int64)
Total bytes held for all games on this server. Compared with `kMaxHeldBytes` in `take_lease`; adjusted in `drop_held`, `run_held`, `take_lease`.

#### `trips`, `failed_trips`, `slowest_trip` (atomics)
Counters since the last `report()`. `trip` increments them; `report` resets them with `exchange(0)`. `slowest_trip` is in milliseconds and updated with a compare-exchange loop (keeps the max).

#### `size_of(key, value)`
Returns `key.size() + value.dump().size()` as bytes. That is how this file counts storage. Cost: it serializes the value every time.

#### `struct Game`
Everything of one game on this server. Fields:
- `home`, `id`: written once in `game_of`, then read without lock.
- `mutex`: guards copies, waiting, held and the rest.
- `copies` (map key -> Copy), `waiting` (deque of Write), `next_number`, `arrived` (every write up to this number reached the home), `refreshed_at`.
- `held` (player -> Held), `cooldown` (player -> time until which the player's data is reached over the network, because the home took it back), `renewed_at`.
- `sending_upto`: writes up to this number are on a trip and must not be changed anymore.
- `last_change` (slot "token key" -> number of the waiting change), `last_set` (path -> number of the waiting `realtime.set`): used to merge writes.
- `struct Asked { json call; shared_ptr<promise<json>> answer; }`, and the deques `asked` (calls that want an answer) and `leases` (lease requests, also `Asked`).
- `revoked` (token -> expiry): leases the home took back before their answer arrived here.
- `space`: bytes the account may still save, as the home said with the last lease; -1 before any lease.
- `taken` (player -> (count, last time)): how often the home took the player's data back lately.
- `trip` (mutex): one trip at a time, so writes arrive in order.

#### `games_mutex`, `games`
Global registry, key from `game_key`. The comment explains why home is part of the key: a member that lies about being the home of a game shares nothing with the real one.

#### `game_key(home, game_id)`
`home + "\n" + game_id`. Private helper.

#### `game_of(home, game_id)`
Finds or creates the `Game` under `games_mutex` and returns a `shared_ptr`. Callers: `call`, `run_call`. The shared pointer matters: `run` only deletes a game nobody else holds (`use_count() > 1` check).

#### `copy_key(module, name, arguments)`
Builds the key of a copy: `module.name <arguments dumped>`, for example `realtime.get ["players/1"]`. Other code parses it back with `find('.')` and `find(' ')` (see `trip`, `apply`, `changed`), so the format must stay.

#### `is_read(module, name)`
True for `realtime.get`, `realtime.list`, `data.get`, `data.list`, `cache.get`. Only these are served from copies.

#### `given(arguments, index)`
True if `arguments` has an element at `index` and it is not null. Used to see whether an optional argument was passed.

#### `answer_now(module, name, arguments)`
Returns an answer for writes whose result the code cannot use, so they can answer immediately and go to the home later; returns `nullopt` if the home must decide.
- `realtime.set` without argument 2 (a version/condition): `{"n":0,"values":{}}`.
- `data.set` without argument 3 (version): same.
- `cache.set` unless options have `onlyIfAbsent` true: `{"n":1,"values":{"1":true}}`.
- `delete` of realtime/data/cache: `{"n":1,"values":{"1":true}}` (always says true, even if the key did not exist; unclear: whether the home answers differently, the code here never checks).
A write with a version or `onlyIfAbsent` answers whether it happened, only the home knows, so it returns nullopt.

#### `one_value(value)`
Wraps one value in the answer shape: null gives `{"n":1,"values":{}}` (missing), otherwise `{"n":1,"values":{"1":value}}`.

#### `under(path, parent)`
True if `parent` is empty, or `path == parent`, or `path` is a child of `parent` (starts with parent then `/`). Example: `under("a/b/c","a/b")` is true, `under("a/bc","a/b")` is false.

#### `apply(Game&, const Write&)` (private, caller holds the mutex)
Makes a write visible in the copies at once, so the room reads what it wrote. Not the same as the public `apply`.
- A lambda `touch(key, value)` creates the copy if missing (with `read_at` now) and sets its answer and `written = write.number`.
- A lambda `change(values, key, value)` erases or sets a key in an object (erase when the write is a delete).
- `realtime` with a string path in argument 0: touches `realtime.get [path]` (null on delete or when no value). Then walks every other `realtime.` copy: a `realtime.list` whose parent contains the path gets the key changed in its object, and `written` set; a `realtime.get` of a path above or below gets only `written` set (its value is unknown, so it keeps the old value until the home answers after this write; `trip` accepts the home's answer only when `written <= max(last, arrived_before)`).
- `data` with 2+ arguments: touches `data.get [player,key]`, and edits `data.list [player]` if it exists.
- `cache` with 1+ argument: the player comes from argument 1 for a delete, or from the options object (`player`) for a set; touches `cache.get [key]` or `[key, player]`.
Edge: `json::parse(..., nullptr, false)` is used on keys so a bad key gives a discarded value and does not throw.

#### `is_change(write)`
True for `data.change`: a change of held data. The home takes these before other writes.

#### `trip(Game&, json extra, bool refresh)`
The heart of the file. One trip to the home. Returns the home's answer json, `{"error": ...}` when the trip failed, or an empty object when there was nothing to send.
Steps:
1. Takes `game.trip` (only one trip at a time per game).
2. Under `game.mutex`: copies up to `kMaxBatch` waiting writes into `changes` (data changes) and `writes` (the rest, as room/module/name/arguments); `last` is the number of the last one taken. Sets `sending_upto` to at least `last` so they are not merged anymore. Moves up to `kMaxBatch` `asked` calls (and their promises). Moves lease requests only if all waiting writes are in this trip (`all_writes`): a lease must go after every write made before it. If `refresh`: drops copies not read for `kForgetAfter`, and adds to `reads` every copy whose `pulled_at` is older than `kPushedFresh` (parses module, name and arguments back out of the key), then sets `refreshed_at`.
3. Nothing to send: returns an empty object.
4. Fills `extra` with `game`, `changes`, `writes`, `reads`, `calls`, `leases` and calls `ansekai::rooms::network::call(game.home, "/api/network/rooms/batch", extra)`. `extra` may carry `renew` ({keep, release} token lists).
5. Updates counters. A lambda `settle` resolves the promises: each waiting call gets `answers[index]` or `{"error": ...}`; each lease gets `leases[index]` or null.
6. On failure: settles all with the error text from the body (or "the home of the game didn't answer"). If the status is not 0 (the home answered with a refusal) the sent writes are dropped and `arrived` is advanced, because a home that refused will refuse again. If status is 0 (no answer at all) the writes stay for the next trip. Returns `{"error": ...}`.
7. On success: settles, removes sent writes and the `last_set`/`last_change` slots up to `last`, advances `arrived`, then stores the re-read answers into the copies only if the copy was not written after this trip (`written <= max(last, arrived_before)`), the answer has no error, and the revision (`revision` for realtime, `stamp` for others in the answer) is not older than the copy's.
Callers: `ask`, `take_lease`, `run`, `flush_all`.
Things that can go wrong: `json::parse` of a key throws if a key is damaged (the caller `run` catches exceptions). The network call blocks the thread (not under `game.mutex`, but under `game.trip`).

#### `ask_later_locked(game, call)` / `ask_later(game, call)`
Put a call in `game.asked` with a new promise and return its `shared_future`. The `_locked` form expects the caller to hold `game.mutex`; the other takes it. The answer arrives with the next trip.

#### `run_held` (forward declaration, defined later)
Needed because `ask` calls it before its definition.

#### `ask(game, call)`
A call that waits here. For module `data` with a string player: under the lock, if the player's data is held here now, it runs `run_held` right away (instead of sending it). Otherwise it queues the call, and then calls `trip(game, {}, false)` itself (the calling thread makes the trip if no one else is on it; if another trip is running it waits on `game.trip`, and that trip or the next picks the call up), and waits for the future. For other modules: queue, trip, wait. Callers: `run_call`.

#### `error_of(text)`
Returns `{"error": text}`.

#### `add_change(game, room, player, held, key, value)` (caller holds the mutex)
Records a change of held data for the home. Builds `{token, seq, player, key, op: "set"|"delete", value?}` where `seq = held.next_change++`. Merge rule: if the same slot (`token + " " + key`) has a change that still waits and is newer than `sending_upto` (not on a trip), then its arguments are replaced by this new change (binary search with `lower_bound` by `Write::number` on `waiting`). A key that changes every tick therefore sends only its last value. Else a new `Write` is pushed with `next_number++` and recorded in `last_change`.
Note that a replaced change takes the new `seq`, so the old seq is skipped (the home must accept gaps; unclear: how the home treats the gap, the code of the home is not in this file).

#### `merge_set(game, write)`
Same idea for `realtime.set` of the same path: a later set of the same path replaces the waiting one. Returns the number of the write it merged into, or `nullopt`.
Refuses when: not `realtime.set` with a string path; no waiting set for the path or it is already on a trip (`last <= sending_upto`); the earlier write is not found or more than `kMaxLook` (256) writes sit after it; or any write after it is a realtime write of a path above or below it (the home must see those in order). When it merges it replaces `room` and `arguments` of the earlier write and returns its number.

#### `drop_held(game, held)`
Removes a held player from `game.held` (the data goes home), subtracts its bytes from `held_bytes`, removes its `last_change` slots (those whose key starts with `token + " "`), returns the next iterator. Callers must hold the mutex. Callers: `take_lease`, `take`, `run`, `flush_all`.

#### `run_held(game, room, player, held, name, arguments)`
`ansekai.data` on held data, in memory, with the same rules as the home so the code sees no difference. Caller holds the mutex. Sets `held.used_at`.
- `list`: returns all entries as an object.
- Key comes from argument 1 and must pass `ansekai::data::valid_key` else `invalid_key_name`.
- `get`: the value or empty.
- If `game.waiting.size() >= kMaxWaiting`: error "the home of the game is too far behind, the write was dropped".
- `delete`: optional version in argument 2; removes only if the version matches (or none given). Frees bytes (also from `game.space` when known), calls `add_change(... nullopt)`. Returns `{"n":1,"values":{"1": removed}}`.
- `set`: value from argument 2; must pass `data::storable` and be at most `data::kMaxValueSize` when dumped, else `value_too_large`. Optional version in argument 3: 0 means "only if absent", a number means "only if the version equals", else `version_conflict`. A version that is not a number counts as -1, which never matches any real version, so it always gives `version_conflict`.
- `increment`: amount from argument 2 (default 1), must be finite (`invalid_amount`); existing value must be a number (`not_a_number`); result is stored as integer if whole and below 9e15, else double.
- Any other name: "there is no such call".
- A new key beyond `data::kMaxKeysPerPlayer` gives `too_many_keys`.
- Version is 1 for a new key or old+1. `grown` = size change; if `game.space >= 0` (the account quota as last told by the home) and it grows more than `space`, error `storage_full`; otherwise `space` is reduced (or increased when the data shrinks). The home checks again when the change arrives.
- Updates `held.bytes`, `held_bytes`, stores the entry, calls `add_change`. Returns the new value for increment, else `{"n":0,"values":{}}`.
Callers: `ask`, `immediate`, `run_call`, public `apply`.

#### `take_lease(game, room, player)`
Take a player's data from the home. Returns true when it is now in `game.held`.
1. If `held_bytes > kMaxHeldBytes`: sets `cooldown[player]` to now + `kCooldown` and returns false (the player is reached over the network).
2. Pushes `{room, player}` into `game.leases` with a promise and runs a trip (which sends the writes before it, then the lease), then waits for the answer.
3. If the answer has no `token`: cooldown and false.
4. Reads `space` from the answer if it is an integer. If the token is in `game.revoked` (the home took it back while the answer was on its way) it is erased, cooldown set, false.
5. Loads `entries` ({key, value, version}) into a new `Held`.
6. Replays on top of it the writes that wait in `game.waiting` for that player (`data.change`, or plain `data.set`/`data.delete` with that player), in order, since the home does not have them yet. Each counts a version like the home will when it writes.
7. If the player is already held with the same token (another call took it meanwhile) it keeps the newer entries and returns true. A different old token is dropped via `drop_held`.
8. Adds bytes to `held_bytes` and stores the `Held`.
Only called from `run_call`. Blocking: the calling thread waits for a trip.

#### `immediate(game, room_id, module, name, arguments)`
Answer without the home, under the lock: for `data` with a string player: held gives `run_held`; not held but in cooldown (the home keeps it for now) falls to the read check; not held and no cooldown returns `nullopt` (a lease trip is needed). For reads: if a copy exists, refresh `read_at` and return its answer. Otherwise `nullopt`.

#### `waiting_pool()`
A function-local static `ThreadPool` with 8 threads and queue 1024. It runs calls whose answer the room does not need right now (`later` reads and data calls). `submit` returns false if the queue is full; then the caller runs the call inline.

#### `run_call` (declaration, then definition)
Declared before `call`, defined after it (in a second anonymous namespace block). Does the real work for a call, always on the calling thread. See "How it works". Detail:
- `data` with a string player: held gives `run_held`. Else if not in cooldown, `take_lease` (measures time waited in microseconds), then runs on held data. If the lease fails it goes on and the call is a normal one over the network.
- Read: copy hit returns it. Miss: `ask` (a trip), and if the answer is an object without `error`, store the copy; when `copies.size() >= kMaxCopies` the least recently read copy is evicted first (`min_element` by `read_at`). A write of this server that came meanwhile is newer: the answer replaces the copy only if the copy is new or `written <= game->arrived`. Returns the copy's answer and the waited time.
- `answer_now` writes: re-checks that the data has not been taken here meanwhile (then runs on held data instead). If `waiting.size() >= kMaxWaiting`: error, write dropped. Builds a `Write` (number 0), tries `merge_set`; on merge, `apply` the write with the merged number and return. Else gets `next_number++`, `apply`, records `last_set` for `realtime.set`, pushes to `waiting`. Returns the instant answer.
- Anything else: `ask` with the room and call, which sends all waiting writes before it. Returns the answer and waited microseconds.
Edge: in the `answer_now` branch `arguments[0]` is read for `realtime.set`; `merge_set` and `apply` guard for non-string, but this line checks `is_string()` on `arguments[0]` of a possibly empty array (unclear: `arguments` empty on realtime.set would be undefined access on a json array, a risk that depends on the caller always passing a path).

#### `ansekai::rooms::remote_data::call(...)` (public)
Entry point from a room. Gets the game, tries `immediate` (returns `{value, 0, {}}`). If `later` is false or the call is an instant write, runs `run_call` inline. If `later` and the call is not a read and not `data` (so it needs the home): returns `Answer{nullptr, 0, future}` from `ask_later` (the next trip answers; the room's code goes on). Otherwise (reads and data) submits `run_call` to `waiting_pool` and returns a future; if the pool is full it runs inline. An exception inside the pool job becomes `{"error": "the call failed: ..."}`.
Caller: `call_home` in `rooms.cpp`.

#### `ansekai::rooms::remote_data::report()` (public)
Builds the once-a-minute log line and handles the alert. Counts games, waiting writes, waiting calls+leases, held players, copies (locks `games_mutex` then each game). Resets the trip counters. If 5 or more trips failed in the minute it calls `ansekai::site::alerts::raise("trips home", ...)`, else `clear("trips home")`. Returns an empty string if there is no game and no trip; otherwise the formatted line (held kilobytes rounded up).
Callers: `run`.

#### `ansekai::rooms::remote_data::changed(home, game_id, changes)` (public)
The home pushes changes. Ignores unknown games. For each change:
- If `kind` is not `realtime` (it is `data` or `cache`): finds `data.get [player,key]` (or `cache.get [key]`/`[key,player]`) and, for data, also the `data.list [player]` copy, and updates them if the pushed `stamp` is newer than the copy's `revision` and the copy has no write newer than `arrived`. Deleted means null.
- Otherwise (realtime): for each `realtime.` copy with a lower revision and no unsent write of this server, updates `realtime.get` of the same path, and `realtime.list` copies whose parent contains the path (set or erase the key).
Caller: the `changed` route in `network.cpp`. Uses `json::parse` with no throw.

#### `ansekai::rooms::remote_data::take(home, game_id, player, token, release)` (public)
The home asks for the player's data back (or only the changes). Returns an object, or `{"error": ...}`.
- Unknown game or `game->home != home` gives an empty object.
- If the player is not held with this token, the token is recorded in `revoked` for one minute (the answer of the lease may still be on its way) and expired entries are removed.
- Collects every waiting `data.change` of this player (also those already on the way, the home writes each once, by seq).
- If `release`: `drop_held`, then updates `taken`: if the last take was more than a minute ago the count restarts at 0, else it grows up to 5; `cooldown[player] = now + kCooldown * 2^times` (so up to 32 s).
- If there are changes, makes a trip of its own (`network::call` to `/api/network/rooms/batch` with only the changes) and returns an error if it failed. The home must have the changes before this returns.
Caller: route `/api/network/data/take` (`take_data` in `network.cpp`).

#### `ansekai::rooms::remote_data::apply(home, game_id, player, token, name, arguments)` (public)
The home writes on data held here (for example the dashboard edits a player's key). Needs the game, the player held with the same token, same home, and `name` one of `set`, `delete`, `increment`; else returns an empty object. Runs `run_held` with an empty room and returns `{answer, value, version}` where value/version are the key's state after (null and 0 if gone).
Caller: route `/api/network/data/apply` (`apply_data`).

#### `ansekai::rooms::remote_data::run(std::stop_token)` (public)
Background loop on its own thread (a `jthread` in `main.cpp`). Wakes every `kRound` (20 ms) using a `condition_variable_any` with the stop token. Each round:
1. Every minute: prints `report()` and `ansekai::data::leases::report()` (the lines of the lease owner side) to stderr when not empty.
2. Under `games_mutex`: erases games nobody holds (`use_count() <= 1`) that have no waiting writes, copies, held or asked calls; collects the rest.
3. For each game (try/catch, logs "copies of rooms failed"): decides `refresh` (has copies and `kFresh` since last refresh), `writes` (waiting or asked non-empty). Every `kRenewEvery` and with held data: held data idle longer than `kIdleLease` is released (`drop_held`, token in `release`), the others are in `keep`; this goes in `extra["renew"]`. Expired cooldowns are erased.
4. If anything to do: `trip`. If the answer has `kept`, any lease that was asked about (in `keep`) and is not in `kept` was lost on the home: it is dropped, so the player's data is reached over the network again. A lease taken while the trip was on its way is not in `asked`, so it stays.

#### `ansekai::rooms::remote_data::flush_all()` (public)
On shutdown. For each game: drops all held data (tokens in `release`), then up to 5 trips (the first carries `renew` with empty keep and the release list) until `waiting` is empty. Exceptions are logged ("the last changes of rooms didn't leave"). Caller: `main.cpp` at stop. The comment in the header says the home writes it before the leases end.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kRound` | 20 ms | How often the background loop wakes; how often waiting writes leave, and soonest a copy is re-read |
| `kFresh` | 100 ms | A game's copies are re-read at most this often |
| `kPushedFresh` | 2 s | The home pushes changes, so a copy is re-read only if older than this (safety) |
| `kForgetAfter` | 30 s | A copy no room read for this long is dropped |
| `kMaxCopies` | 4096 | Copies per game; the least recently read goes first |
| `kMaxWaiting` | 10000 | Waiting writes per game; more means the home is far behind, new writes error |
| `kMaxBatch` | 512 | Calls/changes/writes/leases/reads per trip |
| `kRenewEvery` | 10 s | Lease renewal period (leases live 30 s on the home) |
| `kIdleLease` | 30 s | Held data not touched for this long goes home |
| `kCooldown` | 1 s | After the home takes data back, rooms reach it over the network for this long (doubles with each repeat, max factor 32) |
| `kMaxHeldBytes` | 256,000,000 | Bytes of held player data for all games on this server |
| `kMaxLook` (local in `merge_set`) | 256 | How many waiting writes after the earlier set are examined for merging |
| waiting pool | 8 threads, queue 1024 | Threads for `later` reads and data calls |
| `taken` window | 1 minute, max exponent 5 | Repeated take-backs lengthen the cooldown |
| `revoked` memory | 1 minute | A revoked token is remembered this long |
| alert threshold | 5 failed trips in a minute | Raises alert "trips home" |
| Report period | 60 s | Log lines from `run` |

## Things that bite

- **Lock order.** `games_mutex` then `Game::mutex`. `report` and `run` follow it. `trip` takes `game.trip` first, then `game.mutex` briefly; it never holds `game.mutex` during the network call. Do not call `trip` while holding `game.mutex` (it would deadlock with another trip, and the network call would block everybody). `ask`, when data is held, returns from inside the lock on purpose.
- **Write order is the contract.** Writes carry numbers; a lease request goes only after all earlier waiting writes (`all_writes`); an `ask` goes with the writes before it. Never send a write outside `trip`.
- **`sending_upto`.** Once a write is on a trip it must not be merged or edited. Both `add_change` and `merge_set` check it.
- **`written` vs `arrived`.** A copy touched by a write of this server must not be overwritten by a home answer older than that write. Check `written <= arrived` (or `<= max(last, arrived_before)` in `trip`) in any new code that stores an answer.
- **Copy key format** is parsed back in several places. Do not change `copy_key` without changing `trip`, `apply`, `changed`.
- **Delete answers true without checking** (`answer_now`), and a set without version answers `n: 0` immediately. If the home later refuses the write (for example over quota) the room never learns of it; only the logs of the trip show it. Writes dropped because of `kMaxWaiting` do return an error.
- **Refused trips drop writes** (status not 0), but unanswered trips keep them. A home that is down makes `waiting` grow to `kMaxWaiting`.
- **Held data and the home both write.** The home asks `take` or `apply`; `take` with `release` also sets a cooldown so the rooms don't ping-pong the lease.
- **The `revoked` map** handles a race: a `take` can arrive before the lease answer. If you change `take_lease`, keep the revoked check after reading the answer.
- **`run` deletes games** only when nobody else holds the `shared_ptr`. A room call in flight holds one, so a game is not deleted under it.
- **`flush_all` runs once at shutdown**, up to 5 trips; a dead home loses the waiting writes.
- `run_held` checks the quota with `game.space` only as a hint; it can be wrong (the home decides).
- **`ask` for `data`** may run on held data if the lease arrived meanwhile; do not assume a queued data call goes to the home.

## How to change it

1. **Add a new cached read** (say a new module `foo.get`): add it to `is_read`; make `apply` (private) update its copy when a write of module `foo` is made, or let it keep its old value until the home answers (set `written` so the home answer is checked); add a branch in `changed` if the home pushes it; make sure `trip` can re-read it (its key must be `module.name <json>`).
2. **Add a new instant write** (answers before the home): add a case to `answer_now` with the answer shape the room code expects, and a case in the private `apply` so the copies show it. If its repeats can be folded (like realtime.set) write a merge like `merge_set` and use `last_set`-like bookkeeping, remove numbers after a trip like `trip` does for `last_set`.
3. **Add a new held-data operation** (like `increment`): add a branch in `run_held`: validate, compute the new value, update `bytes`, `held_bytes`, `game.space`, call `add_change`. Then allow it in public `apply` (the `name != "set" && ...` check) if the home may call it.
4. **Change a limit**: edit the constant at the top; remember `kMaxBatch` must be what the home route `/api/network/rooms/batch` accepts: `home_batch` in `network.cpp` has its own `kMaxBatch = 512` and refuses a request whose `writes`, `reads`, `changes`, `calls` or `leases` array is larger. Raise both together.
5. **Add a field to the trip**: put it in `extra` in `trip` (or in `run`'s `extra`), read its answer after `network::call`, and add the matching reading in the home's `home_batch` route in `network.cpp`.
