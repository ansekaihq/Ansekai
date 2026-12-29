# backend-loops — part 1: the loop host and its panel routes

## What this part is

Ansekai is the game backend. A **loop** is a piece of Luau code (Luau is the small scripting language the project uses for game code; "Kumi" is the visual version of it, where the developer draws a graph instead of writing text). The loop runs again and again on the server, a fixed number of times per second. This number is the **tick rate**. One run is a **tick**. A game developer uses loops for things like "every second, reset the daily quests" or "every 1/20 second, move the bots".

This part is two files. `loops.hpp` is the public face: eight functions and one struct that the rest of the server calls. `loops.cpp` holds everything else: a **Host** (the engine that keeps the time and runs every running loop), one `Instance` struct per running loop, a budget system (a game may only spend so many CPU milliseconds per second, decided by its plan), log batching, and the HTTP routes under `/api/game/loops` used by the admin panel. Only the panel talks to loops. Game clients never call them directly; they see the effects through data and realtime.

Terms used below. **main** = the main server. **node** = an extra regional server (not used by this part). **plugin** = Luau code a developer uploads, run in a sandbox; a loop is a plugin-style program that uses the same VM (`ansekai::plugins::LoopMachine`). **plan** = the subscription of the game's owner; it sets how many loops may run, the maximum tick rate and the CPU budget. **Tsunagi** = the io_uring network engine (not used here directly; the thread pool and the router sit on top of it). **Kura** = the object store (not used here).

## How it works from start to finish

```
 panel (browser)
   |  POST /api/game/loops/create   -> row in table loops
   |  POST /api/game/loops/save     -> source text saved (not live yet)
   |  POST /api/game/loops/publish  -> compile, check, new row in loop_versions, live_version set
   |  POST /api/game/loops/start    -> running=true, launch()
   v
 launch()  -> compile_version() (cached bytecode) -> Instance -> Host::start()
                                                        |
                                    timer thread  Host::schedule()   (one jthread, a time-sorted queue)
                                                        | when a tick is due
                                                        v
                                    ThreadPool (4 threads, 2 for one game)  Host::work_in_turn() -> Host::work()
                                                        |  (the game has time left on the threads, or the tick is skipped)
                       first time: build LoopMachine, run phase "start"
                       later:      budget ok? -> phase "tick"   ;   stopping? -> phase "stop"
                                                        v
                                                  Host::step()
                    (transaction opened lazily when the code first touches data,
                     commit if Done, else roll back; meter usage; collect logs; count strikes)
```

Order of one tick: the timer takes the earliest entry from `queue_`, marks the instance `busy`, submits `work_in_turn()` to the pool in the lane of its game, and puts the instance back into the queue for the next time (`due + period`). If the instance is still `busy` from the last tick, the tick is skipped and counted. In `work()`, the first call builds the Luau machine and runs the "start" phase. After that every call runs "tick" unless the game's budget is used up for this second (skipped), or the instance is stopping (runs "stop", then ends).

Every tick of the periodic task in `main.cpp` (steps named "memory" and "loop logs") it calls `meter_memory()` and `flush_logs()`. On start-up `main.cpp` calls `resume()`, and on shutdown paths other modules call `stop_game`, `stop_games_of` and `apply_plan`.

## Files

### `Ansekai/backend/include/ansekai/loops/loops.hpp` — the public API of loops

The header includes `db/database.hpp` and `http/router.hpp` only. Everything is in namespace `ansekai::loops`.

#### `add_routes(http::Router &router)`
Registers the panel routes (see the table in `loops.cpp` below). Called once in `main.cpp` when the server is built. Returns nothing.

#### `resume(db::Database &database)`
After a restart the memory of the loops is gone, but the owner had them switched on (`running = true` in the database). This function starts them again. Called once from `main.cpp` at start-up with the thread connection. Side effects: database read, new Instances, scheduler entries.

#### `apply_plan(const std::string &owner_id)`
Run after the plan of an account changes, or what a game jam adds to it. Stops loops the new plan does not allow and lowers rates. Callers: `billing/billing.cpp`, `games/routes.cpp`, `jams/jams.cpp`, `network/homes.cpp`, `site/site.cpp`.

