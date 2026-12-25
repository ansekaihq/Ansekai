# backend-plugins — part 2: physics (Jolt 3D, Box2D 2D), physics memory, room state (replica)

## What this part is

Words first. **Ansekai** is the game backend. A **plugin** is a Luau script (Luau is a small, safe Lua dialect) that a game developer uploads; the server runs it inside a sandbox called a **machine** (one Luau VM with a memory limit). A **room** is a live match that players join; a room runs its plugin in its own machine. A **node** is one server of the fleet, **main** is the central server. **Tsunagi** is the io_uring network engine, **Kura** is the object store, **Kumi** is the visual/Luau scripting; none of those are touched here. A **world** here is a physics world (a box of bodies that move under gravity). Do not confuse it with the room's `RoomWorld` (the "scene" world from `ansekai/worlds/room_world.hpp`), which is a separate thing that this part only calls into. A **sync** is the physics sync feature: objects of a room that clients move and the server checks. A **Self packet** is not used in this part.

This part has four files:

1. `physics.cpp` exposes the 3D physics engine **Jolt** to Luau as `ansekai.physics`. It also builds two small tables for rooms: `ansekai.room.world` (ray and shape casts against the room's scene world, plus handles to move synced objects) and `ansekai.room.sync` (read where the synced objects are). What it shares with the world of a room is in `physics_step.hpp` (the layers) and `step_time.hpp` (the time of a step).
2. `physics2d.cpp` does the same for the 2D engine **Box2D** as `ansekai.physics2d`.
3. `physics_memory.cpp` is the shared allocator for both engines. Every block they allocate is counted against the machine that asked for it, so physics cannot eat memory without the machine's limit noticing.
4. `replica.cpp` is the **room state**: a key/value map that the room's plugin writes with `ansekai.room.state.set(...)` and that every player in the room receives as small deltas (only what changed). It has the `Replica` class (the data and the delta logic) and the Luau functions.

The public header for the physics side is `include/ansekai/plugins/physics.hpp`; for the state it is `include/ansekai/plugins/replica.hpp`. Both are read as part of this chunk because the .cpp files implement them.

## How it works from start to finish

Physics, from a plugin's point of view:

```
vm.cpp (building the machine)
  context.physics = new Host        (one Host per machine)
  Host.lua_memory / max_memory      -> point at the machine's counters
  physics::open(state, host)        -> ansekai.physics   (Jolt, 3D)
  physics::open_2d(state, host)     -> ansekai.physics2d (Box2D, 2D)
  (rooms only) physics::open_room_world / open_room_sync

Luau:  local w = ansekai.physics.world({maxBodies = 100})
         -> make_world: checks memory, checks world count, builds World
       w:addBox({size = vector.create(1,1,1), position = ...})
         -> add_box -> add_body: makes a body, returns a Body userdata
       w:step(1/60)   -> World::system.Update(...)
       body:position()
```

Every function that can allocate in the engines creates a `Paying paying(host)` object first. `Paying` sets a thread-local pointer to the host; `allocate()` in `physics_memory.cpp` reads that pointer, writes the owner into a small header in front of the block, and adds the block size to `host.bytes`. `release()` reads the header and subtracts. So the count is right even when the block is freed later on another call or from a destructor. `vm.cpp` adds `host.bytes` to Luau's own memory when it checks the machine limit (the allocator callback and the memory report), and `check_room` in the physics files stops a call early when both together are at or above the limit.

Room state:

```
plugin: ansekai.room.state.set("score", {a = 1})
   -> state_set -> write_value (Luau value -> binary bytes) -> Replica::set
room tick (rooms.cpp):  replica.flush()            -> close the writes into change number N
per player seat:        replica.ack(viewer, acked) -> (unreliable players only)
                        replica.delta(viewer, time, binary) -> packet or "" (nothing new)
```

`flush` bumps the change counter only if something was written. `delta` compares the player's `Viewer.base` (the change it has) with the current number and sends only newer entries. Keys travel as small numbers after the first time (binary mode). JSON clients get a `room.state` event with the key names.

## Files

### `include/ansekai/plugins/physics.hpp` — the public face of the physics code

Declares the limits, the `Host`, the open functions, the allocator and `Paying`.

#### Constants `kMaxWorlds`, `kGameWorlds2D`, `kMaxBodies`, `kDefaultBodies`, `kMaxStepSeconds`, `kMaxCollisionSteps`
Limits listed in the settings table below. Used by `physics.cpp`, `physics2d.cpp`.

#### `struct Host`
What one machine gives physics. It lives as long as the machine. Fields: `lua_memory` and `max_memory` are pointers to the machine's counters (set by `vm.cpp` before `open`); `bytes` is an atomic count of bytes held by Jolt and Box2D for this machine (atomic because a block can be freed on another thread); `code_end` and `run_end` point to the times when the code that runs now has to end, `deadline()` gives the first of the two; `worlds` is how many worlds the machine has (2D and 3D together); `game` is the game id, used to count 2D worlds per game. Created in `vm.cpp` (`std::make_unique<Host>`); `game` is set in `vm.cpp` when a machine is made or run. `worlds_host()` in `worlds/shapes.cpp` has its own static Host for scene shapes.

#### `start()`, `open()`, `open_room_world()`, `open_room_sync()`, `open_2d()`
Declarations, described under their definitions below.

#### `allocate(size, alignment)` and `release(block)`
Declarations of the shared allocator.

#### `class Paying`
RAII guard: constructor sets the paying host for this thread, destructor restores the previous one. Not copyable.

### `include/ansekai/plugins/step_time.hpp` — the end of a step

#### `class StepTime`
The time of a step, for the worlds of Jolt and of Box2D. A step has no end of its own: thousands of bodies in one place all touch each other. `start(end)` sets when it is over. `ask()` is called for every pair, for every contact of Jolt and for everything a fast 2D body looks at, and reads the clock at every 64th call; `over()` says whether the time ran out.

### `include/ansekai/plugins/physics_step.hpp` — layers, and the end of a step

What the worlds of the code (`physics.cpp`) and the world of a room (`worlds/room_world.cpp`) both give Jolt.

#### `kStill`, `kMoving`, `kStillLayer`, `kMovingLayer` and `class Layers`
Two object layers and the matching broad-phase layers. Static bodies are "still", everything else is "moving". `Layers` tells Jolt which belongs to which. `GetBroadPhaseLayerName` exists only when Jolt profiling macros are defined.

#### `class LayerVsBroadPhase`, `class LayerPairs`
Collision rules: two bodies collide unless both are still, what never moves doesn't collide with itself. Once the time is over the answer is no for everything, so the step ends soon after. Each world has its own two, with its own `StepTime`.

#### `class ContactTime` (ContactListener)
`OnContactValidate` takes every contact until the time is over, then it refuses the rest of the pair: a whole level is one body, two bodies can have thousands of contacts.

### `src/plugins/physics.cpp` — Jolt 3D physics for Luau, and the room world/sync tables

The file starts with constants, then an anonymous namespace of helpers and Luau functions, then the public `open` functions. Luau functions here follow the Luau C API: they get a `lua_State *`, read arguments from the stack, push results, and return how many results they pushed. `luaL_errorL` raises a Luau error (it unwinds the call; it never returns).

#### Constants `kWorldTag`, `kBodyTag`
Userdata tags 41 and 42. A tag tells Luau which metatable (method table) a userdata value has. Must not clash with other tags (2D uses 43 and 44).

#### `kMaxSize`
10000 meters. Any coordinate or size beyond is rejected as a mistake (stops NaN and huge values from breaking Jolt).

#### `kStepLength`
1/60 second. A step is cut into collision steps of about this length.

#### `kMaxContacts`
1024. Only this many "new contact" pairs are kept per step; more are dropped silently.

#### `kMinPairs`
64. Lower bound for the pair table size of a world.

#### `kJoinedAtOnce`
96. The tree of a world is built again after this many bodies joined (`Tree::joined`). A search through a much deeper one would run out of its stack and miss bodies.

#### `allocate_block(size)` / `reallocate_block(block, old_size, new_size)`
Adapters given to Jolt (`JPH::Allocate`, `JPH::Reallocate`). They forward to `physics::allocate`/`release` with 16-byte alignment. `reallocate_block` allocates a new block, copies `min(old, new)` bytes, frees the old one; returns null if allocation failed (the old block is then freed anyway, which is how the code is written).



#### `class Contacts` (a `ContactTime`)
Jolt calls `OnContactAdded` for pairs that touch for the first time. It stores the two body ids in `added` while the list is under `kMaxContacts`. No lock: the step runs on one thread (single-threaded job system).

#### `struct World`
One physics world: `host`, a malloc temp allocator, a single-threaded job system, the `StepTime` with the two filters, the `Contacts` listener, `last_contacts` (what the last step produced), `max_bodies` (what the code asked for), the `Tree` and the `JPH::PhysicsSystem`. The system is declared last on purpose: members are destroyed in reverse order, so the system goes first while the listener is still alive. The destructor does `host->worlds--`. Not copyable. Created by `make_world` inside a `shared_ptr`.

#### `struct WorldHandle`, `struct BodyHandle`
The data stored inside Luau userdata. `WorldHandle` holds a `shared_ptr<World>`. `BodyHandle` holds a `shared_ptr<World>` plus the `JPH::BodyID`. A body therefore keeps its world alive even if the plugin drops the world variable.

#### `start_jolt()`
Runs once per process (`std::call_once`). Replaces Jolt's allocator functions with the counted ones, creates `JPH::Factory::sInstance`, calls `JPH::RegisterTypes()`. Called by `open` and by `physics::start`.

#### `host_of(state)`
Reads the Host pointer from upvalue 1 of the running C function (an upvalue is a value attached to a C closure when it is created).

#### `check_room(state, host)`
Raises "physics ran out of memory" if Luau memory plus physics bytes is at or above the machine limit. Called at the start of anything that makes a world, a body or a cast shape.

#### `finite(state, value, what)`
Checks a number is finite and within +-`kMaxSize`; returns a float, else raises an error naming `what`.

#### `read_vector(state, index, what)`
Reads a 3D vector from the stack. Accepts a Luau vector, or a table with `x`,`y`,`z` or with items 1..3. Uses raw reads on purpose, so a table with a metatable `__index` cannot run plugin code in the middle of a call (it could delete the body that was just checked). Errors if neither form or if a value is not finite.

#### `push_vector(state, vec)`
Pushes a Luau vector from a `JPH::Vec3`.

#### `has_option(state, options, name)`
For option tables like `{mass = 3}`. If the argument is missing/nil, returns false. If it is not a table, raises "options must be a table". Otherwise pushes the field and returns true, **leaving the value on the stack**; the caller must pop it. If the field is nil it pops and returns false.

#### `vector_option`, `number_option`, `flag_option`
Wrappers on `has_option`: get a vector, a number checked against `[low, high]`, or a boolean. Each pops what it pushed and returns a fallback when absent. `number_option` errors on non-number, NaN or out of range.

#### `motion_option(state, options)`
Reads `motion` as `"dynamic"` (default), `"static"` or `"kinematic"` and returns the Jolt motion type; otherwise raises an error.

#### `world_at(state, index)`
Returns the `World&` from a world userdata or raises a type error ("world").

#### `body_at(state, index)`
Returns the `BodyHandle&` or raises a type error ("body").

#### `live_body(state, index)`
Like `body_at` but also errors "this body was removed" if the body is no longer added to the system.

#### `push_body(state, world, id)`
Creates a body userdata (placement-new of `BodyHandle`) with the body metatable.

#### `shared_world(state, index)`
Like `world_at` but returns the `shared_ptr` (so a function can keep the world alive while it works, e.g. when it pushes bodies that keep the world).

#### `make_world(state)` (Lua: `ansekai.physics.world(options)`)
Creates a world. Steps: `Paying`; `check_room`; refuse if `host.worlds >= kMaxWorlds`; read `maxBodies` (1 to `kMaxBodies`, default `kDefaultBodies`) and `gravity` (default 0,-9.81,0); make the `World`, `host.worlds++`; `system.Init(Tree::room_for(bodies), 0, pairs, pairs, ...)` where pairs = max(2*bodies, `kMinPairs`); set gravity and contact listener; push a `WorldHandle`. Returns 1 value. Example: `local w = ansekai.physics.world({maxBodies = 200, gravity = vector.create(0,-20,0)})`.

#### `add_body(state, shape_settings)`
Common part of `addBox/addSphere/addCapsule`. Reads from argument 2: `motion`, `position`, `rotation` (Euler angles in radians), `friction` (0 to 10, default 0.2), `restitution` (bounciness, 0 to 1), `sensor` (a sensor reports touches but does not push), `velocity`, `mass` (0.001 to 1e6; when given, Jolt calculates inertia from it). Creates the shape (error if Jolt cannot), creates and adds the body. Static bodies are not activated. If the world holds `max_bodies` already it raises "this world is full, ask for more with maxBodies". Tells the `Tree` that a body joined. Pushes the body. Has `Paying` and `check_room`.
Edge: when `mass` is present, the code pops the stack value left by `has_option` before `number_option` reads it again.

#### `size_of(state, value, what)`
Checks `0.001 < value <= kMaxSize` and returns a float. Used for sizes, radius, height.

#### `add_box`, `add_sphere`, `add_capsule` (Lua: `world:addBox/addSphere/addCapsule(options)`)
Require argument 2 to be a table. Box: `size` vector (default 1,1,1), turned into half extents; the rounded-edge radius is limited to half of the smallest half extent. Sphere: `radius` (default 0.5). Capsule: `radius` (0.5) and `height` (1), where `height` is the whole straight part; Jolt wants half of it, so it is divided by 2. All call `add_body`.

#### `step_world(state)` (Lua: `world:step(seconds)`)
Runs the simulation. Errors if seconds is not finite or not above zero. Seconds is capped at `kMaxStepSeconds` (0.25), collision steps = ceil(seconds / 1/60) clamped to 1..`kMaxCollisionSteps`. Clears `contacts.added`, starts the `StepTime` with the time the code still has (`Host::deadline`), calls `system.Update`, then moves the new contacts to `last_contacts`. Changes world state. Example: `w:step(1/60)`.

#### `cast_ray(state)` (Lua: `world:raycast(from, to)`)
Casts a ray from `from` to `to`. Returns nil when nothing is hit, else a table `{body, point, normal, fraction}`. The normal comes from a body read-lock; it stays zero if the lock fails. Note: it has `Paying` (the body userdata it creates is Lua memory, the Paying is just to be safe).

#### `read_cast_shape(state, options)`
Reads `{shape = "box"|"sphere"|"capsule", ...}` into a `worlds::CastShape` (a plain struct from `room_world.hpp`). Box uses `size`; sphere uses `radius`; capsule uses `radius` and `height` (stored as `half_height`). Raw read of `shape`. Errors for any other kind.

#### `cast_shape_of(state, options)`
Calls `read_cast_shape` and builds the real Jolt shape. Errors "the shape can't be made" if Jolt fails.

#### `room_world_of(state)`
For the room tables: upvalue 1 is a `RoomLink*`; asks it for its `RoomWorld`; errors "the room has no world" when null.

#### `array_of(vec)`, `vec_of(array)`
Convert between `JPH::Vec3` and `std::array<float,3>`.

#### `push_world_hit(state, hit)`
Pushes nil for no hit, else a table `{point, normal, fraction, depth}`.

#### `room_world_raycast(state)` (Lua: `ansekai.room.world:raycast(from, to)`)
Asks the `RoomWorld` for a ray hit. The `:` call means arguments start at index 2.

#### `room_world_cast(state)` (Lua: `ansekai.room.world:castShape(shape, from, to)`)
Reads the shape table and optional `rotation`, calls `RoomWorld::cast` with the rotation as a quaternion array.

#### `room_object_index(state)`
Reads the object index from upvalue 2.

#### `turn_of(angles)` / `angles_of(rotation)`
Euler angles (radians around x, y, z) to quaternion array and back.

#### `room_object_position`, `room_object_rotation`, `room_object_velocity`
Return the object's current state from `RoomWorld::state(index)` as a vector.

#### `room_world_taken(state)`
Before the plugin moves an object, calls `room_object_reclaim(index)` on the room link: a player that is holding (controlling) the object lets go first. "The code wins over its moves." Returns the room world.

#### `room_object_set_position`, `room_object_set_rotation`, `room_object_set_velocity`, `room_object_add_impulse`
Use `room_world_taken`, then call `place`, `set_velocity` or `add_impulse` on the world. Return 0 values.

#### `room_object_move_to(state)` (Lua: `obj:moveTo(position, seconds, rotation?)`)
Only for kinematic objects (error mentions the key otherwise). Seconds must be 0..3600. Calls `RoomWorld::move_to`. Note: it does **not** call `room_world_taken`, so it does not reclaim from a holder (unclear: whether that is intended).

#### `room_object_key`, `room_object_owner`
`key` returns the object's key text. `owner` returns the player id holding it (`room_object_holder`) or nil while the server moves it.

#### `room_world_object(state)` (Lua: `ansekai.room.world:object(key)`)
Finds an object by key (`RoomWorld::find`). Returns nil if missing. Otherwise builds a fresh read-only table of 10 methods (`kMethods`: position, rotation, velocity, setPosition, setRotation, setVelocity, addImpulse, moveTo, key, owner). Each is a C closure with two upvalues: the room link and the object index. A new table is made on every call, so cache it if you call often.

#### `cast_shape(state)` (Lua: `world:castShape(shape, from, to)`)
Moves a shape through the Jolt world and returns the first hit as `{body, point, normal, fraction, depth}` or nil. Uses `CollideWithBackFaces` and `mReturnDeepestPoint` so a shape starting inside something reports fraction 0 and a depth. Normal is the negated penetration axis (zero if the axis is tiny). Depth is clamped to 0 or more. `Paying` and `check_room` apply.

#### `list_contacts(state)` (Lua: `world:contacts()`)
Returns a list of `{a = body, b = body}` for pairs that touched first in the last step. Creates body userdata for each (up to 1024 of them).

#### `find_body(state)` (Lua: `world:body(id)`)
Finds a body by the number from `body:id()`. A number outside 0..4294967295 (NaN too) or a body not in the system returns nil.

#### `count_bodies(state)` (Lua: `world:bodyCount()`)
Number of bodies in the system.

#### `body_id`, `body_valid`
`id` returns Jolt's index-and-sequence number as a Lua number. `valid` tells whether the body is still added.

#### `body_position`, `body_rotation`, `body_velocity`, `body_spin`, `body_active`
Read-only getters through `live_body`. Rotation is Euler angles. `active` = not sleeping.

#### `body_set_position`, `body_set_rotation`, `body_set_velocity`, `body_set_spin`, `body_add_force`, `body_add_impulse`
Setters through `live_body` and `read_vector`. Position and rotation wake the body.

#### `body_move_to(state)` (Lua: `body:moveTo(position, seconds)`)
Kinematic bodies only. Seconds must be between 1/240 and 3600 (a tiny time would give infinite velocity). Uses `MoveKinematic`; the body gets there in the next step and pushes what is in the way. Keeps current rotation.

#### `body_remove(state)`
Removes and destroys the body if it is still added; does nothing otherwise. Uses `body_at` (not `live_body`), so removing twice is fine.

#### `body_equal`, `body_text`
`__eq` (same world and id) and `__tostring` (`"body <number>"`).

#### `make_type(state, tag, name, methods)`
Builds a locked metatable: `__index` is a read-only table of the methods, `__type` is the name, `__metatable` is "locked" (so the plugin cannot read or change it), and for bodies `__eq` and `__tostring`. Registered with `lua_setuserdatametatable`.

#### `physics::open(state, host)`
Calls `start_jolt`, sets userdata destructors for both tags (so the `shared_ptr`s are released when Luau collects a handle or closes), makes the "World" and "Body" types and pushes a read-only table with one function, `world`, whose upvalue is the host. `vm.cpp` stores it as `ansekai.physics`.

#### `sync_room_of`, `vector_of(json)`
Helpers for the sync table: the room link from upvalue 1; a Vec3 from a JSON array of three numbers.

#### `push_synced(state, object)`
Turns one synced-object JSON into a Luau table: `id`, `owner` (only if not empty), `prefab`, `key` (only if present), `position`, `rotation` (angles), `velocity`. Throws a JSON error if the object lacks expected fields (unclear: the room supplies it, so it should not happen).

#### `room_sync_objects(state)` (Lua: `ansekai.room.sync.objects(owner?)`)
Asks `RoomLink::room_synced(owner)` and returns a list of tables. No `:` here: first argument is the optional owner id.

#### `room_sync_position(state)` (Lua: `ansekai.room.sync.position(playerId)`)
Position of the first synced object of that player, or nil.

#### `physics::open_room_sync(state, room)`
Pushes the table with `objects` and `position`, read-only.

#### `physics::start()`
Public wrapper of `start_jolt`. Called by `worlds/shapes.cpp` and `worlds/room_world.cpp` so scene shapes and the room world can be built without a plugin. Those two files also use `Paying` with their own Host (`worlds_host()` in `shapes.cpp`, `state_->host` in `room_world.cpp`), so their memory is counted too.

#### `physics::open_room_world(state, room)`
Pushes the table with `raycast`, `castShape`, `object`, read-only. Called by `vm.cpp` for room machines.

### `src/plugins/physics2d.cpp` — Box2D 2D physics for Luau

Same shape as the 3D file, so only differences are explained. Vectors are 2D (`z` is dropped on read and pushed as 0). Rotation is a single angle in radians.

#### Constants
`kWorldTag` 43, `kBodyTag` 44, `kMaxSize` 10000, `kSubSteps` 4 (Box2D sub-steps), `kMaxContacts` 1024, `kMinPairs` 64, `kWallsOfBody` 8, `kPairBytes` 1200, `kSensorOverlaps` 65536 (sensor overlaps are outside the pair limit, so sensors are limited so that sensors times bodies stays below it), `kMinSensors` 4, `kPi`.

#### `worlds_mutex`, `worlds_of_game`
Box2D keeps all its worlds in one process-wide array, so creating and destroying one must not race (mutex). `worlds_of_game` counts 2D worlds per game id so one game cannot take every slot (limit `kGameWorlds2D`, 256; Box2D has 4096 for all games).

#### `struct World`
Fields: host, game, Box2D `b2WorldId`, `bodies`, `max_bodies`, `max_pairs` (2x bodies, min 64), `sensors`, `max_sensors` (`kSensorOverlaps / limit`, min 4), `pairs_left`, `last_contacts`. The destructor locks the mutex, destroys the Box2D world, decrements the game's count (erasing it at 0), then `host->worlds--`.

#### `struct WorldHandle`, `struct BodyHandle`
Userdata contents; the body holds a `shared_ptr<World>` and a `b2BodyId`.

#### `allocate_block(size, alignment)` and `start_box2d()`
Adapter to the counted allocator, and a once-only `b2SetAllocator` call.

#### `allow_pair(shapeA, shapeB, context)`
Box2D custom filter callback. Box2D makes a contact for every two shapes whose boxes overlap; thousands of bodies on one spot would make millions in one step. This lets only `pairs_left` new pairs in each step; others are refused until some pairs separate (Jolt does the same through its pair limit). Pairs with something the physics doesn't move, a wall or a platform, get `kWallsOfBody` more for each body the world may have: a pile that uses up all others still lies on its floor, and a bullet that stopped at a wall stays there. No pair is made that wouldn't fit into the memory the machine has left (`room_left`, `kPairBytes` a pair). Box2D asks it a second way too, before it looks at the bodies near one (`cmake/box2d-pairs.cmake`), without shapes or with the first one alone when it looks for walls and platforms: once the pairs of that kind are used up the search ends there, and that question itself takes no pair. And a third way with the second shape alone (`cmake/box2d-hits.cmake`): may a body that moves far go on looking for what it hits. That takes no pair either. Past the time of the step (`StepTime`) it says no to all three.

#### `moved_by_physics(shape)`
Is the body of this shape dynamic. Static and kinematic ones are the walls and platforms of `allow_pair`.

#### `host_of`, `check_room`, `finite`, `read_vector`, `push_vector`, `has_option`, `vector_option`, `number_option`, `flag_option`, `motion_option`, `size_of`
Same as in 3D, with 2D types. `motion_option` returns `b2_dynamicBody`, `b2_staticBody`, `b2_kinematicBody`.

#### `shared_world`, `body_at`
Type errors name `world2d` and `body2d`.

#### `live_body(state, index)`
Checks `b2Body_IsValid`; Box2D would stop the server on an old id, so every call checks first. Errors "this body was removed".

#### `push_body`, `number_of(id)`
`number_of` makes a Lua number `index1 * 65536 + generation` from the body id.

#### `make_world(state)` (Lua: `ansekai.physics2d.world(options)`)
Same checks as 3D (memory, `kMaxWorlds`), `maxBodies`, `gravity`. The userdata is created first: if Luau ran out of memory after Box2D gave a slot, the slot would leak. Under the mutex it checks the game's share (`kGameWorlds2D`) and calls `b2CreateWorld`. Errors: game share used, or the process has no free slot. Then `host.worlds++`, builds the `World`, installs `allow_pair` as the custom filter.

#### `add_body(state, area, make_shape)` (template)
Common code for shapes. Errors when the world has `max_bodies` bodies. Options: `motion`, `position`, `angle` (+-1000 pi), `velocity`, `fixedRotation`, `bullet` (continuous collision for fast bodies), `friction` (default 0.6), `restitution`, `sensor`, `mass`. Sensors are limited by `max_sensors`. Contact events are turned on (off by default in Box2D) and sensor events too. Density = mass / area, so the body has the mass asked (default mass equals the area, density 1). Increments `bodies` and `sensors`.

#### `add_box`, `add_circle`, `add_capsule`
Box: `size` as 2D vector (default 1,1). Circle: `radius` (0.5). Capsule: `radius` and `length` (the straight part, standing up).

#### `step_world(state)`
Sets `pairs_left = max_pairs - current contact count` and starts the time of the step, which ends with the time of the code (`Host::deadline`), steps with `min(seconds, kMaxStepSeconds)` and `kSubSteps`, then reads the begin events right away (they last only until the next step, and a removed body would take its shapes along). Contact begin events and sensor begin events both go into `last_contacts` (up to 1024).

#### `cast_ray`
`b2World_CastRayClosest`; returns nil or `{body, point, normal, fraction}`. There is no `castShape` in 2D.

#### `list_contacts`, `find_body`, `count_bodies`
`find_body` rebuilds a `b2BodyId` from the number and checks it is valid and belongs to this world (the world part of the id must match). `count_bodies` returns the counter kept by this code.

#### Body functions
`body_id`, `body_valid`, `body_position`, `body_angle`, `body_velocity`, `body_spin` (a number here), `body_active`, `body_set_position`, `body_set_angle`, `body_set_velocity`, `body_set_spin`, `body_add_force`, `body_add_impulse`, `body_move_to` (kinematic only, 1/240 to 3600 seconds, `b2Body_SetTargetTransform`), `body_remove` (gives back the sensor slot, destroys, decrements `bodies`), `body_equal`, `body_text` (`"body2d <n>"`). Same rules as the 3D ones.

#### `make_type`, `physics::open_2d(state, host)`
Same as 3D. `open_2d` calls `start_box2d`, sets destructors, makes types "World2D" and "Body2D", pushes `{world = ...}`. Stored by `vm.cpp` as `ansekai.physics2d`.

### `src/plugins/physics_memory.cpp` — the counted allocator

Both engines call these functions for every block. Each block has a header so `release` knows who paid.

#### `struct Header`
16-byte aligned: `base` (pointer from malloc), `owner` (pointer to a host's `bytes`, or null), `size` (total bytes, used for the count).

#### `thread_local Host *current`
The host whose call runs on this thread. Blocks made outside any call (for example while building the engine) belong to nobody (owner null).

#### `Paying::Paying(host)` / `Paying::~Paying()`
Constructor remembers the old pointer with `std::exchange` and sets the new one; destructor restores. Nesting works.

#### `physics::allocate(size, alignment)`
Allocates `size + alignment + sizeof(Header)` with malloc, aligns the user pointer, writes the header just before it, adds the total to the owner's `bytes`. Returns null if malloc fails. Alignment is at least that of the header.

#### `physics::release(block)`
Null is fine. Reads the header, subtracts size from the owner, `free(base)`. Passing a pointer that did not come from `allocate` is undefined.

### `include/ansekai/plugins/replica.hpp` — public face of the room state

Defines limits, packet type bytes, `Viewer` and `Replica`.

#### Constants `kMaxKeySize` (200), `kMaxValueSize` (16 KB), `kMaxKeys` (10000), `kMaxBytes` (2 MB), `kKeptRemovals` (512), `kMaxRemovals` (10000), `kMaxRemovedBytes` (1 MB)
See the settings table.

#### Packet bytes `kCall` 0x81, `kInput` 0x82, `kAck` 0x83, `kPong` 0x84, `kMove` 0x85 (client to server); `kReply` 0x91, `kEvent` 0x92, `kState` 0x93, `kPing` 0x94, `kSync` 0x95 (server to client)
The first byte of a binary room packet. JSON packets start with `{`, so the two formats cannot be mixed up. Used by `rooms.cpp`, `rooms/sync.cpp` and `webtransport/server.cpp`.

#### `struct Viewer`
What one player has: `base` (the change number it has, 0 = nothing) and `reliable` (true when every packet arrives, so what was sent counts as had). A player that has a change knows the number of every key that was there then, so nothing else has to be kept for it.

#### `class Replica`
Data: `entries_` (key to `Entry{id, born, seq, value}`, `born` is the change that made the key), `removed_` (a deque of `Removal{seq, id, born, key}`), `removed_bytes_`, `forgotten_` (the newest change with a removal that is not in the list anymore), `bytes_`, `seq_` (the current change number), `next_id_` (next key number, starts at 1), `dirty_`. Public inline functions: `current()` returns `seq_`; `memory()` returns what the keys, their values and the remembered removals take (the room adds it to its memory report in `rooms.cpp`). `kNode` = 96 is what a key takes besides its text and its value. Only the job that holds the room busy touches it (comment in `rooms.cpp`), so there is no lock.

### `src/plugins/replica.cpp` — the room state and its Luau functions

#### `Replica::set(key, value)`
`value` is already in binary format. New key: refused (false) if there are `kMaxKeys` keys or total bytes would pass `kMaxBytes`; otherwise stored with a fresh id and `seq = seq_ + 1` (the next change), `dirty_ = true`. Existing key: if the value is identical, returns true and changes nothing (players do not get it again). If the new total would pass `kMaxBytes`, false. Otherwise the value and seq are replaced. Note the `seq_ + 1`: writes belong to the change that `flush` will close.

#### `Replica::get(key)`
Pointer to the stored value bytes or null.

#### `Replica::remove(key)`
Returns false when absent. Otherwise subtracts bytes, remembers a `Removal` with the key's id and the next seq, erases the entry, sets dirty. A key that came and went inside one change was never sent to anyone, so nothing is remembered of it. Past `kMaxRemovals` or `kMaxRemovedBytes` the oldest removals go. The id is never reused (`next_id_` only grows).

#### `Replica::forget_removal()` (private)
Takes the oldest removal out of the list and notes its change in `forgotten_`: a player that has an older one gets the whole state.

#### `Replica::keys(prefix)`
All keys that start with the prefix, sorted. Empty prefix returns all. Cost is linear in the number of keys.

#### `Replica::flush()`
If dirty: clear the flag, `seq_++`, and forget removals that are older than `kKeptRemovals` changes. Returns `seq_`. Called by `rooms.cpp` once per room tick before sending.

#### `Replica::delta(viewer, time, binary)`
Builds what the viewer is missing; returns "" if `viewer.base == seq_`. A viewer is "full" when `base == 0` or `base < forgotten_` (it missed a removal nobody remembers, so it gets everything). Changes are entries with `seq > base` (or all if full). Removals are those between `base` and `seq_`. A reliable viewer hears only of keys it has (`born <= base`); an unreliable one hears of all of them, it may have seen a packet with the key that it didn't ack yet. Two output forms:
- JSON: `{"event":"room.state","seq","full","time","set":{key: value-as-json},"removed":[keys]}`. `viewer.base = seq_` immediately.
- Binary: `kState`, varint seq, byte full, f64 time, then the list of keys defined now (id + text), then all changes (id + raw value), then removed ids. A key's name is sent until the viewer has a change with it (`born > base`, or full), after that only its number.
After a binary packet a reliable viewer has it: `base = seq_`. For an unreliable viewer nothing is assumed, the base moves when an ack arrives.

#### `Replica::ack(viewer, seq)`
Only for unreliable viewers, and only when `viewer.base < seq <= seq_`. Sets `base = seq`. Called by `rooms.cpp` with `seat.acked` before each `delta`.

#### `replica_of(state)`
Gets the room's `Replica` from upvalue 1 (a `RoomLink`) via `room_state()`.

#### `read_key(state, index)`
Key must be text of 1 to 200 bytes in UTF-8, the clients read the keys as text; else error.

#### `is_list(state, index, length)`
True when the table's raw length equals its number of entries (so keys are 1..n). Walks the table with `lua_next`.

#### `write_value(state, index, writer, depth)`
Converts a Luau value to the binary wire format. Types: nil, boolean, number, string, vector, table. Errors: depth above `wire::kMaxDepth`; output already bigger than `kMaxValueSize` (`check_size`, asked while writing, because one table can contain the same table many times, and before a text or the names of a table are copied); the time of the code, asked at every table through the interrupt of the machine; too deep for the Luau stack; a function, userdata, etc. A table that is a non-empty list becomes a list; any other table must have only text keys and becomes a map with **sorted** keys, so the same table always gives the same bytes and writing it again changes nothing. An empty table becomes an empty map.

#### `push_value(state, reader, depth)`
The reverse: reads one value from bytes and pushes it. Returns false for broken data, too deep, or no stack space. Handles Nil, False, True, Int (zig-zag varint, then to a double), Float, Text, Vector, List, Map. Tables are created with a size hint capped at 1024. Note that Int and Float both come back as Luau numbers.

#### `state_set(state)` (Lua: `ansekai.room.state.set(key, value)`)
Nil value removes the key. Otherwise writes to bytes, checks size, calls `Replica::set`; errors with the key/MB limits if refused. Returns 0.

#### `state_get(state)` (Lua: `.get(key)`)
Returns the value or nil; errors "a value of the state is broken" if decoding fails.

#### `state_delete(state)` (Lua: `.delete(key)`)
Returns true if the key existed.

#### `state_keys(state)` (Lua: `.keys(prefix?)`)
Returns a sorted list of key names.

#### `replica::open(state, room)`
Pushes a read-only table with `set`, `get`, `delete`, `keys`, each a closure holding the room link. `vm.cpp` places it as `ansekai.room.state` (room machines only).

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kMaxWorlds` | 4 | Worlds per machine, 2D and 3D together |
| `kGameWorlds2D` | 256 | 2D worlds one game may hold in the process (Box2D has 4096 in all) |
| `kMaxBodies` | 4096 | Bodies per world (`maxBodies` option) |
| `kDefaultBodies` | 1024 | Default `maxBodies` |
| `kMaxStepSeconds` | 0.25 | Longest step; longer is cut |
| `kMaxCollisionSteps` | 4 | Most Jolt collision steps in one `step` |
| `kStepLength` (3D) | 1/60 | Target length of one collision step |
| `kSubSteps` (2D) | 4 | Box2D sub-steps |
| `kMaxSize` | 10000 | Largest coordinate or size in meters |
| `kMaxContacts` | 1024 | Contact pairs kept per step |
| `kMinPairs` | 64 | Minimum pair table size |
| `kSensorOverlaps` | 65536 | 2D: sensors times bodies must stay below this |
| `kMinSensors` | 4 | 2D: least sensors a world may have |
| `kWorldTag`/`kBodyTag` | 41/42 (3D), 43/44 (2D) | Luau userdata tags |
| `kMaxKeySize` | 200 | Longest state key |
| `kMaxValueSize` | 16 KB | Largest encoded state value |
| `kMaxKeys` | 10000 | Most state keys per room |
| `kMaxBytes` | 2 MB | Most state bytes (keys plus values) |
| `kKeptRemovals` | 512 | Changes a removal is remembered; who missed one that is forgotten gets a full state |
| `kMaxRemovals` / `kMaxRemovedBytes` | 10000 / 1 MB | Removals remembered at once |
| `kJoinedAtOnce` | 96 | Bodies that join before the tree of a world is built again |
| `moveTo` seconds | 1/240 to 3600 (body), 0 to 3600 (room object) | Allowed times |
| option ranges | friction 0 to 10, restitution 0 to 1, mass 0.001 to 1e6 | Body options |

## Things that bite

- `Paying` must be alive before any engine call that can allocate. Without it, blocks belong to nobody and escape the memory limit. Setters like `body_set_velocity` skip it because they do not allocate (unclear: whether Jolt can allocate there).
- Freed blocks must go back through `physics::release`, never `free`. Engines are given only the counted functions.
- `has_option` leaves the value on the stack. Every reader must pop it. The `mass` option reads twice for that reason.
- Raw reads (`lua_rawgetfield`) are required for options and vectors: a plugin metatable could run code mid-call and remove the body or world just checked.
- Whoever makes a `PhysicsSystem` makes it with `Tree::room_for`, keeps the number of its bodies below what was asked for and calls `Tree::joined` for each body: Jolt ends the process when its tree has no node left.
- A step that ran out of time leaves the world as it is then: some things that touch went through each other. The code is out of time too, so its tick fails.
- The World member order matters: the `PhysicsSystem` goes last so it is destroyed first.
- Box2D worlds: handle created before `b2CreateWorld`; the mutex covers create and destroy; the per-game count must match. `World`'s destructor decrements both counts.
- Removing a 2D sensor must give back the sensor slot (`body_remove`).
- Contact lists are cut at 1024 without a warning.
- `Replica::set` stamps `seq_ + 1`; without a `flush()` nobody sees the write. Do not call `delta` before `flush` in a tick.
- Key ids are never reused, so removing and re-adding a key sends its name again.
- Unreliable players only advance `base` through `ack`. If acks stop, the player gets everything since its `base` again and again, and the whole state once a removal it missed is forgotten.
- `write_value` drops metatables and numbers keep only double precision; mixed tables (list part plus text keys) are errors, and an empty table comes back as an empty map (not a list).
- A cap on binary payload: a state change must fit packets of the transport; `webtransport/server.cpp` only sends datagrams for `kState`, `kPing`, `kSync` up to `kMaxDatagram`.
- `room_object_move_to` does not reclaim from a holding player, unlike the other setters.

## How to change it

1. **Add a method to a 3D body** (for example `setFriction`): write `static int body_set_friction(lua_State *)` in the anonymous namespace of `physics.cpp` using `live_body`, `read_vector` or `luaL_checknumber` and `finite`; add `{"setFriction", body_set_friction}` to the Body list in `physics::open`. Do the 2D version in `physics2d.cpp` (`open_2d`). Add `Paying` if the call can allocate.
2. **Add a new shape to the 3D world** (for example cylinder): write `add_cylinder` that checks the option table, builds a `JPH::CylinderShapeSettings`, calls `add_body`; register `addCylinder` in the World list in `open`; include the Jolt header at the top. For casts, also extend `worlds::CastShape` and `read_cast_shape`/`cast_shape_of`.
3. **Change a limit**: edit the constants in `physics.hpp` (worlds, bodies, step) or `replica.hpp` (key, value, total sizes). Check the memory per world in a test before raising `kMaxWorlds`.
4. **Add a field to the room state API** (for example `count`): add a method to `Replica` in `replica.hpp`/`replica.cpp`, write `state_count` in the anonymous namespace, and add it to `functions[]` in `replica::open`.
5. **Add a method to a room world object**: write `room_object_<name>` in `physics.cpp`, use `room_world_taken` if it moves the object, then add the pair to `kMethods` in `room_world_object` and bump the `std::array` size (it is `10`).
