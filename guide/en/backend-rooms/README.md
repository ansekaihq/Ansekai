# backend-rooms — module index

Reading help for `Ansekai/backend/src/rooms` and `Ansekai/backend/include/ansekai/rooms`. Turkish version: [../../tr/backend-rooms/README.md](../../tr/backend-rooms/README.md). The design of the module is in [ARCHITECTURE.md](../../../backend/src/rooms/ARCHITECTURE.md).

## What this module is

**Ansekai** is a game backend: one C++ server program that game clients (Godot, Unity, web, native) talk to, plus a web panel for game makers. **Tsunagi** is the io_uring network engine under its HTTP and socket servers. **Kura** is the object store (files); this module does not call it directly.

A **room** is one live match of a game, for example one round for 8 players. It is made from a **template**: a saved recipe with Luau code (Luau is the small scripting language of the project; **Kumi** is the visual way to make such scripts), a **tick rate** (steps per second, 1 to 128) and limits such as the number of players. A **plugin** is Luau code a game owner uploads; a **loop** is plugin code on a timer without players. A room is like a loop that has players.

`backend-rooms` is everything about rooms:

- **Host**: keeps every running room of this server in memory, runs its ticks, sends state to the players (WebSocket, WebTransport, TCP/UDP **link**), closes it. This is `rooms.cpp`.
- **Routes**: the HTTP side. Panel routes for game owners (templates, open, close, regions, cheat reports) and client routes for players (join, match, create, list). This is `routes.cpp`.
- **Matching**: a waiting line in memory that groups players into new rooms. This is `matching.cpp`.
- **Network**: signed calls between servers. Ansekai runs on many servers. The **main** is the server that knows the whole network, a **node** is any other server, together they are **members**. Every game has a **home**: the member that owns the game's database data. A room may run on another member (a **remote room**, chosen by **region**, to be near players). This is `network.cpp`.
- **Remote data**: a remote room must not wait for a trip to the home on every `ansekai.data.get`. `remote_data.cpp` keeps copies, holds player data under a lease and batches writes. When the home is away the rooms go on and their writes wait.
- **Watch**: the home pushes "this changed" to members that keep copies. This is `watch.cpp`.
- **Sync**: the optional object sync of a room (players spawn objects, the server checks their moves against the **world** with the shape and the speed the template names for each prefab, a level file with walls, doors and balls, to stop cheating). This is `sync.cpp`.

## Where it sits

```
 game SDK (HTTP / WebSocket / WebTransport / link) ---> routes.cpp, rooms.cpp socket_* entry points
 panel (browser) ----------------------------------->  routes.cpp (panel_*)
 plugins/vm.cpp (Luau ansekai.rooms.*) ------------->  rooms::open, add_player, close, open_rooms
 loops/loops.cpp ----------------------------------->  rooms::stop_game
 main.cpp: 3 threads + routes + socket hooks --------> network::run, remote_data::run, watch::run
 data, cache, realtime code ----------------------->  watch::*_changed
 data/leases.cpp ---------------------------------->  network::call (data/take, data/apply)
 site/status.cpp, site.cpp, alerts.cpp ------------->  network::regions, network::call, network::caller
 metrics/metrics.cpp ------------------------------>  rooms::counts_here, take_bytes

 rooms module calls: database (db), plugins (Luau VM, RoomLink, physics, replica), players (sessions,
 add_client_route), realtime/data/cache (leases, after_commit), logs, auth/plans, worlds, network
 (members, gossip, peers, protocol), http, link, webtransport
```

All calls were found by grep in the source. Other servers call this module over HTTP routes `/api/network/...`, signed with member keys.

## Files

