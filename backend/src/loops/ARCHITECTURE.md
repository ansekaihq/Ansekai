# ARCHITECTURE: loops

A **loop** is a Luau script (Luau = the small scripting language of the project; Kumi = its visual graph form) that the server runs a fixed number of times per second (the **tick rate**). This module runs them. Terms: **main** = main server, **plugin** = sandboxed Luau code (loops share its VM, `plugins::LoopMachine`), **plan** = the owner's subscription, **Tsunagi** = the io_uring network engine under the HTTP server.

Details per function: [part-1](../../../guide/en/backend-loops/part-1.md). Index: [README](../../../guide/en/backend-loops/README.md).

## Parts and how they talk

```
 admin panel --HTTP--> panel_* handlers (anonymous namespace, RouteMode::Blocking)
                          |  DB rows: loops, loop_versions
                          v
                 launch() -> compile_version() [plugins::compiled] -> Instance
                          |
                          v
   +----------------------- Host (static singleton) ------------------------+
   | mutex_       : queue_ (time -> Instance), running_ (id -> Instance)     |
   | budget_mutex_: budgets_ (game -> Budget)                                |
   | log_mutex_   : logs_ (waiting log lines)                                |
   | held_        : core::Allowance (game -> time on the threads)            |
   | timer_ (1 jthread, schedule)  --submit-->  pool_ (4 threads, work/step) |
   +--------------------------------------------------------------------------+
   other modules call: stop_game / stop_games_of / apply_plan / live /
                       meter_memory / flush_logs / resume / add_routes
```

Public API (`loops.hpp`): `add_routes`, `resume`, `apply_plan`, `stop_game`, `stop_games_of`, `Live`, `live`, `meter_memory`, `flush_logs`. Everything else is private to `loops.cpp`.

## Main data flows

Publish and start:

```
 save    -> UPDATE loops.source/graph            (not live, not compiled)
 publish -> compile + check_code -> TX: INSERT loop_versions, trim to 30, UPDATE live_version
            -> if running now: launch() again (new code replaces old, state lost)
 start   -> checks (overage, published, rate, max running) -> running=true -> launch()
```

One tick:

```
 timer: pop earliest entry -> finished? drop
        busy.exchange(true) already true -> skipped++
        else pool_.submit(lane = game, work_in_turn)  (queue or lane full -> busy=false, skipped++)
        re-queue at due+period (or now+period if behind; now+5ms if stopping)
 work_in_turn : held_.left(game, no turn for a second?)? no (and not starting or stopping) -> skipped++; else work, then held_.spend(time)
 work : first time: find plugin access, build LoopMachine, log "started", step("start")
        stopping -> step("stop"), final memory charge, finished
        no budget -> skipped++
        else step("tick", seconds since last tick)
 step : machine->step; before_data opens Transaction (step_limits) + HeldChanges lazily
        Done + TX -> commit, release realtime; commit error -> Crashed
        spend budget, usage meter, metrics, logs (max 20/s/loop)
        crash -> errors++, strikes (none when it waited for the database); OutOfMemory or 5 strikes -> give_up
```

Logs: `Host::log` -> `logs_` (max 2000) -> periodic `flush_logs` -> `logs::write(db, "loop", lines)`; on exception or `false` (ScyllaDB away) lines are put back.

## State and where it lives

- Memory: `Instance` objects (counters, rate, machine, flags), `running_`, `queue_`, `budgets_`, `held_`, `logs_`. Compiled code is in the cache of the server (`plugins::compiled`). All lost on restart.
- Database: table `loops` (name, tick_rate, source, graph, running, live_version, last_error, updated_at), table `loop_versions` (version rows, deleted with the loop by `ON DELETE CASCADE` in migration `016_loops.sql`). `running = true` is what `resume` uses to restart after a boot.
- Log lines: written through the `logs` module (ScyllaDB, see its docs). Usage numbers: through `usage::meter()`.
- Files: none.

## Threads and locks

- Timer thread (`std::jthread`, runs `schedule`), pool threads (4, `kThreads`, queue 1024; one game has 2 of them and 128 waiting steps), and API threads (panel handlers).
- `mutex_` guards `queue_` and `running_`. `budget_mutex_` guards `budgets_`. `log_mutex_` guards `logs_`. `held_` has a mutex of its own. `turn_of` gives each loop one of 64 mutexes for the changes of its owner and of itself, it is taken before `mutex_`. No other code holds two of them at once; `live()` releases `mutex_` before taking `budget_mutex_`.
- `Instance::busy` is the real lock for `machine`, `strikes`, `started`, `log_lines`: only the pool job that won `busy.exchange(true)` touches them. Other fields are atomics.
- Panel handlers use `thread_connection()`, one DB connection per thread. Blocking routes run where blocking is allowed.

