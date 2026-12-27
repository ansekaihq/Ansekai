# Architecture of `backend/src/plugins`

Turkish version: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md). Module index: [guide/en/backend-plugins/README.md](../../../guide/en/backend-plugins/README.md). Detailed per-function parts: [part 1](../../../guide/en/backend-plugins/part-1.md), [part 2](../../../guide/en/backend-plugins/part-2.md), [part 3](../../../guide/en/backend-plugins/part-3.md), [part 4](../../../guide/en/backend-plugins/part-4.md).

Words first. **Ansekai** is the game backend. A **plugin** is a Luau script (Luau is a sandboxed Lua dialect) that a game owner uploads. It registers **handlers**: `rpc` (a client calls it by name), `hook` (runs on an event such as `player.signed_in`), `job` (runs every N seconds). A **loop** is a script that stays alive between steps (`start`, `tick`, `stop`). A **room** is a live match driven by a loop; room code also hears `join`, `leave`, `message`, `cheat`. **Kumi** is the visual scripting that turns into Luau. **Main** is the central server, a **node** is an extra server hosting rooms, the **home** of a game is the server with its database; a **remote room** runs on a node that is not the home. **Tsunagi** is the io_uring network engine, **Kura** the object store. A **machine** is one Luau VM with a memory limit. A **world** here is a physics world; **sync** is the physics sync feature (clients move objects, the server checks).

## 1. The parts and how they talk

```
                  +-------------------------------+
 Panel (admin) -->|                               |
 Game client   -->| routes.cpp                    |--compile/inspect/run-->+---------+
 players/routes   | (HTTP, execute, hooks, jobs,  |                        | vm.cpp  |
  fire()       -->|  thread pool), code_cache.cpp |<------RunResult--------| Luau    |
 main.cpp tick -->|                               |                        | sandbox |
  run_due_jobs    +-------------------------------+                        +----+----+
                                                                                |
 loops/loops.cpp, rooms/rooms.cpp, rooms/routes.cpp --LoopMachine-------------->|
 rooms/network.cpp -------------------------- compile + run ------------------>|
                                                                                |
         vm.cpp opens into each machine:                                        v
           ansekai.data / realtime / storage / cache / rooms  -> other modules
           ansekai.mail                  -> game_mail/order.cpp (a mail in line, inside of the transaction of the run)
           ansekai.physics / physics2d   -> physics.cpp / physics2d.cpp (Jolt / Box2D)
                                             \__ physics_memory.cpp (counted allocator)
           ansekai.room.state            -> replica.cpp   (only if the room has a Replica)
           ansekai.history               -> history.cpp   (only if the room has a History)
           ansekai.room.world / .sync    -> physics.cpp   (room scene world and synced objects)
```

- `vm.hpp` is the contract between `routes.cpp`, the other modules and `vm.cpp`. `RoomLink` is the abstract class a room implements so Luau can talk to it (send, broadcast, kick, state, world, history). `LoopMachine` is the machine that is kept alive.
- `code_cache.cpp` keeps published bytecode for plugins, loops and rooms in one cache (`plugins::compiled`); it calls `compile` when the code isn't there.
- Direction of knowledge: `vm.cpp` knows the physics, replica and history modules (it calls their `open` functions). They do not know `vm.cpp`; they reach the machine only through a `Host` (physics) or a `RoomLink` (replica, history, room world).
- Callers (checked by grep): `main.cpp` calls `add_routes` and `run_due_jobs`; `players/routes.cpp` calls `fire`, `call_access`, `lane_of`, `client_call`; `loops/loops.cpp`, `rooms/rooms.cpp`, `rooms/routes.cpp` build `LoopMachine`; `rooms/network.cpp` calls `compile` and `run`.

## 2. Main data flows

### 2.1 Publishing a plugin (panel)

```
panel_save    -> plugins.source / graph (draft, nothing runs)
panel_publish -> read_panel_call -> put_live:
                   compile -> (error?) 400 code_error
                   inspect -> handlers list (error?) 400 code_error
                   new plugin_versions row -> rebuild plugin_handlers
                   (job turns kept by name) -> plugins.live_version = n
panel_rollback-> put_live with an old version's source (new row or reuse: see part 3)
```