#### `stop_game(const std::string &game_id, const std::string &reason = "the game is stopped")`
Stops every running loop of one game and also the game's rooms. `reason` is saved as `last_error` so the owner sees why. Callers: `games/limit.cpp`, `usage/spend.cpp` (reason "the overage limit is reached"), `games/routes.cpp` (game deleted), `network/homes.cpp`.

#### `stop_games_of(const std::string &owner_id)`
Same, for every game of an account (account held or removed). Callers: `network/homes.cpp`, `site/users.cpp`.

#### `struct Live`
What the loops of a game do right now.
- `running` (int, default 0): how many loops run.
- `memory` (int64, bytes): memory held by the running loops.
- `ticks` (int64): ticks of every loop in the last whole second.
- `micros` (int64): time spent inside code in the last second; a million means one full core.

#### `live(const std::string &game_id)`
Returns a `Live`. Callers: `usage/usage.cpp` (twice).

#### `meter_memory()`
Charges the memory the running loops held since the last charge. Called from `main.cpp` in a periodic task.

#### `flush_logs(db::Database &database)`
Writes the waiting log lines. Called from `main.cpp` twice: in the periodic "loop logs" step, and in `write_waiting`, which writes the waiting numbers and log lines when the server stops.

### `Ansekai/backend/src/loops/loops.cpp` — the host, the budget and the panel routes

The file starts with includes and `using` lines, then constants, then an anonymous namespace (everything private), then the public functions defined as `ansekai::loops::...`.

#### Constants (global, before the anonymous namespace)
See the table in "Settings, constants and limits" below. Names: `kMaxSourceSize`, `kMaxNameSize`, `kMaxLoopsInGame`, `kKeptVersions`, `kMaxTickRate`, `kMaxStrikes`, `kThreads`, `kQueue`, `kQueueOfGame`, `kThreadsOfGame`, `kLeastHeld`, `kMostHeld`, `kQuietTurn`, `kMaxWaitingLogs`, `kLogsInSecond`, `kMaxTickBudget`, `kStartBudget`, `kBudgetWindow`, `kStopCheck`, `kStartedMessage`.

#### `struct Instance`
One running loop. Fields:
- `id`, `game_id`, `name`, `version`: identity. `id` is the loop's uuid in table `loops`.
- `bytecode`: `shared_ptr<const string>`, compiled Luau shared with the cache.
- `rate` (atomic int): ticks per second; the panel can change it live.
- `budget_ms` (atomic int): milliseconds per second the plan gives the whole game.
- `machine`: the `LoopMachine` (Luau VM). Only the job that holds `busy` may touch it.
- `busy`: true while a pool job works on this instance. This is the "one tick at a time" lock.
- `stopping`: asked to stop; the next job runs the "stop" phase.
- `started`: the "start" phase has been tried.
- `finished`: done for good; the scheduler drops it.
- `strikes`: failures in a row (plain int, only touched under `busy`).
- `last_tick`: time of the last tick, used for the `seconds` (delta time) given to the code.
- Counters: `ticks`, `skipped` (tick not done because the one before still ran, or the budget was used), `errors`, `micros` (sum of code time), `memory` (bytes), `metered_at` (clock milliseconds up to which memory is already paid).
- `log_window`, `log_lines`: log rate limit, at most `kLogsInSecond` lines per second per loop.

#### `struct Budget`
Per game (not per loop). `window` (start of the current second), `micros` and `ticks` (spent in this window), `last_micros` and `last_ticks` (the window before, shown in the panel).

#### `using LogLine = ansekai::logs::Line`
One log row: game id, loop name, failed flag, message.

#### `class Host`
Keeps time for all running loops. Real work happens on pool threads. Members: `mutex_` guards `queue_` (a `multimap` from due time to instance) and `running_` (id to instance); `wake_` is a condition variable that wakes the timer; `budget_mutex_` guards `budgets_`; `log_mutex_` guards `logs_`; `pool_` (a `core::ThreadPool`) and `timer_` (a `std::jthread` running `schedule`). Lock order: the code never holds two of these mutexes at once, except that `live()` takes `mutex_` and releases it before taking `budget_mutex_`.

#### `host()`
Function-local static `Host`. First call creates it (and starts the timer thread and the pool). Used by every public function.

