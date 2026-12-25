# backend-cache: architecture

Module: a hybrid key/value cache (memory tier and disk tier) for games, with HTTP routes for game clients and the panel. Files: `backend/include/ansekai/cache/cache.hpp`, `routes.hpp`, `backend/src/cache/cache.cpp`, `routes.cpp`. Details per function: `guide/en/backend-cache/part-1.md`. Index: `guide/en/backend-cache/README.md`.

Words: Ansekai = the game backend. main = central server. node = one server of the fleet; the cache is per process, so per node. Tsunagi = the io_uring network engine. Kura = the object store on Tsunagi. plugin = a Luau script on the server. room = a group of players.

## Parts and how they talk

```
                    +-------------------- routes.cpp ---------------------+
 HTTP /api/cache/* ->| http_call -> client_call -> run_call -> owner_of    |
 players/routes.cpp ->|                    (session check)  (SQL: plan)    |
 panel /api/game/cache* -> panel_usage / panel_settings / panel_clear      |
                    +---------------------------+-----------------------+
                                                | cache::get/set/increment/remove/drop_game/shrink_game
 plugins/vm.cpp --------------------------------+ (plugins call the store directly, using owner_of)
                                                v
                    +-------------------- cache.cpp ----------------------+
                    | stripes[64]  ->  mutex  ->  items / orders / games / |
                    |                  accounts / players / node / expiries|
                    +--------------+------------------------+-------------+
                                   | (no lock held)         | cache_changed
                                   v                        v
                          Kura store, bucket "cache"   rooms::watch
 main.cpp: open() at start, run() on a thread of its own (sweep, objects that were thrown away, compact).
 usage/accounts.cpp: disk_bytes(), make_room().  loops/loops.cpp: shrink_account().  network/homes.cpp, games/routes.cpp: drop_game().  players/players.cpp: drop_player().
```

`cache.cpp` knows nothing about HTTP. `routes.cpp` knows nothing about the tables; it only calls the public functions.

## Main data flows

Client write (`cache.set`):

```
client -> http_call: JSON object + content type ok? game key ok (players::request_access)? gate (players::check_gate)?
       -> client_call: session_player: Missing 401 / Expired 401 / Active
       -> run_call: valid_key, shared?, options, storable value, size <= 12 KB, meter write
       -> owner_of: one SQL query (account, plan, cloud-save bytes), disk room and game limit for Disk
       -> cache::set: stripe lock
            only_new and key exists? -> Exists (409)
            store_value:
              Disk: write new Kura object FIRST (no lock)
              Disk: shrink_account, shrink_game (a limit that got smaller)
              mutex: find old, fit_player, fit_game + fit_disk for Disk, fit_memory for both
                     no room -> Full (403), queue the new object for delete
                     else update item, counters, expiry
              unlock; forget(objects) deletes old objects from Kura
            Done -> rooms::watch::cache_changed
       <- {"entry": {key, value, tier, expiresAt}}
```

Read (`cache.get`): under `mutex` find (drops an expired key), `touch`. Memory returns at once. Disk: copy the object name, unlock, read the object from Kura. A miss is 404 `key_not_found`.

Sweep: the thread of `run()` calls `sweep()` every 5 seconds; it takes every key that ran out from the front of `expiries`, throws their objects away and forgets accounts that keep nothing anymore. The Kura store is compacted every ten minutes, and after 30 seconds when the disk took no value or holds far more dead bytes than values.

Many keys at once (`drop_game`, `drop_player`, `shrink_account`, `shrink_game`, `make_room`, the sweep): `take_out` unlinks 500 keys (`kAtOnce`), gives the lock up, and goes on while there are more. The names of the objects go into `garbage`, the thread of `run()` deletes them.

Make room for cloud saves: `usage/accounts.cpp` calls `make_room(account, bytes)`: oldest disk keys of the account go first ("cloud saves come before the cache").

## State and where it lives

| State | Where | Survives restart |
|---|---|---|
| items (keys on disk too, all but their value), recency lists, expiry map, per account/game/node counters | memory, globals in `cache.cpp`, under `mutex` | no |
| memory-tier values | `Item::value` in memory | no |
| disk-tier values | Kura bucket `cache` at `config.cache_path` (default `<source>/cache`), one object per write (`o<counter>`) | no: `open` removes the files of the store at start |
| game's own disk limit `maxDisk` | database, module settings `cache` (`games::set_module_settings`) | yes |
| plan limits `cache_memory`, `cache_disk`, cloud-save bytes | database (plan, users, games) | yes |

## Threads and locks

