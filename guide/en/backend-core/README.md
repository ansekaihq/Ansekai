# backend-core — module index

Reading help for `Ansekai/backend/src/core` and `Ansekai/backend/include/ansekai/core`. Turkish version: [../../tr/backend-core/README.md](../../tr/backend-core/README.md). The design of the module is in [ARCHITECTURE.md](../../../backend/src/core/ARCHITECTURE.md).

## What this module is

**Ansekai** is a game backend: one C++ server program that game clients (Godot, Unity, web, native) talk to, plus a web panel for game makers. `backend-core` is the small base layer under all the other backend modules. It has eight independent pieces, each a few dozen to a hundred lines:

- **Config**: one struct `Config` with every server setting, filled from environment variables by `load_config`, with `load_env_file` reading a `.env` file first.
- **Disk helper**: `thread_loop` and `wait_for`. **Kura** is the project's object store. It is built on **Tsunagi**, the io_uring network/IO engine, and works with callbacks on a `Loop` (event loop). A normal thread has no loop. This helper gives each thread one and lets it block until a Kura answer comes.
- **ThreadPool**: worker threads with a bounded queue, "lanes" (for example one per address) and "groups" of lanes (for example one per game), so one busy game or address cannot starve the others.
- **Places**: how many connections one address and all addresses together may hold. A connection keeps a `Place` and gives it back when it goes.
- **Allowance**: how much time of shared threads each key, like a game, may take in a second. Who took more waits until it is paid back.
- **Watchdog**: a thread that asks the server's own `/api/health` and tells systemd it is alive, so systemd restarts a hung server.
- **JSON**: the reader every JSON text from outside goes through, with a limit of 64 lists and objects inside each other, and the one for values that were saved before.
- **Ids**: `is_uuid`, the one check of the server for an id.

## Where it sits

```
 src/main.cpp ---- load_env_file, load_config, watchdog::run ---> core
 many modules ---- const Config & ----------------------------> core (Config)
 http, link, loops, rooms, plugins,
 network (peers), webtransport -- ThreadPool ----------------> core
 http, link, webtransport ------ Places ---------------------> core ---> limits (source_of)
 loops, rooms ------------------ Allowance ------------------> core
 storage, cache ------- thread_loop, wait_for ---------------> core ---> tsunagi + kura
 every module ------------------ parse_json, is_uuid --------> core
 core/watchdog -- HTTP GET /api/health --> src/site/alerts.cpp (the route)
 core/watchdog -- NOTIFY_SOCKET datagram --> systemd
```

Core calls only the C++ standard library, libcurl (watchdog), Tsunagi and Kura (disk helper). The only other Ansekai function it calls is `limits::source_of` (places), which calls nothing back. Words you will meet: **main** is the central server of a network of servers, a **node** is another server in it, a **room** is a live game session, a **plugin** is a Luau script a developer uploads, a **link** is a game client's connection.

## Files

| File | What it holds | Where to read |
|---|---|---|
| `include/ansekai/core/config.hpp` | `Config`, `Config::PaddleAccount`, `load_env_file`, `load_config` declarations | [part 1](part-1.md#ansekaibackendincludeansekaicoreconfighpp--the-config-struct-and-the-two-loader-declarations) |
| `include/ansekai/core/disk.hpp` | `thread_loop` declaration, template `wait_for` | [part 1](part-1.md#ansekaibackendincludeansekaicorediskhpp--per-thread-tsunagi-loop-and-a-blocking-wait-for-kura-calls) |
| `include/ansekai/core/allowance.hpp` | class `Allowance` | [part 1](part-1.md#ansekaibackendincludeansekaicoreallowancehpp--time-of-shared-threads) |
| `include/ansekai/core/places.hpp` | class `Places`, `Places::Place`, `descriptors_for_connections` declaration | [part 1](part-1.md#ansekaibackendincludeansekaicoreplaceshpp--places-of-connections) |
| `include/ansekai/core/thread_pool.hpp` | `Lane`, `PoolLimits`, class `ThreadPool` | [part 1](part-1.md#ansekaibackendincludeansekaicorethread_poolhpp--class-declaration-of-threadpool) |
| `include/ansekai/core/watchdog.hpp` | `watchdog::run` declaration | [part 1](part-1.md#ansekaibackendincludeansekaicorewatchdoghpp--declaration-of-the-systemd-watchdog) |
| `include/ansekai/core/json.hpp`, `src/core/json.cpp` | `kMaxJsonDepth`, `too_deep`, `parse_json`, `text_size`, `stored_json` | [part 1](part-1.md#ansekaibackendincludeansekaicorejsonhpp--reading-json) |
| `include/ansekai/core/text.hpp` | `start_of` | [part 1](part-1.md#ansekaibackendincludeansekaicoretexthpp--cutting-a-text) |
| `include/ansekai/core/ids.hpp`, `src/core/ids.cpp` | `is_uuid` | [part 1](part-1.md#ansekaibackendincludeansekaicoreidshpp--what-is-an-id) |
| `src/core/text.cpp` | `readable`: bytes of code as text that JSON and the databases take | [part 1](part-1.md#ansekaibackendsrccoretextcpp--text-that-everyone-takes) |
| `include/ansekai/core/crashes.hpp`, `src/core/crashes.cpp` | `watch`, `resting`, `rests`, `lift`, class `Running` | [part 1](part-1.md#ansekaibackendincludeansekaicorecrasheshpp--whose-code-ran-when-the-server-died) |
| `src/core/config.cpp` | `trim`, `env_or`, `load_env_file`, `load_config`, Google URL constants | [part 1](part-1.md#ansekaibackendsrccoreconfigcpp--reads-the-environment-into-config) |
| `src/core/disk.cpp` | `thread_loop` | [part 1](part-1.md#ansekaibackendsrccorediskcpp--the-per-thread-loop) |
| `src/core/allowance.cpp` | `left`, `spend`, how much may be owed | [part 1](part-1.md#ansekaibackendsrccoreallowancecpp--paying-the-time-back) |
| `src/core/places.cpp` | `take`, `give_back`, `descriptors_for_connections`, limits of the descriptors | [part 1](part-1.md#ansekaibackendsrccoreplacescpp--counting-the-connections) |
| `src/core/thread_pool.cpp` | two constructors, destructor, three `submit`, `next_turn`, `let_go`, `work` | [part 1](part-1.md#ansekaibackendsrccorethread_poolcpp--the-pool-with-lanes) |
| `src/core/watchdog.cpp` | `kAskSeconds`, `kStartAtMost`, `ignore`, `answers`, `notify`, `run` | [part 1](part-1.md#ansekaibackendsrccorewatchdogcpp--the-systemd-watchdog) |

Tests: `backend/tests/thread_pool_test.cpp` (the pool), `backend/tests/shares_test.cpp` (the allowance) and the end-to-end tests `test_watchdog` in `backend/tests/e2e/alerts.py` and a start-with-watchdog case in `backend/tests/e2e/faults.py`. Config has no unit test of its own: only `backend/tests/auth_test.cpp` includes `config.hpp`, and it does not call `load_config` (unclear: why it includes it); e2e starts real servers with many variables.

## Key concepts

- **Environment first**: every setting is an environment variable. A `.env` file only fills variables that are not set yet.
- **Clamps**: timers are forced to at least 1 second so a zero cannot make a busy loop.
- **Lane**: a named queue inside the pool. Workers serve lanes in turn, one job each.
- **Group**: the lanes that belong together, like all addresses of one game. A group has a share of the queue and may run only so many jobs at once.
- **Place**: the right of one connection to stay open. It is counted by address (an IPv6 line, a /64, is one address) and in total.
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
