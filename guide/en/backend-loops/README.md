# backend-loops: module index

## What this module is

Ansekai is a game backend. A **loop** is a piece of Luau code (Luau is the small scripting language used for game code; **Kumi** is the visual form of it, where the developer draws a graph instead of typing text) that the server runs again and again, a fixed number of times per second. That number is the **tick rate**. One run is a **tick**. Example: "every second, reset the daily quests".

This module is the **loop host**. It keeps the time for every running loop, runs each tick on a small thread pool, limits how much CPU a game may use, collects log lines, and exposes the admin panel routes under `/api/game/loops`. It is one source file, `loops.cpp`, and one public header, `loops.hpp`.

## Where it sits in the system

Words used here: **main** = the main server. **plugin** = Luau code run in a sandbox; a loop uses the same VM (`plugins::LoopMachine`). **plan** = the subscription of the game's owner (it sets max loops, max tick rate, CPU budget). **Tsunagi** = the io_uring network engine under the HTTP server. **Kura** = the object store (not used here).

Who calls loops:
- The admin panel, through the HTTP routes (`add_routes`).
- `main.cpp`: `add_routes`, `resume` at start-up, `meter_memory` and `flush_logs` in the periodic task, `flush_logs` again when the server stops.
- `billing/billing.cpp`, `games/routes.cpp`, `network/homes.cpp`, `site/site.cpp`: `apply_plan`.
- `games/limit.cpp`, `usage/spend.cpp`, `games/routes.cpp`, `network/homes.cpp`: `stop_game`. `network/homes.cpp` and `site/users.cpp`: `stop_games_of`.
- `usage/usage.cpp`: `live`.

What loops calls: `plugins` (compile and run Luau, the cache of compiled code), `db` (transactions, the tables `loops` and `loop_versions`), `players` (find the game's plugin access), `realtime` (hold messages until commit), `usage` (metering, CPU scope, overage limit), `metrics`, `logs` (store log lines), `kumi` (graph read/write), `rooms` (`stop_game`), `auth` and `games` (who may call), `core::ThreadPool`, `core::Allowance`.

Game clients never call loops. They see the effects through data and realtime.

## File table

| File | What it holds | Where to read |
|---|---|---|
| `backend/include/ansekai/loops/loops.hpp` | Public API: `add_routes`, `resume`, `apply_plan`, `stop_game`, `stop_games_of`, `Live`, `live`, `meter_memory`, `flush_logs` | [part-1, Files](part-1.md#files) |
| `backend/src/loops/loops.cpp` | `Instance`, `Budget`, `Host` (timer, pool jobs, budget, logs), helpers, panel routes, public functions | [part-1, Files](part-1.md#files) |
| Constants and limits | `kMaxSourceSize`, `kMaxLoopsInGame`, `kMaxTickRate`, `kMaxStrikes`, ... | [part-1, Settings](part-1.md#settings-constants-and-limits) |
| Pitfalls | busy flag, budget, missed ticks | [part-1, Things that bite](part-1.md#things-that-bite) |
| Recipes | add a route, change a limit, ... | [part-1, How to change it](part-1.md#how-to-change-it) |
| Whole design | diagrams, threads, failure, tests | [ARCHITECTURE.md](../../../backend/src/loops/ARCHITECTURE.md) |

Source: [loops.cpp](../../../backend/src/loops/loops.cpp), [loops.hpp](../../../backend/include/ansekai/loops/loops.hpp).

## Key concepts

- **Instance**: one running loop in memory.
- **Host**: the single engine (a function-local static) with one timer thread and a pool of 4 threads, 2 of them at most for one game.
- **Phase**: "start" (once), "tick" (repeated), "stop" (once at the end).
- **Budget**: CPU microseconds per second a whole game may spend, from its plan. Over budget, ticks are skipped, not delayed.
- **Time on the threads**: a `core::Allowance` for each game, ten times its budget: waits for the database count there. Above it ticks are skipped too.
- **Strike**: a crash in a row; 5 stop the loop. Out of memory stops it at once.
- **Transaction per step**: opened lazily when code first touches data; committed on success, rolled back otherwise. Realtime messages are held until commit.
- **Versions**: publishing writes a row in `loop_versions` (last 30 kept). Save only stores text; it is not live.
- **Test**: runs the editor text once on real data and undoes all changes.

## Reading order for a newcomer

1. This page.
2. [part-1: how it works from start to finish](part-1.md#how-it-works-from-start-to-finish).
3. [ARCHITECTURE.md](../../../backend/src/loops/ARCHITECTURE.md) for threads, locks, failure.
4. [part-1: Files](part-1.md#files) in source order, with `loops.cpp` open beside it.
5. [Things that bite](part-1.md#things-that-bite) and [How to change it](part-1.md#how-to-change-it).
