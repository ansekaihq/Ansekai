# backend-worlds — part 1: world files, shapes, room physics and the panel routes

## What this part is

Ansekai is a backend for game developers. Tsunagi is its io_uring network engine. Kura is its object store (the place where files are kept; in this code it is reached through `storage::get_object` and `storage::put_object`). Kumi is its visual/Luau scripting. A **game** is one project of a developer. A **room** is one running match of a game on one server. A **home** is the one node (server) that runs a game. **main** is the central server with the account database; a **node** is any server of the fleet. A **template** is a saved recipe for opening rooms (a room template). A **plugin** is a Luau script that runs on the server. **Sync** is the opt-in feature (AnsekaiSync) that keeps moving objects in step between players and the server.

A **world** is the still collision of a level: walls, floors, meshes, terrain, plus a short list of objects that move (balls, doors, lifts). It is one binary file with the magic `AWLD`. An exporter in Unity or Godot writes the file, uploads it to the server, and a room template can name a world. Rooms that open with that template get the world's collision inside a Jolt physics system (Jolt is the C++ physics library used here). The server uses it to check player moves (anti-cheat casts) and to simulate objects that move.

This module has four jobs. (1) `file.cpp`: read and strictly check a world file, and write one. (2) `shapes.cpp`: turn a checked world into Jolt shapes once per server, share them between rooms, and cache them. (3) `room_world.cpp`: the per-room Jolt system (`RoomWorld`) with raycasts, shape casts, moving objects, players as bodies. (4) `routes.cpp`: the HTTP routes of the panel (list, detail, file, create, save, rename, delete) and the exporter upload flow (ticket, then streamed upload).

## How it works from start to finish

```
Exporter (Unity/Godot)                         Panel (browser)
   |  POST /api/worlds/ticket {gameId}            |  GET /api/game/worlds, /world, /world/file
   v                                              |  POST /api/game/worlds/create|save|rename|delete
upload_ticket(): main answers {url, ticket}       v
   |                                         routes.cpp handlers (Blocking)
   |  POST <home>/api/worlds/upload?name=&engine=       |
   v                                                    |
open_upload(): checks ticket, name, engine, size  <-- save_world() base64 --+
   |  Upload::write() collects bytes                    |
   |  Upload::finish() -> thread pool -> keep_upload() <-+
   v
keep_upload(): game stopped? 120 an hour? room for the bytes? -> parse() -> build() -> storage_trash row
   -> bytes there already? else put_object() -> add_version(), a transaction: world row, world_versions row, prune old

Room opens (rooms.cpp)
   worlds::shared(game, hash [, fetch])  -> cache, or fetch bytes, sha256 check, parse(), build(), keep()
   RoomWorld(shared Built)               -> Jolt PhysicsSystem with still bodies + moving objects
   room loop: step(seconds), cast(), raycast(), touching(), hold()/let_go(), place(), move_to()...
```

A ticket: the exporter first asks the main (`/api/worlds/ticket`) where the game lives. The answer gives the home url (empty string if this very server is the home) and a signed ticket. The upload itself goes to the home. The home reads the ticket, accepts a stream of bytes, and checks everything again (it never trusts the exporter).

File layout of a world file (from `parse` and `write`):

```
bytes 0-3   "AWLD"
bytes 4-7   format number (uint32, now 1)
bytes 8-11  size of the JSON in bytes (uint32)
12 ...      JSON text  (bodies, objects, source)
padding     zeros up to a multiple of 4
rest        binary data: floats and uint32 that the bodies point into
```

Each shape that needs big arrays (convex points, mesh vertices and indices, heightfield samples) names a **Part**: `offset` (bytes from the start of the binary data) and `count` (how many values).

## Files

### `Ansekai/backend/include/ansekai/worlds/worlds.hpp` — public types and limits of a world file

This header defines the limits, the shape types, the parsed structures (`Body`, `WorldObject`, `World`) and the declarations of `parse`, `write`, `object_name` and `add_routes`. It includes the HTTP router and nlohmann JSON. Everything is in namespace `ansekai::worlds`.

#### Constants `kMaxFileSize`, `kMaxBodies`, `kMaxObjects`, `kMaxKeySize`, `kMaxTriangles`, `kMaxVertices`, `kMaxHullPoints`, `kMaxSamples`, `kMaxConvexPoints`, `kMaxHeightfieldSize`, `kMaxWorlds`, `kKeptVersions`, `kMaxGameBytes`
Limits. Values are in the constants table below. Triangles, vertices, hull points and samples count over all bodies and objects of a file together: many of them may name the same part of the data, each still costs its own work and memory. Used by `parse`, `read_body`, `read_object`, the routes and `shapes.cpp`.

#### `enum class ShapeType`
`Box, Sphere, Capsule (along y), Cylinder (along y), Convex, Mesh, Heightfield`. The shape of one body. Mesh and Heightfield can only be still.

