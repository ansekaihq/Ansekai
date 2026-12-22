# backend-realtime: module index

## What this module is

Ansekai is a backend for games. A game developer makes a game in the panel (the admin website), switches on "modules" (feature switches), and the game talks to the server through an SDK. Tsunagi is the io_uring network engine that serves the connections. Kura is the object store (this module does not use it).

The **realtime** module is a small tree database for one game. Values (JSON text) live at paths such as `config/version` or `lobby/news`. A client can read a value, write it (if the rules allow), list a branch, and **subscribe** to a path. After subscribing, the client hears every change at once, over a live connection (WebSocket, WebTransport or "link").

Three layers:

1. **Hub**: memory only. Knows which live connections ("channels") listen to which path. Pushes text to them.
2. **Store**: PostgreSQL. Tables `realtime_games`, `realtime_nodes`, `realtime_changes`. Reads, writes, deletes, "what did I miss since revision N", path validation, access rules.
3. **Routes**: HTTP routes for game clients (`/api/realtime/...`) and for the panel (`/api/game/realtime...`), the shared `client_call` that sockets use too, `server_call` for plugins (Luau code that runs on the server), and `HeldChanges`, a tool that delays "tell the listeners" until a database transaction has committed.

## Where it sits

```
 game client (SDK)           panel (owner)             plugin / loop / room code
   |  HTTP POST               |  HTTP, cookie            |  in-process
   |  socket / link message   |                          |
   v                          v                          v
 players::add_client_route   realtime::add_routes     realtime::server_call
 players::socket_message       (panel routes)            HeldChanges, after_commit
   |                          |                          |
   +--------> realtime::client_call / write_value / remove_value <---+
                       |                         |
                  store (realtime.cpp)       announce -> hub().publish
                  PostgreSQL                  -> Channel push_ -> transport worker
```

Who calls it (checked by grep): `src/main.cpp` (`add_routes`), `src/players/routes.cpp` (`client_call`), `src/plugins/vm.cpp` (`server_call`), `src/http/server.cpp`, `src/link/server.cpp`, `src/webtransport/server.cpp` (create channels with `hub().channel`), `src/rooms/*`, `src/loops/loops.cpp`, `src/plugins/routes.cpp` (`HeldChanges`), `src/rooms/watch.cpp` (`after_commit`), `src/metrics/metrics.cpp` and `src/site/numbers.cpp` (connection counts).

What it calls: PostgreSQL through `db::Database`, `players::session_player` and `players::request_access` (who is the caller), `games::find_game` and `games::set_module_settings`, `usage::fits_plan` (plan storage) and the usage meters, `data::storable` (value check), `rooms::watch::changed`, and OpenSSL (HMAC and AES-GCM for sealed cursors).

## Files and where to read

| File | What it holds | Read in part-1 |
|---|---|---|
| `backend/include/ansekai/realtime/hub.hpp` | `Reader`, `Channel`, `Hub`, `hub()` | [hub.hpp](part-1.md#backendincludeansekairealtimehubhpp--header-of-the-listener-registry) |
| `backend/include/ansekai/realtime/realtime.hpp` | `Access`, `Rules`, `Node`, `Child`, `Change`, `Missed`, `Write`, store function declarations | [realtime.hpp](part-1.md#backendincludeansekairealtimerealtimehpp--header-of-the-store) |
| `backend/include/ansekai/realtime/routes.hpp` | `HeldChanges`, `after_commit`, `add_routes`, `client_call`, `server_call` | [routes.hpp](part-1.md#backendincludeansekairealtimerouteshpp--header-of-the-routes) |
| `backend/src/realtime/hub.cpp` | channel and hub logic, subscribe, publish, counters | [hub.cpp](part-1.md#backendsrcrealtimehubcpp--implementation-of-the-hub) |
| `backend/src/realtime/realtime.cpp` | SQL store, path rules, revisions, sync | [realtime.cpp](part-1.md#backendsrcrealtimerealtimecpp--implementation-of-the-store) |
| `backend/src/realtime/routes.cpp` | routes, `client_call`, `server_call`, sealed cursors, paging, held changes | [routes.cpp](part-1.md#backendsrcrealtimeroutescpp--routes-calls-and-the-held-changes-tool) |
| `backend/migrations/013_realtime.sql` | the three tables | [limits and tables](part-1.md#settings-constants-and-limits) |
| `backend/tests/realtime_test.cpp`, `backend/tests/e2e/realtime.py` | tests | [ARCHITECTURE: testing](../../../backend/src/realtime/ARCHITECTURE.md#how-it-is-tested) |

Also in part-1: [how it works from start to finish](part-1.md#how-it-works-from-start-to-finish), [things that bite](part-1.md#things-that-bite), [how to change it](part-1.md#how-to-change-it).

## Key concepts

- **Path**: text like `a/b/c`. Letters, digits and `_ - . : /` only, at most 256 characters, fewer than 16 slashes (`valid_path`).
- **Node**: the JSON value at one path. At most 10000 nodes per game. One value is at most 4096 bytes of JSON text.
- **Revision**: a counter per game, +1 on every write or delete. A node's **version** is the revision of its last write. Version 0 in a write means "must not exist", no version means "no check".
- **Access**: `Public`, `Players`, `Shared`, `Server`. Rules map paths to access; the closest parent rule wins. They live in the module settings JSON (`defaultAccess`, `paths`).
- **Channel and Hub**: one live connection and the registry of who listens to what. A subscription covers the path and everything below it.
- **Sync**: `realtime.sync {since}` returns what changed after a revision, or `reset: true` ("read everything again").
- **Sealed cursor**: an encrypted paging marker (starts with `~`) so a page never names a path the player cannot read.
- **HeldChanges**: delay "tell listeners" until after the commit. Thread-local.

## Reading order for a newcomer

1. This file, then [part-1 intro and "how it works"](part-1.md#what-this-part-is).
2. `realtime.hpp` entries (the data types), then `realtime.cpp` (`valid_path`, `set_node`, `missed_changes`).
3. `hub.hpp` and `hub.cpp` (`subscribe`, `publish`).
4. `routes.cpp`: `announce`, `write_value`, `open_call`, `live_call`, then `client_call`.
5. `HeldChanges` and "things that bite".
6. [ARCHITECTURE.md](../../../backend/src/realtime/ARCHITECTURE.md) for the whole picture, and `backend/tests/realtime_test.cpp` for small working examples.
