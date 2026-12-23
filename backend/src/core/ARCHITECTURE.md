# ARCHITECTURE of `core`

Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md). Reading guide: [guide/en/backend-core/README.md](../../../guide/en/backend-core/README.md) and [part 1](../../../guide/en/backend-core/part-1.md).

Files: `src/core/{config,disk,thread_pool,watchdog}.cpp` and `include/ansekai/core/{config,disk,thread_pool,watchdog}.hpp`. Namespace `ansekai::core` (watchdog in `ansekai::core::watchdog`).

Words: **Ansekai** is the game backend. **Tsunagi** is the io_uring network engine (it has `Loop` and `Timer`). **Kura** is the object store built on Tsunagi, callback based. **main** is the central server, a **node** another server of the network, a **room** a live game session, a **link** a game client's connection.

## 1. The parts and how they talk

Four pieces that do not call each other. Only `main.cpp` and other modules call them.

```
                       +-----------------+
 main.cpp -----------> | config          | load_env_file, load_config -> Config
                       +-----------------+
 main.cpp -----------> | watchdog        | run(stop, Config)  --curl--> own /api/health
                       |                 |                    --unix datagram--> systemd
                       +-----------------+
 http, link, loops,    | thread_pool     | ThreadPool: submit(lane, job)
 rooms, plugins,       +-----------------+
 network, webtransport
 storage, cache -----> | disk            | thread_loop(), wait_for<T>() --> Tsunagi Loop + Kura
                       +-----------------+
```

The only dependencies of `core` itself: `watchdog` uses `Config` and libcurl; `disk.hpp` includes `tsunagi/tsunagi.hpp` and `kura/store.hpp`; the rest use the standard library only.

Note: the CMake target `ansekai_core` is a static library of all backend sources, not only this folder. Tests link it.

## 2. Main data flows

Start-up:

```
main.cpp
  load_env_file(ANSEKAI_SOURCE_DIR "/.env")   setenv(name, value, 0): real env wins
  load_config()                                 env_or(...) -> Config; clamp; validate; throw
  curl_global_init(...)
  jthread( watchdog::run(stop, config) )
  ... database, servers ...
```

Pool:

```
submit("game-1", job)                       worker
  lock                                        lock; wait(queued_ > 0 or stop)
  lane = lanes_["game-1"]                     lane = turns_.front(); pop
  full? (queued_ >= queue_limit_              job = lane.front(); queued_--
   or lane.size >= lane_limit_) -> false      lane empty ? erase : turns_.push_back(lane)
  new lane? turns_.push_back                  unlock; try { job() } catch (std::exception)
  push job, queued_++
  unlock; notify_one
```

Disk wait:

```
pool thread: loop = thread_loop()   (thread_local Loop, 64 entries)
  wait_for<T>(loop, call):
     call(callback)  -> Kura starts the work, returns
     Timer every 1 ms (keeps the loop awake)
     while (!result) loop.wait()    -> callback runs on this loop, fills result
     return result  (value or kura::Error)
```

Watchdog:

```
every = WATCHDOG_USEC / 3
loop: answers(url)?  yes -> answered = true; send WATCHDOG=1
      no, never answered, < 5 min since start -> send WATCHDOG=1
      no otherwise -> log, send nothing (systemd times out and restarts)
      wait(every) or stop
```

## 3. State and where it lives

- Memory: the `Config` object (made in `main.cpp`, then shared by reference), the `ThreadPool` queues (`lanes_`, `turns_`, `queued_`), one `thread_local tsunagi::Loop` per thread that calls `thread_loop`, the watchdog's `answered` flag and start time (locals in `run`).
- Process environment: `load_env_file` writes into it with `setenv`.
- Files: `load_env_file` reads one `.env` file. Many `Config` fields are paths (`releases_path`, `release_state_path`, `release_keys_path`, `update_path`, `os_updates_path`, `members_path`, `storage_path`, `cache_path`); core only holds the strings and never opens them.
- Database: none. `Config` holds the `database_url` string only.
- Nothing is saved between runs.

## 4. Threads and locks

- `ThreadPool`: one `std::mutex mutex_` guards `lanes_`, `turns_`, `queued_`. A `std::condition_variable_any ready_` wakes workers and understands a `std::stop_token`. Jobs run without the lock, so a job may call `submit` on the same pool. Workers are `std::jthread`, declared last so they are destroyed first.
- `thread_loop`: no lock, one loop per thread. A loop must be used only by its own thread.
- `watchdog::run`: runs on its own thread. It keeps a local mutex only for the condition-variable wait. It reads `Config` (read only).
- `load_env_file` uses `setenv`, which is not safe beside other threads that read the environment: call it before starting threads (as `main.cpp` does).
- `Config` is plain data. After start it is only read.

## 5. How it fails and recovers

- `load_config` throws `std::runtime_error` for a bad `ANSEKAI_SMTP_SECURITY`, a bad `ANSEKAI_PADDLE_ENVIRONMENT`, or an empty `DATABASE_URL`. A non-number in a numeric variable throws `std::invalid_argument` or `std::out_of_range` from `std::stoi`/`std::stoll`. The caller in `main.cpp` runs it in a `try` (see part 1).
- A missing `.env` is ignored.
- `ThreadPool::submit` returns `false` when full: the caller must answer "busy". A job that throws `std::exception` is printed to `std::cerr` ("a job failed: ...") and the worker goes on. Any other thrown type ends the process.
- Pool shutdown: the destructor clears the `std::jthread` vector, which asks stop and joins. A worker's wait returns the predicate on stop, so workers keep taking jobs while `queued_ > 0` and leave when it is 0. So queued jobs are run, although the header comment says they are dropped. A job that never ends blocks shutdown.
- `wait_for` has no timeout: if Kura never answers, the thread waits for ever.
- Watchdog: no `NOTIFY_SOCKET` or `WATCHDOG_USEC` means it returns at once. A failed ask is a connect error or a timeout of 10 s (`kAskSeconds`); any HTTP status counts as an answer. After the first answer, one failed ask means no heartbeat; systemd then restarts the service (if `WatchdogSec` is set). `notify` ignores all socket errors.