- Callers are many: HTTP worker threads, the plugin VM, the ticker thread and the thread of `run()`. Panel routes run as `RouteMode::Blocking` because they use the database.
- Two levels: one of 64 stripe mutexes (by hash of the key id) held for a whole write of that key (this makes `only_new` and `increment` atomic), then the global `mutex` for the tables.
- Order: stripe first, then `mutex`. Never the reverse.
- The global `mutex` is never held while Kura works. Disk objects are written before the lock and deleted after it (`unlink` only collects names in a vector; `forget` deletes up to 8 of them, more go to the thread of `run()` through `throw_away`). Kura calls block the calling thread with `wait_for` on a `thread_loop`.
- `cache_changed` is called after `mutex` is released but while the key's stripe is still held (in `set`, `increment` and `remove`).
- `garbage_mutex` guards the names of objects that wait for their delete. It is never taken while `mutex` is held.
- Each account, game and player has its own order of keys (`Orders`, `players`), so the oldest key of one of them is found at once, however many keys the others hold.
- Each disk write gets a fresh object name, so a late delete can never hit a newer value, and an open reader stays valid when a newer write replaces the object.

## How it fails and recovers

- Kura cannot open or the bucket cannot be made: `open` throws `std::runtime_error`, startup fails.
- Disk write fails: `Result::Failed`, HTTP 503 `cache_unavailable`.
- No room even after eviction: `Result::Full`, HTTP 403 `cache_full`; the new object is deleted.
- The accounts here use more of their parts together than `ANSEKAI_CACHE_MEMORY`: every part is smaller by as much while the memory is full. What a plan gives and nobody uses doesn't count. `keeps_promises` says so and the admins get an alert.
- Object delete fails: logged only; garbage stays until the next start, when `open` removes the files of the old store. That takes the same moment for a small cache and a big one. The key is already gone from the tables.
- Disk object missing at read time: read returns a miss.
- Crash or restart: all keys are lost on purpose.
- Increment on a non-number or a non-finite sum: `NotANumber`, 409.

## Security boundaries

- The client is trusted for nothing: key names pass `data::valid_key`, values pass `data::storable`, value text at most `kMaxValueSize` (12 KB), TTL 0..`kMaxTtlSeconds` (30 days), `by` must be a finite number.
- Identity comes from the game key (`players::request_access`) plus the player session token, not from the body. A call to a player key only touches that player's keys.
- Shared (game-wide) keys: clients may read, only server code (plugins) writes; clients get 403 `read_only_key`.
- Panel routes need a signed-in user who owns the game (404 `game_not_found` otherwise); `maxDisk` must be between 0 and the plan's `cache_disk`.
- Key ids join game, player and name with a zero character, which cannot appear in them, so ids cannot collide.
- Limits: a key counts with what it really takes, `kEntryOverhead` (440 bytes) and its name and value in memory. A key on disk counts there and with `kIndexOverhead` (580 bytes) and its name in memory. One player has 1000 keys in a game (`kMaxPlayerKeys`). The memory guarantee keeps one account from evicting another account that is inside its part.

## Performance limits

- One global `mutex` for all tables; the work under it is small (no disk) and at most 500 keys when many go, also in a sweep.
- Disk reads and writes block the calling thread until Kura answers.
- 64 stripes: unrelated keys may share a stripe and wait for each other.
- Memory eviction asks each account for its oldest key and takes the one used the longest ago of those above their part. It costs one look per account, not per key.
- `increment` always asks `owner_of` with `Tier::Disk`, so it does the extra disk-room computation even for memory keys.

## How it is tested

- [`backend/tests/cache_test.cpp`](../../tests/cache_test.cpp): a smaller limit takes the oldest keys of one game only, `make_room`, `drop_game` and `drop_player`, that keys on disk count in memory, that a player has a limit of its own, that a smaller plan drops the oldest keys, that an account keeps its part of a full memory and that all of them share it when the plans give more than there is.
- End to end, in `backend/tests/e2e/`: `storage.py` ("Files and the cache": routes, limits, panel settings, socket `cache.set`, plugin `ansekai.cache.*`), `billing.py` (cache calls blocked and allowed with credit), `latency.py` and `soak.py` / `network.py` (plugin and route calls using the cache).

## How to add / change

1. New client method: add a line in `add_routes` (`routes.cpp`), a branch in `run_call` (reads before the shared-key write block), a store function in `cache.hpp` / `cache.cpp` if needed; check `players/routes.cpp`, which calls `client_call` for the other transports.
2. Change a limit: edit `kMaxValueSize`, `kMaxTtlSeconds` or `kMaxPlayerKeys` in `cache.hpp`. Keep `kMaxValueSize` under the request size limit. `kEntryOverhead` and `kIndexOverhead` are measured: when `Item` or the index of Kura changes, measure again.
3. New write option: add a field to `Write`, parse it in `read_write`, use it in `set` or `increment`.
4. New result: add it to `Result`, return it, map it in `result_answer`, and check `check_cache` in `plugins/vm.cpp`.
5. Change eviction: edit `oldest_lent`, `fit_memory`, `fit_disk`, `fit_game`; keep "never evict `keep`" and keep it under `mutex`.
6. Any new code that unlinks items must call `forget(objects)` or `throw_away(objects)` after unlocking, and must never call Kura while holding `mutex`. Code that removes many keys goes through `take_out`.