### 2.2 A client calls an rpc

```
POST /api/plugins/call
  http_call: JSON object? -> request_access(..., "plugins") -> call_access (own settings?)
           -> lane_of (header X-Ansekai-Lane) -> check_gate (rate, limits, peer rules)
           -> client_call:
                find rpc handler in plugin_handlers -> session check (unless public)
                -> bytecode_of (plugins::compiled by plugin id + version, else compile from plugin_versions)
                -> execute:
                     usage::cpu::Scope -> Transaction (run_limits) -> HeldChanges -> plugins::run(...)
                     Done and not dry? -> commit, release held realtime changes
                     else rollback (transaction ends without commit)
                     logs + usage meter (not for dry runs)
                -> answer_of -> 200 / 422 / 500
```

### 2.3 Hooks and jobs

```
players/routes.cpp: fire(game, "player.signed_in", player) -> run_later -> pool.submit(lane = kind + game, group = game)
main.cpp tick "jobs": run_due_jobs -> moves next_run FIRST -> run_later
pool thread: find access (find_access_by_id) -> bytecode_of -> execute (not dry)
queue full for the lane -> run lost, log line to the developer at most once a minute per game
over usage limit (usage::over_limit) -> run silently skipped
```

### 2.4 One-shot run inside `vm.cpp`

```
run(request): Context + open_machine -> load_code (runs the TOP, registers handlers)
  -> find "kind:name" in references -> lua_pcall(handler, ctx, params)
  -> outcome order: Failed > TimedOut > database failed > OOM > Crashed > Done
  -> result read as JSON (max 64 KiB) -> ~Machine closes the state
```

### 2.5 A room step

```
rooms.cpp (tick) -> History::begin(now)         new frame = copy of last
                 -> Replica::flush()            close writes into change N
                 -> LoopMachine::step(Tick)     calls "tick" / "join" / "message" ...
                       Luau: ansekai.room.state.set(...) -> Replica::set
                             ansekai.history.record(...) -> History::record
                             ansekai.physics.world(...):step() -> Jolt (Paying -> counted allocator)
                 -> per player: Replica::ack (unreliable players), Replica::delta -> packet or ""
shot message: ansekai.history.raycast(time, ...) -> clamp time -> History::at (blend two frames) -> hit
```

### 2.6 Remote room data call

```
handler calls ansekai.data.get -> turn wrapper (kTurnWrapper, Luau): yields while another handler
  holds the Player Data turn -> api_call<home_call> -> future for the home's answer
  -> handler goes to WaitingHandler list; later step resumes it with the answer (or lua_resumeerror)
```

## 3. State and where it lives

| State | Where | Lifetime |
|---|---|---|
| Plugin rows: `plugins`, `plugin_versions`, `plugin_handlers`, `live_version`, job `next_run` | Database (via `db::Database`) | permanent |
| Plugin logs and usage | Database logs and `usage` meter | by those modules |
| Compiled code (`plugins::compiled`) | Process memory: one `CodeCache` for plugins, loops and rooms, 128 MB; what wasn't used for the longest time goes first | process |
| "Queue full" told-times (`run_later`) | Process memory, static mutex and map by game | process |
| Background thread pool (`background()`) | Process, function-local static `core::ThreadPool` (8 threads, queue 8192, 256 per lane, 2 threads per game) | process |
| One-shot machine (Luau state, `Context`) | Heap, owned by `Machine` guard | one `run` |
| `LoopMachine` state (Luau state, `waiting`, `turn_waiting`) | Heap, owned by the room or loop | life of the room or loop |
| Physics worlds and bodies (Jolt, Box2D) | Heap, counted by the allocator into `Host.bytes`; handles are Luau userdata | life of the machine (or until `world` is dropped) |
| 2D worlds per game | `worlds_of_game` in `physics2d.cpp` under `worlds_mutex` | process |
| Room state (`Replica`) | Memory of the room: key to bytes, change numbers, removals (512 remembered) | room |
| Room history (`History`) | Memory of the room: ring of `rate * 1s + 1` frames | room |
| Files | None. The module writes no files itself (storage calls go to the storage module) | n/a |