## 6. Security boundaries

- Core does not authenticate anyone. It trusts the process environment and the `.env` file (both are controlled by the person who runs the server).
- `Config` carries secrets (`google_client_secret`, `smtp_password`, Paddle keys, `aws_secret_access_key`, `frontend_secret`, `setup_token`, `metrics_token`, `network_key`). Core does not log them; the watchdog logs only its interval and a fixed failure line.
- `admin_second_step` (`ANSEKAI_ADMIN_SECOND_STEP`, default true, only the exact text `false` turns it off) makes every admin set up a second step before the admin side opens; the e2e tests turn it off. `secret_key_path` (`ANSEKAI_SECRET_KEY_FILE`, default `/etc/ansekai/secret.key`) names the file with the key that locks the secrets in the database (`site_settings`, the node secrets in `network_members`, the admin authenticator secrets); core only holds the path, `site::secrets::configure` reads the file.
- Checks core does: the SMTP mode and Paddle environment values are whitelisted; `DATABASE_URL` must be set; timers are clamped to a minimum.
- No check: ports are cast with `static_cast<uint16_t>` from `std::stoi`, so a value above 65535 wraps (unclear: whether other code guards this). Boolean settings are exact text matches (`true`/`false`).
- The watchdog asks only the server's own address and port, a local HTTP request. The response body is thrown away.
- `ANSEKAI_INSECURE_LINK` and `ANSEKAI_INSECURE_NETWORK` are developer-machine switches stored in `Config`; the checks are in the modules that use them.

## 7. Performance limits

- `ThreadPool`: bounded by `queue_limit` in total and `lane_limit` per lane (0 means the whole `queue_limit`). Examples seen in callers (see part 1): the plugins background pool 4 threads, queue 1024, lane 256; the remote data pool 8 threads, queue 1024. A job that blocks a worker for long lowers throughput; jobs that wait on other jobs of the same pool can dead-lock.
- `wait_for`: wakes every 1 ms because of its keep-awake timer, so a waiting thread is not free CPU-wise. Loop size is 64 io_uring entries per thread.
- `submit` has one lock for the whole pool. `std::unordered_map` and `std::deque` cost is small per job.
- Watchdog: one curl handle per ask, three asks per systemd period.
- `cache_memory` is read as decimal megabytes times 1,000,000.

## 8. How it is tested

- `backend/tests/thread_pool_test.cpp`: `lanes_take_turns` (one lane's flood does not go in front of others: the order `flood 1, quiet, other, flood 2, flood 3`) and `lane_limit` (a lane stops at its share, other lanes and the default lane still get in). Plain `main()` with `ANSEKAI_CHECK`. Registered with `ansekai_add_test(thread_pool_test thread_pool_test.cpp)`.
- `backend/tests/e2e/alerts.py` `test_watchdog`: a fake `NOTIFY_SOCKET` and `WATCHDOG_USEC=3000000`; expects two `WATCHDOG=1` datagrams.
- `backend/tests/e2e/faults.py`: a start whose database stays away, with `WATCHDOG_USEC` set; it must exit with "startup failed" in under 20 s and not hang on the watchdog.
- `Config`, `wait_for` and `thread_loop`: no direct unit test (unclear if any other test touches them besides e2e runs that start real servers and storage). The only unit test that includes `config.hpp` is `auth_test.cpp`.

## 9. How to add / change

1. **New setting.** Add a field to `Config` in `config.hpp` (a default there if not set in `load_config`). In `config.cpp` `load_config` add `config.x = env_or("ANSEKAI_X", "default");`, `std::stoi` and `std::max` for numbers. Add validation at the end if needed. Add the variable to deploy scripts (outside this module). Add an e2e or unit check if the behavior matters.
2. **New Paddle field.** Add it to `Config::PaddleAccount` and one `account->field = read("FIELD");` line in the loop in `load_config`.
3. **Use a pool.** `ThreadPool pool(threads, queue_limit, lane_limit);` `if (!pool.submit(game_id, job)) { /* busy */ }`. Keep jobs short and catch their own errors.
4. **Call Kura from a normal thread.** `auto &loop = thread_loop(); auto result = wait_for<T>(loop, [&](kura::Callback<T> done){ store.op(loop, ..., std::move(done)); });` and check `result`. Use `kura::DoneCallback` and `void` for operations that return nothing. Never on a loop thread.
5. **Change the watchdog.** Edit `watchdog.cpp`: `kAskSeconds`, `kStartAtMost`, the URL building in `run`, the notify decision in the `do` body. The route is in `src/site/alerts.cpp`.
6. **Fix the stale comments.** The header comment of `~ThreadPool` (drops queued jobs) and the second comment on `spend_check_seconds` in `config.hpp` (it describes `billing_check_seconds`) are wrong; change comments only, then update the guide.
