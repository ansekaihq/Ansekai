# ARCHITECTURE of `core`

Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md). Reading guide: [guide/en/backend-core/README.md](../../../guide/en/backend-core/README.md) and [part 1](../../../guide/en/backend-core/part-1.md).

Files: `src/core/{allowance,config,disk,ids,json,places,thread_pool,watchdog}.cpp` and `include/ansekai/core/{allowance,config,disk,ids,json,places,text,thread_pool,watchdog}.hpp`. Namespace `ansekai::core` (watchdog in `ansekai::core::watchdog`).

Words: **Ansekai** is the game backend. **Tsunagi** is the io_uring network engine (it has `Loop` and `Timer`). **Kura** is the object store built on Tsunagi, callback based. **main** is the central server, a **node** another server of the network, a **room** a live game session, a **link** a game client's connection.

## 1. The parts and how they talk

Eight pieces that do not call each other. Only `main.cpp` and other modules call them.

```
                       +-----------------+
 main.cpp -----------> | config          | load_env_file, load_config -> Config
                       +-----------------+
 main.cpp -----------> | watchdog        | run(stop, Config)  --curl--> own /api/health
 main.cpp, plugins --> | crashes         | watch; Running, resting --> <storage path>.crashes
                       |                 |                    --unix datagram--> systemd
                       +-----------------+
 http, link, loops,    | thread_pool     | ThreadPool: submit(lane, job)
 rooms, plugins,       +-----------------+
 network, webtransport +-----------------+
 http, link,           | places          | Places: take(ip) -> Place --> limits::source_of
 webtransport          +-----------------+
 loops, rooms -------> | allowance       | Allowance: left(key, a_second, waited), spend(key, micros)
                       +-----------------+
 storage, cache -----> | disk            | thread_loop(), wait_for<T>() --> Tsunagi Loop + Kura
                       +-----------------+
 every module that     | json            | parse_json, stored_json, too_deep, text_size
 reads from outside -> | ids             | is_uuid
                       +-----------------+
```

The only dependencies of `core` itself: `watchdog` uses `Config` and libcurl; `disk.hpp` includes `tsunagi/tsunagi.hpp` and `kura/store.hpp`; `places` uses `limits::source_of`; the rest use the standard library only.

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
submit({"1.2.3.4", "game-1"}, job)          worker
  lock                                        lock; wait(next_turn() finds a lane, or stop)
  full? (queued_ >= limits_.queue             lane = first of turns_ whose group runs < limits_.running
   or lane.size >= limits_.lane               job = lane.front(); group.queued--, group.running++
   or group.queued >= limits_.group) -> false lane empty ? erase : turns_.push_back(lane)
  new lane? turns_.push_back                  unlock; try { job() } catch (std::exception)
  push job, group.queued++, queued_++         destroy the job
  unlock; notify_one                          lock; group.running--; forget an empty group
```

Places:

```
accept: place = places.take(ip)        source_of(ip): IPv4 as it is, IPv6 its /64
          taken >= total, or of[address] >= of_address -> none: the connection closes as it came
          else of[address]++, taken++ -> Place, kept in the object of the connection
connection goes -> ~Place -> of[address]--, taken--
```

Allowance:

```
step due -> left(game, micros a second)?   taken -= time passed * a_second (0 .. 3 seconds of it)
              taken >= a_second (2 * a_second for a step that had no turn for a while) -> no: this step is skipped
              else run the step on the thread -> spend(game, how long the thread was held)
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

- Memory: the `Config` object (made in `main.cpp`, then shared by reference), the `ThreadPool` queues (`lanes_`, `groups_`, `turns_`, `queued_`), the counts of each `Places` (shared with its places), the accounts of each `Allowance`, one `thread_local tsunagi::Loop` per thread that calls `thread_loop`, the watchdog's `answered` flag and start time (locals in `run`).
- Process environment: `load_env_file` writes into it with `setenv`.
- Files: `load_env_file` reads one `.env` file. Many `Config` fields are paths (`releases_path`, `release_state_path`, `copies_path`, `release_keys_path`, `update_path`, `os_updates_path`, `members_path`, `storage_path`, `cache_path`); core only holds the strings and never opens them.
- Database: none. `Config` holds the `database_url` string only.
- Nothing is saved between runs.

## 4. Threads and locks

