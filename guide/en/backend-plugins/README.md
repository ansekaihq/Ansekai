# backend-plugins: module index

Language: English. Turkish version: [../../tr/backend-plugins/README.md](../../tr/backend-plugins/README.md).
Architecture of the module (flows, threads, failures, recipes): [backend/src/plugins/ARCHITECTURE.md](../../../backend/src/plugins/ARCHITECTURE.md).

## What this module is, in plain words

**Ansekai** is a game backend. A game owner needs server code, so Ansekai lets them write small programs in **Luau** (a fast, sandboxed Lua dialect made by Roblox). These programs are called **plugins**. A plugin can register three kinds of **handlers**:

- `rpc`: a game client calls it by name (like a remote function).
- `hook`: it runs when something happens, for example `player.signed_in`.
- `job`: it runs every N seconds.

A **loop** is a bigger kind of script that stays alive between steps and has the phases `start`, `tick`, `stop`. A **room** is one live match of a game, driven by a loop (a "room template" is its code), and room code also hears `join`, `leave`, `message` and `cheat`. **Kumi** is the visual scripting layer; its graphs are turned into Luau before they reach this module.

This module (`backend/src/plugins` and `backend/include/ansekai/plugins`) is the **plugin machine**. It does four things:

1. It compiles Luau and runs it in a locked sandbox with strict limits (memory, time, number of server calls) and gives it the `ansekai` API (Player Data, realtime, storage, cache, rooms, mail, physics, the room itself).
2. It exposes the HTTP routes that the panel (the admin website) and the game clients use to manage and call plugins, and it runs hooks and jobs on a small thread pool.
3. It gives rooms three extras: physics (Jolt for 3D, Box2D for 2D), a shared state table that players receive as small changes (`Replica`), and a short history of hit shapes for lag compensation (`History`).
4. It counts physics memory against the machine that asked for it.

Other words you will meet: **Main** is the central server, a **node** is an extra server that hosts rooms, the **home** of a game is the server that holds the game's database, a **remote room** is a room on a node that is not the home (its data calls travel to the home). **Tsunagi** is the io_uring network engine under everything, and **Kura** is the object store behind `ansekai.storage`. A **world** in the physics files is a physics world (bodies under gravity); a **sync** is the physics sync feature where clients move objects and the server checks them.

## Where it sits in the system

```
Panel editor ----HTTP----> plugins/routes.cpp ----compile/inspect/run----> plugins/vm.cpp
Game client  ----HTTP----> players/routes.cpp -> plugins::client_call ----> (same)
players/routes.cpp (sign in) -> plugins::fire    --pool thread-------------> (same)
main.cpp tick "jobs"         -> plugins::run_due_jobs -> pool ------------> (same)
loops/loops.cpp, rooms/rooms.cpp, rooms/routes.cpp -> LoopMachine (vm.cpp)
rooms/network.cpp -> compile + run (two built-in scripts for remote rooms)
rooms/rooms.cpp   -> History / Replica / physics::open_room_*  (room extras)

vm.cpp calls: data, db, cache, realtime, rooms, storage, game_mail, usage (CPU meter),
              physics (physics.cpp, physics2d.cpp), replica, history
```

Who calls it was checked with grep: `main.cpp` calls `add_routes` and `run_due_jobs`; `players/routes.cpp` calls `fire`, `call_access`, `lane_of` and `client_call`.

## File to what it holds to where it is explained

