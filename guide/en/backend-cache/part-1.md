# backend-cache — part 1: the hybrid key/value cache and its routes

## What this part is

Ansekai is a backend for games. A game developer makes a "game" in the Ansekai panel, and the players of that game talk to the Ansekai server. This module is the **cache**: a small key/value store. A game (or a plugin, a Luau script that runs on the server) can save a JSON value under a name, give it a time to live (TTL), and read it back later. Typical use: a counter, a short-lived token, a leaderboard snapshot.

The cache is **hybrid**. Every key lives on one of two **tiers**, and the game picks the tier for each key:

- `Memory`: fast and small. The plan of the account owns a part of the server's memory.
- `Disk`: larger and a little slower. It is stored in a **Kura** store (Kura = the Ansekai object store, built on **Tsunagi**, the io_uring network/file engine). Disk bytes of the cache count against the account's **cloud saves** (Player Data, Realtime Database and files). So the cache on disk uses the same space budget.

The cache never survives a restart. On start the disk store is emptied. It is a cache, not a database.

The part has four files. `cache.hpp` / `cache.cpp` hold the store itself (no HTTP). `routes.hpp` / `routes.cpp` hold the HTTP routes for game clients (`/api/cache/...`) and for the panel (`/api/game/cache...`), plus helpers that turn a game id into the account and plan limits.

Words used below: **main** = the central server; **node** = one server of the fleet (this cache is per process, so each node has its own cache); **plugin** = Luau script run in a sandbox; **account** = the user who owns games; **plan** = the account's subscription, which has `cache_memory` and `cache_disk` numbers.

## How it works from start to finish

```
startup (main.cpp)           open(path, memory_budget)   -> opens Kura store, wipes old objects
                             add_routes(router)          -> registers HTTP routes
main.cpp (own thread)        run()                       -> removes expired keys, deletes thrown away objects, compacts now and then

client / plugin call
  HTTP POST /api/cache/set  -> http_call -> client_call -> run_call -> cache::set
  WebSocket/other transport -> players/routes.cpp calls client_call directly
  plugin (Luau) in plugins/vm.cpp -> calls cache::get / set / remove / increment directly

cache::set
  lock the stripe of the key (keys written one at a time)
  if only_new and key exists -> Exists
  store_value:
     disk tier? write object into Kura FIRST (no lock held)
     take the big mutex
       find old item, compute size, make room (fit_memory or fit_game + fit_disk)
       cannot fit -> Full, new object deleted
       else make/update the item, counters, expiry
     release the mutex, delete the objects of the write that nobody needs from Kura
  tell rooms::watch::cache_changed (so watchers see the change)
```

Data structures inside `cache.cpp` (all under one global `mutex`):

```
items         id -> Item (the owner of every item)
accounts[a]   memory, disk, guarantee, orders (its keys of each tier, the one used last first)
games[g]      usage (memory, disk, keys), orders (the same for the keys of one game)
players[p]    the keys of one player of one game
node          Usage of the whole server
expiries      multimap end-time -> Item (sorted, so the sweep only looks at the front)
garbage       names of disk objects that the thread of run() deletes, under a mutex of its own
```

Two lock levels: 64 **stripes** (one mutex per hash bucket of the key id) make writes of the same key wait for each other; the single `mutex` protects all the tables. The rule: the big mutex is never held while the disk works. Disk objects that must be deleted are collected in a `objects` vector and deleted after the lock is released (`forget`). When many keys go at once, the lock is given up after every 500 (`take_out`), and their objects go to the thread of `run()`.

## Files

### `backend/include/ansekai/cache/cache.hpp` — public API of the store

This header declares the limits, the data types and the functions. It includes only `<cstdint>`, `<optional>`, `<stop_token>`, `<string>`, `<string_view>`. It lives in namespace `ansekai::cache`.

#### `kMaxValueSize`
`12 * 1024` bytes. The biggest JSON value (as text) a client may write. A request is 16 KB like Player Data, so 12 KB leaves room for the rest of the request. Used in `routes.cpp` (`run_call`) which answers 413 `value_too_large`.

#### `kMaxTtlSeconds`
30 days in seconds. The biggest TTL a client may ask for. Checked in `read_write` (routes.cpp).