- `ThreadPool`: one `std::mutex mutex_` guards `lanes_`, `groups_`, `turns_`, `queued_`. A `std::condition_variable_any ready_` wakes workers and understands a `std::stop_token`. Jobs run without the lock, so a job may call `submit` on the same pool. Workers are `std::jthread`, declared last so they are destroyed first.
- `Places`: one mutex for its two counts, taken for a moment in `take` and when a place goes; the workers of the HTTP server share one `Places`.
- `Allowance`: one mutex for its accounts, taken for a moment before and after a step. The steps of a key that run side by side each asked before the others were counted.
- `thread_loop`: no lock, one loop per thread. A loop must be used only by its own thread.
- `crashes`: `Running` writes thread-local memory, the signal handler reads it, adds the time and does one `write`. The lists of the games and accounts that rest are under a shared mutex, a flag spares it while nobody rests; an admin can take one out (`lift`). The record of a process that knew of a death ends with `--`, so the next start tells only of new ones.
- `watchdog::run`: runs on its own thread. It keeps a local mutex only for the condition-variable wait. It reads `Config` (read only).
- `load_env_file` uses `setenv`, which is not safe beside other threads that read the environment: call it before starting threads (as `main.cpp` does).
- `Config` is plain data. After start it is only read.

## 5. How it fails and recovers

- `load_config` throws `std::runtime_error` for a bad `ANSEKAI_SMTP_SECURITY`, a bad `ANSEKAI_PADDLE_ENVIRONMENT`, or an empty `DATABASE_URL`. A non-number in a numeric variable throws `std::invalid_argument` or `std::out_of_range` from `std::stoi`/`std::stoll`. The caller in `main.cpp` runs it in a `try` (see part 1).
- A missing `.env` is ignored.
- `ThreadPool::submit` returns `false` when full: the caller must answer "busy". A job that throws `std::exception` is printed to `std::cerr` ("a job failed: ...") and the worker goes on. Any other thrown type ends the process.
- Pool shutdown: the destructor clears the `std::jthread` vector, which asks stop and joins. A worker's wait returns the predicate on stop, so workers keep taking jobs while `next_turn` finds one and leave when it doesn't. So queued jobs are run, although the header comment says they are dropped. A job that never ends blocks shutdown.
- `wait_for` has no timeout: if Kura never answers, the thread waits for ever.
- Watchdog: no `NOTIFY_SOCKET` or `WATCHDOG_USEC` means it returns at once. A failed ask is a connect error or a timeout of 10 s (`kAskSeconds`); any HTTP status counts as an answer. After the first answer, one failed ask means no heartbeat; systemd then restarts the service (if `WatchdogSec` is set). `notify` ignores all socket errors.

## 6. Security boundaries

- Core does not authenticate anyone. It trusts the process environment and the `.env` file (both are controlled by the person who runs the server).
- `Config` carries secrets (`google_client_secret`, `smtp_password`, `ses_secret`, Paddle keys, `aws_secret_access_key`, `frontend_secret`, `setup_token`, `metrics_token`, `network_key`, `scylla_password`). Core does not log them; the watchdog logs only its interval and a fixed failure line.
- `admin_second_step` (`ANSEKAI_ADMIN_SECOND_STEP`, default true, only the exact text `false` turns it off) makes every admin set up a second step before the admin side opens; the e2e tests turn it off. `secret_key_path` (`ANSEKAI_SECRET_KEY_FILE`, default `/etc/ansekai/secret.key`) names the file with the key that locks the secrets in the database (`site_settings`, the node secrets in `network_members`, the admin authenticator secrets); core only holds the path, `site::secrets::configure` reads the file.
- `parse_json` takes a text of 64 levels at most, everything else is discarded before it becomes a value. Bodies, messages of sockets, tokens and answers of other servers go through it.
- `start_of` cuts a text at a whole letter. Text of other servers and of game code goes through it, not through `substr`: half a letter stops the JSON or the row it ends up in.
- `is_uuid` knows an id only in small letters, so nothing that is found by its id in memory is there twice.
- Checks core does: the SMTP mode and Paddle environment values are whitelisted; `DATABASE_URL` must be set; timers are clamped to a minimum. `ANSEKAI_MAIL_TEST` is only read here, `game_mail::configure` takes nothing but a name below `.test` and an address of this machine. The `ANSEKAI_SES_` settings are only read here too: `game_mail::ses::configured` says whether all of them are there, with one missing the addresses of ours stay off.
- `Places` holds how many connections one address and all of them together keep open on a port, so the descriptors stay for files and the database.
- No check: ports are cast with `static_cast<uint16_t>` from `std::stoi`, so a value above 65535 wraps (unclear: whether other code guards this). Boolean settings are exact text matches (`true`/`false`).
- The watchdog asks only the server's own address and port, a local HTTP request. The response body is thrown away.
- `ANSEKAI_INSECURE_LINK` and `ANSEKAI_INSECURE_NETWORK` are developer-machine switches stored in `Config`; the checks are in the modules that use them.