#### `struct Part`
`offset` and `count` (both uint64) into the binary data. Created by `Reader::part`.

#### `struct Body`
One body: `name`, `position` (x,y,z), `rotation` (quaternion x,y,z,w, default identity), `friction` (default 0.6), `restitution` (default 0), `type`, and shape fields: `half_extents` (box), `radius`, `half_height` (sphere, capsule, cylinder), `points` (convex, xyz floats), `vertices` and `indices` (mesh), `samples` and `size` and `scale` (heightfield; samples are size x size heights, scale is the step in x, y, z).

#### `enum class Motion`
`Dynamic` (falls and gets pushed) or `Kinematic` (moves only where the room code sends it, like a door or a lift).

#### `struct WorldObject`
An object that moves: `key` (id the editor gave it; clients find the object by it), `body` (shape and start place), `motion`, `mass` (default 1).

#### `struct World`
A file that passed every check: `bodies`, `objects`, `data` (the binary part), `source` (JSON with engine, version, scene for the panel to show), `triangles` (total count over all meshes).

#### `parse(std::string_view file)` -> `expected<World, string>`
Reads and checks a file. The error text says what is wrong. Defined in `file.cpp`. Callers: `keep_upload` (routes.cpp) and `shared` (shapes.cpp).

#### `write(const World &)` -> `string`
Makes the file bytes of a world. Defined in `file.cpp`. The only caller found is the fuzz test `tests/fuzz/world_fuzz.cpp` (it checks that `parse(write(w))` works); the server itself never calls it.

#### `object_name(game_id, hash)` -> `string`
The Kura object name of a version: `worlds/<game_id>/<hash>`. Used by `world_file`, `keep_upload`, `shared`, and `rooms/network.cpp` (when a remote home serves the file to another node).

#### `add_routes(http::Router &)`
Registers the routes. Called once in `src/main.cpp`.

### `Ansekai/backend/include/ansekai/worlds/shapes.hpp` — the shared Jolt shapes of a world

Declares how a checked world becomes immutable Jolt shapes (`Built`) shared by all rooms. Forward-declares `JPH::PhysicsSystem` so the header does not include Jolt.

#### `kMaxShapeMemory`, `kMaxTotalShapes`, `kKeptBuilt`, `kBuildsAtOnce`
Memory cap of one version's shapes, and of all versions of one game on one server; the cap of every game on a server together; how many built versions stay in memory after no room uses them; how many threads make shapes at once, so the rest of the server goes on.

#### `struct Built` (opaque here)
The shapes of one version. Jolt never changes a shape after it is made, so rooms on many threads read the same `Built` at once. Its body is in `shapes.cpp`.

#### `build(const World &)` -> `expected<shared_ptr<const Built>, string>`
Makes the shapes. The error says why Jolt cannot (example: a convex hull whose points all lie on one plane).

#### `using Fetch = std::function<std::optional<std::string>()>`
A callback that returns the file bytes when this server does not keep them (a room of another home fetches from the home).

#### `shared(game_id, hash, fetch = {})`
The cached build for a version. Without `fetch`, the file is read from this server's store.

#### `memory(const Built &)`, `body_count(const Built &)`
Bytes the shapes take, and how many still bodies `add_bodies` will create.

#### `add_bodies(PhysicsSystem &, const Built &, uint16_t layer)`
Adds the still bodies of the world to a system.

#### `struct MovingObject`
`key`, `name`, `motion` of a moving object as a room knows it.

#### `moving_objects(const Built &)`
The list of moving objects in file order.

#### `add_objects(PhysicsSystem &, const Built &, uint16_t layer)` -> `vector<uint32_t>`
Adds the moving objects (awake) and returns their body ids as 32-bit values (Jolt `BodyID` index plus sequence number) in file order.

#### `total_memory()` -> `int64_t`
Bytes the shapes of every world on this server take now. (Grep found no caller of `total_memory` or `memory` outside this module; `body_count` is called by the `RoomWorld` constructor.)

### `Ansekai/backend/include/ansekai/worlds/room_world.hpp` — the per-room physics system

Declares `CastShape`, `Hit`, `ObjectState` and the class `RoomWorld`. The Jolt internals are hidden behind `struct State` (pimpl, held by `unique_ptr`). Used by `plugins/physics.cpp` (Luau API), `rooms/rooms.cpp` (creates and owns it), `rooms/sync.cpp` (anti-cheat checks and object ownership).

#### `struct CastShape`
A shape that a cast moves, e.g. a player. `Kind` is `Box`, `Sphere` or `Capsule` (along y). Fields: `kind` (default Sphere), `half_extents` (0.5 each), `radius` (0.5), `half_height` (0.5).

#### `struct Hit`
Result of a ray or cast: `point`, `normal`, `fraction` (0..1 along the move), `depth` (how deep a shape that starts inside something is in it).

#### `struct ObjectState`
`position`, `rotation` (x,y,z,w), `velocity`, `asleep`.