#### `turn_of(loop_id)` (private)
The mutex of a loop, one of 64 by the hash of its id. What the database says of a loop and what runs change together, one change after the other: `panel_start`, `panel_stop`, `panel_delete`, `put_live`, `apply_plan` and `give_up` hold it. A loop that ends by itself while its owner publishes would otherwise write that nothing runs beside the version that just started.

#### `Host::Host()`
Builds the pool with `kThreads` threads and queue size `kQueue`, where the loops of one game are a lane of `kQueueOfGame` waiting steps and have `kThreadsOfGame` threads at once, then starts the timer thread running `schedule`.

#### `Host::start(shared_ptr<Instance>)`
Puts a loop into `running_` and schedules its first tick immediately. If a loop with the same id already runs (a new version was published), the old instance gets `stopping = true` and is queued at once so it runs its "stop" phase ("says goodbye"), and the new one replaces it in `running_`. Wakes the timer. Called by `launch`.

#### `Host::stop(const std::string &id)`
Lets the instance go (`let_go`) and removes it from `running_`. So it stops being paid for and the panel sees it as gone at once, while the "stop" phase still runs on the pool. Unknown id: nothing happens.

#### `Host::stop_game(game_id)`, `Host::let_go(instance)` and `Host::leave(instance)`
`stop_game` lets go of every loop of a game that runs here, whatever the database says of them. `let_go` marks an instance `stopping` and queues it for now. `leave` takes an instance that ended by itself out of `running_`; it gives false when another version runs in its place or its owner stopped it.

#### `Host::set_rate(id, rate)`
Changes the atomic `rate` of a running loop. The new period applies when the timer re-queues the instance.

#### `clock_milliseconds()`
Milliseconds since the steady clock's epoch. Used for memory metering.

#### `meter_instance(Instance &)`
Charges memory: `memory_bytes * elapsed_ms / 1000` (byte-seconds) to `usage::meter().add_loop_memory(game_id, ...)`. It swaps `metered_at` to now with `exchange`, so two callers (the regular timer and the last charge when a loop ends) never charge the same moment twice. If `metered_at` was 0 (never started) nothing is charged.

#### `Host::meter_memory()`
Copies the list of running instances under `mutex_`, then calls `meter_instance` for each outside the lock. Public wrapper: `loops::meter_memory`.

#### `Host::find(id)`
Returns the running instance or `nullptr`. Used by `stats_of`, `put_live`, `panel_start`, `apply_plan`.

#### `Host::log(const Instance&, bool failed, string message)`
Adds a `LogLine` to `logs_` unless `kMaxWaitingLogs` is reached (then the line is dropped silently). Thread-safe.

#### `Host::take_logs()`
Empties `logs_` and returns the lines (`std::exchange`).

#### `Host::put_back_logs(lines)`
Appends lines back to the end of `logs_` after a failed write. They go behind any lines that arrived in the meantime, and lines that no longer fit under `kMaxWaitingLogs` are dropped.

#### `Host::schedule(std::stop_token)`
The timer thread's loop. Under `mutex_`: if the queue is empty it waits for an entry; if the first entry is in the future it waits until then (or until an earlier one arrives). When one is due it is erased; `finished` instances are dropped. Otherwise `busy.exchange(true)`: if already busy the tick is counted in `skipped`; else a job `work_in_turn(instance)` is submitted to the pool in the lane of the game; if the pool refuses (queue full) `busy` is reset and `skipped` counted. Then the next due time is computed as `due + period` (period = 1 / rate seconds) so the rate stays correct over time. If the server fell behind (next is already past) it starts from now: missed ticks are lost on purpose. A `stopping` instance is re-queued after `kStopCheck` (5 ms), so it comes back soon without spinning while its last tick is still running.

#### `Host::has_budget(const Instance&)`
Checks the game's CPU budget. Takes `budget_mutex_`, gets the game's `Budget`. If a full second passed, it rolls the window: the finished window becomes `last_*` (but only if less than two seconds passed, else zeros: a quiet second), and counters reset. Returns `micros < budget_ms * 1000`.

#### `Host::spend(const Instance&, micros, tick)`
Adds time (and one tick if `tick`) to the game's budget.

#### `Host::live(game_id)`
Counts running instances and their memory of that game under `mutex_`, then takes the last-second `ticks` and `micros` from the budget if the window is fresh (under two seconds old) and something is running. Otherwise those stay 0, because "loops that stopped ticking leave old numbers behind".