#### `kEntryOverhead`, `kIndexOverhead` and `kDiskOverhead`
What the bookkeeping of one key costs, measured. `kEntryOverhead` (440 bytes) is for a key in memory. `kIndexOverhead` (580 bytes) is what a key on disk still takes in memory, with the place the store remembers for it. `kDiskOverhead` (96 bytes) is what a key on disk takes there besides its name and its value. They are added in `store_value` and `memory_of`, so the limits count what a key really takes.

#### `kMaxPlayerKeys`
1000. The keys of one player in one game. A new key above it takes the place of the one the player made first.

#### `enum class Tier`
`Memory` or `Disk`. See above. The game picks it for every key.

#### `struct Key`
Three strings: `game` (game id), `player` (player id; empty means "the whole game", a shared key), `name` (key name). Built in `routes.cpp` `run_call` and in `plugins/vm.cpp`.

#### `struct Entry`
What a read or write gives back: `key` (the name), `value` (JSON text), `tier`, `expires_at` (milliseconds since 1970, 0 = never).

#### `struct Owner`
The account a write counts for and what its plan allows: `account` (user id), `memory` (the guaranteed memory part), `disk` (the plan's disk part), `disk_room` (free space left in the account's cloud saves, not counting the cache on disk), `game_disk` (the game's own disk limit; -1 means "all of the plan"). Built by `owner_of`.

#### `struct Write`
What a write asks for: `value` (JSON text), `tier`, `ttl_seconds` (0 = never expires), `only_new` (do nothing if the key exists).

#### `enum class Result`
`Done`, `Exists` (only_new but key was there), `NotANumber` (increment on a non-number), `Full` (no room even after dropping old keys), `Failed` (disk write failed).

#### `struct Usage`
`memory`, `disk`, `keys`: counters (bytes, bytes, count). `memory` holds the keys in memory and what the keys on disk take there.

#### Function declarations
`open`, `tier_named`, `tier_name`, `get`, `set`, `increment`, `remove`, `drop_game`, `drop_player`, `game_usage`, `shrink_account`, `shrink_game`, `disk_bytes`, `make_room`, `node_usage`, `memory_budget`, `keeps_promises`, `run`. Each is explained at its definition in `cache.cpp` below.

### `backend/include/ansekai/cache/routes.hpp` — public API of the routes

Includes the cache header, `db/database.hpp`, `http/router.hpp`, `players/players.hpp` and forward-declares nlohmann json. Declares four functions: `add_routes`, `owner_of`, `expiry_json`, `client_call`. Defined in `routes.cpp`.

### `backend/src/cache/cache.cpp` — the store

Holds all state in file-local globals inside an anonymous namespace, plus the public functions. It uses `core/disk.hpp` (`thread_loop`, `wait_for`: run a Kura async call and block the current thread until it finishes) and `rooms/watch.hpp` (`cache_changed`).

File-level constants (outside the namespace):
- `kBucket` = `"cache"`: the Kura bucket name for cache objects.
- `kStripes` = 64: number of key mutexes.
- `kInline` = 8: objects a call deletes itself, more go to the thread of `run`.
- `kAtOnce` = 500: keys that go while the lock is held, then everyone else has a turn.
- `kSweepPeriod` = 5 seconds: the time between two sweeps.
- `kCompactPeriod` = 10 minutes: the disk store is compacted this often (same idea as the file store).
- `kCompactPause` = 30 seconds: the shortest time between two compactions when there is a reason for one, see `run`.
- `kCompactBelow` = 0.5: the compact threshold passed to Kura `compact`, a segment with a smaller part of live bytes is rewritten.
- `kSegmentSize` = 64 MB: the segments of this store. Kura never compacts the segment it writes now, so it is small here.
- `kDeadBytes` = 256 MB: when the disk holds more than twice the values and this on top, that is a reason to compact.
- `kBrokenFor` = 10 minutes: how long `keeps_promises` remembers that a part had to be smaller.
- `kNoObject`: the number of an item that has no object on the disk.

#### `Order` and `Expiries` (private aliases)
`Order` is `std::list<Item *>`, a recency list. `Expiries` is `std::multimap<int64_t, Item *>`, end time to item (many keys may end at the same millisecond). The top of the file also has `using` lines that bring `Entry`, `Key`, `Owner`, `Result`, `Tier`, `Usage`, `Write`, `thread_loop`, `wait_for` and `json` into scope. `routes.cpp` has the same kind of `using` block (`error_response`, `Request`, `Response`, `RouteMode`, `Router`, `GameAccess`, `Player`, `SessionState`, `json`).

#### `struct Item` (private)
One stored key. There can be millions, so it names nothing twice: `account` and `game` point to the entries of the maps below, and the name of the key is the end of `id`, after `player_size` bytes. Fields: `id`, `value` (only for memory), `account`, `game`, `object` (a number, only for disk; every write gets a new one so a late delete can never hit a newer value), `size` (on its tier), `expires_at`, `player_size`, `tier`, `used` (a number that grows with every use, it says which of two keys was used last), `in_account`, `in_game` and `in_player` (its places in the three orders, the last only for a key of a player), `expiry` (iterator into `expiries`, or `end()` when it never expires).

#### `struct Orders` (private)
The keys of one tier from the one used last, one list for memory and one for disk; `of(tier)` gives the right one. An account and a game each have their own, so whoever needs the oldest key of one of them takes it from the end and never looks through the keys of others.

#### `struct Account` and `struct Game` (private)
Per account: its `id`, `memory` (with what its keys on disk take there) and `disk` bytes used, `guarantee` (the plan's memory part, refreshed by the last write) and its `orders`. Per game: its `id`, its `usage` and its `orders`.

#### Globals (private)
`mutex` (never held while the disk works, and only for `kAtOnce` keys when many go), `items` (by the `id` inside each item), `expiries`, `accounts` (one without keys goes with the next sweep), `games`, `players` (by the start of the id), `node`, `uses` (the counter behind `Item::used`), `budget` (memory limit of this server), `broke_promise_at` (when a part was smaller than its plan says), `store` (Kura store), `next_object` (counter for object names like `o17`), `short_of_room` (the disk didn't take a value), `stripes`. Under `garbage_mutex`: `garbage` and `garbage_there`, which wakes `run`.

#### `now_ms()`
Current time in milliseconds since 1970.

#### `id_of(key)`
Joins game, player and name with a zero character. A zero char cannot be part of an id or key name, so two different keys never give the same id. (Key names are validated by `data::valid_key` in routes.)

#### `player_of(item)`
The part of an id that names the game and the player, empty for a key of the whole game. It is the key of the `players` table.

#### `memory_of(item)` and `object_name(object)`
What an item takes in memory: its size when it lives there, its name and `kIndexOverhead` when it is on disk. `object_name` makes the name of an object from its number.

#### `stripe_of(id)`
Hash of the id modulo 64 gives the mutex. Two keys may share a stripe by chance; that only makes them wait, it is harmless.

#### `expired(item, now)`
True when `expires_at` is set and not in the future.

#### `count(item, sign)`
Adds (`+1`) or subtracts (`-1`) the item to the account, game and node totals: `memory_of` for both tiers, its size on the disk only for a key there, and one key.

#### `throw_away(objects)`
Hands names of objects to the thread of `run`, nobody waits for the disk.

#### `unlink(item, objects)`
Removes an item from everything: counters, the orders of its account, game and player, expiry map, the `items` table. Disk object names go into `objects` for the caller to delete after unlocking. Erases the game entry when its key count reaches zero. The id is the key of the `items` table, so the item outlives its place there. Caller must hold `mutex`.

#### `delete_objects(objects)`
Deletes disk objects from Kura one by one, waiting for each. Failures are only logged (garbage stays until the next start; the key is already gone from the table). Does nothing when `store` is not open. Must be called **without** `mutex`.

#### `forget(objects)`
The objects of what one call replaced. Up to `kInline` are deleted here, so writes never come faster than the disk deletes; more go through `throw_away`. Must be called **without** `mutex`.

#### `find(id, objects)`
Looks up a live item. If it is expired it is unlinked on the spot and `nullptr` returned. Caller holds `mutex`.

#### `set_expiry(item, expires_at)`
Moves the item in the `expiries` map: removes the old entry, sets the new time, inserts if non-zero.

#### `touch(item)`
Moves the item to the front of the orders of its account and its game and gives it a new `used` number.

#### `oldest(order, keep)`
The key of an order that was used the longest ago, but never `keep`, the one that is written now. `nullptr` when there is none.

#### `fair_share(writer, grow)`
How much of its plan every account has for sure while the memory is full, 1 is all of it. Only what an account really uses of its part counts, with what the writer is about to add, so a big plan with a few keys takes nothing from the others. When the accounts use more of their parts than `budget`, the share goes up from the least it can be, for `kShareRounds` rounds at most: the accounts that need less than their part leave the rest of it to the others. It notes the moment in `broke_promise_at`. It asks every account, so `fit_memory` keeps the share for a while: until a 256th of the memory was written (`kSharesAMemory`) or a second passed (`kShareFor`), or nobody has more than its part by the kept one.

#### `oldest_lent(keep, share)`
The key used the longest ago among the accounts that hold more than their part, on either tier: a key on disk takes memory too. The part is the guarantee of the plan times the share of `fair_share`.

#### `fit_memory(account, grow, keep, objects)`
Makes room for `grow` bytes in node memory. While `node.memory + grow > budget` it drops what `oldest_lent` gives, never `keep` (the key being rewritten). When nobody holds more than its part, the account that writes makes room for itself: its own oldest key goes. Returns false when it has none. Meaning: an account inside its part is safe from the others.

#### `fit_player(player, objects)`
While the player has `kMaxPlayerKeys` keys, drops the one it made first.

#### `fit_disk(account, grow, cap, keep, objects)`
While the account's disk use plus `grow` is above `cap`, drops the account's oldest disk item (not `keep`). False if none left.

#### `fit_game(game, grow, cap, keep, objects)`
Same but the limit is the game's disk total and the victims come from the order of that game. The game goes with its last key, so it is looked for again each time.

#### `make_item(owner, key, id, tier)`
Creates a new empty `Item`, puts it at the front of the orders of its account, its game and, for a key of a player, its player, and registers it in `items`. Returns the raw pointer. Counters are not touched yet.

#### `entry_of(item, value)`
Builds an `Entry` from an item and a value text.

#### `read_object(object)`
Reads a whole disk object from Kura into a string: opens a reader, loops `reader->read` until `remaining()` bytes are filled. Returns nullopt if the object is gone or a read fails or returns 0 bytes.

#### `read(id)`
The read path. Under `mutex`: find (drops expired), `touch`; memory items return at once. Disk items copy `object` and metadata. Then the lock is released, and only after that the disk objects of keys that ran out are deleted, whether the key was found or not: a slow disk holds up this reader and nobody else. Last the value is read from Kura. A reader keeps working if a newer write deletes the object meanwhile (the open reader still holds it; if the open fails the read returns nullopt = a miss).

#### `store_value(owner, key, id, value, tier, expires_at, entry)`
The write path; the stripe of the key must be held. Steps:
1. `size = id.size() + value.size()` and `kEntryOverhead` for memory or `kDiskOverhead` for disk.
2. For disk: new object name `"o" + counter`, written into Kura **before** the lock. Failure returns `Failed`.
   Then `shrink_account` and `shrink_game` bring what is above a limit that got smaller down a few keys at a time, so the write itself only makes room for its own value.
3. Under `mutex`: find the old item, store `owner.memory` as the account guarantee, take the old size (only if same tier). A new key of a player goes through `fit_player`. Disk: the game limit first (`fit_game`, only when `owner.game_disk >= 0`), then the account limit (`fit_disk` with cap = min(plan disk, max(disk_room, 0))). Both tiers: `fit_memory` for what the key takes there.
4. If it does not fit: `Full`, and the freshly written object is queued for deletion.
5. Otherwise: a key moving to the other tier is unlinked and made again; an existing same-tier key is un-counted, touched, and its old object queued for deletion. Then size, value/object, counters and expiry are set and `entry` filled.
6. After unlock, delete queued objects.
Edge: in the same-tier case the old item is `keep`, so it is never its own victim.

#### `expiry_of(ttl_seconds)`
`now + ttl*1000` in ms, or 0 when ttl is not positive.

#### `open(path, memory_budget)`
Called once in `main.cpp` at startup (path from config, default `<source dir>/cache`; budget from `config.cache_memory`). Saves the budget, then removes the files the store of the last run left under the path: `data/*.seg`, `log/*.log`, `snapshot` and `snapshot.tmp` (the files of Kura, others stay). Removing its keys one by one would take as long as the cache is big. Then it creates a temporary Tsunagi `Loop` (64 entries), opens the Kura store, which is empty now, creates the `cache` bucket, and keeps the store. Throws `std::runtime_error` if the store cannot open or the bucket cannot be made.

#### `tier_named(name)`
`"memory"` -> Memory, `"disk"` -> Disk, otherwise nullopt. Used by `read_write` and plugins.

#### `tier_name(tier)`
Reverse: gives `"memory"` or `"disk"`.

#### `get(key)`
Public read: `read(id_of(key))`. Returns nullopt when missing or expired. Callers: `routes.cpp` `run_call`, `plugins/vm.cpp`.

#### `set(owner, key, write, entry)`
Takes the stripe, handles `only_new` (check under mutex, delete any expired garbage, return `Exists`), calls `store_value`, and on `Done` calls `rooms::watch::cache_changed(game, player, name, value)`. Note: the `only_new` check and the write are protected together by the stripe, so two "only if absent" writes cannot both win.

#### `increment(owner, key, amount, write, entry)`
Adds a number in one step. Holds the stripe, reads the current value. Missing key starts at 0. A non-number (or invalid JSON) gives `NotANumber`. If the current value is an integer and `amount` is whole and both are below 9e15 in absolute value, integer math is used (so whole counters stay whole); otherwise double math, and a non-finite sum gives `NotANumber`. An existing key keeps its tier; a new one uses `write.tier`. The end time stays unless `write.ttl_seconds > 0` gives a new one. Then `store_value` and a `cache_changed` notification. Note: the stripe is held across read and write so two increments cannot lose an update.

#### `remove(key)`
Takes the stripe, unlinks the item if live, deletes its object, and notifies `cache_changed(..., nullopt)`. Returns false if it was not there.

#### `take_out(next)` (private)
Takes out one key after the other while the function `next` gives one. It gives the lock up after every `kAtOnce` keys, so everyone else has a turn, and the objects go to the thread of `run`. Every function that removes many keys uses it.

#### `drop_game(game)`
Forgets every key a game has at this moment; one that goes on writing doesn't keep the call busy. No watch notification. Callers: `network/homes.cpp`, `games/routes.cpp` (game stopped or deleted), and `panel_clear`.

#### `drop_player(game, player)`
Forgets every key of a player, found through the `players` table. A key without an end would stay for good after the player is gone. Callers: `players::delete_player` and `players::delete_idle_guests`.

#### `game_usage(game)`
Copy of the game's `Usage`, or zeros. Callers: `usage/usage.cpp`, `panel_usage`.

#### `shrink_account(account, disk_bytes)`
While the account's disk use is over the limit, takes out its oldest disk key. Used by `loops::apply_plan` when a plan got smaller, and before each write on disk.

#### `shrink_game(game, disk_bytes)`
While the game's disk use is over the limit, takes out the oldest disk key of the game. Used by `panel_settings` and before each write on disk.

#### `disk_bytes(account)`
Disk bytes the cache of the account uses on this node. Used by `usage/accounts.cpp` so the cache counts as part of cloud saves.

#### `make_room(account, bytes)`
Drops the account's oldest disk items until at least `bytes` are freed, through `take_out`. Returns true if enough was freed. Used in `usage/accounts.cpp` when cloud saves need space ("cloud saves come before the cache").

#### `node_usage()` and `memory_budget()`
Copy of the whole-node `Usage`, and the budget given to `open`.

#### `keeps_promises()`
False while a part had to be smaller than its plan says within the last `kBrokenFor`. `main.cpp` looks every five seconds and tells the admins, they can give the cache more with `ANSEKAI_CACHE_MEMORY`.

#### `sweep()`, `mostly_dead()` and `compact()` (private)
`sweep` takes out every key that ran out, through `take_out`, and then the accounts that keep nothing here anymore: what their plan gives them is free for the others. `mostly_dead` asks Kura whether the disk holds more than twice the values and `kDeadBytes` on top, like after a key that was written over and over. `compact` lets Kura rewrite segments that are mostly garbage, a failure is logged.

#### `run(stop)`
The loop of the thread that looks after the store, started by `main.cpp`. It sleeps until something was thrown away, 5 seconds at most, and deletes those objects. Every 5 seconds it calls `sweep`. It calls `compact` every ten minutes, and already after 30 seconds when the disk didn't take a value or is `mostly_dead`. An exception is printed and the loop goes on; it ends with the stop token.

### `backend/src/cache/routes.cpp` — HTTP routes and limit lookup

Everything in the anonymous namespace is private; the four public functions follow.

#### `game_disk_limit(database, game_id)` (private)
Reads the `cache` module settings of the game (`games::find_module`), parses JSON, and returns `maxDisk` if it is an integer, else nullopt (meaning "all of the plan").

#### `text_field(body, name)` (private)
String field of a JSON object, or empty string when missing or not a string.

#### `entry_json(entry)` (private)
JSON `{key, value (parsed), tier, expiresAt}`. The value is read with `core::stored_json`: one that can't be read shows as null.

#### `result_answer(result, entry)` (private)
Maps `Result` to HTTP: Exists -> 409 `key_exists`, NotANumber -> 409 `not_a_number`, Full -> 403 `cache_full`, Failed -> 503 `cache_unavailable`, Done -> `{"entry": ...}`.

#### `read_write(params, write)` (private)
Reads the optional `tier` (string `memory`/`disk`), `ttl` (integer 0..`kMaxTtlSeconds`) and `onlyIfAbsent` (boolean). Null counts as absent. Returns false on any bad value.

#### `run_call(access, player, method, params)` (private)
The heart of a client call. Steps:
1. `key` must pass `data::valid_key`, else 400 `invalid_key_name`.
2. `shared: true` makes a game-wide key (empty player); otherwise the key is the player's own.
3. `cache.get`: 404 `key_not_found` if missing; meters a read (`usage::meter().add_read`); returns the entry.
4. Any other method on a shared key: 403 `read_only_key` (game-wide keys are written only by server code such as plugins).
5. `cache.delete`: 404 if missing, else `{}`.
6. Read options (400 `invalid_options`).
7. `cache.set`: `value` required and must pass `data::storable` (400 `invalid_value`); larger than 12 KB gives 413 `value_too_large`; meters a write; asks `owner_of` for limits for the chosen tier, then `cache::set`.
8. `cache.increment`: optional `by` (default 1), must be a finite number (400 `invalid_amount`). It always asks `owner_of` with `Tier::Disk`, because an existing key keeps its tier and the disk room must be known in case it is on disk.
9. Otherwise 404 `unknown_method`.
Note: `increment` does not meter a write (unclear: whether that is intended).

#### `http_call(request, method)` (private)
For the plain HTTP routes: parse body as a JSON object and check content type (`auth::is_json`) else 400 `invalid_request`; `players::request_access(request, "cache")` identifies the game (401 `invalid_key` if not); `players::check_gate` can stop the request (for example a blocked or limited game); then `client_call` with the session token from `players::request_token`. The answer goes through `players::name_protocol`.

#### `panel_usage(request)` (private)
GET for the panel. Needs a signed-in user (401), `id` query must be a UUID of a game that user owns (404 `game_not_found`). Returns memory, disk, keys of the game, `accountDisk`, plan limits `memoryLimit` and `diskLimit`, `gameDiskLimit` (own limit capped by the plan, else the plan) and `ownDiskLimit` (whether the game set its own). It does not list keys: they come and go too fast.

#### `panel_settings(request)` (private)
POST: sets the game's own disk limit. Body `gameId` and `maxDisk`. `maxDisk` null or missing gives all of the plan again; an integer must be between 0 and the plan's `cache_disk` (400 `invalid_limit`). Saves it as module settings `cache` (`games::set_module_settings`); then, if a number was set, `shrink_game` drops the oldest disk keys right away. Answers `{"maxDisk": value-or-null}`.

#### `panel_clear(request)` (private)
POST: the owner clears every key of the game (`drop_game`). Answers `{}`.

#### `owner_of(database, game_id, tier)`
Runs one SQL query joining `games` and `users`: gets the account id, the plan and `storage_bytes + file_bytes` (cloud saves used). Builds `Owner` with the plan's `cache_memory` and `cache_disk`. For the disk tier only, it sets `disk_room = usage::account_limit(...) - saves used` and `game_disk = min(own limit, plan disk)` if the game set one. The query's `.front()` assumes the game exists (unclear: what happens if it does not; the callers have already found the game by key). Callers: `run_call`, `plugins/vm.cpp`.

#### `expiry_json(expires_at)`
Null when 0, otherwise an ISO text like `2026-12-21T10:00:00Z` (seconds precision, UTC).

#### `client_call(access, method, params, token)`
Looks up the player session (`players::session_player`): Missing -> 401 `not_signed_in`, Expired -> 401 `token_expired`; Active -> `run_call`. Called by `http_call` and by `players/routes.cpp` (every connection mode ends here).

#### `add_routes(router)`
Registers `POST /api/cache/get`, `/set`, `/delete`, `/increment` through `players::add_client_route`, each bound to its method name. Panel routes: `GET /api/game/cache`, `POST /api/game/cache/clear`, `POST /api/game/cache/settings`, all `RouteMode::Blocking` (they use the database). Called in `main.cpp`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kMaxValueSize` | 12 KB | largest JSON value text |
| `kMaxTtlSeconds` | 30 days | longest TTL |
| `kEntryOverhead` / `kIndexOverhead` | 440 / 580 bytes | what a key in memory, or on disk, takes in memory besides its name and value |
| `kDiskOverhead` | 96 bytes | what a key on disk takes there besides its name and value |
| `kMaxPlayerKeys` | 1000 | keys of one player in one game |
| `kBucket` | `cache` | Kura bucket |
| `kStripes` | 64 | per-key write mutexes |
| `kSweepPeriod` | 5 s | time between sweeps |
| `kInline` / `kAtOnce` | 8 / 500 | objects a call deletes itself, keys that go while the lock is held |
| `kCompactPeriod` / `kCompactPause` | 10 min / 30 s | time between compactions, and the shortest one when there is a reason |
| `kSegmentSize` / `kDeadBytes` | 64 MB / 256 MB | segments of the store, bytes nobody needs that are a reason to compact |
| `kCompactBelow` | 0.5 | compact threshold given to Kura |
| `config.cache_path` | default `<source>/cache` | where the disk store lives (main.cpp) |
| `config.cache_memory` | server memory budget | passed to `open` as `memory_budget` |
| plan `cache_memory` / `cache_disk` | per plan | guaranteed memory part / disk part of an account |
| game setting `maxDisk` | integer or none | the game's own disk limit, inside module `cache` settings |

## Things that bite

- Lock order: stripe first, then the big `mutex`. Never call `forget` or any Kura call while holding `mutex`.
- `unlink` only collects disk objects; if you forget to call `forget(objects)` or `throw_away(objects)` after unlocking, garbage stays until restart.
- A key stands in up to three orders. Code that adds or removes one keeps all of them right: `make_item` and `unlink` are the only places that do.
- Disk objects are written before the lock and deleted after it. If the write ends in `Full`, the new object is queued for deletion; keep that.
- Memory eviction removes keys of accounts above their part, and the own oldest key of the account that writes when there are none. A write gets `Full` in memory only when its account has no other key.
- A key on disk takes memory too. It counts in `Usage::memory`, and it can go when the memory is needed.
- The guarantee of an account is refreshed only by its last write (`account.guarantee = owner.memory`). An account that never wrote has guarantee 0, and one without keys leaves the table with the next sweep.
- `increment` calls `owner_of` with `Tier::Disk` always, so it runs the extra disk-room computation even for memory keys.
- Shared (game-wide) keys can be read by clients but only written by server code (plugins); clients get 403 `read_only_key`.
- `drop_game`, `drop_player`, `shrink_game` and the sweep remove keys without calling `cache_changed`, so room watchers are not told.
- The cache is per node and per process; it is wiped at start.
- `disk_room` can be negative; `store_value` clamps it with `max(..., 0)`.
- Key ids use a zero character as separator. Never let a game id, player id or key name contain one.

## How to change it

1. **Add a new client method (for example `cache.exists`)**: add a `add("/api/cache/exists", "cache.exists")` line in `add_routes` (routes.cpp), add an `if (method == "cache.exists")` branch in `run_call` before the write-only part if it is a read, and, if other transports use method names, check `players/routes.cpp` (it calls `client_call`). Add a function in `cache.hpp`/`cache.cpp` if the store needs it.
2. **Change a limit (value size, TTL)**: edit `kMaxValueSize` or `kMaxTtlSeconds` in `cache.hpp`. Keep `kMaxValueSize` below the request limit.
3. **Add a new write option (for example a "keep TTL" flag)**: add a field to `Write` in `cache.hpp`, parse it in `read_write` (routes.cpp), and use it in `set` or `increment` in `cache.cpp`.
4. **Add a new result**: add it to `enum class Result`, return it from the store, and map it to a status in `result_answer`. Also check `plugins/vm.cpp` (`check_cache`) so plugins get a message for it.
5. **Change how eviction chooses victims**: edit `fit_memory`, `fit_disk` or `fit_game` in `cache.cpp`; keep the "never evict `keep`" rule and keep everything under `mutex`.