#### `class RoomWorld`
Copying is deleted. Members are described under `room_world.cpp`.

### `Ansekai/backend/src/worlds/file.cpp` — read, check and write the world file

A hand-written strict parser. Every number is checked for finite and range. Reading stops at the first problem and the error names the body and field, such as `bodies[3]: radius must be more than 0`.

#### Constants `kMagic`, `kFormat`, `kHeaderSize`, `kMaxCoordinate`, `kMaxExtent`, `kMaxStep`, `kMaxFriction`, `kMaxNameSize`, `kMaxSourceText`
File-local limits (see table).

#### `read_u32(bytes, at)` (private)
Reads a little-endian uint32 with `memcpy`. Callers must make sure `at + 4` is inside the bytes (the callers do: header size is checked first; mesh indices are range-checked by `part`).

#### `class Reader` (private)
Reads fields of one body JSON. Holds a reference to the binary data and a text like `bodies[2]`. `error` is the first problem (later problems are ignored by `fail`).
- `number(body, name, low, high, fallback)`: one number. Missing with a fallback returns the fallback. Missing without it, not a number, not finite or out of range sets the error and returns 0.
- `size(body, name)`: like `number` over 0..`kMaxExtent`, but must be more than 0 (Jolt cannot make a shape of nothing).
- `numbers<Count>(body, name, low, high, fallback)`: an array of exactly `Count` numbers, each checked. Example: `position` needs 3 numbers, `rotation` 4.
- `part(body, name, stride)`: reads `{offset, count}`. It looks keys up with `find` (never `[]`, which could read past the end on a const JSON). Both must be unsigned integers. The offset must be a multiple of 4, and `offset + count*stride` must lie inside the data. The checks are written as divisions and subtractions so they cannot overflow.
- `check_floats(part, per_value, limit, name)`: every float in the part must be finite and within `limit`; stops at the first error.
- `fail(problem)`: records only the first error, prefixed by the body's place.

#### `shape_type(name)` (private)
Maps text (`box`, `sphere`, `capsule`, `cylinder`, `convex`, `mesh`, `heightfield`) to `ShapeType`; `nullopt` if unknown.

#### `type_name(type)` (private)
The reverse mapping, used by `body_json`.

#### `struct Totals`, `add(read, total, count, limit, what)` (private)
`Totals` holds what the bodies of a file name together: `triangles`, `vertices`, `points`, `samples`. `add` adds to one of them and fails the reader when it is over its limit ("the heightfields have more samples than ..."). It runs before the data of a body is looked at, so a small file that names the same data thousands of times is refused at once.

#### `read_body(item, index, data, totals)` (private)
Reads one body. Steps: must be an object; optional `name` (text, at most 128 bytes); `position` (required, within 100000); `rotation` (default identity, each part -2..2); `friction` (0..10, default 0.6); `restitution` (0..1, default 0). The rotation length must be within 0.01 of 1, and then it is divided by its length to be exactly 1. Then `shape.type` selects the checks:
- Box: `halfExtents` three numbers, all more than 0.
- Sphere: `radius`.
- Capsule/Cylinder: `radius` and `halfHeight`.
- Convex: `points` part (stride 12), 4 to 256 points, at most 1,000,000 over all bodies, floats within 10000.
- Mesh: `vertices` (stride 12) and `indices` (stride 4); at least 3 vertices, indices a multiple of 3; over all bodies at most 6,000,000 vertices and 2,000,000 triangles; then floats within 100000 and every index below the vertex count.
- Heightfield: `size` an unsigned integer 4..2049, `samples` part, `scale` three numbers (0..1000, all more than 0), sample count must be size x size, over all bodies at most `kMaxSamples` (four of the largest), floats within 100000.
Returns the `Body` or the error.

#### `read_object(item, index, data, totals, keys)` (private)
Reads a moving object. It reuses `read_body` with the same `totals` as the bodies, rewrites the error prefix from `bodies[` to `objects[`, and rejects Mesh and Heightfield. `key` must be 1 to 64 characters of letters, digits, `-` and `_`, and unique (checked against the `keys` set). Optional `motion` (`dynamic` or `kinematic`) and `mass` (0.01 to 100000, default 1).

#### `put_u32(bytes, value)` (private)
Appends a uint32 in machine order (little endian).

#### `part_json(part)`, `body_json(body)` (private)
Build the JSON of a part and of a body (the reverse of `read_body`). `name` is written only when not empty.

#### `parse(file)`
Checks in order: size at most 32 MB; at least 12 bytes and the `AWLD` magic; format equals 1; JSON size fits; the data start (header + JSON rounded up to a multiple of 4) is inside the file; the JSON parses (no exceptions: `core::parse_json`) and has a `bodies` array of at most 16384; each body via `read_body`; optional `objects` (array, at most 256, via `read_object`); optional `source` where only `engine`, `version`, `scene` strings of at most 100 bytes are copied. The binary data is copied into `World::data`. Side effects: none. Callers: `keep_upload`, `shared`.

