# backend-plugins — part 1: headers of the plugin machine, room history (lag compensation)

## What this part is

Ansekai is a game backend. A game owner writes small programs in Luau (a fast, sandboxed Lua dialect). Ansekai calls them **plugins** when they answer client calls (rpc), react to events (hook) or run on a timer (job). A **loop** is a plugin that stays alive between steps, and a **room** is one match of a game that is driven by such a loop (a "room template" is its code). **Main** is the central server, a **node** is an extra server that hosts rooms, and the **home** of a game is the server that holds the game's database. **Tsunagi** is the io_uring network engine under all of this. **Kumi** is the visual layer that produces Luau.

This part covers six headers and one source file of the `backend/src/plugins` and `backend/include/ansekai/plugins` folders:

- `history.hpp` and `history.cpp`: the "last second of hit shapes" of a room. A shooter game records where each player's hit boxes were on every tick. When a shot arrives late, the code can ask "where were things when that player pulled the trigger?" This is called lag compensation (rewind).
- `code_cache.hpp`: the compiled code of plugins, loops and rooms, kept by its bytes. The `.cpp` is in a later part.
- `physics.hpp`: the interface of the Jolt (3D) and Box2D (2D) physics glue. The `.cpp` files are in later parts.
- `replica.hpp`: the room state table that players see, with delta updates. The `.cpp` is in a later part.
- `routes.hpp`: the HTTP routes and entry points for plugins. The `.cpp` is in a later part.
- `vm.hpp`: the Luau machine interface (compile, inspect, run, LoopMachine, RoomLink). The `.cpp` is in a later part.

Only `history.cpp` has its body in this part. For the others, this part describes the contract (what each declaration promises) and who uses it.

## How it works from start to finish

A room's life with history:

```
room starts (rooms.cpp)
  -> History(rate)                    ring of rate*1s + 1 frames
  -> history->begin(wall_seconds())   first frame
  -> LoopMachine(..., room link)      Luau code loads; vm.cpp sees room_history() != nullptr
        and calls history::open(state, room)   -> table ansekai.history
every tick (rooms.cpp)
  -> history->begin(now)              new frame = copy of the last frame
  -> Luau tick:  ansekai.history.record(id, {head = {sphere=..., radius=..}, body = {...}})
a shot message comes
  -> Luau: ansekai.history.raycast(shot_time, origin, dir, dist, {player = shooter})
        read_lookup clamps the time -> History::raycast -> cast -> at(time) -> ray_shape per shape
        returns {id, part, point, normal, distance, at}
```

The ring: `frames_` is a fixed vector. `next_` is where the next frame goes. `count_` is how many frames hold a time. Age 0 is the newest frame, age `count_-1` the oldest. Rewinding to a time finds the two frames around it and blends them.

## Files

### `backend/include/ansekai/plugins/history.hpp` — public types and class of the room history

The header forward-declares `lua_State` and `RoomLink` so it needs no Luau include. Everything lives in `ansekai::plugins::history`.

#### Constants `kMaxBodies`, `kMaxParts`, `kMaxPartNames`, `kKeptSeconds`, `kDefaultRewind`, `kRewindSlack`, `kDefaultDelay`
Limits and defaults. 128 bodies per frame, 8 parts per body (like head and body), 32 different part names per room, 1.0 second kept, default rewind 0.5 s, slack 0.05 s on top of ping plus delay, default drawing delay of the SDK 0.1 s. Used by `history.cpp` and nothing else. See the table below.

#### `using Vector = std::array<float, 3>`
A 3D point or direction. 2D games use x and y and ignore z.

#### `enum class Kind : uint8_t { Sphere, Capsule, Box }`
The three shape types. Stored in `Shape::kind`.

