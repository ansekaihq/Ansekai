# backend-worlds — architecture

Turkish version: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md). Reading help, function by function: [../../../guide/en/backend-worlds/README.md](../../../guide/en/backend-worlds/README.md) and [part-1.md](../../../guide/en/backend-worlds/part-1.md).

**Ansekai** is a game backend in C++. **Tsunagi** is its io_uring network engine. **Kura** is its object store. **main** = central server with the account database, **node** = any other server, **home** = the node that runs a game, **room** = one running match, **plugin** = Luau server script, **Sync** = the opt-in AnsekaiSync feature. A **world** is the still collision of a level plus a few moving objects, in one `AWLD` file. Jolt is the C++ physics library.

## 1. The parts and how they talk

```
 exporter / panel
      |  HTTP
      v
 routes.cpp --parse/build--> file.cpp (parse, write, object_name)
      |   \--build/shared--> shapes.cpp (Built, cache) --uses--> plugins::physics (Jolt start, Host/Paying)
      |   \--put/get--> storage (Kura) ; database (worlds, world_versions, storage_trash)
      v
 rooms.cpp --shared(game,hash)--> shapes.cpp --> Built (shared, read-only)
      |
      +--make_unique--> RoomWorld (room_world.cpp) <-- plugins/physics.cpp (Luau)
                                                   <-- rooms/sync.cpp (anti-cheat, ownership)
```

- `worlds.hpp`: limits, types, `parse`, `write`, `object_name`, `add_routes`.
- `shapes.hpp`: `Built` (opaque), `build`, `shared`, `add_bodies`, `add_objects`, `total_memory`.
- `room_world.hpp`: `RoomWorld`, `CastShape`, `Hit`, `ObjectState` (Jolt hidden behind a pimpl `State`).
- `rooms/network.cpp` uses `object_name` and `kMaxFileSize` to serve and fetch a world file between nodes.

## 2. Main data flows

Upload from an exporter:

```
Exporter --POST /api/worlds/ticket--> main: upload_ticket()
         <-- {url, ticket, maxSize} (url empty = this server is the home)
Exporter --POST <home>/api/worlds/upload?name&engine, X-Ansekai-Ticket--> open_upload()
   checks ticket, name, engine, size, <=4 uploads and one of the game  -> Upload (streams bytes)
   Upload::finish() -> blocking pool (lane worlds:<game>, group game:<game>) -> keep()
   keep_upload(): game stopped? 423/403 -> 120 an hour? 429 -> sha256 hash
      new hash? -> storage::reserve: free disk (507), game bytes <= 512 MB (413)
      parse -> build (400 invalid_world)
      storage_trash row (due 1 day) -> bytes in the store with this size? else put_object
      add_version, a transaction (game row FOR UPDATE): world row / version number / world_versions row
        / remove trash row / prune old versions
   -> 201 {world, version} or {unchanged:true}
```

Panel save: `save_world` decodes base64 (up to 512 KB) and calls `keep_upload(..., "panel", ...)`.

Room open:

```
rooms.cpp: world hash known and node is the home
  -> shared(game, hash)
       lock: live in `made`? return it : wait on `making` future : register promise
       builder: bytes (fetch() or storage::get_object) -> sha256 == hash? -> parse -> build
       keep(): the game under 256 MB here, the server under its total? -> `made` (weak) and `kept` (last 8)
       fulfil promise
  -> RoomWorld(Built): Jolt system, add_bodies, add_objects, OptimizeBroadPhase
room loop: step(seconds), cast/raycast/touching/hold/let_go/place/move_to/put_player...
```

## 3. State and where it lives

| State | Where | Life |
|---|---|---|
| `worlds`, `world_versions` rows | database (`migrations/150_worlds.sql`) | permanent |
| world file bytes `worlds/<game>/<hash>` | Kura | until trash sweep after last version is gone |
| `storage_trash` row | database | temporary guard during upload; also written by trigger `world_file_gone` |
| `Built` shapes | process memory, cache (`made` weak, `kept` 8 strong) | while a room uses it, plus 8 recent |
| `RoomWorld::State` | process memory, owned by the room | room life |
| local ticket key | process memory (`local_key`) | until restart |
| `uploads` (games with an upload) | set in memory under `uploads_mutex` | per upload |
| uploads of a game in an hour | `static limits::Limiter` in `keep_upload` | lost on restart |
| reserved bytes of an upload | `storage::Reservation` | until the version has its row |

## 4. Database

One migration: `150_worlds.sql`. `worlds` (unique per game and name, engine `panel`/`unity`/`godot`, `version` = newest), `world_versions` (hash, size, bodies, triangles, source JSON; primary key world and version), index on `(game_id, hash)`, and function/trigger `world_file_gone` that sends a file to `storage_trash` when its last version row is deleted. Migrations are append-only: a change needs a new number.

## 5. Threads and locks

