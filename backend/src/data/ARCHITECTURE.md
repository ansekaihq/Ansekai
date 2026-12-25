# Architecture of `data` (player data and leases)

This module keeps small JSON values per player ("cloud saves") in PostgreSQL, serves them over HTTP to game clients and to the panel, and lets another server (a node) borrow one player's data while that player is in a room there. Read the detailed per-function guide in `guide/en/backend-data/part-1.md` and the index in `guide/en/backend-data/README.md`.

Words: **home** = the main server of a game, owner of the database. **node / member** = another fleet server running rooms. **room** = live match. **lease** = loan of one player's data to a node. **module** = feature switch of a game ("data"). **panel** = admin web UI. **plugin** = server-side Luau game code.

## 1. The parts and how they talk

```
                 +--------------------+
 client link --->|  routes.cpp        |---- client_call / run_call ---+
 (HTTP, others)  |  (HTTP + panel)    |                              |
 panel --------->|                    |---- panel_* -----------------+
                 +--------------------+                              v
 plugins, loops,                                          +--------------------+
 cache, realtime, rooms ---------------------------------|  data.cpp          |--> PostgreSQL
                                                          |  (SQL, rules,      |    player_data
                                                          |   key/value checks)|    game_modules.settings
                                                          +---------+----------+
                                                       before_access|forward   ^ set_entry/delete_entry
                                                                    v          | (from write_changes)
 rooms/network.cpp  ---- grant / renew / write_changes -->  +--------------------+
 (node asks the home)                                       |  leases.cpp        |--> PostgreSQL data_leases
                                                            |  (mutex + maps)    |--> rooms::remote_data::call
                                                            +--------------------+    (HTTP to the node)
```

- `data.cpp` is the only place with SQL for `player_data`. Everyone else goes through `get_entry`, `list_entries`, `set_entry`, `delete_entry`, `increment_entry`.
- `routes.cpp` turns HTTP into those calls and turns `Write` results into HTTP errors.
- `leases.cpp` sits beside `data.cpp`. `data.cpp` asks it before each access (`before_access`, `forward`). The lease code writes back through `set_entry` and `delete_entry` under a `WritingChanges` guard, so it does not ask itself.
- Other modules use `data.hpp` limits and checks (`kMaxValueSize`, `valid_key`, `storable`) for their own names and small JSON.

## 2. Main data flows

### 2.1 Client write, no lease

```
client --POST /api/data/set--> http_call
  -> players::request_access (API key + "data" module on)  -> 401 invalid_key
  -> check_gate
  -> client_call -> players::session_player (player token)  -> 401 not_signed_in / token_expired
  -> run_call: parse_rules, own?, valid_key, Access check, storable, size <= kMaxValueSize
  -> set_entry
       leases::forward(...)            nullopt (no lease)
       leases::before_access(write)    nothing to do
       Transaction
         take_place      (line_up: numbers of the game, player; counts keys)
         saved_size      (old size)
         INSERT / UPSERT / UPDATE ... WHERE version = N  RETURNING
         usage::fits_plan(old, new)    false -> return StorageFull, no commit = rollback
       commit
       rooms::watch::data_changed
  -> write_answer: 200 {"entry"} or 409/403
```

### 2.2 Lease lifecycle

```
node B (room starts)  --> rooms/network.cpp --> leases::grant
     grant: check player in game; skip if home took it < 1 s ago (kept);
            if another node holds it: before_access(write) first;
            Transaction + lock player row; new token; read all entries;
            INSERT data_leases; keep Lease in memory; commit; return {token, entries, space}
            the same run of the node again while its lease holds: the same token, longer, with seq = newest number written;
            a node that started again: a new token, the old lease is sealed
node B, every few seconds --> leases::renew(keep, release)   (+30 s each in one statement, one that ran out goes on too)
node B, its changes       --> leases::write_changes: per change check token, member, game;
                              write_change: player row and numbers of the game both free?  -> look at the lease again,
                                            seq > last seq -> set_entry/delete_entry (WritingChanges), commit
                                            lease taken back -> only a key the home left alone since then still takes it
                                            not free -> hold nothing, 5 ms, again in line for the numbers; after 5 s 503, the trip comes again
                              tokens that take nothing anymore go back as `gone`, the node drops those copies
```

### 2.3 Home touches data that a node holds