| File | What it holds | Where to read |
|---|---|---|
| `include/ansekai/rooms/matching.hpp` | `matching::enter`, `leave`, `waiting`, `run` declarations | [part 1](part-1.md#backendincludeansekairoomsmatchinghpp--api-of-the-waiting-line) |
| `include/ansekai/rooms/network.hpp` | `Failure`, `call`, `caller`, `pick`, `regions`, `address`, `run`, `fetch_world`, `parts`, `kMaxCallList`, `send_beats_now`, `add_routes` | [part 1](part-1.md#backendincludeansekairoomsnetworkhpp--api-of-member-to-member-calls) |
| `include/ansekai/rooms/remote_data.hpp` | `Answer`, `call`, `take`, `apply`, `changed`, `report`, `flush_all`, `run` | [part 1](part-1.md#backendincludeansekairoomsremote_datahpp--api-of-the-data-copies-of-a-remote-room) |
| `include/ansekai/rooms/watch.hpp` | `want`, `stamp`, `changed`, `data_changed`, `cache_changed`, `run` | [part 1](part-1.md#backendincludeansekairoomswatchhpp--api-of-what-changed-messages-from-the-home) |
| `include/ansekai/rooms/rooms.hpp` | constants, `Connection`, `Options`, `open`, `close`, `join`, `describe`, `socket_*`, `client_call`, `add_routes` and more | [part 1](part-1.md#backendincludeansekairoomsroomshpp--the-central-api-of-rooms) |
| `include/ansekai/rooms/sync.hpp` | `Move`, `Report`, `Prefab`, `read_prefabs`, `SyncOutput`, `View`, `class Sync`, anti-cheat constants | [part 1](part-1.md#backendincludeansekairoomssynchpp--objects-every-client-sees-the-same-with-anti-cheat) |
| `src/rooms/matching.cpp` | the waiting lines, `kGiveUp`, `matching::*` | [part 1](part-1.md#backendsrcroomsmatchingcpp--the-waiting-line-implementation) |
| `src/rooms/network.cpp` | member calls, signatures, all `/api/network/...` handlers, beats, world pieces | [part 1](part-1.md#backendsrcroomsnetworkcpp--signed-calls-between-members-and-their-handlers) |
| `src/rooms/remote_data.cpp` | copies, held data, trips to the home, leases | [part 2](part-2.md#ansekaibackendsrcroomsremote_datacpp--copies-held-data-and-trips-to-the-home) |
| `src/rooms/rooms.cpp` | `Room`, `Host`, tickets, sockets, open/close, remote rooms, beats | [part 3](part-3.md#ansekaibackendsrcroomsroomscpp--the-room-host-rooms-in-memory-the-clock-that-runs-them-tickets-and-every-socket-entry-point) |
| `src/rooms/routes.cpp` | panel and client HTTP routes, template publish | [part 4](part-4.md#ansekaibackendsrcroomsroutescpp--the-http-routes-of-rooms-panel-for-owners-client-calls-for-players) |
| `src/rooms/sync.cpp` | `class Sync`: moves, checks, correction, holding, snapshots | [part 4](part-4.md#ansekaibackendsrcroomssynccpp--the-object-sync-engine-with-anti-cheat-class-sync) |
| `src/rooms/watch.cpp` | topics, change queue, push loop | [part 4](part-4.md#ansekaibackendsrcroomswatchcpp--push-of-data-changes-to-servers-that-keep-copies) |

Tests: `backend/tests/rooms_test.cpp` and the end-to-end files `backend/tests/e2e/rooms.py`, `sync.py`, `worlds.py`, `network.py`, `faults.py` (details in [ARCHITECTURE.md](../../../backend/src/rooms/ARCHITECTURE.md)). Migrations that make the tables are listed there too.

## Key concepts

- **Room record vs room object**: the `rooms` table row is only a record. The running room lives in memory of one server.
- **Tick**: one step of the room loop. Late ticks are dropped, there is no catch-up.
- **Step = one transaction**: a join, a message or a tick commits once at its end.
- **Ticket**: a one-use pass (60 s) that a player gets from `join` and shows to the socket.
- **Region**: where a room runs. Another region means another server and a remote room.
- **Beat**: every second a room server tells the home usage, logs, cheats and ended rooms.
- **Held data and lease**: a remote room borrows one player's whole data from the home and answers from memory.
- **Epoch and correction**: sync's way to say "your move was refused, go back here".
- **Signed call**: every member call carries a time and a signature, strangers get 404.

## Reading order for a newcomer

1. Read [part 3](part-3.md) "What this part is" and "How it works from start to finish" (the room host).
2. Read [part 4](part-4.md) first section (the HTTP edge) and the `join_room` and `panel_open` entries.
3. Read [part 1](part-1.md): the headers (`rooms.hpp` first), then `matching.cpp`.
4. Read `network.cpp` (part 1) for remote rooms: `network::call`, `caller`, `home_beat`.
5. Read [part 2](part-2.md) (remote data) once you know why a remote room needs it.
6. Read `watch.cpp` (part 4), small.
7. Read `sync.cpp` (part 4) last. It is separate and optional.
8. Finish with [ARCHITECTURE.md](../../../backend/src/rooms/ARCHITECTURE.md) and the "Things that bite" list of each part.
