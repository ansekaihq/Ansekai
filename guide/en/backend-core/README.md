# backend-core — module index

Reading help for `Ansekai/backend/src/core` and `Ansekai/backend/include/ansekai/core`. Turkish version: [../../tr/backend-core/README.md](../../tr/backend-core/README.md). The design of the module is in [ARCHITECTURE.md](../../../backend/src/core/ARCHITECTURE.md).

## What this module is

**Ansekai** is a game backend: one C++ server program that game clients (Godot, Unity, web, native) talk to, plus a web panel for game makers. `backend-core` is the small base layer under all the other backend modules. It has four independent pieces, each a few dozen to a hundred lines:

- **Config**: one struct `Config` with every server setting, filled from environment variables by `load_config`, with `load_env_file` reading a `.env` file first.
- **Disk helper**: `thread_loop` and `wait_for`. **Kura** is the project's object store. It is built on **Tsunagi**, the io_uring network/IO engine, and works with callbacks on a `Loop` (event loop). A normal thread has no loop. This helper gives each thread one and lets it block until a Kura answer comes.
- **ThreadPool**: worker threads with a bounded queue and "lanes" (for example one lane per game) so one busy game cannot starve the others.
- **Watchdog**: a thread that asks the server's own `/api/health` and tells systemd it is alive, so systemd restarts a hung server.

## Where it sits

```
 src/main.cpp ---- load_env_file, load_config, watchdog::run ---> core
 many modules ---- const Config & ----------------------------> core (Config)
 http, link, loops, rooms, plugins,
 network (peers), webtransport -- ThreadPool ----------------> core
 storage, cache ------- thread_loop, wait_for ---------------> core ---> tsunagi + kura
 core/watchdog -- HTTP GET /api/health --> src/site/alerts.cpp (the route)
 core/watchdog -- NOTIFY_SOCKET datagram --> systemd
```

Core calls only the C++ standard library, libcurl (watchdog), Tsunagi and Kura (disk helper). It calls no other Ansekai module, so it has no cycle with them. Words you will meet: **main** is the central server of a network of servers, a **node** is another server in it, a **room** is a live game session, a **plugin** is a Luau script a developer uploads, a **link** is a game client's connection.

## Files

| File | What it holds | Where to read |
|---|---|---|
| `include/ansekai/core/config.hpp` | `Config`, `Config::PaddleAccount`, `load_env_file`, `load_config` declarations | [part 1](part-1.md#ansekaibackendincludeansekaicoreconfighpp--the-config-struct-and-the-two-loader-declarations) |
| `include/ansekai/core/disk.hpp` | `thread_loop` declaration, template `wait_for` | [part 1](part-1.md#ansekaibackendincludeansekaicorediskhpp--per-thread-tsunagi-loop-and-a-blocking-wait-for-kura-calls) |
| `include/ansekai/core/thread_pool.hpp` | class `ThreadPool` | [part 1](part-1.md#ansekaibackendincludeansekaicorethread_poolhpp--class-declaration-of-threadpool) |
| `include/ansekai/core/watchdog.hpp` | `watchdog::run` declaration | [part 1](part-1.md#ansekaibackendincludeansekaicorewatchdoghpp--declaration-of-the-systemd-watchdog) |
| `src/core/config.cpp` | `trim`, `env_or`, `load_env_file`, `load_config`, Google URL constants | [part 1](part-1.md#ansekaibackendsrccoreconfigcpp--reads-the-environment-into-config) |
| `src/core/disk.cpp` | `thread_loop` | [part 1](part-1.md#ansekaibackendsrccorediskcpp--the-per-thread-loop) |
| `src/core/thread_pool.cpp` | constructor, destructor, two `submit`, `work` | [part 1](part-1.md#ansekaibackendsrccorethread_poolcpp--the-pool-with-lanes) |
| `src/core/watchdog.cpp` | `kAskSeconds`, `kStartAtMost`, `ignore`, `answers`, `notify`, `run` | [part 1](part-1.md#ansekaibackendsrccorewatchdogcpp--the-systemd-watchdog) |

Tests: `backend/tests/thread_pool_test.cpp` (the pool) and the end-to-end tests `test_watchdog` in `backend/tests/e2e/alerts.py` and a start-with-watchdog case in `backend/tests/e2e/faults.py`. Config has no unit test of its own: only `backend/tests/auth_test.cpp` includes `config.hpp`, and it does not call `load_config` (unclear: why it includes it); e2e starts real servers with many variables.

## Key concepts

- **Environment first**: every setting is an environment variable. A `.env` file only fills variables that are not set yet.
- **Clamps**: timers are forced to at least 1 second so a zero cannot make a busy loop.
- **Lane**: a named queue inside the pool. Workers serve lanes in turn, one job each.
- **Back pressure**: `submit` returns `false` when full. The caller must answer "busy".
- **Per-thread loop**: one Tsunagi `Loop` per thread, so no locks.
- **Heartbeat**: the watchdog sends `WATCHDOG=1` only while the server answers.

## Reading order for a newcomer

1. Read [part 1](part-1.md) sections "What this part is" and "How it works from start to finish".
2. Read the `ThreadPool` entries (small, the most reused piece).
3. Read `load_env_file` and `load_config`, then skim the `Config` field list when you need a setting.
4. Read `thread_loop` and `wait_for` when you open `src/storage/storage.cpp`.
5. Read the watchdog last, with `/api/health` in `src/site/alerts.cpp` beside it.
6. Finish with [ARCHITECTURE.md](../../../backend/src/core/ARCHITECTURE.md) and "Things that bite" in part 1.