```
home write ------> forward() --HTTP /api/network/data/apply--> node B
                      answer: used as the result (forwarded_write)
                      no answer (status 0): seal lease, node's last changes lost; a plain set or delete the home writes itself,
                      an increment or one with a version that may have arrived ends with AnswerLost (504 connection_lost)
home write in a transaction, or any lease problem
          ------> before_access(): HTTP /api/network/data/take (release=true) --> node B
                      node B sends its changes on another thread; home writes them; answers
                      lock the player row (in a transaction), then seal the lease
                      (tokens in `sealed` for 120 s, player in `kept` for 1 s)
home plain read  -> nothing special: reads what the home has
```

### 2.4 Panel

```
owner --> /api/game/data* --> signed-in user -> games::find_game (owner) -> player in game
      -> set_entry / delete_entry / list_entries   (access rules ignored)
      /api/game/data/rules -> games::set_module_settings("data", {defaultAccess, keys})
```

## 3. State and where it lives

| State | Where | Notes |
|---|---|---|
| Player values | table `player_data` (migration `012_player_data.sql`) | one row per game, player, key; `version` starts at 1 |
| Access rules | `game_modules.settings` JSON of module `"data"` | read on every request by `parse_rules`, no cache |
| Storage usage | database trigger `count_player_data` (migration `014_storage_usage.sql`) | `saved_size` counts the same way |
| Leases, durable | table `data_leases` (migration `084_data_leases.sql`) | survive a home restart, loaded by `leases::load` before the first port opens |
| Leases, live | memory in `leases.cpp`: `active`, `by_token`, `sealed`, `kept`, counters | one `std::mutex` |
| Per-thread flags | thread-locals `writing_changes`, `caller` | set by `WritingChanges`, `set_caller` |
| Files | none | |

The in-memory `written` numbers of a lease (last change number per key) are not saved. Above 1000 keys the ones nobody asked about for two minutes are forgotten. After `load` it is empty; the node goes on counting, so nothing it sends looks old.

## 4. Threads and locks

- Each request thread uses its own database connection (`db::thread_connection()`). Panel routes are `RouteMode::Blocking`.
- Database lock: `line_up` locks the numbers of the game (`game_storage`) and then the player row, every writer of player data calls it first and always in this order, so two transactions of a game never wait for each other. Uploads and the deletes of files and players keep the same order. It says whether the player is still there: a write for one that was deleted a moment ago gives `player_not_found`. Two writes for one player run one after another. `grant` locks only the player row.
- `write_change` holds nothing while it waits: a run of the home that holds the numbers of the game may be about to take this player. It stands in line for the numbers first and takes the player only when the row is free, else it lets both go and tries again.
- Memory lock: one `std::mutex` in `leases.cpp`. Rules: nothing under it asks the database, every write of player data of every game waits for it. `seal` is called with it held, the marks are read before and the rows deleted after (`end_leases`). `before_access` and `forward` must make their network call with it released, because the node answers on another thread and may call back into the home.
- `grant` waits for the row lock, so home code that read and is about to write in the same transaction (`line_up`) is not overtaken by a node.
- Network waits are at most `kMemberWait` (2 s) and block the calling thread. A member that gossip knows as dead isn't asked. One that left a question without an answer isn't asked for the data of players another member wants for `kSilentFor` (3 s): a trip that wants many of them would wait for each.

## 5. How it fails and recovers

- Node does not answer on take: the home warns on `std::cerr`, counts `taken_without_answer`, seals the lease and goes on. The node's last unsent changes are lost. `report()` alerts through `site::alerts::tell`.
- Node does not answer on forward (`status == 0`): same. When the write may have arrived there, what the node did may be saved already, so only a write that is the same twice is done again here: a plain set or delete. An increment, or a write with a version, throws `http::AnswerLost`: clients get `connection_lost`, code gets an error, and nobody counts it twice.
- Other forward error or no `"answer"`: returns nullopt, the lease stays, `before_access` then takes it back.
- Lease runs out (30 s without `renew`), because a server or the network was away: the node goes on with its rooms, and the lease still takes its changes and can be renewed until somebody else needs the data, for an hour at most (`kStaleLife`). The home then asks the node like for any other lease.
- Late changes of a lease that was taken back: the home wrote after them, so they are left out. They are in the failed list, which goes to the log of the room, and count for an alert; one the home had written before is known and isn't told. Each is told once, however often its trip comes. A failure that may pass (`DatabaseError::passes`) is none of these: the trip ends with 503 and comes again. The node hears of the token in `gone`. Only a change that had to wait here while the home took the data, on a key the home left alone, is still written.
- Home restart: `load` restores the leases, also those that ran out meanwhile, so the home does not write over data a room still holds and the rooms lose nothing.
- Node restart: while the old lease holds it gets the same one again with the newest change number (`seq`) and counts on from there. After that it gets a new one.
- Plan full or too many keys: the transaction is not committed, so nothing is written. `StorageFull` or `TooManyKeys` goes to the caller.
- A change that can't be written now (rows in use, a deadlock, the database away) is tried again or comes again with the next trip, its number counts only once it is written. A change that is refused is told in the log.
- `forwarded_write` maps unknown node errors to `TooManyKeys`.
- Database outage: covered by the e2e fault test (`faults.test_database_outage`), exact data-route behavior (unclear: not read here).