#### `write(world)`
Builds the JSON (`bodies`, `source`, and `objects` only if there are some), then writes magic, format, JSON size, JSON, zero padding to a multiple of 4, then the binary data. `parse(write(w))` should give back an equal world.

#### `object_name(game_id, hash)`
Returns `"worlds/" + game_id + "/" + hash`, the id in small letters (`db::id`), so every version has one name whatever the caller wrote.

### `Ansekai/backend/src/worlds/shapes.cpp` — build and cache the Jolt shapes

Turns a `World` into a `Built` and keeps a process-wide cache so many rooms share one build.

#### `kConvexRadius` (0.05)
Jolt rounds the corners of convex shapes by this; a thin box gets less (the smaller of this and its smallest half extent).

#### `struct Built`
Holds `parts` (still bodies: shape, position, rotation, friction, restitution), `objects` (moving: shape, position, rotation, mass, friction, restitution), `moving` (the `MovingObject` list in the same order) and `bytes` (memory used).

#### `worlds_host()` (private)
A static `plugins::physics::Host`. Jolt allocations while building are charged to it (through `Paying`), so the memory of a shared shape belongs to the server, not to the room that happened to build it. `total_memory()` reads its `bytes`.

#### `vec(...)`, `quat(...)`, `floats_of(data, part, per_value)` (private)
Convert arrays to Jolt types (the quaternion is normalized), and copy a part of the data into a `vector<float>`.

#### `made(result, what)` (private)
Turns a Jolt `ShapeResult` into the value or an error `"<what>: <jolt error>"`.

#### `convex_shape(body, data, what)` (private)
Makes a primitive or a convex hull. Other types return `"<what>: not a convex shape"`. Used by `make` and for objects.

#### `Material`, `struct Group` (private)
A group per (friction, restitution) pair. Each group has a compound for primitives, a vertex list and a triangle list for meshes.

#### `make(world)` (private)
Calls `plugins::physics::start()` (the Jolt setup). For each body: a mesh adds its vertices (moved into world space by position and rotation) and indices to its material group, so thousands of meshes become few bodies; a heightfield becomes its own part; everything else is added to the compound of its group. After the loop, each group becomes one compound part and one mesh part (Jolt drops zero-area triangles, so a mesh of only those fails with an error). Each object gets its own shape around its own centre. Then the memory is counted with `GetStatsRecursive` over visited shapes (shared shapes are counted once) and the total must be at most `kMaxShapeMemory` (256 MB) or an error is returned.

#### `struct Cache`, `cache()` (private)
A mutex plus three maps: `made` (weak pointers: alive while a room holds it), `making` (shared futures: two rooms opening with the same world wait for one build), `kept` (a deque of strong pointers to the last 8 built versions, each with its game).

#### `total_limit()` (private)
What the shapes of every game may take on this machine: `kMaxTotalShapes` (4 GB) or a quarter of its memory, whichever is less. Read once.

#### `memory_of(cache, game_id)` (private)
Bytes the living versions of a game take on this server, those that rooms hold and those that are kept.

#### `keep(cache, game_id, key, built)` (private)
Puts a new version into the cache, with the mutex held; a text is the reason why it can't. Expired entries of `made` go first. When the game would have more than `kMaxShapeMemory`, its versions in `kept` go; still too much, what open rooms hold, gives "the worlds of the open rooms take more than 256 MB on this server". Then the oldest of `kept` go until there are fewer than 8 and the server is under `total_limit()`; still over it gives "this server has no memory left for worlds". Otherwise the version goes into `made` and `kept`.

#### `build(world)`
Waits for one of `kBuildsAtOnce` (2) places (a semaphore), opens a `Paying` for `worlds_host()`, calls `make`, and turns `std::bad_alloc` into `"its shapes don't fit in memory"`. Called by `keep_upload` (to prove a file can be built before it is stored) and `shared`.

#### `shared(game_id, hash, fetch)`
Key is `game_id/hash`. Under the lock: return the live cached `Built` if any; otherwise either wait for the build already in progress, or register a promise. The builder fetches the bytes (`fetch()` if given, else `storage::get_object(object_name, kMaxFileSize)`), requires `sha256_hex(bytes) == hash` (a file changed on disk is a different hash), then `parse` and `build`. Any exception becomes an error result. A good result goes through `keep`; when the game or the server has no memory left for it, the result becomes that reason. `making` is erased and the promise is always fulfilled, so waiters never hang. Failures are not cached; the default failure text is "the file of the world is missing". Called by `rooms.cpp` when opening a room (local home: no fetch; remote: fetch through `rooms::network::fetch_world`).

#### `memory(built)`, `body_count(built)`
Return `bytes` and `parts.size()`.

