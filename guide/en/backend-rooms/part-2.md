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
3. **Data of one player is "held"**: the room server takes a *lease* of that player's whole data from the home and then answers every `ansekai.data` call in memory, including `increment` and versions. Changes go back to the home as "changes", each numbered. When the home is away for a while the rooms go on, their changes wait here.
4. Only a call that really needs the home's answer waits. The writes before it travel in the same trip, so the home sees them first.

This file is only the room-server side. The home side (the route `/api/network/rooms/batch`, the lease owner in `ansekai/data/leases.hpp`) lives elsewhere.

## How it works from start to finish

```
Luau in a room  ->  rooms.cpp call_home(...)  ->  remote_data::call(home, game, room, module, name, args, later)
                                                       |
                       run_call()  (held data, copy, simple write)  --- answer now
                                                       |  waits for a trip, its `done` hears the answer
                  later                         ----> future, the room goes on
                  no later, or answer_now()     ----> the caller makes trip()s itself, 10 s at most

run_call():
  module=="data"  -> held? run_held()      else wait in game.coming; arrive() runs all of them on the held data
  otherwise over_network():
  read            -> copy? return it       else ask(), its answer becomes a copy
  simple write    -> write_later(): apply() to copies, push into game.waiting (merge_set may fold it)
  anything else   -> ask() (goes once the writes before it went)

background thread remote_data::run():  every 20 ms
  per game: give_up_late()  (calls that waited 10 s)
  per game, on a pool (3 at once for one home): look_after()
            trip(refresh) = send waiting writes + asked calls + leases + re-read copies
            every 10 s: renew leases ("keep"), release idle ones
  every 60 s: log report(), raise/clear an alert, forget_stale of the leases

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
See the table below. They are `kRound`, `kFresh`, `kPushedFresh`, `kForgetAfter`, `kMaxCopies`, `kMaxWaiting`, `kMaxCalls`, `kMaxWaitingBytes`, `kMaxCopyBytes`, `kMaxHeldOfGame`, `kMaxBytes`, `kShareOfGame`, `kMaxBatch`, `kCallsBeside`, `kBytesBeside`, `kCallWait`, `kRenewEvery`, `kRefusedFor`, `kRefusedPause`, `kFlushFor`, `kFailedTrips`, `kTripThreads`, `kTripsToHome`, `kIdleLease`, `kCooldown`, `kMaxHeldBytes`, `kMaxRevoked`. The texts are the errors the code of a room hears: `kNoAnswer`, `kFarBehind`, `kTooManyCalls`, `kTooMuchHeld`.

#### `struct Copy`
One cached read answer. Fields: `answer` (the json answer), `read_at` (last time a room read it, used for forgetting and for evicting), `written` (number of the last write of this server that touched it; an answer from the home that is older than that write must not overwrite it), `revision` (Realtime Database revision or Cache/Data stamp when the copy was made; a pushed change is newer only if above it), `pulled_at` (last time it was re-read from the home). `bytes` is the memory of the answer. Created by `apply` and `over_network`; changed by `trip`, `changed`, always through `set_answer` or `put_in_list` so the bytes stay right.

#### `struct Write`
A write waiting for the home. Fields: `number` (global order number in this game, starts at 1), `room`, `module`, `name`, `arguments`, `text` (bytes of the arguments on a trip) and `bytes` (memory it takes here). Lives in `Game::waiting`. A held-data change is also a `Write` (module `data`, name `change`), see `add_change`.

#### `struct Call`
A call of a room that waits for a trip, and who hears its answer. Fields: `room`, `module`, `name`, `arguments`, `done` (called once with the answer or `{"error": ...}`, never under `Game::mutex`), `until` (when it gives up), `after` (number of the last write made before it, the home sees those first), `text` and `bytes` like in `Write`. No thread waits for a call that has a `done`: it is only an entry in a list.

#### `struct Coming`
The data of a player on its way here: `room` (whose call asked first), `asked` (a trip is on its way with it), `until`, and `calls`, every call on that player that came meanwhile.

#### `struct Held`
The data of one player that this server holds. `token` (lease id from the home), `entries` (key -> (value, version)), `used_at` (last touch), `next_change` (counter, the home writes each change once and in order by it; it starts after the `seq` of the lease), `bytes` (size of its entries).

#### `held_bytes` (atomic int64)
`held_bytes` is the memory of the player data held for all games on this server, `kept_bytes` that of waiting writes, waiting calls and copies. Each game has its own parts of them (`Game::held_bytes`, `waiting_bytes`, `copy_bytes`). Only `count_held`, `count_waiting` and `count_copies` change them.

#### `trips`, `failed_trips`, `slowest_trip`, `given_up` (atomics)
Counters since the last `report()`. `trip` increments them; `report` resets them with `exchange(0)`. `slowest_trip` is in milliseconds and updated with a compare-exchange loop (keeps the max). `given_up` counts the writes a home refused for too long.

#### `whole(answer, name, otherwise)`
A whole number of an answer, or what stands in for it when the field is missing or of another type.

#### `size_of(key, value)`
The bytes an entry counts for the cloud saves of the plan: `key.size() + core::text_size(value)`. Only `game.space` uses it. Cost: it serializes the value every time.

#### `memory_of(value)`, `memory_of(key, value)`
About how much memory a value takes here, an entry of an object with its key. The text of a value says little about that: a list of small numbers takes eight times its text. Walks the value once.

#### `struct Released`
A lease that goes back to the home: its `token` and its `player`.

#### `struct Game`
Everything of one game on this server. Fields:
- `home`, `id`, `name`: written once in `game_of`, then read without lock. `name` is random, it tells the home whose numbers a trip carries: a server that starts again counts from one under a new name.
- `mutex`: guards copies, waiting, held and the rest.
- `copies` (map key -> Copy), `waiting` (deque of Write), `next_number`, `arrived` (every write up to this number reached the home), `refreshed_at`.
- `held` (player -> Held), `cooldown` (player -> time until which the player's data is reached over the network, because the home took it back), `renewed_at`.
- `sending_upto`: writes up to this number are on a trip and must not be changed anymore.
- `last_change` (slot "token key" -> number of the waiting change), `last_set` (path -> number of the waiting `realtime.set`): used to merge writes.
- `waiting_bytes`, `copy_bytes`, `held_bytes`: memory of the parts, see `count_waiting`.
- `asked` (deque of Call: calls that want an answer), `coming` (player -> Coming) and `next_coming` (the players no trip asked for yet, in their order).
- `revoked` (token -> time: leases the home took back before their answer arrived here), `space` (bytes the account may still save, -1 when unknown), `taken` (player -> how often the home took the data back lately), `releasing` (leases to give back).
- `refused_since`, `pause_until`: the home answers but takes no trips. `working`: a thread makes the regular trip of this game.
- `trip` (a `timed_mutex`): one trip at a time, so writes arrive in order. `trips`: how many there were, the number of a trip.

#### `count_waiting(game, bytes)`, `count_copies(game, bytes)`, `count_held(game, held, bytes)`
Add to (or take from) the memory of a part, of the game and of the server. Everything that puts something into `waiting`, `asked`, `coming`, `copies` or `held` or takes it out calls one of them.

#### `has_place(game, bytes)`, `may_hold(game)`
Is there room for more that waits, and for the data of one more player. A game has 32 MB of waiting writes and calls and 128 MB of held data. When the server as a whole is above its limit, a game keeps one megabyte, so a few games that fill the memory take nothing from the others.

#### `set_answer(game, copy, answer)`, `put_in_list(game, copy, key, value)`
Change a copy and its bytes: the whole answer, or one entry of a list (no value takes the entry out).

#### `trim_copies(game)`
When a game has more than 4096 copies or 32 MB of them, the least recently read ones go until a quarter is free. A copy that is gone costs only the next read a trip.

#### `games_mutex`, `games`
Global registry, key from `game_key`. The comment explains why home is part of the key: a member that lies about being the home of a game shares nothing with the real one.

#### `game_key(home, game_id)`
`home + "\n" + game_id`. Private helper.

#### `game_of(home, game_id)`
Finds or creates the `Game` under `games_mutex` and returns a `shared_ptr`. Caller: `call`. The shared pointer matters: `run` only deletes a game nobody else holds (`use_count() > 1` check).

#### `copy_key(module, name, arguments)`
Builds the key of a copy: `module.name <arguments dumped>`, for example `realtime.get ["players/1"]`. Other code parses it back with `find('.')` and `find(' ')` (see `trip`, `apply`, `changed`), so the format must stay.

#### `is_read(module, name)`
True for `realtime.get`, `realtime.list`, `data.get`, `data.list`, `cache.get`. Only these are served from copies.

#### `is_copy_of(key, player)`
Is this the key of a copy of Player Data of this player, one value or the list.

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
- Entries of lists change through `put_in_list` (a delete takes the entry out).
- `realtime` with a string path in argument 0: touches `realtime.get [path]` (null on delete or when no value). Then walks every other `realtime.` copy: a `realtime.list` whose parent contains the path gets the key changed in its object, and `written` set; a `realtime.get` of a path above or below gets only `written` set (its value is unknown, so it keeps the old value until the home answers after this write; `trip` accepts the home's answer only when `written <= max(last, arrived_before)`).
- `data` with 2+ arguments: touches `data.get [player,key]`, and edits `data.list [player]` if it exists.
- `cache` with 1+ argument: the player comes from argument 1 for a delete, or from the options object (`player`) for a set; touches `cache.get [key]` or `[key, player]`.
Edge: `core::parse_json` is used on keys so a bad key gives a discarded value and does not throw.

#### `is_change(write)`
True for `data.change`: a change of held data. The home takes these before other writes.

#### `player_of(write)`
The player a plain write of Player Data is about, empty for every other write and for changes.

#### `forget_writes(game, last)`
The home has every write up to this number, or never takes them: they leave `waiting`, `last_set` and `last_change`, and `arrived` goes up. Returns how many they were.

#### `error_of(text)`
Returns `{"error": text}`.

#### `tell(answers)`
Calls `done` of each call with its answer, without any lock. An exception of one is logged and the others still hear theirs.

#### `take_calls(game, error)` (caller holds the mutex)
Takes every call that is in line out of it, with this error as its answer: `asked`, and the calls on players no trip asked for yet (the next call asks for them again). For a home that takes no trips now, nobody waits for it in vain.

#### `give_up_late(game)`
The calls whose `until` is over get `kNoAnswer`, whatever the trips do. `run` calls it for each game in every round, so a call ends in time also while the trips of its game hang or pause.

#### `struct Aboard`
The calls and the players of one trip. `fail(error)` answers them all with the error; the destructor does the same, so a call hears something however the trip ends.

#### `trip(Game&, json extra, bool refresh, until)`
The heart of the file. One trip to the home. Returns the home's answer json, `{"error": ...}` when the trip failed, or an empty object when there was nothing to send.
Steps:
1. Takes `game.trip` (only one trip at a time per game), until `until` at most. A home that rests after calls without an answer (`network::homes::may_ask`, or for this game alone `rested_at`) isn't asked: the calls that wait hear at once that it didn't answer, the writes stay in line.
2. Under `game.mutex`: copies waiting writes into `changes` (data changes) and `writes` (the rest, as room/module/name/arguments/number), up to `Game::batch` entries and `Game::most` bytes (`kMaxBatch` and `network::kMaxCallList`, half of both after a home found a trip too long), so the trip also fits a call over HTTP; one bigger entry goes alone. `last` is the number of the last one taken, `sending_upto` goes up to it. The home takes the changes of a trip before its other writes, so a change made after a plain write of the same player ends the list and waits for the next trip.
3. Calls of `asked` go once every write made before them (`after`) went or is in this trip. When the first one is ready, the writes leave it 64 places and 100 KB, or as much as it needs: a room that fills every trip with writes can't keep the calls waiting.
4. Leases in `releasing` go (as `renew.release`) when no change of them is left behind. Players of `next_coming` are asked for (as `leases`) when nothing about them is left behind, no write, no call and no lease that goes back: the home must see all of that before it lends the data.
5. With `refresh`: forgets copies nobody read for `kForgetAfter`, then collects copies whose last pull is older than `kPushedFresh` into `reads`, up to `kMaxBatch`.
6. If nothing is to do, returns `{}`. Else adds `game`, the lists and `trip` (`from` = `Game::name`, `number`, and `parts`: this server takes an answer for a part of its writes) and calls `network::call(home, "/api/network/rooms/batch")` without `game.mutex`. The numbers let the home write each write once and leave out a trip that comes late.
7. On failure: the calls of the trip and all others in line hear the error, the leases go back into `releasing`, the writes stay. No answer or 503 means that they come again, 503 after `kRefusedPause`; any other status is a refusal, after `kRefusedFor` the writes of this trip are given up, with a log line and an alert.
8. On success, under the lock: drops held data named in `gone`, forgets the writes up to `last`, stores the answers of the reads (only where no newer write or push touched the copy), and gives each granted lease to `arrive`. Then, without the lock, everybody hears its answer.
9. An answer with `written` is one for a part: something is in the way of a write at the home. Only the writes up to that number are forgotten, the next trip comes after `kPartPause` and brings the others again. A call answered with null has to see one of them: it goes back to the front of `asked` until its time is over. Leases that were to go back stay in `releasing`.

#### `run_held` (forward declaration, defined later)
Needed because `arrive` calls it before its definition; `arrive` itself is declared before `trip` for the same reason.

#### `with_plain_ids(module, name, arguments)`
The arguments of a call with the ids of players in small letters (`db::id`): the first argument of `data`, the player of `cache`. A player has one name here; under two names its data would be held twice and the last one would win. What is no id becomes the id of nobody, and `call` answers "no such player in this game" for it without a trip.

#### `add_write(game, write)`, `replace_arguments(game, write, arguments)`
The only two ways into `waiting`: they measure the arguments (`text`, `bytes`) and count them.

#### `add_change(game, room, player, held, key, value)` (caller holds the mutex)
Records a change of held data for the home. Builds `{token, seq, player, key, op: "set"|"delete", value?}` where `seq = held.next_change++`. Merge rule: if the same slot (`token + " " + key`) has a change that still waits and is newer than `sending_upto` (not on a trip), then its arguments are replaced by this new change (binary search with `lower_bound` by `Write::number` on `waiting`). A key that changes every tick therefore sends only its last value. Else a new `Write` is pushed with `next_number++` and recorded in `last_change`.
Note that a replaced change takes the new `seq`, so the old seq is skipped (the home only looks that the number is bigger than the last one it wrote for the key).

#### `merge_set(game, write)`
Same idea for `realtime.set` of the same path: a later set of the same path replaces the waiting one. Returns the number of the write it merged into, or `nullopt`.
Refuses when: not `realtime.set` with a string path; no waiting set for the path or it is already on a trip (`last <= sending_upto`); the earlier write is not found or more than `kMaxLook` (256) writes sit after it; any write after it is a realtime write of a path above or below it (the home must see those in order); or the bigger value finds no place (`has_place`). When it merges it replaces `room` and `arguments` of the earlier write and returns its number.

#### `drop_held(game, held)`
Removes a held player from `game.held` (the data goes home), takes its bytes off (`count_held`), removes its `last_change` slots (those whose key starts with `token + " "`), returns the next iterator. Callers must hold the mutex. Callers: `trip`, `take_in`, `take`, `look_after`, `flush_all`.

#### `run_held(game, room, player, held, name, arguments)`
`ansekai.data` on held data, in memory, with the same rules as the home so the code sees no difference. Caller holds the mutex. Sets `held.used_at`.
- `list`: returns all entries as an object.
- Key comes from argument 1 and must pass `ansekai::data::valid_key` else `invalid_key_name`.
- `get`: the value or empty.
- If `kMaxWaiting` writes wait already or `has_place` finds no room: error `kFarBehind`. A write that makes the held data of the game bigger than twice `kMaxHeldOfGame` gets `kTooMuchHeld`.
- `delete`: optional version in argument 2; removes only if the version matches (or none given). Frees bytes (also from `game.space` when known), calls `add_change(... nullopt)`. Returns `{"n":1,"values":{"1": removed}}`.
- `set`: value from argument 2; must pass `data::storable` and be at most `data::kMaxValueSize` when dumped, else `value_too_large`. Optional version in argument 3: 0 means "only if absent", a number means "only if the version equals", else `version_conflict`. A version that is not a number counts as -1, which never matches any real version, so it always gives `version_conflict`.
- `increment`: amount from argument 2 (default 1), must be finite (`invalid_amount`); existing value must be a number (`not_a_number`); a sum that no double can hold gives `not_a_number` too; result is stored as integer if whole and below 9e15, else double.
- Any other name: "there is no such call".
- A new key beyond `data::kMaxKeysPerPlayer` gives `too_many_keys`.
- Version is 1 for a new key or old+1. `grown` = size change; if `game.space >= 0` (the account quota as last told by the home) and it grows more than `space`, error `storage_full`; otherwise `space` is reduced (or increased when the data shrinks). The home checks again when the change arrives.
- Updates `held.bytes`, `held_bytes`, stores the entry, calls `add_change`. Returns the new value for increment, else `{"n":0,"values":{}}`.
Callers: `run_call`, `arrive`, public `apply`.

#### `take_in(game, player, lease)` (caller holds the mutex)
The data of a player came from the home. Returns true when it is now in `game.held`.
1. False when the answer has no text in `token`, or when the token is in `game.revoked` (the home took it back while the answer was on its way).
2. The change numbers go on after `seq` of the answer. Reads `space` when it is an integer. Loads `entries` ({key, value, version}) into a new `Held`; an entry without a key is left out.
3. Replays on top of it the writes that still wait in `game.waiting` for that player (`data.change`, and plain `set` or `delete`), in their order, each counts a version: the home will count the same when it writes them. `trip` forgot the writes the home has before it calls this.
4. Drops the copies of this player's data (`is_copy_of`): from here on it is read from the held data, and nobody keeps them fresh for the time after it.
5. Counts the bytes and stores it.

#### `arrive(game, player, lease)` (caller holds the mutex)
The home answered for a player of `coming`. The calls that waited run on the held data in their order (`run_held`); when the data stays with the home, the player gets a cooldown and they go on with `over_network`, one by one. Returns the calls that have their answer now, the caller tells them without the lock.

#### `ask(game, call)` (caller holds the mutex)
Puts a call in line for the next trip: measures it, sets `after` to the last write made so far and pushes it into `asked`. An error `kTooManyCalls` when 4096 calls wait or there is no room.

#### `write_later(game, call, now)` (caller holds the mutex)
A write whose answer is known (`answer_now`): `merge_set` tries to fold it into one that waits, else it gets the next number, goes into `waiting` and shows in the copies at once (`apply`). An error `kFarBehind` when too much waits.

#### `over_network(game, call)` (caller holds the mutex)
A call on what isn't held here. A read: the copy, or `ask`, and its answer becomes a copy before the caller hears it (unless a newer write of this server touched the copy meanwhile, or the player is held by then). A write with a known answer: `write_later`. Anything else: `ask`. Empty when the call waits.

#### `run_call(game, call)` (caller holds the mutex)
Runs a call of a room as far as that goes without a trip. `data` with a string player: held gives `run_held`; when the data is on its way the call joins the others in `coming`; when it isn't and the home doesn't keep it for now (`cooldown`, or `may_hold` says no) the player goes into `coming` and `next_coming`. Everything else goes to `over_network`. Empty when the call waits, its `done` hears the answer.

#### `ansekai::rooms::remote_data::call(...)` (public)
Entry point from a room. Writes the ids in small letters (`with_plain_ids`), gets the game, builds a `Call` whose `done` fills a promise, and runs `run_call` under the lock. An answer comes back at once. With `later` the room gets a future and goes on, the next regular trip takes the call; no thread waits for it. Without `later`, for code that can't wait on its own, the calling thread waits until the answer is there, `kCallWait` (10 s) at most. The trip is a regular one: `hurry` wakes `run` for it at once. A home of an older version knows no `mail`: its error becomes `false` and `mail_off` with the line for the logs, like for a game without a mail account. One of 1.21.0 knows `mail` but no `language`: its error becomes `false` and `no_language` with a warning for the logs, and no mail goes out until that server has its update.
Caller: `call_home` in `rooms.cpp`.

#### `hurry()` (private)
Wakes `run` before its next round is due, through `wanted` and `next_round` under `round_mutex`.

#### `ansekai::rooms::remote_data::report()` (public)
Builds the once-a-minute log line and handles the alert. Counts games, waiting writes, waiting calls+leases, held players, copies (locks `games_mutex` then each game). Resets the trip counters. Writes that were given up become an alert. If 3 or more trips failed in the minute (`kFailedTrips`; a home that doesn't answer rests between them) it calls `ansekai::site::alerts::raise("trips home", ...)`, else `clear("trips home")`. Returns an empty string if there is no game and no trip; otherwise the formatted line (held kilobytes rounded up).
Callers: `run`.

#### `ansekai::rooms::remote_data::changed(home, game_id, changes)` (public)
The home pushes changes. Ignores unknown games. For each change:
- If `kind` is not `realtime` (it is `data` or `cache`): finds `data.get [player,key]` (or `cache.get [key]`/`[key,player]`) and, for data, also the `data.list [player]` copy, and updates them if the pushed `stamp` is newer than the copy's `revision` and the copy has no write newer than `arrived`. Deleted means null.
- Otherwise (realtime): for each `realtime.` copy with a lower revision and no unsent write of this server, updates `realtime.get` of the same path, and `realtime.list` copies whose parent contains the path (set or erase the key).
Caller: the `changed` route in `network.cpp`. Keys are read with `core::parse_json`.

#### `ansekai::rooms::remote_data::take(home, game_id, player, token, release, with_answer)` (public)
The home asks for the player's data back (or only the changes). Returns an object, or `{"error": ...}`. With `with_answer` (`inline` in the request) the changes come back in `changes` and stay in line here too: the home writes them itself, in the transaction that needs the data, and knows them when they come with the next trip. A home from before this doesn't ask for it and gets them on trips of their own.
- Unknown game or `game->home != home` gives an empty object.
- Collects the waiting changes of this lease by its token (also those already on the way, the home writes each once, by seq), also when the data isn't held anymore: a lease that is given back waits for its last writes.
- If the player is not held with this token and nothing of it waits, the token is recorded in `revoked` (`kMaxRevoked` at most) for one minute (the answer of the lease may still be on its way) and expired entries are removed.
- If `release`: `drop_held`, then updates `taken`: if the last take was more than a minute ago the count restarts at 0, else it grows up to 5; `cooldown[player] = now + kCooldown * 2^times` (so up to 32 s).
- If there are changes, sends them in trips of their own (`network::call` to `/api/network/rooms/batch` with only the changes, cut by `network::parts`) and returns an error if it failed. The home must have the changes before this returns.
Caller: route `/api/network/data/take` (`take_data` in `network.cpp`).

#### `ansekai::rooms::remote_data::apply(home, game_id, player, token, name, arguments)` (public)
The home writes on data held here (for example the dashboard edits a player's key). Needs the game, the player held with the same token, same home, and `name` one of `set`, `delete`, `increment`; else returns an empty object. Runs `run_held` with an empty room and returns `{answer, value, version}` where value/version are the key's state after (null and 0 if gone).
Caller: route `/api/network/data/apply` (`apply_data`).

#### `look_after(game)`
What a game has to do now and then, on a thread of the pool. While the game pauses after a refusal it does nothing. Otherwise it decides `refresh` (has copies and `kFresh` since last refresh, and the home refuses nothing now: it may refuse a trip for what it reads) and `writes` (something waits, a lease to give back included). Every `kRenewEvery` and with held data: held data idle longer than `kIdleLease` is dropped and its token goes into `releasing`, the others are in `keep` of `extra["renew"]`. Expired cooldowns are erased. If anything is to do: `trip`. If the answer has `kept`, any lease that was asked about (in `keep`) and is not in `kept` was lost on the home: it is dropped, so the player's data is reached over the network again. A lease taken while the trip was on its way is not in `asked`, so it stays.

#### `ansekai::rooms::remote_data::run(std::stop_token)` (public)
Background loop on its own thread (a `jthread` in `main.cpp`). Wakes every `kRound` (20 ms), or at once after `hurry`, using a `condition_variable_any` with the stop token. Each round:
1. Every minute (try/catch): prints `report()`, forgets stale leases (`leases::forget_stale`) and prints `ansekai::data::leases::report()` (the lines of the lease owner side) to stderr when not empty.
2. Under `games_mutex`: erases games nobody holds (`use_count() <= 1`) that have nothing waiting, no copies, nothing held, no calls and no leases to take or give back; collects the rest.
3. Calls `give_up_late` for each game, then gives its `look_after` to a pool of `kTripThreads` threads, unless one is on its way already (`working`). The lanes are the games, the group is the home, and a home has `kTripsToHome` threads at once: one that is slow or gone holds up only its own games. A game whose last trip took `kSlowTrip` (2 s) or got no answer goes to a second pool of `kSlowTripThreads` (16) with the same three places for a home, until one is quick again: it leaves the first three to the others, and a home that is slow for everybody is no worse off. Exceptions are logged ("copies of rooms failed").

#### `ansekai::rooms::remote_data::flush_all()` (public)
On shutdown, for `kFlushFor` (30 s) at most, each home on a thread of its own. Drops all held data (the tokens go into `releasing`), then goes round after round over the games of the home and makes a trip for each that still has writes or leases to give back. A round in which a trip failed is followed by a second of rest: a home that starts again at this moment gets the writes a little later, and a game it refuses holds up none of the others. What is left at the end is logged by game. Exceptions are logged ("the last changes of rooms didn't leave"). Caller: `main.cpp` at stop.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kRound` | 20 ms | How often the background loop wakes; how often waiting writes leave, and soonest a copy is re-read |
| `kFresh` | 100 ms | A game's copies are re-read at most this often |
| `kPushedFresh` | 2 s | The home pushes changes, so a copy is re-read only if older than this (safety) |
| `kForgetAfter` | 30 s | A copy no room read for this long is dropped |
| `kMaxCopies` | 4096 | Copies per game; the least recently read goes first |
| `kMaxWaiting` | 10000 | Waiting writes per game; more means the home is far behind, new writes error |
| `kMaxCalls` | 4096 | Calls of a game that wait for an answer, and players on their way |
| `kMaxWaitingBytes` / `kMaxCopyBytes` | 32 MB / 32 MB | Memory of the waiting writes and calls of a game, and of its copies |
| `kMaxHeldOfGame` | 128 MB | Memory of held player data of a game above which no more players come; what is held may grow to twice that |
| `kMaxBytes` / `kShareOfGame` | 512 MB / 1 MB | Waiting writes, calls and copies of all games; above it a game keeps its share |
| `kCallsBeside` / `kBytesBeside` | 64 / 100 KB | What the writes of a trip leave to a call that is ready |
| `kCallWait` | 10 s | A call without an answer for this long fails |
| `kMaxBatch` | 512 | Calls/changes/writes/leases/reads per trip |
| `kRenewEvery` | 10 s | Lease renewal period (leases live 30 s on the home) |
| `kRefusedFor` | 60 s | A home may refuse the writes this long before they are given up |
| `kRefusedPause` | 1 s | Pause of the regular trips after a refusal or a 503 |
| `kFlushFor` | 30 s | How long `flush_all` goes on at the stop |
| `kPartPause` | 500 ms | Until the next regular trip after one whose writes the home did in part (`written`): the others come again, and with them the calls it answered with null |
| `kTripThreads` / `kTripsToHome` | 16 / 3 | Regular trips at once, and to one home |
| `kSlowTripThreads` / `kSlowTrip` | 16 / 2 s | Trips of games whose last one took that long, `kTripsToHome` to a home |
| `kUnansweredTrips` / `kRestFor` | 3 / 10 s | After so many trips in a row that arrived and got no answer the game rests, until the home answers anybody (`homes::answered_since`) and at most this long. For the home itself (`tell_home`) each game counts once until it answers somebody |
| `network::kMaxCallList` | 400 KB | Writes, changes and calls in one trip |
| `kIdleLease` | 30 s | Held data not touched for this long goes home |
| `kCooldown` | 1 s | After the home takes data back, rooms reach it over the network for this long (doubles with each repeat, max factor 32) |
| `kMaxHeldBytes` | 512 MB | Memory of held player data for all games on this server; above it a game keeps one megabyte |
| `kMaxLook` (local in `merge_set`) | 256 | How many waiting writes after the earlier set are examined for merging |
| `taken` window | 1 minute, max exponent 5 | Repeated take-backs lengthen the cooldown |
| `revoked` memory | 1 minute, `kMaxRevoked` = 10000 tokens | A revoked token is remembered this long |
| alert threshold | 3 failed trips in a minute (`kFailedTrips`) | Raises alert "trips home" |
| Report period | 60 s | Log lines from `run` |