- JSON routes run as `RouteMode::Blocking` on the thread pool (they use the database).
- Upload: bytes arrive on the network loop; `finish` submits `keep()` to the blocking pool in the lane `worlds:<game>` of the group `game:<game>`, so uploads of one game stand in one line and take of the threads their game has. The reply is posted back to the loop. If the pool refuses: busy response.
- `keep_upload` and `create_world` lock the game row (`FOR UPDATE`) to keep the 20-world limit and version numbers right.
- Shape cache: one mutex around three maps. Building runs outside the lock, on two threads at once (`kBuildsAtOnce`, a semaphore); waiters use a shared future.
- `Built` is immutable and read by many room threads at once.
- `RoomWorld` has no locks (no-lock Jolt interfaces) and must be used from its room's thread only.
- Memory accounting: a `Paying` scope around Jolt allocations charges the room's `Host` (or `worlds_host()` for shared shapes). `host` is the first member of `State` so it is destroyed last.

## 6. How it fails and recovers

- Bad file: `parse` or `build` error, 400 `invalid_world`; nothing is stored.
- Crash during upload: the `storage_trash` row (due in 1 day) exists before `put_object`, so an orphan file is swept later.
- The same file comes again while the sweep takes the bytes of an older version out: the upload waits for the trash row, asks the store and brings the bytes again. A version never gets its row without its bytes.
- `put_object` fails: 500 `storage_failed`.
- Bad or missing file when a room opens: `shared` returns an error (default "the file of the world is missing"); failures are not cached; the room does not start (`world_unavailable`).
- A step of a room takes 200 ms at most (`kMaxStepTime`), then the rest of its contacts are left out and `late()` says so. Five in a row end the room with "the world of the room takes too long to move".
- Shapes too big: `kMaxShapeMemory` error; `std::bad_alloc` becomes "its shapes don't fit in memory".
- No memory left when a room opens: the versions no room holds go first; when the open rooms of the game take 256 MB or the server is at its total, the room gets `world_unavailable` and the reason is in the log of the server.
- The game was locked or its account held after the ticket: 423 `game_locked` or 403 `account_suspended`, the file isn't looked at.
- Exceptions in `keep()` become 500 `server_error`.
- Same bytes uploaded again: `{unchanged: true}`.

## 7. Security boundaries

- Trusts nothing from the exporter: ticket checked (HMAC, expiry, purpose), then the whole file is parsed and built again.
- Tickets: local `world.<user>.<game>.<until>.<hmac>` or a member ticket with purpose `world_upload`, so a deploy key never gets a panel ticket.
- Panel routes use `panel_game`: signed in, UUID, owner of the game; else 404 (does not reveal other games).
- File checks: every number finite and in range, `find` instead of `[]`, overflow-safe part bounds, limits on bodies, sizes, names, and on the triangles, vertices, hull points and samples of all bodies together, counted before their data is read.
- A stored file is addressed by sha256; `shared` re-checks the hash.
- Locked (engine) worlds cannot be saved from the panel; panel worlds refuse exports.

## 8. Performance limits

32 MB file, 16384 bodies, 256 objects; over all bodies 2,000,000 triangles, 6,000,000 vertices, 1,000,000 hull points and 16.8 million samples; 20 worlds and 512 MB per game, 4 uploads at once per server and one of a game, 120 uploads of a game in an hour, 30 versions kept; 256 MB shape memory per version and per game on a server, 4 GB or a quarter of the machine for every game together, 2 builds at once, 8 built versions kept. Meshes are merged by (friction, restitution) so thousands of meshes become few bodies. A room reserves still bodies + 256 slots. `step` cuts time to 0.25 s and uses 1 to 4 collision steps. Full table: [part-1.md](../../../guide/en/backend-worlds/part-1.md#settings-constants-and-limits).

## 9. How it is tested

- `backend/tests/e2e/worlds.py`: `test_worlds` (routes, tickets, checks, limits, locked games and held accounts, deploy keys, delete) and `test_room_worlds` (templates, rooms, plugin reaching the world, purge); helpers `world_file`, `world_file_with_objects`, `upload_raw`, `every_shape`, `upload_world`, `arena`.
- `backend/tests/code_test.cpp`: a level of 12,000 shapes in one place ends its step in time and is late, a small one never is.
- `backend/tests/fuzz/world_fuzz.cpp`: a taken file must stay in the totals and build in `kMaxShapeMemory` or fail with a message, and `parse(write(w))` must match. It is the only caller of `write`.
- `backend/tests/e2e/network.py` touches the remote-home world fetch.

## 10. How to add / change

1. New shape type: `ShapeType` (worlds.hpp), `Body` fields, `shape_type` and `type_name`, `read_body` and `body_json` (file.cpp), `convex_shape` (shapes.cpp), reject in `read_object` if it cannot move; bump `kFormat` only if old files read wrong. Add to `every_shape` in the e2e test and the fuzzer.
2. Change a limit: edit the constant (`worlds.hpp`, top of `file.cpp` or `routes.cpp`); `list_worlds` sends public limits to the panel.
3. New route: function in `routes.cpp`, use `panel_game`, register in `add_routes` as `RouteMode::Blocking`.
4. New physics query: declare in `room_world.hpp`, implement with a `Paying` at the top, call from `plugins/physics.cpp` or `rooms/sync.cpp`.
5. New engine: add to `known_engine` and to the `engine` CHECK of `worlds` via a new migration (the current CHECK allows only `panel`, `unity`, `godot`).
6. Table change: new migration, never edit `150_worlds.sql`. Add a CHANGELOG line.
