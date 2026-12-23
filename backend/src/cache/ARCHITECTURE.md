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
                    | stripes[64]  ->  mutex  ->  items / memory_order /   |
                    |                  accounts / games / node / expiries  |
                    +--------------+------------------------+-------------+
                                   | (no lock held)         | cache_changed
                                   v                        v
                          Kura store, bucket "cache"   rooms::watch
 main.cpp: open() at start, sweep() from the ticker.
 usage/accounts.cpp: disk_bytes(), make_room().  network/homes.cpp, games/routes.cpp: drop_game().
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
              mutex: find old, fit_memory | fit_game + fit_disk
                     no room -> Full (403), queue the new object for delete
                     else update item, counters, expiry
              unlock; forget(objects) deletes old objects from Kura
            Done -> rooms::watch::cache_changed
       <- {"entry": {key, value, tier, expiresAt}}
```

Read (`cache.get`): under `mutex` find (drops an expired key), `touch`. Memory returns at once. Disk: copy the object name, unlock, read the object from Kura. A miss is 404 `key_not_found`.

Sweep: the ticker calls `sweep()`; it takes up to `kSweepBatch` (10000) expired items from the front of `expiries`, deletes their objects, and every `kCompactEvery` (120) calls compacts the Kura store.

Make room for cloud saves: `usage/accounts.cpp` calls `make_room(account, bytes)`: oldest disk keys of the account go first ("cloud saves come before the cache").

## State and where it lives

| State | Where | Survives restart |
|---|---|---|
| items, recency lists, expiry map, per account/game/node counters | memory, globals in `cache.cpp`, under `mutex` | no |
| memory-tier values | `Item::value` in memory | no |
| disk-tier values | Kura bucket `cache` at `config.cache_path` (default `<source>/cache`), one object per write (`o<counter>`) | no: `open` removes the files of the store at start |
| game's own disk limit `maxDisk` | database, module settings `cache` (`games::set_module_settings`) | yes |
| plan limits `cache_memory`, `cache_disk`, cloud-save bytes | database (plan, users, games) | yes |

## Threads and locks

- Callers are many: HTTP worker threads, the plugin VM, the ticker thread. Panel routes run as `RouteMode::Blocking` because they use the database.
- Two levels: one of 64 stripe mutexes (by hash of the key id) held for a whole write of that key (this makes `only_new` and `increment` atomic), then the global `mutex` for the tables.
- Order: stripe first, then `mutex`. Never the reverse.
- The global `mutex` is never held while Kura works. Disk objects are written before the lock and deleted after it (`unlink` only collects names in a vector; `forget` deletes them). Kura calls block the calling thread with `wait_for` on a `thread_loop`.
- `cache_changed` is called after `mutex` is released but while the key's stripe is still held (in `set`, `increment` and `remove`).
- `sweep` keeps a static counter used only by the ticker thread.
- Each disk write gets a fresh object name, so a late delete can never hit a newer value, and an open reader stays valid when a newer write replaces the object.

## How it fails and recovers

- Kura cannot open or the bucket cannot be made: `open` throws `std::runtime_error`, startup fails.
- Disk write fails: `Result::Failed`, HTTP 503 `cache_unavailable`.
- No room even after eviction: `Result::Full`, HTTP 403 `cache_full`; the new object is deleted.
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
- Limits: `kEntryOverhead` (96 bytes) is added to every key so many tiny keys cannot cheat; the memory guarantee keeps one account from evicting another account that is inside its part.

## Performance limits

- One global `mutex` for all tables; the work under it is small (no disk). Sweep removes at most 10000 keys per tick.
- Disk reads and writes block the calling thread until Kura answers.
- 64 stripes: unrelated keys may share a stripe and wait for each other.
- Memory eviction walks `memory_order` from the oldest and may skip many items of safe accounts (unclear: worst-case cost is not measured in the code).
- `increment` always asks `owner_of` with `Tier::Disk`, so it does the extra disk-room computation even for memory keys.

## How it is tested

- No C++ unit test file covers the cache (no cache test in `backend/tests/*_test.cpp`).
- End to end, in `backend/tests/e2e/`: `storage.py` ("Files and the cache": routes, limits, panel settings, socket `cache.set`, plugin `ansekai.cache.*`), `billing.py` (cache calls blocked and allowed with credit), `latency.py` and `soak.py` / `network.py` (plugin and route calls using the cache).

## How to add / change

1. New client method: add a line in `add_routes` (`routes.cpp`), a branch in `run_call` (reads before the shared-key write block), a store function in `cache.hpp` / `cache.cpp` if needed; check `players/routes.cpp`, which calls `client_call` for the other transports.
2. Change a limit: edit `kMaxValueSize`, `kMaxTtlSeconds` or `kEntryOverhead` in `cache.hpp`. Keep `kMaxValueSize` under the request size limit.
3. New write option: add a field to `Write`, parse it in `read_write`, use it in `set` or `increment`.
4. New result: add it to `Result`, return it, map it in `result_answer`, and check `check_cache` in `plugins/vm.cpp`.
5. Change eviction: edit `fit_memory`, `fit_disk`, `fit_game`; keep "never evict `keep`" and keep it under `mutex`.
6. Any new code that unlinks items must call `forget(objects)` after unlocking, and must never call Kura while holding `mutex`.