#### `add_bodies(system, built, layer)`
For each part, creates a Static body with its friction and restitution, not activated. Uses the no-lock body interface (the room's thread is the only user).

#### `moving_objects(built)`
Returns `moving`.

#### `add_objects(system, built, layer)`
For each object creates a Kinematic or Dynamic body, with mass override (inertia calculated), motion quality `LinearCast` (a fast ball must not tunnel through a thin wall between two steps), activated. Returns the ids.

#### `total_memory()`
`worlds_host().bytes`.

### `Ansekai/backend/src/worlds/room_world.cpp` — the Jolt system of one room

Each room that opened with a world owns one `RoomWorld`. It is used from the room's own thread (no locking; the no-lock Jolt interfaces are used on purpose). Every public call that allocates opens a `Paying` so the memory is charged to this room's `Host`.

#### Constants `kMovingBodies`, `kMinPairs`, `kStepLength`, `kMaxCollisionSteps`, `kMaxStepTime`
See the table. The layers and their rules come from `plugins/physics_step.hpp`, the worlds of Luau have the same.



#### `vec`, `array_of`, `quat`, `shape_of` (private)
Converters. `quat` falls back to identity when the length is near zero (here a bad quaternion never crashes). `shape_of(CastShape)` makes a Box (convex radius no more than half the smallest half-extent), Capsule or Sphere.

#### `class Walls` (private body filter)
A cast with this filter hits only still bodies and the listed objects.

#### `struct RoomWorld::State`
Holds, in this order: `host` (first so it is destroyed last), the `world` (shared `Built`), the `tree` and `max_bodies`, the `time` of a step with the two filters and the listener that ask it, the Jolt `system`, a malloc temp allocator, a single-threaded job system, `objects` (BodyIDs in file order), `glides` (kinematic objects moving to a goal: position, rotation, seconds left), `players` (object id to body and last accepted place), `held` (objects a player holds). Also has the private `cast` helper.

#### `RoomWorld::RoomWorld(world)`
Starts Jolt, opens a `Paying`, sizes the system: body capacity is the still body count plus 256 (`kMovingBodies`), pairs are twice that (at least 64). The system itself gets room for more (`Tree::room_for`), `max_bodies` is the real limit. Adds still bodies and moving objects and calls `OptimizeBroadPhase`. The `rooms.cpp` caller makes it with `make_unique`.

#### `RoomWorld::~RoomWorld()`
Resets the state under a `Paying` so every block frees against the host that paid for it.

#### `raycast(from, to)`
First hit of a ray from one point to another (`to - from` is the ray direction and length). Returns point, fraction and the surface normal (normal stays zero if the body lock fails).

#### `State::cast(moved, from, to, turn, filter)`
Shape cast with back faces counted (a one-sided wall counts from both sides) and the deepest point returned. Returns the closest hit: contact point, normal (the penetration axis negated; zeros if the axis is tiny), fraction, depth (never negative). `nullopt` if no hit.

#### `cast(shape, from, to, rotation, walls)`
Makes the shape and casts. With `walls == nullptr` every body counts. Otherwise only still bodies and the objects listed (indices into the moving objects) count. Used by sync checks so a ball or door that moved a moment ago does not block a player.

#### `cast_object(index, from, to, rotation, walls)`
Same with the shape of a world object (for objects a player holds). The object itself is left out of the walls. An index out of range is not checked (unclear: callers must pass valid indices).

#### `touching(index, margin)`
Collects bodies that collide with the object within `margin` and returns the ids of players (from `put_player`) among them, without duplicates.

#### `hold(index, position, rotation)` and `let_go(index, velocity)`
`hold`: if not yet held, cancels its glide and makes it kinematic; records the place the room accepted. `let_go`: does nothing if not held; a non-kinematic object becomes dynamic again; then sets the velocity.

#### `objects()`, `key(index)`, `kinematic(index)`, `find(key)`
Count, key, motion type and search by key of the moving objects (`find` returns `nullopt` if none).

#### `state(index)`
Current position, rotation, velocity and asleep flag.

#### `place(index, position, rotation)`
Teleports an object, cancels its glide and wakes it.

#### `set_velocity(index, velocity)`
Sets the linear velocity and activates the body.

#### `add_impulse(index, impulse)`
Kicks a dynamic object; kinematic objects are ignored.

#### `move_to(index, position, rotation, seconds)`
For kinematic objects only: records a glide to a goal in that time (at least 1/240 s). It pushes things in the way during `step`. No effect on dynamic objects.

#### `put_player(object, shape, position, rotation)`
Makes (or updates) a kinematic body for a player's synced object. Capsules and spheres stay upright (identity rotation); only boxes use the rotation. If the world holds `max_bodies` it silently does nothing. Each new body is told to the `tree`.

#### `drop_player(object)`
Removes and destroys that player's body.

#### `step(seconds)`
Ignores non-positive time. The step length is cut to 0.25 s. Each glide moves its body a share of the way with `MoveKinematic` so it pushes with real speed; finished glides are removed and their speed set to zero afterwards. Players and held objects are moved to their accepted places. Collision steps are `ceil(length / (1/60))` clamped to 1..4. Then `system.Update`, `kMaxStepTime` (200 ms) at most: once the time is over nothing touches anymore in this step and it ends.

#### `late()`
Did the last step run out of time. Some things that touch went through each other then. `rooms.cpp` ends a room whose world is late five times in a row.

#### `memory()`
Bytes charged to this room's host (shared shapes excluded).

### `Ansekai/backend/src/worlds/routes.cpp` — panel routes and the exporter upload

All JSON routes are `RouteMode::Blocking` (they run on the thread pool, because they use the database). The upload route is a stream route.

#### Constants `kMaxNameSize` (64), `kMaxPanelFile`, `kMaxUploads`, `kUploadsOfGame`, `kUploadTicket`, `kUploadPurpose`
See the table.

#### `uploads`, `uploads_mutex`, `begin_upload(game_id)`, `end_upload(game_id)`
The games whose exporter uploads are on their way on this server. `begin_upload` takes a place, false when 4 are taken or this game has one already: each upload holds its file in memory until it is checked. `end_upload` gives it back.

#### `struct Uploader`
The user id and game id read from a ticket.

#### `local_key()`, `now_seconds()`, `local_ticket(user, game)`, `read_local_ticket(ticket)`
When the game's home is this server, the ticket is `world.<user>.<game>.<until>.<hmac>`, signed with a random key made at process start (it lives as long as the process; a ticket only lives 10 minutes). The reader checks the prefix, the HMAC with constant-time `same_text`, the format and that the expiry has not passed. A server without a network has no main key, so it uses this local one.

#### `text_field(body, name)`, `valid_name(name)`, `known_engine(engine)`
`text_field`: string field or empty. `valid_name`: 1 to 64 chars of letters, digits, space, `-`, `_`, `.`, no leading or trailing space. `known_engine`: `unity` or `godot`.

#### `panel_game(request, game_id)`
Returns the game id in small letters if the user is signed in, the id is a UUID, and `games::find_game` says this user owns the game on this server; otherwise `nullopt` (the routes answer 404 so they do not reveal other games).

#### `world_json(row)`, `kWorldColumns`, `world_query(where)`
Row to JSON: id, name, engine, `locked` (true when engine is not `panel`: an exported world cannot be edited in the panel), version, updatedAt, size/bodies/triangles of the current version (null if none). The query LEFT JOINs `world_versions` on the current version.

#### `list_worlds` — `GET /api/game/worlds?id=<game>`
Lists the game's worlds by lowercase name, plus `bytes` (sum of distinct files) and `limits` (worlds, bytes, fileSize). 404 `game_not_found`.

#### `world_detail` — `GET /api/game/world?id=&worldId=`
One world with all `versions` (newest first; includes `source` and `hash`) and `templates` that name it with their live version. 404 `world_not_found`.

#### `world_file` — `GET /api/game/world/file?id=&worldId=&version=`
Returns the raw bytes of a version (`application/octet-stream`, cache header `private, max-age=31536000, immutable`, safe since a hash never changes). Version must be up to 9 digits. It reads Kura on this server (the comment says a big file comes from the home with a panel ticket; the route itself only reads the local store). 404 when missing.

#### `create_world` — `POST /api/game/worlds/create {gameId, name}`
Creates an empty panel world (engine `panel`, no version rows). 404 `game_not_found` if the game is not yours, 400 `invalid_name` if the name is bad. In a transaction it locks the game row (`FOR UPDATE`), checks the 20 worlds limit (409 `too_many_worlds`) and inserts with `ON CONFLICT DO NOTHING` (409 `name_taken`). Returns 201.

#### `rename_world` — `POST /api/game/worlds/rename {gameId, worldId, name}`
Checks the name (400 `invalid_name`) and that no other world uses it (409 `name_taken`), then updates and answers `{}`. Reason: an export finds its world by name, so a new name makes the next export a new world.

#### `delete_world` — `POST /api/game/worlds/delete {gameId, worldId}`
Refuses with 409 `world_in_use` and the list of template names when a template names the world or its live version opens with it. Otherwise deletes the row; versions go with it (cascade), and the last user of a file sends it to the trash (a database trigger, mentioned in code comments).

#### `upload_ticket` — `POST /api/worlds/ticket {gameId}`
Main only (a node answers 404). Requires sign-in (401) and an owned, not-deleted game (404), and refuses a stopped one (`games::refuse_stopped`: 423 `game_locked`, 403 `account_suspended`). If the home is another node and it is pending or down: 503 `node_down`. Answers `{url, ticket, maxSize}`: `url` is empty if this server is the home; the ticket is local or a member ticket from `network::homes::member_ticket` with purpose `world_upload`. The code comment explains why: a panel ticket would open every route of the game on its home; a deploy key that may only write worlds must not get one.

#### `add_version(database, game, name, engine, object, hash, size, world)`
The row of a version whose bytes are in the store, in one transaction that locks the game row, so the uploads of its worlds stand in one line. Panel saves need an existing panel world (409 `world_locked`); a new name creates the world (limit 20) with version 1; an existing panel world refuses an export (409 `world_of_the_panel`); otherwise version is old + 1. If the newest version has the same hash, nothing changes: the trash row is removed and the answer is `{unchanged: true}`. Otherwise it inserts `world_versions`, updates `worlds` and removes the trash row. That locks it, so no sweep is at the bytes from here on; if they are gone all the same the answer is 500 `storage_failed` and nothing is kept. Last it deletes versions at or below `version - 30` unless a template version opens with them. Returns 201 with world and version.

#### `keep_upload(user, game, name, engine, file)`
The core. Runs on the thread pool. What costs nothing comes before the file is looked at: find the game (404), `games::refuse_stopped` (423, 403; a ticket from before the lock doesn't help), 120 uploads of a game in an hour (429 `rate_limited` with `Retry-After`, `kUploadsOfGame`; saves of the panel count too). Then the hash. If this hash is not stored yet for the game, `storage::reserve` holds the bytes until the version has its row, against the free disk (507 `disk_full`) and the 512 MB of the game (413 `worlds_full`), so uploads at once count each other. Then `parse` (400 `invalid_world` with message) and `build` (400 too: a file Jolt cannot make never reaches a room). Then the `storage_trash` row, due in 1 day: a crash in between leaves nothing behind, and a sweep that is just taking the same bytes of an older version out is waited for. Only after that it asks the store whether the bytes are really there with the right size, and brings them with `put_object` if not (500 `storage_failed`). Last `add_version`. When that refuses, the trash row is due at once (`-infinity`); the sweep still leaves the bytes alone when another version names them.
Reading and building the file runs in the name of the game (`core::crashes::Running`), and a game whose code rests on this server gets no level built, 400 `invalid_world` says why.

#### `from_base64(text)`
Decodes with OpenSSL `EVP_DecodeBlock`; length must be a multiple of 4; subtracts padding bytes.

#### `save_world` — `POST /api/game/worlds/save {gameId, worldId, file(base64)}`
The panel editor saves its own world. The base64 text may not exceed about `kMaxPanelFile / 3 * 4 + 4` characters (512 KB of file). Then `keep_upload(..., "panel", ...)` with the world's current name. 400 `invalid_world` on bad base64.

#### `class Upload` (an `http::Exchange`)
Collects a streamed body. The constructor reserves `size` bytes. `write` refuses more bytes than the head announced (`done(false)`). `finish` requires exactly `size` bytes (400 `incomplete_upload`), then submits `keep()` to the blocking thread pool in the lane `worlds:<game>` of the group `game:<game>`, with an `http::Returning`; the answer is posted back to the loop. If the pool refuses: `busy_response`. The destructor calls `end_upload`. `keep()` calls `keep_upload` and turns exceptions into 500 `server_error` (and logs to stderr).

#### `open_upload(request, body_size, context)`
Reads the ticket from header `X-Ansekai-Ticket` (local first, then member ticket), requires UUIDs, checks `name`, `engine`, size (0 gives 400, over 32 MB gives 413 `world_too_large`), and takes a place with `begin_upload` (`busy_response` without one: 4 on the server, one of a game). Returns the `Upload`. A missing or bad ticket gives 401 `invalid_ticket`; a bad `name` 400 `invalid_name`; an engine other than unity/godot 400 `invalid_engine`. The place is taken before the `Upload` exists: its destructor gives it back, and when it can't be made (no memory for the file) `open_upload` does and throws on.

#### `add_routes(router)`
Registers: GET `/api/game/worlds`, GET `/api/game/world`, GET `/api/game/world/file`, POST `/api/game/worlds/create`, `/save`, `/rename`, `/delete`, POST `/api/worlds/ticket`, and the stream POST `/api/worlds/upload`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kMaxFileSize` | 32 MB | biggest world file |
| `kMaxBodies` | 16384 | still bodies per world |
| `kMaxObjects` | 256 | moving objects per world (also counts for synced objects of a room) |
| `kMaxKeySize` | 64 | length of an object key |
| `kMaxTriangles` | 2,000,000 | total mesh triangles |
| `kMaxVertices` | 6,000,000 | total mesh vertices, three for a triangle |
| `kMaxHullPoints` | 1,000,000 | total points of convex shapes |
| `kMaxSamples` | 4 x 2049 x 2049 | total heightfield samples |
| `kMaxConvexPoints` | 256 | points of a convex shape (minimum 4) |
| `kMaxHeightfieldSize` | 2049 | heightfield side (minimum 4) |
| `kMaxWorlds` | 20 | worlds per game |
| `kKeptVersions` | 30 | versions kept per world, besides those a template version names |
| `kMaxGameBytes` | 512 MB | sum of distinct files per game |
| `kMaxShapeMemory` | 256 MB | Jolt memory of one version's shapes, and of all versions of a game on one server |
| `kMaxTotalShapes` | 4 GB, or a quarter of the machine | Jolt memory of the shapes of every game on a server |
| `kKeptBuilt` | 8 | built versions kept in memory without a room |
| `kBuildsAtOnce` | 2 | threads that make shapes at once |
| `kMagic`, `kFormat`, `kHeaderSize` | `AWLD`, 1, 12 | file header |
| `kMaxCoordinate` | 100000 | position and mesh/sample limit (float precision) |
| `kMaxExtent` | 10000 | sizes, convex points |
| `kMaxStep` | 1000 | heightfield scale |
| `kMaxFriction` | 10 | friction limit (restitution 0..1) |
| `kMaxNameSize` (file.cpp) | 128 | body name bytes |
| `kMaxSourceText` | 100 | bytes of each source text |
| `kConvexRadius` | 0.05 | Jolt convex rounding |
| `kStill`, `kMoving` | layer 0, 1 | object layers |
| `kMovingBodies` | 256 | spare body slots for moving objects and players |
| `kMinPairs` | 64 | minimum body pairs |
| `kStepLength` | 1/60 s | longest collision step |
| `kMaxCollisionSteps` | 4 | collision steps per `step` |
| `kMaxStepTime` | 200 ms | time of one `step`, a level needs a few milliseconds at most |
| step cap | 0.25 s | `step` cuts a longer time |
| `kMaxNameSize` (routes.cpp) | 64 | world name |
| `kMaxPanelFile` | 512 KB | panel-saved file |
| `kMaxUploads` | 4, one of a game | uploads at once per server |
| `kUploadsOfGame` | 120 in an hour | uploads and panel saves of a game |
| `kUploadTicket` | 10 minutes | ticket life |
| `kUploadPurpose` | `world_upload` | member ticket purpose |
| trash delay | 1 day | `storage_trash` due time before the version row exists |

## Things that bite

- A file that is stored must have passed `parse` and `build`. Keep it that way; rooms call `shared` which parses and builds again, and it checks the sha256 against the hash.
- Cache failures are not cached: every room that opens with a broken version retries the build.
- `RoomWorld` is not thread-safe. It uses the no-lock Jolt interfaces and must be used from the room's thread. Shapes in `Built` are shared and read-only.
- Memory accounting: always keep `Paying` around any Jolt call that allocates. The `host` member is declared first in `State` on purpose, so it is destroyed last. Do not reorder.
- The player body count: `put_player` silently does nothing if the system is full (256 spare slots shared with moving objects).
- Indices passed to `RoomWorld` methods (`state`, `place`, ...) are not range-checked here.
- In `parse`, extra unknown JSON fields are ignored; unknown shape types are an error.
- The limits of a file are checked again when a room opens, because `shared` parses and builds. A stored version that is over a limit doesn't open rooms.
- A new shape type that takes data from the file needs a total in `Totals`, or many bodies can name the same data without a limit.
- Upload order matters in `keep_upload`: the reservation and the trash row first, then the look at the store and `put_object`, then the version row and the trash row removal. This is what makes a crash safe, and it keeps the sweep away from bytes that come again.
- Locks: the game row `FOR UPDATE` lock is held in `create_world` and `keep_upload` to keep the 20 worlds limit and version numbers correct.
- Migrations are append-only (project rule): changing the `worlds`, `world_versions` tables means a new migration (the migrations are not in this part).
- `write` is not called by the server routes or any other server code; the exporters write the files, and only `tests/fuzz/world_fuzz.cpp` calls it.

## How to change it

1. **Add a new shape type** (for example a cone): add it to `ShapeType` in `worlds.hpp`; add fields to `Body` if needed; add the text in `shape_type` and `type_name`, a `case` in `read_body` and `body_json` (file.cpp); add a `case` in `convex_shape` (shapes.cpp). If it cannot move, add it to the rejection in `read_object`. Bump `kFormat` only if old files would read wrong.
2. **Change a limit**: edit the constant in `worlds.hpp` (shared limits) or the top of `file.cpp` / `routes.cpp`. `list_worlds` sends the three public limits to the panel, so the panel follows by itself.
3. **Add a new world route**: write a `Response fn(const Request &)` in the anonymous namespace of `routes.cpp`, use `panel_game` for owner checks, and add it in `add_routes` with `RouteMode::Blocking`.
4. **Add a new physics query for Luau or sync**: declare it in `room_world.hpp`, implement in `room_world.cpp` with a `Paying` at the top (if it allocates), and call it from `plugins/physics.cpp` or `rooms/sync.cpp`.
5. **Add an exporter engine**: add its name to `known_engine` in `routes.cpp` (and the panel/SDK side, outside this part).
