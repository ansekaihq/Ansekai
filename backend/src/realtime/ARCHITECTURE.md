# Realtime: architecture

The realtime module is a per-game tree database (JSON values at paths like `config/version`) plus a live push of changes to clients that subscribed. Ansekai is the game backend. Tsunagi is its io_uring network engine. A "channel" is one live client connection. A "plugin" is server-side Luau code of a game. A "room" is a live match. A "loop" is a scheduled job. "main" is the server that holds the database.

Details of every function are in `guide/en/backend-realtime/part-1.md`. The index is `guide/en/backend-realtime/README.md`.

## The parts and how they talk

| Part | Files | Job |
|---|---|---|
| Hub | `include/ansekai/realtime/hub.hpp`, `hub.cpp` | memory registry of channels per game and path; delivers text |
| Store | `include/ansekai/realtime/realtime.hpp`, `realtime.cpp` | PostgreSQL reads and writes, path and rules logic, revisions, sync |
| Routes | `include/ansekai/realtime/routes.hpp`, `routes.cpp` | HTTP routes, `client_call`, `server_call`, paging, sealed cursors, `HeldChanges` |

```
 transports (http/server.cpp WebSocket, link/server.cpp, webtransport/server.cpp)
      | hub().channel(game_id, push)       -> shared_ptr<Channel> kept per connection
      v
 players::socket_message / add_client_route
      v
 client_call --> parse_rules, session_player --> open_call | live_call
                                                    |             |
                                                    v             v
                                    write_value/remove_value   Channel::subscribe
                                           |                   read_page
                                       set_node / delete_node  (store, SQL)
                                           |
                                        announce  -- queue if HeldChanges else run:
                                           usage meter, rooms::watch::changed,
                                           hub().publish --> Channel::push_ --> transport worker
```

The Hub never touches the database. The Store never touches the Hub. Only `routes.cpp` connects them, in `announce`.

## Main data flows

Write by a client:

```
client set {path,value,version?}
  open_call: access of path must be Shared (else 403 read_only_path)
  write_value: data::storable, size <= 4096, set_node
     set_node: BEGIN; lock_game (game_storage, then realtime_games); version check;
               node limit 10000; next_revision (+ realtime_changes row, trim to 1000);
               upsert realtime_nodes; usage::fits_plan; COMMIT   (any early return = rollback)
  announce -> publish(reader_of(access_of(path)))
```

Subscribe and catch up:

```
subscribe {path}: set_player(signed_in); channel.subscribe(path) FIRST;
                  revision = current_revision; read_page -> reply
write on path or below -> publish -> channel push_
reconnect: sync {since} -> missed_changes -> changes, or reset:true
```

Subscribing before reading means a write in between is heard twice, never lost.

Delivery in `Hub::publish`: collects channels listening to the empty path, every parent prefix and the path itself (one channel only once, keyed by id), under the mutex; then calls `push_` outside the mutex.

Held changes (transactions in rooms, loops, plugins):

```
HeldChanges changes;   // this thread now queues announcements
... write_value ... (DB writes, announce is queued)
transaction.commit();
changes.release();     // queued announcements run now
// on error: destructor drops the queue, nobody hears an uncommitted change
```

## State and where it lives

| State | Where | Notes |
|---|---|---|
| Values | table `realtime_nodes` (game_id, path COLLATE "C", value jsonb, version, updated_at) | migration `backend/migrations/013_realtime.sql` |
| Revision and node count | table `realtime_games` | the row is also the write lock |
| Recent changes | table `realtime_changes` | last 1000 per game, for sync |
| Rules | module settings JSON of the game (`defaultAccess`, `paths`), via `games::set_module_settings` | parsed on every call by `parse_rules` |
| Listeners | `Hub::games_` (game -> path -> id -> `weak_ptr<Channel>`) | memory only, lost on restart; clients resubscribe and sync |
| Connection counts | `Hub::open_`, `Hub::by_game_` | memory |
| Held queue | thread-local `t_held_changes` in `routes.cpp` | per thread |
| Files | none | |

## Threads and locks

- `Hub::mutex_` guards `games_`, `next_id_` and each channel's `paths_`. `Hub::count_mutex_` guards `by_game_` (separate lock). `Hub::open_` is atomic. `Channel::player_until_` is atomic.
- `push_` is never called while the hub mutex is held (a dying channel locks the mutex in its destructor). The hub holds only weak pointers, so it does not keep dead connections alive. The push callbacks post work to the transport worker loop (for example `worker.loop.post` in `http/server.cpp`), so `push_` can be called from any thread.
- Database: every write goes through `lock_game` (`FOR UPDATE` on the counters of the game and then on its row, the order of every write of its data), so writes of one game are serialized and revisions never skip. Different games do not block each other.
- `HeldChanges` is thread-local. Nesting two on one thread is not supported (the constructor clears the queue, the inner destructor stops the outer hold).