#### `Host::give_up(instance, reason)`
Final stop after an error. Logs "stopped: reason" as failed. In the turn of the loop (`turn_of`) it leaves `running_`, and only if it was still the registered one it sets `running = false, last_error = reason` in the database, so a restart does not bring it back (a database error is only printed to `std::cerr`). An old version that breaks while it says goodbye changes nothing of the one that runs now. Then it makes the last memory charge, destroys the machine and sets `finished`. Callers: `step` (out of memory or too many strikes) and `work` (build error or exception).

#### `Host::rest(instance)`
The code of its game rests on this server (`core::crashes`). The loop stays on: the first time it writes the reason to the log and to `last_error`, and it looks again every `kRestLook`. One that is stopping just ends. Once the rest is over, or an admin lifted it, the next look starts the loop, which clears `last_error`.

#### `Host::step(instance, phase, seconds)`
Runs one phase ("start", "tick" or "stop") of the code. Steps:
1. Fill a `Tick`: phase, seconds, count (ticks so far), rate. The time budget is half a period (`0.5 / rate`) capped at `kMaxTickBudget` (50 ms) for "tick", and `kStartBudget` (100 ms) for the other phases.
2. `tick.before_data` is a callback the machine calls the first time the code reaches data. It takes the connection of the thread and opens a database `Transaction` with `plugins::step_limits(phase)` (a statement takes one second at most, the wait for a row included; four in "stop", which comes once) and a `realtime::HeldChanges` (realtime messages held back until commit). A loop that never touches data pays for no transaction.
3. `machine->step(tick)` runs the Luau code.
4. If the outcome is `Done` and a transaction exists: commit, then release the held realtime changes. If commit throws `DatabaseError`, the outcome becomes `Crashed` ("the database refused the changes"), with `waited_for_data` when the database was slow or away. Anything else: the transaction and the held changes are dropped, which rolls back and discards. The order matters: they are reset before anything else uses the connection.
5. `crashed` = outcome is neither `Done` nor `Failed` (`Failed` is a clean script `fail`, not a crash).
6. Spend budget, `usage::meter().add_tick(...)`, and for ticks `metrics::tick(...)` (flagged slow if timed out or over budget).
7. Store memory; for ticks increase `ticks` and `micros`.
8. Log rate limit: reset the one-second window; script log lines and the `fail: code` line go through only while `log_lines < kLogsInSecond`.
9. If not crashed: `strikes = 0`, return. If crashed: `errors++`, log the error (as failed). A step that was lost because the database was slow or away, or another run held the data (`waited_for_data`), ends here: that is no bug of the code and no strike. Else call `give_up` when the outcome is `OutOfMemory` or `strikes` reaches `kMaxStrikes` (5).

#### `Host::work_in_turn(instance)`
The job of the pool. Asks `held_` (a `core::Allowance`) whether the game still has time on the threads: ten times the code time of the plan in a second (`budget_ms`), between `kLeastHeld` (half a second) and `kMostHeld` (two, all of its threads). A loop that had no turn for `kQuietTurn` (`last_turn`) has twice the line, so it gets one next to the busy ones. Waits for the database count here, they hold a thread as much as work does; `has_budget` only counts code. Without time left the tick is skipped (`skipped++`). A loop that starts or is stopping always gets its turn. Then it runs `work` and tells `held_` how long the thread was held.

#### `Host::work(instance)`
One step on the pool thread. Creates `usage::cpu::Scope` (counts CPU time of this thread for the game). In a try block:
- First time (`!started`): load the game's `plugins` access with `players::find_access_by_id` (if it is missing or the game was stopped meanwhile, it leaves and finishes quietly, so it can be started again), `rest` and return when the code of the game rests here, build `LoopMachine(access, name, bytecode)`; if `machine->error()` is set, `give_up` and return. Else record memory, set `metered_at`, log "started", clear `last_error` in the database, run `step(..., "start", 0)`.
- If `finished` or no machine: clear `busy`, return.
- If `stopping`: run "stop", make the last memory charge, destroy the machine, set `finished`, log "stopped".
- Else if no budget: `skipped++`.
- Else compute `seconds` since `last_tick`, run `step(..., "tick", seconds)`.
- A `DatabaseError` of a database that is slow or away: a line in `std::cerr`, and the loop goes on. One that has no machine yet is not `started`, so it tries again at its next tick.
- Any other `std::exception`: `give_up`. At the end `busy = false`.
Edge case: a stopping instance that never started still runs its start phase first (because `started` is false) before it stops.