## Things that bite

- **Lock order.** `games_mutex` then `Game::mutex`. `report` and `run` follow it. `trip` takes `game.trip` first, then `game.mutex` briefly; it never holds `game.mutex` during the network call. Do not call `trip` while holding `game.mutex` (it would deadlock with another trip, and the network call would block everybody). `done` of a call is never called under `game.mutex` either: it may take it (`over_network` stores a copy in it). Collect the answers and give them to `tell`.
- **Write order is the contract.** Writes carry numbers; a player is asked for only when nothing about that player is left behind; a call goes with or after the writes before it (`after`), and doesn't wait for later ones. A lease is given back only after its last change (`releasing`). Never send a write outside `trip`.
- **Count what you keep.** Everything in `waiting`, `asked`, `coming`, `copies` and `held` is in the byte counts. Use `add_write`, `set_answer` and the others, a map changed by hand makes the counts wrong for good.
- **`sending_upto`.** Once a write is on a trip it must not be merged or edited. Both `add_change` and `merge_set` check it.
- **`written` vs `arrived`.** A copy touched by a write of this server must not be overwritten by a home answer older than that write. Check `written <= arrived` (or `<= max(last, arrived_before)` in `trip`) in any new code that stores an answer.
- **Copy key format** is parsed back in several places. Do not change `copy_key` without changing `trip`, `apply`, `changed`.
- **Delete answers true without checking** (`answer_now`), and a set without version answers `n: 0` immediately. If the home later refuses the write (for example over quota) the room never learns of it; only the logs of the trip show it. Writes dropped because too many wait or they take too much memory do return an error.
- **A refusal is not the end.** Writes stay in line when the home doesn't answer and for a minute when it refuses them. A home that is down makes `waiting` grow to `kMaxWaiting` or `kMaxWaitingBytes`. Calls don't wait along: they fail with the trip, or after `kCallWait`.
- **A text may be no UTF-8.** Code of a game can cut a letter in half. Measure values with `core::text_size`, a plain `dump()` throws on them and would stop the line.
- **Held data and the home both write.** The home asks `take` or `apply`; `take` with `release` also sets a cooldown so the rooms don't ping-pong the lease.
- **The `revoked` map** handles a race: a `take` can arrive before the lease answer. If you change `take_in`, keep the revoked check after reading the answer.
- **`run` deletes games** only when nobody else holds the `shared_ptr`. A room call in flight holds one, so a game is not deleted under it.
- **`flush_all` runs once at shutdown**, for 30 seconds at most; a home that stays away longer never gets the waiting writes.
- `run_held` checks the quota with `game.space` only as a hint; it can be wrong (the home decides).
- **A `data` call that waits** runs on held data when the lease arrives; do not assume a queued data call goes to the home.