#### `struct Shape`
One hit shape. Fields: `kind`, `part` (index into the room's part-name list, not the name itself, to save memory), `flat` (true if it came from a 2D `circle` or `rect`), `radius`, and two vectors `a` and `b`. Meaning of `a` and `b` depends on kind: a sphere has its center in `a`; a capsule goes from `a` to `b` and has `radius`; a box has its center in `a` and **half** its size in `b`. A 2D circle and rect are a flat sphere and flat box where z means nothing.

#### `struct Hit`
Result of a raycast: body `id`, `part` name (a real string), `point`, `normal`, `distance` along the ray.

#### `struct Touch`
Result of an overlap: body `id` and `part` name.

#### `struct Pose`
One body of one moment: `id` and its `shapes`. Returned by `at`.

#### `class History`
The ring buffer. One per room. It is not thread-safe by itself. The room code calls it from the room's one job at a time (see "Things that bite").

- `explicit History(int rate)`: size the ring for the tick rate of the room.
- `void begin(double time)`: open a new frame.
- `bool record(const std::string &id, std::vector<Shape> shapes)`: put a body into the newest frame. False when the frame is full or no frame exists yet.
- `void forget(const std::string &id)`: drop a body from the newest frame.
- `std::optional<uint8_t> part_index(const std::string &name)` and `const std::string &part_name(uint8_t index) const`: turn part names into small numbers and back.
- `double oldest() const`, `double newest() const`: times of the oldest and newest frames, 0 when empty.
- `std::vector<Pose> at(double time) const`: all bodies at a time (blended).
- `raycast`, `overlap`, `raycast2d`, `overlap2d`: tests against the history at a time.
- `std::size_t memory() const`: approximate bytes held, used for the room's memory meter.

Private: `struct Body {id, first, count}` is an entry in a frame (where its shapes start in the frame's shape list, and how many). `struct Frame {time, bodies, shapes}` is one tick. `frame_at(age)`, `cast(...)`, `touch(...)` are the shared workers. Members: `frames_`, `next_`, `count_`, `part_names_`.

#### `void open(lua_State *state, RoomLink &room)`
Declared here, defined in `history.cpp`. Pushes the `ansekai.history` table. Called only from `vm.cpp` when the machine has a room whose `room_history()` is not null.

### `backend/src/plugins/history.cpp` — the history ring, the shape math and the Lua functions

Three layers in one file: (1) an anonymous namespace with small vector math and ray/overlap tests, (2) `History` methods, (3) a second anonymous namespace with the Lua binding functions and `open`.

File-level constants (outside any namespace, in the global scope):

- `kMaxCoordinate = 1e6f`: any coordinate with more than this absolute value is refused by the Lua reader.
- `kMaxRadius = 1e4f`: largest radius accepted.
- `kFlatDepth = kMaxCoordinate`: half the depth of a 2D `rect`. It is as deep as the world so z can never miss it.
- `kMaxDistance = 1e6f`: default and maximum ray length.
- `kTiny = 1e-8f`: "nearly zero", used to avoid dividing by zero.

#### Math helpers (anonymous namespace)

- `add`, `sub`, `scale`, `dot`: plain vector operations.
- `normalized(a)`: unit vector. If the length is tiny it returns `{0,1,0}` instead of NaN.
- `lerp(a, b, amount)`: point between a and b.
- `nearest_on_segment(point, a, b)`: the point of segment a-b nearest to `point` (clamped to the ends). A zero-length segment returns `a`.
- `ray_sphere(origin, direction, center, radius)`: distance along the ray, or nothing. A ray that starts inside the sphere (c <= 0) hits at distance 0. A sphere behind the ray (b > 0) is a miss. Direction must be unit length.
- `ray_capsule(origin, direction, a, b, radius)`: first checks if the origin is already inside (returns 0). Then tests the cylinder side with the quadratic (qa, qb, qc); the hit counts only if t >= 0 and the point lies between the ends. Otherwise tests the two end spheres and takes the nearer. If the segment is a point (qa tiny) only the end-sphere path runs.
- `ray_box(origin, direction, center, half)`: slab test of the three axes for an axis-aligned box (it never rotates). A ray parallel to an axis must start between that slab's planes. Returns `near`, which starts at 0 so an origin inside the box returns 0.
- `normal_of(shape, point, direction)`: surface normal at a hit point. Sphere: from center. Capsule: from nearest axis point. Box: the axis along which the point is deepest relative to the half size, with the sign of the offset. The last line (negative direction) is a fallback no real kind reaches.
- `ray_shape(shape, origin, direction)`: switch over kinds to the right ray test.
- `sphere_touches(shape, center, radius)`: does a test sphere touch a shape. Sphere and capsule: distance from center to the nearest point on the shape's core against `radius + shape.radius`. Box: clamp the center into the box to find the nearest point, then compare to `radius` (a box has no radius of its own).
- `on_plane(shape)`: view a shape from above for 2D tests. Sets z of `a` to 0. For a box sets `b[2] = kFlatDepth`, otherwise `b[2] = 0`.
- `same_shapes(first, second)`: two poses of a body can be blended only if the same count, kinds, parts and flat flags are in the same positions.
- `ignored(ignore, id)`: is the id in the ignore list.

#### `History::History(int rate)`
Makes `frames_` with `max(1, ceil(rate * kKeptSeconds)) + 1` entries. A 128 Hz room gets 129 frames (the extra one means one full second is covered). Called from `rooms.cpp` when a room starts (`room->rate`) and by `Draft` in `rooms/routes.cpp` with rate 1 (a stand-in room used when a template is only checked).

#### `History::begin(double time)`
Takes the slot at `next_`. If there is a previous frame (and it is not the same slot, which happens when the ring has one slot) it copies its bodies and shapes, because "the bodies stay where they were until the code says something new". Otherwise it clears. Sets the time, advances `next_`, raises `count_` up to the ring size. When the ring is full the oldest frame is simply overwritten. Called by `rooms.cpp` at room start and every tick (also for a room with no tick function, each time it looks at its players).

#### `History::record(id, shapes)`
Returns false if there is no frame (`count_ == 0`). Finds the newest frame. If the body is new and the frame already has `kMaxBodies` bodies it returns false. Otherwise calls `forget(id)` to remove an old entry of the same body, appends the body (`first` = current shape count, `count` = number of shapes), and appends the shapes. Note `first` is `uint16_t` and `count` is `uint8_t`, which is why parts are limited to 8 per body and bodies to 128 (128*8 = 1024 shapes, fits). Called by the Lua `record`.

#### `History::forget(id)`
Removes a body from the newest frame only. Older frames keep it, so a shot at an old time can still hit a player who has since died. Erases its shapes and shifts `first` of every later-stored body down by `count`. No-op if there is no frame or the body is not there. Called by `record` and the Lua `forget`.

#### `History::part_index(name)`
Linear search in `part_names_`. Returns the index, or adds the name if there is room, or returns nothing when 32 names exist. Not const because it can add a name. Called by `read_shape` in the Lua layer.

#### `History::part_name(index)`
Returns the name. No bounds check: the index must come from `part_index`. Called when building results.

#### `History::oldest()` / `History::newest()`
Time of `frame_at(count_-1)` and `frame_at(0)`. Return 0 with no frames.

#### `History::frame_at(age)` (private)
Returns null if `age >= count_`. Otherwise `frames_[(next_ + size*2 - 1 - age) % size]`. The `size*2` keeps the subtraction from going negative.

#### `History::at(time)`
Returns every body at the time.
1. No frames: empty list.
2. Start with `after = before = newest`. If `time < newest.time`, walk from age 1 to older frames, looking for the first frame with `time <= wanted`. That frame is `before`, the next newer one is `after`. If none is old enough, both are the oldest frame (so a time outside the second gives the nearest edge frame).
3. `span = after.time - before.time`; `amount` = how far between them (0..1), 1 if span is 0.
4. Take the **nearer** frame as the base (so bodies that exist only in the nearer frame appear; bodies that exist only in the farther frame are dropped). For each body, if the other frame has the same body with `same_shapes`, interpolate `a`, `b` and `radius` between the two. If the shapes differ it keeps the nearer frame's shapes unblended.
Cost: for each body a linear search in the other frame's bodies (so at most 128*128 comparisons per call). Called by `cast`, `touch` and the Lua `at`.

#### `History::raycast` / `raycast2d` / `cast`
`raycast` and `raycast2d` call `cast(..., plane=false/true)`. In `cast`: if `plane`, z of origin and direction is zeroed, and a direction that is then near zero (a ray straight along z) returns nothing. The direction is normalized. For every non-ignored pose and every shape (flattened with `on_plane` in 2D) it runs `ray_shape`. A hit is kept only if `t <= distance` and nearer than the best so far. The `Hit` gets point = origin + direction*t, the normal, and `t`. Returns nothing when nothing is hit.

#### `History::overlap` / `overlap2d` / `touch`
Same pattern. `touch` returns a `Touch` for every shape (not every body) touched; one body can appear several times, once per part.

#### `History::memory()`
Sums `frames_.capacity() * sizeof(Frame)`, per frame the capacities of bodies and shapes, each body id's capacity and the names of the parts. Called in `rooms.cpp` when it computes `room->memory`.

#### Lua layer (second anonymous namespace)
Every function gets the `RoomLink` as upvalue 1.

- `room_of(state)`: reads the RoomLink pointer from `lua_upvalueindex(1)`.
- `history_of(state)`: `*room_of(state).room_history()`. It does not check for null, because `open` is called only when it is non-null.
- `finite(state, value, limit, what)`: raises a Lua error if the value is NaN, infinite or larger than the limit in absolute value; else returns it as float. This is the guard against NaN/huge numbers poisoning the math.
- `read_vector(state, index, what)`: accepts a Luau vector or a table with `x`, `y`, `z` (all numbers). Each part is limited by `kMaxCoordinate`. Errors "`<what>` must be a vector".
- `read_point(state, index, what)`: same but only x and y, z is 0. Used by 2D calls.
- `push_vector(state, v)`: pushes a Luau vector.
- `read_radius(state, shape, part)`: reads field `radius` of the shape table. Required, limited to `kMaxRadius`, not negative.
- `read_shape(state, history, part, shape)`: parses one part table. Checks it is a table, gets the part index (error "a room has 32 part names at most"), then looks for the keys in order: `sphere` (+ `radius`), `capsule` (a table of two vectors, not itself a vector, + `radius`), `box` (+ `size`, stored as half-sizes of absolute values), `circle` (flat sphere + `radius`), `rect` (flat box + `size` as width and height; depth is `kFlatDepth`). If none is present it errors. The first key found wins. Note a 3D `box` center uses `read_vector`, a `rect` uses `read_point`.
- `push_shapes(state, history, shapes)`: the reverse: builds a table `partname = {sphere/circle = pos, radius}` etc. Box sizes are doubled again so what Lua gets matches what it wrote. A 2D rect's size gets z = 0. If two shapes share a part name, the later one overwrites the earlier (not possible through `record` because part names are table keys).
- `read_id(state, index)`: string of 1 to 128 chars (`kMaxIdSize`), else a Lua error.
- `text_of(state, index)`: a name or an id. A longer text than one can be names nothing and comes back empty.
- `struct Lookup { double time; std::vector<std::string> ignore; }`.
- `read_lookup(state, time_index, options)`: the heart of the lag-compensation rules. Reads the wanted time (must be finite). Default max rewind 0.5 s. If an options table is given: `maxRewind` (clamped 0..1 s); `ignore` (a single string or an array of up to 256 strings, read until the first non-string); `player` (a string): the shooter is added to the ignore list, and the rewind is limited to `min(rewind, ping(player) + delay + kRewindSlack)` where `delay` is `options.delay` (clamped 0..0.5) or `kDefaultDelay`; with no ping known yet the ping counts as 0. The final time is `clamp(wanted, now - rewind, now)` where `now = room.room_time()`. This means a cheating client cannot ask for a time further back than its own ping allows.
- `record` (Lua `ansekai.history.record(id, parts)`): reads the id, requires a table of parts keyed by name (a non-string key is an error, so is a name longer than 128 characters), at most 8 parts, each parsed by `read_shape`. Sorts shapes by part index so every tick has the same order (needed for blending). Calls `History::record`; false becomes the error "the history holds 128 bodies at most". Returns nothing.
- `forget` (Lua `forget(id)`): calls `History::forget`.
- `cast(state, plane)`: shared by `raycast` and `raycast2d`. Arguments: time, origin, direction, optional distance (default `kMaxDistance`), optional options. Returns nil for a miss, or a table `{id, part, point, normal, distance, at}` where `at` is the real time used after clamping. Example: `ansekai.history.raycast(shot.time, eye, aim, 100, {player = shooter})`.
- `raycast`, `raycast2d`: thin wrappers.
- `touch(state, plane)`: arguments: time, center, radius, options. Returns an array of `{id, part}`.
- `overlap`, `overlap2d`: wrappers.
- `at` (Lua `at(time, id?, options?)`): without an id returns a table of every body id to its parts; with an id returns that body's parts or nil. The options argument is the 3rd one.
- `oldest`, `newest`: push the frame times as numbers.

#### `void ansekai::plugins::history::open(lua_State *state, RoomLink &room)`
Creates the table with the nine functions `record`, `forget`, `raycast`, `overlap`, `raycast2d`, `overlap2d`, `at`, `oldest`, `newest`. Each is a C closure whose upvalue is a light userdata pointing to the room. The table is made read-only (`lua_setreadonly`). It leaves the table on the stack; `vm.cpp` then stores it as field `history` of the `ansekai` table, next to `ansekai.room` (so the Lua name is `ansekai.history`, not `ansekai.room.history`).

### `backend/include/ansekai/plugins/code_cache.hpp` — compiled code that is kept

#### `using Bytecode = std::shared_ptr<const std::string>`
Compiled code that several runs share. A run holds its own pointer, so code that leaves the cache lives until the last run with it ends.

#### `class CodeCache`
Code under a key that never means anything else, like a published version. `CodeCache(limit)` takes the most bytes it holds; `find(key)` returns the code or nothing and marks it as just used; `keep(key, code)` stores it and lets go what waited longest; `bytes()` is what it holds now. One mutex, any thread. Private: `entries_` (a list, the last used first), `places_` (key to its place in the list; the keys are views into the entries), `limit_`, `bytes_`.

#### `Bytecode compiled(key, source)`
The bytecode of a key from the one cache of the server; `source` is only asked when it isn't there. Empty when there is no source or it doesn't compile. Users: `plugins/routes.cpp`, `loops/loops.cpp`, `rooms/rooms.cpp`.

### `backend/include/ansekai/plugins/physics.hpp` — interface of the physics glue

#### Constants
- `kMaxWorlds = 4`: worlds per machine (2D and 3D together).
- `kGameWorlds2D = 256`: 2D worlds one game may have in the whole process (Box2D is built with 4096 for everyone).
- `kMaxBodies = 4096`: bodies in one world. `kDefaultBodies = 1024`. A world may ask for fewer with `maxBodies`.
- `kMaxStepSeconds = 0.25`: a longer step is cut so one call cannot hold the thread.
- `kMaxCollisionSteps = 4`.

#### `struct Host`
What one machine gives physics: pointers `lua_memory` and `max_memory` (so physics can see Luau memory and the shared limit), `std::atomic<int64_t> bytes` (what Jolt and Box2D hold), `code_end` and `run_end` (when the time of the code that runs now is over, `deadline()` gives the first of the two), `worlds` (count) and `game` (whose machine; its 2D worlds count for that game). Lives as long as the machine. `vm.cpp` holds it in a `unique_ptr`; `worlds/shapes.cpp` has a static one for its own use.

#### `void start()`
Set up Jolt once per process (its memory goes through `allocate`). Called in `worlds/shapes.cpp` and defined in `physics.cpp`.

#### `class Tree`
Keeps the tree of a Jolt system in shape. Jolt finds what touches what through a tree with a fixed number of nodes and ends the process when there is none left; a body that joins alone makes the tree deeper, and the nodes of bodies that left come back only when it is built again. `room_for(bodies)` is the number to make a system with when it may hold that many, whoever makes it keeps the number of bodies below what was asked for. `joined(system)` is called for each body that joins and builds the tree again after 96 of them. Used by the worlds of the code and the world of a room.

#### `void open(lua_State*, Host&)` / `open_2d(...)`
Push `ansekai.physics` (Jolt) and `ansekai.physics2d` (Box2D). Every world made counts against the host.

#### `void open_room_world(lua_State*, RoomLink&)` / `open_room_sync(...)`
Push `ansekai.room.world` (raycast and castShape against the world of the room) and `ansekai.room.sync` (where synced objects are, as the room last accepted them). `vm.cpp` calls the first only if the room has a world, the second for every room.

#### `void *allocate(size, alignment)` / `void release(block)`
All memory of the two engines goes here and every block remembers which machine paid. Defined in `physics_memory.cpp`.

#### `class Paying`
RAII: while alive, blocks made on this thread are billed to the given host. Constructor takes a `Host&`, remembers the previous host (`before_`) and the destructor restores it. Copy is deleted. Used in `worlds/shapes.cpp` and in the physics .cpp files.

### `backend/include/ansekai/plugins/replica.hpp` — room state table with delta updates

The "replica" is a map of string keys to string values that the room code writes and that every player sees. Players receive only what changed since the state they have. After the first time, a key travels as a small number.

#### Constants
`kMaxKeySize = 200`, `kMaxValueSize = 16 KiB`, `kMaxKeys = 10000`, `kMaxBytes = 2 MiB`, `kKeptRemovals = 512` (how many changes a removal is remembered), `kMaxRemovals = 10000` and `kMaxRemovedBytes = 1 MiB` (how much of them is remembered at once, the oldest goes first). A player that missed a removal nobody remembers gets the whole state.

Packet type bytes of the binary room protocol (a player's packet starts with one of these, JSON starts with a brace): client to server `kCall 0x81` (id, type, data, a reply follows), `kInput 0x82` (message, no reply), `kAck 0x83` (newest state it has), `kPong 0x84` (time of a ping), `kMove 0x85` (where one of its synced objects is now); server to client `kReply 0x91`, `kEvent 0x92`, `kState 0x93`, `kPing 0x94`, `kSync 0x95`. Used by `rooms.cpp` and `webtransport/server.cpp`.

#### `struct Viewer`
What one player has: `base` (the change it has, 0 is nothing; it knows the number of every key that was there then) and `reliable` (every packet arrives, so what is sent counts as had, otherwise it has a change when it acks it).

#### `class Replica`
- `bool set(key, value)`: write a value (binary format); false when a limit is hit.
- `const std::string *get(key) const`, `bool remove(key)`.
- `std::vector<std::string> keys(prefix) const`: keys with a prefix; empty prefix means all.
- `uint32_t flush()`: close writes since the last call into one new change, return its number. Called by the room once per step (`rooms.cpp`).
- `uint32_t current() const`: the number of the newest change (`seq_`).
- `std::string delta(Viewer&, double time, bool binary) const`: what a player is missing; empty if it has everything. Binary packets start with `kState`, JSON is a `room.state` event; both carry the room time.
- `void ack(Viewer&, uint32_t seq) const`: an unreliable player confirms a change.
- `std::size_t memory() const`: the keys with their values and what is remembered of removals, used in the room memory meter.
Private: `Entry {id, born, seq, value}`, `Removal {seq, id, born, key}`, `forget_removal()`, `entries_` (map), `removed_` (deque), `removed_bytes_`, `forgotten_` (the newest change with a removal that isn't in the list anymore), `bytes_`, `seq_`, `next_id_` (starts at 1), `dirty_`.
(The bodies are in `replica.cpp`, a later part.)

#### `void open(lua_State*, RoomLink&)`
Push `ansekai.room.state` for the room code.

### `backend/include/ansekai/plugins/routes.hpp` — routes and entry points of plugins

Includes the HTTP router and players headers.

- `void add_routes(http::Router&)`: adds `/api/plugins` (for game clients) and `/api/game/plugins` (for the panel). Called once from `main.cpp` at startup (`ansekai::plugins::add_routes(server.router())`), after the routes of `cache`. The handlers live in `plugins/routes.cpp` (a later part).
- `players::GameAccess call_access(const GameAccess &general, const nlohmann::json &params)`: the settings a call of an rpc follows. A plugin with its own settings has them under `plugin:<id>`. Every connection asks this before the gate. Called in `players/routes.cpp`.
- `std::string lane_of(const GameAccess&)`: tells the client that this call has its own road (lane); empty when it follows the module. Called in `players/routes.cpp`.
- `http::Response client_call(access, method, params, token)`: run a game client's call; "every connection ends here". Called in `players/routes.cpp` in a dispatch next to `data`, `realtime`, `storage`, `cache` and `rooms`.
- `void fire(game_id, hook, player_id)`: tell the plugins about an event. They run on their own threads so a slow one cannot hold up a sign in. Called in `players/routes.cpp` with `player.registered`, `player.signed_in` and `player.verified`.
- `void run_due_jobs()`: start jobs whose time came. Called from a step named "jobs" in `main.cpp`.

### `backend/include/ansekai/plugins/vm.hpp` — the Luau machine

#### `struct Handler`
`kind` (rpc, hook or job), `name`, `public_call` (clients may call it), `every_seconds` (job period).

#### `struct Compiled`
`bytecode` and `error` (empty when the code is good).

#### `struct Inspection`
`handlers` and `error`: what the top of the code offers.

#### `enum class Outcome`
`Done`, `Failed` (the plugin called `ansekai.fail`; an answer, not a bug), `Crashed` (error in the code), `TimedOut`, `OutOfMemory`.

#### `struct Run`
The request for one run: `access` (reference; the module whose game is the only one the code may touch), `plugin` and `bytecode` (references, so they must outlive the call), `kind`, `name`, `params` (JSON), `player_id` (optional).

#### `struct RunResult`
`outcome` (default `Crashed`), `value`, `code` (what `ansekai.fail` said), `error` (only the game owner sees it), `logs`, `micros` (time inside the code, waits for the database not counted), `cpu_micros` (billed), `byte_seconds` (peak memory times run time).

#### `struct Tick`
One step of a loop: `phase` (start, tick, stop; a room also has join, leave, message), `player`, `message` (JSON of what a player sent), `seconds` since the last tick, `count`, `rate`, `budget` (microseconds allowed inside the code), `before_data` (callback run before the first call that reaches data, so a step that never does costs no transaction).

#### `struct TickResult`
`outcome`, `code`, `error`, `logs`, `micros`, `cpu_micros`, `waited_for_data` (it failed because the database or the home of the game was slow or away, or another run held the data; loops and rooms don't count that against the code).

#### `class RoomLink`
Abstract interface of what code of a room can reach in its room. The rooms module implements it (`rooms.cpp`), and `Draft` in `rooms/routes.cpp` (a stand-in used to check a template, where nothing reaches the room). Pure virtuals: `room_id`, `room_data` (JSON the room opened with), `room_players`, `room_send(player, json)` (false if not there), `room_broadcast`, `room_kick`, `room_close(result_json)` (ends the room after this step), `room_time` (seconds since 1970; the SDK learns it from pings), `room_ping(player)` (round trip in seconds, empty before the first answer). Virtuals with defaults: `room_history()` (null), `room_state()` (null), `room_world()` (null), `room_object_holder(id)` (empty string), `room_object_reclaim(index)` (nothing), `room_synced(owner)` (empty JSON array), `room_spectate(player, on)` (false), `remote()` (false), `call_home(...)` (returns `{"error": "this room has no home to call"}`).
Nested `struct HomeAnswer { json value; std::shared_future<json> later; }`: when a call needs a trip to the home server, `later` is set and the code waits while the room goes on. `call_home` runs `ansekai.<module>.<name>` with arguments on the home; the answer is `{"n": count, "values": {"1": ...}}` or `{"error": text}`.

#### `class LoopMachine`
A machine that stays between ticks, so variables survive. One thread at a time, but it may change threads between steps. Constructor `(GameAccess access, std::string name, const std::string &bytecode, RoomLink *room = nullptr)` loads the code and runs its top. A room gives its link. `error()` is the load error. `has(phase)` says whether the code offers a phase. `step(tick)` runs a step; a phase the code lacks does nothing. `memory()` returns bytes held. Non-copyable. State is hidden behind a `unique_ptr<State>` (pimpl). Users: `loops/loops.cpp` and `rooms/rooms.cpp`.

#### `Compiled compile(const std::string &source)`
Source to bytecode. Bytecode must come only from here, because Luau does not verify bytecode. Callers: `code_cache.cpp`, and the checks of code in `plugins/routes.cpp`, `loops/loops.cpp` and `rooms/routes.cpp`.

#### `Inspection inspect(name, bytecode, game_id)`
Runs the top of the code to find what it offers. It cannot touch data.

#### `RunResult run(const Run&)`
Runs one handler in a fresh machine; nothing stays and nothing reaches another run. Called in `plugins/routes.cpp`.

#### `db::Limits run_limits()` / `step_limits(phase)` / `write_limits()`
What the caller gives the `db::Transaction` of a run, or of a step of a loop or a room: how long one statement may take and how long it may wait for a row that another run holds. A run has three seconds for a statement, a step one; both wait one second for a row. A `leave` and a `stop` come once and save the last words of a player or a room, they have four. `write_limits` is for the writes of a room on another server, which had its answer already: four and a half. The machine only looks at the time between calls, so these end the call itself.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| history `kMaxBodies` | 128 | bodies in one frame |
| history `kMaxParts` | 8 | parts of one body |
| history `kMaxPartNames` | 32 | different part names per room |
| history `kKeptSeconds` | 1.0 | how long frames are kept |
| history `kDefaultRewind` | 0.5 s | default furthest look back |
| history `kRewindSlack` | 0.05 s | added to ping + delay |
| history `kDefaultDelay` | 0.1 s | SDK drawing delay of other players |
| `kMaxCoordinate` | 1e6 | largest coordinate |
| `kMaxRadius` | 1e4 | largest radius |
| `kFlatDepth` | 1e6 | half depth of a 2D rect |
| `kMaxDistance` | 1e6 | default ray length |
| `kTiny` | 1e-8 | zero guard |
| id length | 1 to 128 | body id in Lua |
| ignore list | 256 | max entries read |
| `maxRewind` option | 0..1 s | clamp |
| `delay` option | 0..0.5 s | clamp |
| physics `kMaxWorlds` | 4 | per machine |
| physics `kGameWorlds2D` | 256 | 2D worlds per game in the process |
| physics `kMaxBodies` / `kDefaultBodies` | 4096 / 1024 | per world |
| physics `kMaxStepSeconds` | 0.25 | step cut |
| physics `kMaxCollisionSteps` | 4 | collision steps |
| replica `kMaxKeySize` | 200 | bytes of a key |
| replica `kMaxValueSize` | 16 KiB | bytes of a value |
| replica `kMaxKeys` | 10000 | keys |
| replica `kMaxBytes` | 2 MiB | total |
| replica `kKeptRemovals` | 512 | changes a removal is remembered |
| replica `kMaxRemovals` / `kMaxRemovedBytes` | 10000 / 1 MiB | removals remembered at once |
| history `kMaxIdSize` | 128 | bytes of an id and of the name of a part |
| packet bytes | 0x81-0x85 client, 0x91-0x95 server | see replica section |

## Things that bite

- History holds copies, not live data. A body must be recorded **every tick** with `record`. `begin` copies the last frame, so an un-recorded body stays at its old place, and `forget` is the only way to remove it from new frames (older frames still hold it, on purpose).
- `record` before the first `begin` returns false (`count_ == 0`), which Lua reports as the "holds 128 bodies at most" error. Rooms call `begin` at start, so this only matters for new callers.
- `first` is `uint16_t` and `count` is `uint8_t` in `Body`. Raising `kMaxBodies` or `kMaxParts` far enough would overflow them.
- `at` only blends when `same_shapes` is true, and shapes are sorted by part index in `record`. If a body changes its set of parts between ticks it will snap instead of blend.
- Blending follows the **nearer** frame: a body that exists only in the farther frame is missing from the result.
- `part_index` can only add names; names are never freed for the life of the room, and the limit (32) is per room.
- `history_of` dereferences `room_history()` without a null check. `open` must only be called when it is non-null (`vm.cpp` checks).
- The time is always clamped to `[now - rewind, now]`. A client claiming a shot time in the future is moved back to now; a very old time is moved forward. Always pass `{player = shooter}` for shots, otherwise the player is not excluded from the hit test and the ping limit is not applied.
- The 2D calls (`raycast2d`, `overlap2d`) work on shapes made by `circle`/`rect`, but a 3D shape also gets flattened by `on_plane`. Mixing both in one room works but is rarely wanted.
- `luaL_errorL` aborts the Lua function with a C++ exception, so the destructors of C++ objects that are alive (`std::string`, `Lookup`, `std::vector<Shape>`) run, for example in `record` and `read_lookup`.
- `RunResult::error` is for the game owner only. Do not send it to players.
- `Run` holds references; the strings must outlive `run`.
- `LoopMachine` belongs to one thread at a time. Do not call `step` from two threads together.
- `History::memory` counts capacities, so it only grows over a room's life.

## How to change it

1. **Add a new shape type to history (for example an oriented box).** In `history.hpp` add a value to `Kind`. In `history.cpp` add a branch in `ray_shape`, `normal_of`, `sphere_touches`, and a key in `read_shape` and `push_shapes`. Check `same_shapes` and the blend in `History::at` (it only lerps `a`, `b` and `radius`; a rotation would need its own field in `Shape`).
2. **Add a new Lua function to `ansekai.history`.** Write a `static int` function in the second anonymous namespace of `history.cpp` using `history_of(state)`, validate input with `read_id`, `read_vector`, `finite`. Add `{"name", function}` to the `functions` array in `open`. Update the Lua type definitions or docs elsewhere (unclear: where the Luau type stubs live; they are not in this part).
3. **Change how far back a shot may look.** Edit `kDefaultRewind`, `kKeptSeconds`, `kRewindSlack` or `kDefaultDelay` in `history.hpp`. If `kKeptSeconds` grows, memory grows with it, since `History(rate)` allocates `rate * kKeptSeconds + 1` frames; also review `read_lookup`, which clamps `maxRewind` to `kKeptSeconds`.
4. **Give a room link a new ability.** Add a virtual with a harmless default to `RoomLink` in `vm.hpp`, override it in the room class in `rooms/rooms.cpp`, then expose it as a Lua function in the part of `vm.cpp` that builds `ansekai.room`. Keep the `Draft` class in `rooms/routes.cpp` working through the default.
5. **Add a new packet type to the room protocol.** Add the byte constant in `replica.hpp` (client 0x8x, server 0x9x), handle it in `rooms.cpp` where packets are read, and in `webtransport/server.cpp` where kinds are checked.