## 6. Security boundaries

- Clients are trusted with nothing. The game API key and the `data` module switch (`players::request_access`), then the player token (`session_player`), then the per-key `Access` rules, then key name, value shape and size checks.
- A private key of another player gives 404, not 403, so existence is not revealed.
- `Server` keys cannot be written by clients; plugins and the panel can.
- The panel is trusted only after the user is signed in and owns the game (`games::find_game`) and the player belongs to that game.
- Lease side: a node can only change data under a token it was given for that game. `write_changes` checks token, member, game id, that the lease is open or the home left the key alone since it took the data back, change order, and that the key and the value are ones the game could keep. `grant` checks the player id and that the player is in the game. Whether the network call itself is signed is handled in the `network` module (not here).
- `storable` stops `\0` and deep nesting that PostgreSQL or the stack cannot take. `valid_key` limits characters.
- All SQL uses parameters (`$1`...). The only string glue is the fixed column list macro.

## 7. Performance limits

- One value up to 12 KB text, 100 keys per player, key up to 128 characters.
- A write takes a row lock on the player: writes for one player are serialized, different players run in parallel.
- Reads are one query. Plain reads never wait for a node.
- `increment_entry` is one SQL statement, no read-modify-write loop.
- `grant` also reads all entries (up to 100 values) and computes `space` with account totals.
- Many leases end and are renewed together: one query for the marks, one for the rows, a thousand at a time.
- `parse_rules` parses JSON on every request.

## 8. How it is tested

- `backend/tests/e2e/players.py`: `test_player_data` (set, get, list, increment, versions, access rules, limits, panel). Registered as a Step in `tests/e2e/__main__.py`.
- `backend/tests/e2e/network.py`: `test_room_network` covers lease rows in `data_leases`, a node holding the data, taking it back, and the account space the node gets.
- `backend/tests/e2e/server_code.py`: plugins reading and writing data; a client cannot write a server-controlled value.
- `backend/tests/e2e/connections.py`, `stress.py`, `usage.py`: the data routes through other link types, under load, and storage usage.
- There is no C++ unit test file for this module in `backend/tests` (unit tests exist for other modules, for example `realtime_test.cpp` tests its own `parse_rules`).
- Run through CTest target `e2e` (see `backend/tests/CMakeLists.txt`).

## 9. How to add or change

1. **New client operation (for example `data.append`)**: add the SQL function in `data.cpp` and declare it in `data.hpp` (copy `increment_entry`: forward, `before_access(true)`, `Transaction`, `take_place`, `fits_plan`, commit, `watch::data_changed`). Add a branch in `run_call` and a route line in `add_routes`. If a node can hold the data, add the same name on the node side of `/api/network/data/apply` (`rooms/network.cpp` and `rooms::remote_data::apply`) and handle it in `forwarded_write`.
2. **New access level**: add it to `Access`, then `access_from`, `known_access`, `access_name`, then decide read and write in `run_call`. Teach the panel UI.
3. **Change a limit**: `kMaxValueSize`, `kMaxKeysPerPlayer` in `data.hpp`; `kMaxKeySize`, `kMaxValueDepth` in `data.cpp`; `kMaxRules` in `routes.cpp`. Keep `kMaxValueSize` below the request size (16 KB); other modules use it.
4. **Change lease timings**: constants at the top of `leases.cpp`. The node must renew more often than `kLeaseLife` (`rooms/remote_data.cpp`).
5. **New panel route**: a function in the anonymous namespace of `routes.cpp` (use `panel_call` for body-based calls), registered with `RouteMode::Blocking` in `add_routes`.
6. **Schema change**: never edit an old migration (`012`, `014`, `084`); add the next number.
7. Always add a line to `CHANGELOG.md` under Unreleased, and an e2e check.