## How it fails and recovers

- Early return in `set_node` and `delete_node` (conflict, too many paths, storage full, nothing deleted) means no commit, so the `Transaction` rolls back.
- Server restart: listeners vanish. Clients reconnect and call `sync {since}`; they get changes or `reset: true`.
- Client too old (first missed change trimmed, or more than 200 changes): `reset: true`. Client revision higher than the server's (game started again): also `reset`.
- A subscribe racing a write: duplicate delivery, no loss.
- If a transaction fails, `HeldChanges` drops its queue. If code forgets `release()`, notifications are silently lost.
- Revoked token: channel keeps hearing `Players` changes for up to 60 s (`kPlayerGrace`).

## Security boundaries

- Game client calls need a game key (`players::request_access`, else 401 `invalid_key`) and pass `players::check_gate`. HTTP bodies must be JSON objects.
- Per path `Access`: `Server` paths look absent to clients (404) and are never published to them; `Players` need a valid token; writes need `Shared`. Rules are parsed with no exceptions; unknown names become `Public`, so a typo opens a path (the panel rule save rejects unknown names).
- Panel routes need a signed-in panel user and an owned game (`games::find_game`). The panel and plugins (`server_call`) ignore access rules.
- Input checks: `valid_path`, value through `data::storable`, size 4096, rules max 200, limits on page size.
- Sealed cursors: when a page stops on a path the player cannot read, the cursor is AES-256-GCM encrypted with a key from HMAC-SHA256 over the game's token secret, bound to game and prefix. It starts with `~` (never valid in a path). Rotating the secret kills old cursors.
- Plan storage: `usage::fits_plan` stops writes when cloud saves are full (403 `storage_full`).
- `rooms::watch::changed` hears every change including `Server` paths (server-side only). If the module is not open to clients (`sdk_access` false), nothing is published to the hub.

## Performance limits

32 subscribed paths per channel; 10000 nodes per game; 4096 bytes per value; path 256 chars, depth under 16; sync remembers 1000 changes and gives up beyond 200 missed; page default 100, max 200, scans at most 2000 paths in batches of 200; panel children max 200 (with one extra query each, `list_children`); delete-tree removes 200 nodes per call. One writer per game at a time (row lock). `publish` cost is the number of parent prefixes plus the listeners found. Usage meters count written bytes and read bytes (size times listeners reached).

## How it is tested

- `backend/tests/realtime_test.cpp` (unit, registered in `backend/tests/CMakeLists.txt`): `test_paths` (`valid_path`), `test_rules` (`parse_rules`, `access_of`), `test_frames` (WebSocket frame reading, not the realtime code itself), `test_hub` (publish, parents, readers, other games), `test_hub_threads` (threads on the `Hub`, watched by the sanitizers).
- `backend/tests/e2e/realtime.py`: `test_realtime` runs the HTTP and socket routes against a real server and database.
- Other e2e files that touch it: `usage.py`, `kumi.py`, `soak.py`, `latency.py`, `webtransport_browser.cjs`. See `backend/tests/ARCHITECTURE.md`.

## How to add or change

1. New access level: `Access` in `realtime.hpp`; `access_from`, `known_access`, `reader_of` in `realtime.cpp`; `access_name`, `can_read`, the Shared check in `open_call` in `routes.cpp`; the panel UI.
2. New client method (for example `realtime.count`): add a branch in `open_call` (or `live_call` plus its name in the `live` test in `client_call`), a route line in `add_routes`, a store function declared in `realtime.hpp`, and decide whether `client_call` meters it.
3. Change limits: edit the constants (`kMaxValueSize`, `kMaxPaths`, ...). Check the plan meter and SDK docs. Never edit an old migration; add a new numbered one for table changes.
4. Notify from new transactional code: `realtime::HeldChanges changes;` before the writes, then `transaction.commit()`, then `changes.release()`. Use `after_commit` for your own side effects, and `after_told` for what the thread has to wait for.
5. New transport with live connections: `hub().channel(game_id, push)`, keep the `shared_ptr` for the connection's life, pass it to `client_call`.
6. Always add a CHANGELOG line under Unreleased in each touched repo.

Known sharp edge: `server_call` treats any method that is not `realtime.get`, `realtime.list` or `realtime.set` as a delete; pass only the four known names.