#### `text_field(const json&, const char*)`
Returns the string value of a key, or "" if missing or not a string.

#### `compiled_limit(int rate, const Plan&)`
Clamps `rate` to 1 .. min(plan max tick rate, `kMaxTickRate`). The plan comes from [`jams::plan_of`](../backend-jams/part-1.md#plan_ofdatabase-game_id), like everywhere in this file: the plan of the owner, with what the game jam of this game adds.

#### `compile_version(Database&, loop_id, version)`
Returns the bytecode of a published version through `plugins::compiled` under the key `loop <id> <version>`: from the cache the whole server shares, or compiled from `loop_versions.source`. `nullptr` if the row is missing or compilation fails. Versions never change once written, which is why caching is safe.

#### `launch(Database&, loop_id)`
Starts a loop from its database row: reads game, name, `live_version`, `tick_rate` (only if `live_version IS NOT NULL`), gets the bytecode, builds an `Instance` with rate clamped by the plan and `budget_ms` from the plan, calls `host().start`. Returns false if there is no row, no live version, or compile failed. Callers: `put_live`, `panel_start`, `resume`.

#### `panel_game(const Request&, game_id)`
Authorization for every panel route. Needs a logged-in user (`auth::request_user`), a uuid-shaped id and a game that this user owns (`games::find_game(conn, user->id, game_id)`). Returns the id or `nullopt`.

#### `stats_of(id)`
JSON for a running loop: `ticks`, `skipped`, `errors`, `averageMicros`, `memory`. `null` if not running.

#### `ANSEKAI_LOOP_COLUMNS` (macro)
The SELECT column list for a loop row: id, name, tick_rate, running, live_version, last_error, updated_at as UTC ISO text. `loop_json` reads these by position.

#### `loop_json(const Row&)`
Builds the JSON of a loop: `id`, `name`, `tickRate`, `running`, `updatedAt`, `liveVersion` (or null), `lastError` (or null), `stats`.

#### `limits_json(const Plan&)`
`{maxLoops, maxTickRate, budgetMs}`.

#### `panel_list` (GET `/api/game/loops?id=<game>`)
Returns all loops of the game sorted by name, the recent loop logs (`logs::recent(db, "loop", game)`, the field `name` renamed to `loop`), the plan limits and `dollarsPerMegabyteMinute` (price of loop memory). 404 `game_not_found` if the game is not the user's.

#### `panel_detail` (GET `/api/game/loop?id=<game>&loopId=<loop>`)
One loop with `source`, `graph` (via `kumi::graph_json`), `savedIsLive` (true if the saved source equals the source of the live version), and `versions` (newest first: version, createdAt, `kumi` = whether that version has a graph). 404 `loop_not_found` on bad ids.

#### `struct PanelCall`
Parsed body of a POST: `body` (json), `game`, `loop`.

#### `read_panel_call(request, PanelCall&)`
Shared first step of the POST routes. Parses JSON, requires a JSON content type (`auth::is_json`) and an object (else 400 `invalid_request`), checks game ownership from `gameId` (404 `game_not_found`), and that `loopId` is a uuid of a loop of that game (404 `loop_not_found`). Returns `nullopt` if all is fine, else the error response.

#### `code_error(message)`
400 response `{"error":"code_error","message":...}`.

#### `check_code(game, name, bytecode)`
Builds a throwaway `LoopMachine` to verify the code loads and offers a tick (and does not reach data at top level). Returns a `code_error` response or `nullopt`. Note: it dereferences the access without a null check.

#### `panel_create` (POST `/api/game/loops/create`)
Body: `gameId`, `name`, `source`, optional `tickRate` (default 1), optional graph. Checks in order: JSON, game, name (max 64 and `data::valid_key`) -> 400 `invalid_name`, source size -> 413 `source_too_large`, graph -> 400 `invalid_graph`, tick rate 1..plan max -> 400 `invalid_tick_rate`, loop count under 50 -> 403 `too_many_loops`. Counts and inserts in one transaction after `db::line_up("loops:" + game)`, so the limit holds when many requests come at once; returns 201 `{id}`. A unique violation gives 409 `name_taken`. Source is not compiled here.

#### `panel_save` (POST `/api/game/loops/save`)
Saves `source` and the graph (a save without a graph keeps the old one, through `CASE WHEN`). Does not compile and does not change the live code. Returns `{}`.

#### `put_live(database, call, name, source, optional<int> version)`
Makes code live. Compiles (400 `code_error` on failure), runs `check_code`. Then, in the turn of the loop, in one transaction: if no `version` is given (a publish), it takes the next number, inserts a row into `loop_versions` (copying the graph of the loop) and deletes versions older than the last `kKeptVersions` (30); then sets `loops.live_version`. After commit, if the loop is currently running, `launch` is called so the new code replaces the old one at once (the old state is lost with the old code). Returns `{liveVersion}`. For rollback, `version` is the existing one and no new row is made.

#### `panel_publish` (POST `/api/game/loops/publish`)
Reads the saved name and source, calls `put_live` with no version.

#### `panel_rollback` (POST `/api/game/loops/rollback`)
Body has an integer `version` (else 400 `invalid_version`). Finds that version's source (404 `version_not_found`) and calls `put_live` with it. Note: `version->get<int>()` is used for a value read as int64 above; a huge number would not match a row first, so it ends in 404.

#### `panel_start` (POST `/api/game/loops/start`)
In the turn of the loop it checks in order: still there (404 `loop_not_found`), overage limit (`usage::over_limit` -> 403 `overage_limit`), published (409 `not_published`), already running and in memory (returns `{}`), saved tick rate over plan (403 `tick_rate_over_plan`), number of other running loops at the plan max (403 `too_many_running`). Counting and `running = true` (with `last_error` cleared) are one transaction in the same line of the game, then `launch`.

#### `panel_stop` (POST `/api/game/loops/stop`)
In the turn of the loop: sets `running = false`, `Host::stop`.

#### `panel_rate` (POST `/api/game/loops/rate`)
Integer `tickRate` 1..60 (400 `invalid_tick_rate`) and at most the plan max (403 `tick_rate_over_plan`). Updates the row and the running instance.

#### `panel_delete` (POST `/api/game/loops/delete`)
In the turn of the loop: stops the instance, deletes the row (versions go with it, presumably by foreign key cascade: unclear, the schema is not in this part).

#### `panel_test` (POST `/api/game/loops/test`)
Runs the editor text on real data for one "start" and one "tick" (0.016 s, rate 60, budget 100 ms), inside a transaction and a `HeldChanges` that are never committed, so every change is undone. Returns `outcome` ("done", "failed", "timeout", "memory", "crashed"), `message`, `logs`, `micros`, `memory`. Compile errors give 400 `code_error`. Stops at the first phase that is not `Done`.

#### `add_routes`
Registers everything, all with `RouteMode::Blocking` (the handler may block on the database): GET `/api/game/loops`, GET `/api/game/loop`, and POST `create`, `save`, `publish`, `rollback`, `start`, `stop`, `rate`, `delete`, `test` under `/api/game/loops/`.

#### `resume`
Selects loops with `running` and a `live_version` whose game and user are not stopped (the macro `ANSEKAI_GAME_STOPPED("g","u")` from `games/games.hpp`) and `launch`es each.

#### `apply_plan`
Does nothing for a plan this server doesn't know: what it stops and drops doesn't come back by itself. Else for each game of the owner: first the cache on disk of the account goes down to what the plan allows (`cache::shrink_account`). Then it walks the running loops oldest first; those beyond `plan.max_loops` are set `running = false` with `last_error = 'the plan allows fewer loops'` and stopped; the others get the new `budget_ms`. Then every loop rate above the plan's maximum is lowered in the database and in running instances.

#### `stop_game`
First `rooms::stop_game` (rooms run code too), then marks all running loops of the game `running = false` with the reason and stops every one that runs here (`Host::stop_game`).

#### `stop_games_of`
Calls `stop_game` for every game of the owner.

#### `live`, `meter_memory`
Thin wrappers over the Host.

#### `flush_logs`
Takes waiting lines and calls `logs::write(database, "loop", lines)`. If it throws, the lines are put back and the exception is rethrown. If it returns false (ScyllaDB is away), the lines are put back and wait for the next flush.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kMaxSourceSize` | 64 KiB | Biggest source text |
| `kMaxNameSize` | 64 | Biggest loop name |
| `kMaxLoopsInGame` | 50 | Loops (any state) in one game |
| `kKeptVersions` | 30 | Published versions kept |
| `kMaxTickRate` | 60 | Hard top of tick rate (plan can be lower) |
| `kMaxStrikes` | 5 | Crashes in a row before the loop is stopped |
| `kThreads` | 4 | Pool threads for loops (separate from the API) |
| `kQueue` | 1024 | Pool queue size |
| `kQueueOfGame` | 128 | Steps of one game that wait in it |
| `kThreadsOfGame` | 2 | Threads the loops of one game have at once |
| `kQuietTurn` | 1 s | Without a turn this long a loop has twice the line |
| `kLeastHeld` / `kMostHeld` | 0.5 s / 2 s | Time of threads the loops of a game hold in a second, waits too; ten times the code time of the plan in between |
| `kMaxWaitingLogs` | 2000 | Log lines waiting for a flush |
| `kLogsInSecond` | 20 | Log lines per loop per second |
| `kMaxTickBudget` | 50 ms | Cap of the time of one tick |
| `kStartBudget` | 100 ms | Time for "start", "stop" and tests |
| `kRestLook` | 10 s | How often a loop whose code rests looks whether the rest is over |
| `kBudgetWindow` | 1 s | Window of the per-game budget |
| `kStopCheck` | 5 ms | Re-check delay of a stopping loop |
| `kStartedMessage` | "started" | First log line |
| plan: `max_loops`, `max_tick_rate`, `loop_budget_ms` | `auth::Plan`, from `jams::plan_of` | Running loops, rate and ms per second per game; a game jam can raise the first two |

## Things that bite

- `busy` is the only lock around `machine`. Never touch `machine` outside a job that got `busy`. `give_up` resets it from `step`, which runs inside the job, so that is allowed.
- The budget is per game, shared by all loops of that game. Over budget ticks are skipped, not delayed. Beside it the game has a time on the threads (`held_`), where waits for the database count too.
- Missed ticks are never caught up.
- `stopping` instances go through `schedule` again; the stop phase runs on the pool, so a stopped loop can log "stopped" slightly after the panel call returned.
- `Host::stop` removes the id from `running_` first, so `stats_of` reports null at once, but `launch` right after may start a second instance before the old one finished its stop phase. `Host::start` handles the same-id case only if the old one is still in `running_`.
- Compile or code errors from `publish` are 400s, but errors found later (start phase) stop the loop with `last_error` set.
- A failed commit counts as a crash (a strike). A statement that passed the limits of the step loses the step, but it is no strike.
- Logs are lost silently when more than 2000 wait, and over 20 lines per second per loop are dropped.
- `panel_create` and `panel_save` do not compile; only `publish` and `test` do.
- `compile_version` caches by (loop, version); never change an existing version row.
- `check_code` and `panel_test` dereference optional values without checks.
- `ANSEKAI_LOOP_COLUMNS` order is relied on by index in `loop_json` and `panel_detail` (source is index 7, graph index 8).

## How to change it

1. **Add a new panel route** (for example "duplicate loop"): write `Response panel_duplicate(const Request&)` in the anonymous namespace of `loops.cpp`, start with `read_panel_call`, and register it in `add_routes` with `add("/api/game/loops/duplicate", panel_duplicate)`. Document the route in the panel frontend (outside this part).
2. **Change a limit** (max loops, tick rate cap, versions kept): edit the matching `k...` constant at the top of `loops.cpp`. Plan-based limits live in `auth/plans` (`Plan` fields), not here. Read them with `jams::plan_of`, `find_plan` alone knows nothing of game jams.
3. **Add a new field to the loop JSON**: add the column to `ANSEKAI_LOOP_COLUMNS` at the END (so indexes 7 and 8 in `panel_detail` must be shifted) and read it in `loop_json`; or add it to `stats_of` if it is a live counter (add an atomic to `Instance` first).
4. **Add a new phase or tick input for the code**: extend `plugins::Tick` (in the plugins module), fill it in `Host::step`, and call `step` with the new phase name from `Host::work`.
5. **Stop loops in a new situation** (for example a new account state): call `ansekai::loops::stop_game(game_id, "reason")` or `stop_games_of(owner)` from the place that detects it; do not touch the Host directly.