## 4. Threads and locks

- HTTP handlers (`http_call`, panel routes, `client_call`) run on the server's request threads. `execute` takes the thread's own database connection (`db::thread_connection`), so each run has its own transaction. `run_limits` ends a statement that takes too long or waits too long for a row; loops and rooms use `step_limits`, the writes of remote rooms `write_limits`.
- Hooks and jobs run on the pool threads of `background()`. The lane is the hooks of a game or its jobs, 256 waiting each; a game has 2 threads at once.
- Rooms and loops call `LoopMachine::step` from their own driver. `LoopMachine` belongs to one thread at a time; never call `step` from two threads together. Which thread drives a room is decided in `rooms/rooms.cpp` (unclear: not read in this module's files).
- Locks in this module: the mutex of `CodeCache` (held only for lookup and insert, not during compile or the database query, so two threads may compile the same version once each); `run_later` told-times mutex; `worlds_mutex` in `physics2d.cpp` (covers create and destroy of Box2D worlds and the per-game count).
- `thread_local Host *current` in `physics_memory.cpp`: `Paying` sets it so the allocator knows whom to charge. The charge is an `std::atomic<int64_t>` owner counter written into a header in front of every block, so a block freed later, from another call or a destructor, is still subtracted from the right owner.
- Physics is single-threaded inside the step of the code that asks for it (see the comment in `CMakeLists.txt`).
- No callbacks are made under the module's own locks.

## 5. How it fails and recovers

- Bad source: `compile` returns an error string (never throws). The panel gets 400 `code_error`; nothing is published.
- One run ends in an `Outcome`. Only `Done` commits. `Failed`, `TimedOut`, `OutOfMemory`, `Crashed` and dry runs roll back. Held realtime changes are dropped with them.
- Commit failure: `DatabaseError` becomes `Crashed` with "the database refused the changes".
- Client answers: `Done` 200, `Failed` 422 with the plugin's code, `TimedOut` 500 `plugin_timeout`, `OutOfMemory` 500 `plugin_out_of_memory`, others 500 `plugin_error` with no detail. Details go to the logs for the owner only.
- Exceptions on pool threads are caught and printed to stderr; the thread lives on.
- A failing job is not retried until its next turn (`next_run` is moved before the run).
- Queue full or over the usage limit: the hook or job is dropped; nothing retries.
- A `bad_alloc` in the machine gives `OutOfMemory`. A Luau memory error gives `OutOfMemory`. Time overruns are caught by the `interrupt` hook (not during garbage collection; the next check catches it). Functions of the Luau library with long loops of their own call it too (`cmake/luau-time.cmake`), and so does every table that is read into JSON or into the state of a room. A step of Jolt ends with the time of the code (`StepTime`), one of Box2D has a limit of pairs and looks for no more once it has them (`cmake/box2d-pairs.cmake`).
- A machine that is full closes like any other: `Machine` holds the state from its first moment, and `error_text` reads what the code threw without asking the machine for memory. An error is never empty, and errors and log lines are always UTF-8.
- The server dies while code runs: `core::crashes` wrote down whose. The code of a game it died with twice in a day rests on that server, `inspect` and `run` refuse it too: a day the first time, twice as long for every death after that, four days at most. An account whose games brought three deaths rests with all of its games. A new build starts over.
- Loop and room: an error in a step is returned in `TickResult` and the owner decides what to do. A load error is available through `LoopMachine::error()`; callers must check it.
- Remote room: a handler waiting for its home is kept as a `WaitingHandler`. At most 1024 wait. A handler that yields on its own gets "a handler can't yield...".
- Replica: if an unreliable player's acks stop, the removal list is trimmed (512) and the player gets a full state. History: a body that is not recorded stays where it was.

## 6. Security boundaries

What it trusts:
- Bytecode only if it came from `compile`. Luau does not verify bytecode, so foreign bytes must never be loaded.
- The caller's `GameAccess` (it was checked by `players::request_access` and `check_gate`).
- `RoomLink` implementations (rooms module).

What it checks:
- Panel routes: logged-in user, valid UUID, owns the game (`panel_game`), plugin belongs to the game.
- Source size (`kMaxSourceSize` 64 KiB), name length, plugin count per game (50).
- Client route: JSON object body, session for non-public rpc, gate (rate, limits, peer rules) after `call_access`. Do not move the gate before `call_access`.
- Inside the sandbox: `luaL_sandbox`, `debug` removed, `ansekai` subtables set read-only by hand, the top of the code has no database access, time/memory/API-call/log/message limits, table depth 32, result 64 KiB, JSON values read under a budget.
- Player ids go through `db::id` and are checked against the database (`player_argument`); keys, names and fail codes are validated.
- `ansekai.mail.send` takes a player and never an address, and the code never hears one. A run that fails or is a test sends nothing. Every rule of it is in [game_mail](../game_mail/ARCHITECTURE.md).
- Physics: option values must be finite and in range, raw reads (`lua_rawgetfield`) so metatables cannot run code mid-call, handles are checked live before use, memory is charged to the machine. The tree of each world is built again before its nodes run out (`Tree`).
- The state of a room: a value is 16 KB, the keys are counted while they are read, and what is remembered of removed keys has a limit of its own and counts in the memory of the room. A name or an id of the history is 128 characters.
- Panel responses may carry full error text (it is the owner); client responses never do.

## 7. Performance limits

| Limit | Value |
|---|---|
| Memory of one run / loop machine | 8 MiB / 16 MiB (Luau plus physics together) |
| Code time of a run | 100 ms (server-call waiting time is added back), wall clock 5 s |
| Loop step wall clock | 1 s, 5 s for a `leave` or a `stop` |
| Database statement of a run / of a step | 3 s / 1 s, 1 s of it for a row that another run holds; 4 s in a `leave` or a `stop`, 4.5 s for the writes of a remote room |
| Server API calls | 100 per run, 50 per loop step |
| Logs | 20 lines, 500 bytes each |
| Result / table depth | 64 KiB / 32 |
| Job interval, jobs per plugin | 60 s to 30 days, 64 |
| Rpcs per plugin | 256, counted when it is published |
| Room sends per step | 1000 messages, 4 MiB |
| Pool | 8 threads, queue 8192, 256 hooks and 256 jobs per game, 2 threads per game |
| Physics | 4 worlds per machine, 4096 bodies per world, step cut at 0.25 s, 1024 contacts per step, 256 2D worlds per game in the process |
| Replica | key 200 B of UTF-8, value 16 KiB, 10000 keys, 2 MiB total, 512 removals remembered |
| History | 128 bodies, 8 parts, 32 part names, 1 s kept |
| Compiled code | 128 MB for plugins, loops and rooms together |
| Slowdown | `kSlowdown` is 1 and 10 with a sanitizer, multiplies every time limit |

Costs worth knowing: every `Paying` object sets a thread-local; `player_argument` costs a database query per call; the history ring allocates all frames at start (`rate * kKeptSeconds + 1`); `History::memory` counts capacity, so it only grows.

## 8. How it is tested

- `backend/tests/rooms_test.cpp`: `values_round_trip`, `reliable_players_get_only_changes`, `unreliable_players_resend_until_acked`, `removals_have_a_size`, `a_removal_reaches_a_player_before_its_ack` (Replica and its binary format), `history_looks_back` (History ring, rewind, ignore list, `forget`).
- `backend/tests/fuzz/luau_fuzz.cpp` (with `machine.hpp`, `luau.dict`, `seeds`): hostile Luau through the sandbox. `backend/tests/fuzz/physics_fuzz.cpp`: random physics calls (3D and 2D worlds).
- End-to-end, `backend/tests/e2e/server_code.py`: `test_plugins`, `test_loops`, `test_physics`, `test_hostile_arguments`, `test_plugin_settings`, `test_deploy_keys`, `test_cli`.
- End-to-end, `backend/tests/e2e/rooms.py`: `test_rooms`, `test_room_fairness`, `test_fps_example`, `test_cubes_example`, `test_webtransport`. `backend/tests/e2e/sync.py`: `test_sync`, `test_world_objects`, `test_interest`, `test_sync_calls`, `test_web_sync`.
- Other e2e files that touch plugins: `security.py`, `soak.py`, `load.py`, `native.py`, `network.py`, `storage.py`, `kumi.py`, `oauth.py`.
- `backend/tests/e2e/game_mail.py`: `ansekai.mail.send` from plugins and from a room on another server, and the hook `player.verified`.
- `backend/tests/code_test.cpp`: the library keeps the time and finds the same, bodies that come and go, a step that ends in time, a full machine. `backend/tests/crashes_test.cpp`: code the server died with.
- `routes.cpp` is reached through the e2e tests only.

## 9. How to add or change things

1. **New server API function** (for example `ansekai.data.exists`): write `int data_exists(lua_State *state, Context &context)` in `vm.cpp` next to the other `data_*` functions, throw `ApiError` for user errors, register it in `open_machine` with `add_api(state, context, "data", "exists", api_call<data_exists>)` before `lua_setreadonly`. If it is a Player Data function, add it to `wrap_data_calls`; the home must understand module and name in `call_home`.
2. **New API group**: create the table with `lua_createtable`, add functions with `add_api`, `lua_setreadonly(state, -1, 1)`, `lua_setfield(state, -2, "name")` in `open_machine` before `lua_setglobal(state, "ansekai")`.
3. **New hook name**: add it to `kHooks` in `vm.cpp` and call `plugins::fire(game_id, "<hook>", player_id)` where the event happens (see `players/routes.cpp`). The hooks today are `player.registered`, `player.signed_in` and `player.verified`.
4. **New room event**: extend the room branch of `add_hook` and the two `tick.phase` checks in `LoopMachine::step`; the rooms module must produce a `Tick` with that phase.
5. **New panel route**: write a function in the anonymous namespace of `routes.cpp`, start with `read_panel_call` for one-plugin routes, register it in `add_routes`.
6. **New plugin column**: add it at the end of `ANSEKAI_PLUGIN_COLUMNS`, read it in `plugin_json`; a new column needs a new migration (never edit an old one).
7. **New outcome**: extend `Outcome` in `vm.hpp`; update `answer_of`, `write_logs`, the "bad run" test in `execute` and the outcome text in `panel_test`.
8. **Change a limit**: edit the constants at the top of `vm.cpp`, `routes.cpp`, `physics.hpp`, `replica.hpp` or `history.hpp`. Check the error texts and the Docs that mention it; re-run the plugin tests. The panel editor may keep its own copy of the source limit (unclear: not checked here).
9. **New body method (3D or 2D)**: a `static int body_...` function in the anonymous namespace using `live_body` and `finite`, then add it to the Body list in `physics::open` or `open_2d`. Add `Paying` if the call can allocate.
10. **New room state function**: add a method to `Replica`, write `state_<name>` in `replica.cpp`, add it to `functions[]` in `replica::open`.
11. **New history shape or Lua function**: see "How to change it" in [part 1](../../../guide/en/backend-plugins/part-1.md#how-to-change-it).
12. **New room link ability**: add a virtual with a harmless default to `RoomLink` in `vm.hpp`, override it in `rooms/rooms.cpp`, expose it in the `ansekai.room` part of `open_machine`; keep `Draft` in `rooms/routes.cpp` working through the default.
13. **New packet type**: add the byte in `replica.hpp` (client `0x8x`, server `0x9x`), handle it in `rooms.cpp` and `webtransport/server.cpp`.

Known traps to remember while changing code: bytecode only from `compile`; `Paying` before any allocating engine call; free engine blocks only through `physics::release`; keep `HeldChanges` before `Transaction` in `execute`; the `add_job` error text states the interval limits backwards (the real rule is at least 60 s and at most 30 days).