## How to change it

1. **Add a new cached read** (say a new module `foo.get`): add it to `is_read`; make `apply` (private) update its copy when a write of module `foo` is made, or let it keep its old value until the home answers (set `written` so the home answer is checked); add a branch in `changed` if the home pushes it; make sure `trip` can re-read it (its key must be `module.name <json>`).
2. **Add a new instant write** (answers before the home): add a case to `answer_now` with the answer shape the room code expects, and a case in the private `apply` so the copies show it. If its repeats can be folded (like realtime.set) write a merge like `merge_set` and use `last_set`-like bookkeeping, remove numbers after a trip like `trip` does for `last_set`.
3. **Add a new held-data operation** (like `increment`): add a branch in `run_held`: validate, compute the new value, update the bytes with `count_held` and `game.space`, call `add_change`. Then allow it in public `apply` (the `name != "set" && ...` check) if the home may call it.
4. **Change a limit**: edit the constant at the top; remember `kMaxBatch` must be what the home route `/api/network/rooms/batch` accepts: `home_batch` in `network.cpp` has its own `kMaxBatch = 512` and refuses a request whose `writes`, `reads`, `changes`, `calls` or `leases` array is larger. Raise both together.
5. **Add a field to the trip**: put it in `extra` in `trip` (or in the `extra` of `look_after`), read its answer after `network::call`, and add the matching reading in the home's `home_batch` route in `network.cpp`.