## 7. Performance limits

- `ThreadPool`: bounded by `PoolLimits`: `queue` in total, `lane` per lane, `group` per group `running`, the threads of one group, and `lane_running`, the threads of one lane (0 is no limit of its own). A job without a lane has only the limit of the queue. Examples seen in callers (see part 1): HTTP and the link give one game half of the threads and a quarter of the queue; the plugins background pool 4 threads, queue 1024, lane 256; the remote data pool 8 threads, queue 1024. A job that blocks a worker for long lowers throughput; jobs that wait on other jobs of the same pool can dead-lock.
- `wait_for`: wakes every 1 ms because of its keep-awake timer, so a waiting thread is not free CPU-wise. Loop size is 64 io_uring entries per thread.
- `submit` has one lock for the whole pool. `std::unordered_map` and `std::deque` cost is small per job.
- Watchdog: one curl handle per ask, three asks per systemd period.
- `cache_memory` is read as decimal megabytes times 1,000,000.

## 8. How it is tested

- `backend/tests/shares_test.cpp`: `a_second_of_threads` (who took its second waits until it is paid back, one very slow step costs three seconds at most, a forgotten key starts again).
- `backend/tests/thread_pool_test.cpp`: `lanes_take_turns` (one lane's flood does not go in front of others: the order `flood 1, quiet, other, flood 2, flood 3`) `lane_limit` (a lane stops at its share, other lanes still get in, jobs without a lane until the queue is full), `group_limits` (ten lanes of one group get two of four threads and its share of the queue ends, another group still runs at once) and `lane_threads` (one lane gets two of four threads, another lane of its group still runs). Plain `main()` with `ANSEKAI_CHECK`. Registered with `ansekai_add_test(thread_pool_test thread_pool_test.cpp)`.
- `backend/tests/e2e/alerts.py` `test_watchdog`: a fake `NOTIFY_SOCKET` and `WATCHDOG_USEC=3000000`; expects two `WATCHDOG=1` datagrams.
- `backend/tests/e2e/faults.py`: a start whose database stays away, with `WATCHDOG_USEC` set; it must exit with "startup failed" in under 20 s and not hang on the watchdog.
- `backend/tests/crashes_test.cpp`: processes that really die, by an abort, a signal, one from outside and a full stack, and what the next start knows of them.
- `backend/tests/http_test.cpp`: the depth limit of `parse_json`, brackets inside of strings and `stored_json`.
- `Config`, `wait_for` and `thread_loop`: no direct unit test (unclear if any other test touches them besides e2e runs that start real servers and storage). The only unit test that includes `config.hpp` is `auth_test.cpp`.

## 9. How to add / change

1. **New setting.** Add a field to `Config` in `config.hpp` (a default there if not set in `load_config`). In `config.cpp` `load_config` add `config.x = env_or("ANSEKAI_X", "default");`, `std::stoi` and `std::max` for numbers. Add validation at the end if needed. Add the variable to deploy scripts (outside this module). Add an e2e or unit check if the behavior matters.
2. **New Paddle field.** Add it to `Config::PaddleAccount` and one `account->field = read("FIELD");` line in the loop in `load_config`.
3. **Use a pool.** `ThreadPool pool(threads, queue_limit, lane_limit);` `if (!pool.submit(game_id, job)) { /* busy */ }`, or `PoolLimits` and `Lane{address, game_id}` when many clients share a game. Keep jobs short and catch their own errors.
4. **Call Kura from a normal thread.** `auto &loop = thread_loop(); auto result = wait_for<T>(loop, [&](kura::Callback<T> done){ store.op(loop, ..., std::move(done)); });` and check `result`. Use `kura::DoneCallback` and `void` for operations that return nothing. Never on a loop thread.
5. **Change the watchdog.** Edit `watchdog.cpp`: `kAskSeconds`, `kStartAtMost`, the URL building in `run`, the notify decision in the `do` body. The route is in `src/site/alerts.cpp`.
6. **Read a new JSON text.** `core::parse_json(text)` for what comes from outside, then check `is_object()`. `core::stored_json(text)` for a value of the database. Don't call `json::parse` on either.
7. **Fix the stale comments.** The header comment of `~ThreadPool` (drops queued jobs) and the second comment on `spend_check_seconds` in `config.hpp` (it describes `billing_check_seconds`) are wrong; change comments only, then update the guide.