## How it fails and recovers

- A script `fail` is not a crash. Timeout, error or a refused commit is a crash: one strike, reset on the next good step. A step that waited too long for the database (`plugins::step_limits`) or found it away is lost and logged without a strike (`TickResult::waited_for_data`), a step that never reaches data doesn't notice. A loop that couldn't start for that reason tries again at its next tick.
- `OutOfMemory` or 5 strikes (`kMaxStrikes`): `give_up` writes `running = false` and `last_error`, so a restart does not bring it back. It writes nothing when another version runs by then.
- The server dies while the code of a loop runs: the start brings the loop back. After the second death in a day the code rests (`core::crashes`): the loop stays on, says why in its error and starts by itself when the rest is over (`Host::rest`).
- An exception in `work`: `give_up`. A build error of the machine: `give_up`.
- Pool full: tick skipped. Over budget, or no time left on the threads: tick skipped. Server behind: missed ticks are dropped, not caught up.
- Restart: `resume` relaunches loops with `running` and a `live_version`, except stopped games/accounts.
- Plan lowered: `apply_plan` stops extra loops (oldest kept), lowers rates and drops the keys of the cache on disk that are above the new plan.
- Log write fails: lines go back to `logs_` (bounded, extra lines dropped).
- A failed DB write in `give_up` is only printed to `std::cerr`.

## Security boundaries

- Trusts: the session user from `auth::request_user`; the database; the plan.
- Checks: every id is uuid-shaped (`is_uuid`) before SQL; game must belong to the user (`games::find_game`); the loop must belong to that game; JSON content type and object body; name length 64 and `data::valid_key`; source max 64 KiB; graph validity; tick rate against plan; loop count max 50; SQL always uses parameters.
- User Luau code runs in the plugin sandbox with a time budget per tick, a memory limit (via `LoopMachine`) and data access of that game only (`find_access_by_id(..., "plugins")`).
- `test` route changes are rolled back (Transaction never committed, `HeldChanges` dropped).
- Unclear: `check_code` and `panel_test` dereference optional values with no check.

## Performance limits

4 pool threads shared by all games, 2 of them for one; 1024 queued jobs, 128 of one game; a game holds the threads ten times its code time in a second, 0.5 to 2 s, waits included; tick rate max 60 (and plan max); tick time limit min(half a period, 50 ms); start/stop/test 100 ms; game CPU budget per second from the plan; 20 log lines per loop per second; 2000 waiting log lines. The timer is one thread with a sorted queue.

## How it is tested

- `backend/tests/e2e/server_code.py`: `test_loops` (routes, publish, rollback, run, limits) and a `small_loop` helper.
- `backend/tests/e2e/kumi.py`, `usage.py`, `billing.py`, `website.py`, `soak.py`, `faults.py`, `network.py` (a `loops` helper): touch loops through plan changes, usage and faults (unclear: which exact cases).
- `SDKs/cli/test/cli.test.mjs`: the CLI calls the loop routes.
- No C++ unit tests for this file were found; `shares_test.cpp` tests the allowance and the cache of code it uses.

## How to add / change

1. New panel route: write `Response panel_x(const Request&)` in the anonymous namespace, start with `read_panel_call`, register with `add("/api/game/loops/x", panel_x)` in `add_routes`.
2. Change a limit: edit the `k...` constant at the top of `loops.cpp`; plan limits live in `auth::Plan`, and `jams::plan_of` gives them with what the game jam of a game adds.
3. New JSON field: append the column to `ANSEKAI_LOOP_COLUMNS` at the end, move the source/graph indexes (7, 8) in `panel_detail`, read it in `loop_json`. Never edit an old migration; add a new one for schema.
4. New phase or tick input: extend `plugins::Tick`, fill it in `Host::step`, call `step` with the new phase from `Host::work`.
5. Stop loops in a new case: call `loops::stop_game` or `stop_games_of` from the code that sees the case.
6. Add a CHANGELOG.md line under Unreleased.