| File | What it holds | Where |
|---|---|---|
| `backend/include/ansekai/plugins/code_cache.hpp` | `CodeCache` and `compiled`: the compiled code of plugins, loops and rooms | [part 1](part-1.md#files) |
| `backend/src/plugins/code_cache.cpp` | The cache of the server (128 MB of code) | [part 4](part-4.md#files) |
| `backend/include/ansekai/plugins/history.hpp` | Types and class of the room history (ring of recent frames of hit shapes) | [part 1](part-1.md#files) |
| `backend/src/plugins/history.cpp` | History ring, shape math (ray, sweep, overlap), the `ansekai.history` Lua functions | [part 1](part-1.md#files) |
| `backend/include/ansekai/plugins/physics.hpp` | Interface of the physics glue: `Host`, `Tree`, `open*` functions, `Paying`, limits | [part 1](part-1.md#files), [part 2](part-2.md#files) |
| `backend/include/ansekai/plugins/replica.hpp` | Room state table, packet bytes, `Viewer`, `Replica` | [part 1](part-1.md#files), [part 2](part-2.md#files) |
| `backend/include/ansekai/plugins/routes.hpp` | Public entry points: `add_routes`, `call_access`, `lane_of`, `client_call`, `fire`, `run_due_jobs` | [part 1](part-1.md#files), [part 3](part-3.md#files) |
| `backend/include/ansekai/plugins/vm.hpp` | Luau machine interface: `compile`, `inspect`, `run`, `LoopMachine`, `RoomLink`, results | [part 1](part-1.md#files), [part 4](part-4.md#files) |
| `backend/include/ansekai/plugins/step_time.hpp` | The time of a step of a 2D or 3D world: `StepTime` | [part 2](part-2.md#files) |
| `backend/include/ansekai/plugins/physics_step.hpp` | Layers of the two kinds of Jolt worlds and how they ask for the time of a step: `Layers`, `LayerVsBroadPhase`, `LayerPairs`, `ContactTime` | [part 2](part-2.md#files) |
| `backend/src/plugins/physics.cpp` | Jolt 3D as `ansekai.physics`, plus `ansekai.room.world` and `ansekai.room.sync` | [part 2](part-2.md#files) |
| `backend/src/plugins/physics2d.cpp` | Box2D 2D as `ansekai.physics2d` | [part 2](part-2.md#files) |
| `backend/src/plugins/physics_memory.cpp` | Counted allocator used by both engines (`Paying`, `allocate`, `release`) | [part 2](part-2.md#files) |
| `backend/src/plugins/replica.cpp` | `Replica` data and delta logic, `ansekai.room.state` functions | [part 2](part-2.md#files) |
| `backend/src/plugins/routes.cpp` | Panel routes, client route, `execute`, hooks, jobs, thread pool | [part 3](part-3.md#files) |
| `backend/src/plugins/vm.cpp` | Sandboxed machine, the whole `ansekai` API, limits, `compile`/`inspect`/`run`, `LoopMachine` | [part 4](part-4.md#files) |

Each part also has the sections "Settings, constants and limits" ([1](part-1.md#settings-constants-and-limits), [2](part-2.md#settings-constants-and-limits), [3](part-3.md#settings-constants-and-limits), [4](part-4.md#settings-constants-and-limits)), "Things that bite" ([1](part-1.md#things-that-bite), [2](part-2.md#things-that-bite), [3](part-3.md#things-that-bite), [4](part-4.md#things-that-bite)) and "How to change it" ([1](part-1.md#how-to-change-it), [2](part-2.md#how-to-change-it), [3](part-3.md#how-to-change-it), [4](part-4.md#how-to-change-it)).

The parts in short:

- [part 1](part-1.md): the six headers and `history.cpp`.
- [part 2](part-2.md): `physics.cpp`, `physics2d.cpp`, `physics_memory.cpp`, `replica.cpp`.
- [part 3](part-3.md): `routes.cpp`.
- [part 4](part-4.md): `vm.cpp` and `code_cache.cpp`.

## Key concepts

- **Machine**: one Luau VM with a memory limit. A one-shot run builds a fresh machine and throws it away. A `LoopMachine` keeps one alive.
- **Handler**: a function the script registers (`ansekai.rpc`, `ansekai.on`, `ansekai.every`), found by the key `kind:name`.
- **Top of the code**: the code outside any handler. It runs once to register handlers, with no database access.
- **Outcome**: how a run ended: `Done`, `Failed` (the script called `ansekai.fail`), `TimedOut`, `OutOfMemory`, `Crashed`.
- **One run, one transaction**: `execute` commits only on `Done` and not on a dry run. Realtime changes are held until the commit.
- **Version**: a published copy of the source. A version never changes, so its bytecode is kept under its number in one cache for plugins, loops and rooms (`plugins::compiled`, 128 MB; what wasn't used for the longest time goes first).
- **Lane**: the hooks of a game, or its jobs, in the thread pool, so one game cannot fill the queue and its jobs do not push out its hooks.
- **Replica**: the room state table sent to players as deltas, with a change number (`seq`) and a per-player `Viewer`.
- **History**: a fixed ring of frames used to rewind hit shapes to the time a shot was fired.
- **Paying**: a small guard that tells the physics allocator which machine to charge.
- **Remote room turn**: in a remote room, only one handler at a time may wait for Player Data from the home.

## Reading order for a newcomer

1. This README, then the first two sections of [ARCHITECTURE.md](../../../backend/src/plugins/ARCHITECTURE.md).
2. [part 4](part-4.md): the machine. Everything else hands code to it. Read "How it works from start to finish", then the constants.
3. [part 3](part-3.md): how code gets in (panel and client routes) and how hooks and jobs are queued. Read `execute` carefully.
4. [part 1](part-1.md): the headers, so you know the public contracts (`vm.hpp` first).
5. [part 2](part-2.md): room state (`replica.cpp`) first, then physics, because they are used only by rooms and plugins that ask for them.
6. [part 1](part-1.md) again for history (lag compensation), when you work on shooters.
7. The "How to change it" sections, to see the shape of a normal change.
