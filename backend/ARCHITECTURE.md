# Architecture: backend-root (build and server start)

Detail per symbol: [guide/en/backend-root/part-1.md](../guide/en/backend-root/part-1.md). Index: [README](../guide/en/backend-root/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## Parts and how they talk

- `CMakeLists.txt`: builds `ansekai_core` (static, all `src/*.cpp` except `main.cpp`) and the executable `ansekai` (`src/main.cpp`). Pulls in `tsunagi` (io_uring engine) and `kura` (object store) from sibling folders, system libs (OpenSSL 3.2, libpq, libcurl, ngtcp2/nghttp3, cassandra, zlib), and pinned downloads: nlohmann_json 3.12.0, Luau 0.746, Jolt v5.3.0, Box2D v3.1.1.
- `cmake/luau-saturate.cmake`: run once per fresh Luau download. Replaces the double-to-int and double-to-int64 conversion macros in `VM/src/lnumutils.h` with clamping inline functions (NaN becomes 0).
- `cmake/luau-time.cmake`: run after it. Functions of the Luau library with long loops of their own (`string.find`, patterns, `string.split`, `table.sort`) ask for the time like the code does, so they end with it.
- `cmake/box2d-pairs.cmake`, `cmake/box2d-hits.cmake`: run once per fresh Box2D download. A 2D world that has all pairs it may have looks for no more in that step, walls and platforms have pairs of their own, and the look of a fast body for what it hits ends with the time of the step.
- `cmake/jolt-trees.cmake`: run once per fresh Jolt download. The trees of the bodies, of the parts of a level and of a mesh stay inside the arrays Jolt walks them with, however the bodies lie.
- `src/main.cpp`: only wires. It calls `configure/start/open/add_routes/run` of the modules, owns the thread objects, and owns the stop sequence.

## Startup flow

```
block SIGTERM/SIGINT
  -> load_env_file, load_config, set_frontend_secret
  -> network::life::set_aside   (ends here while /etc/ansekai/restoring or /etc/ansekai/moved is there)
  -> office::papers::configure
  -> read_release, updating::configure, network::configure
  -> curl_global_init
  -> watchdog thread
  -> db::configure, wait_for_database
  -> office::papers::start   (asks the other servers; another one is the main: serve_closed, nothing but 503)
  -> run_migrations
  -> site::load, network::start, network::life::over, homes::load, office::round::begin, configure(billing, alerts, operations, metrics)
  -> crashes::watch   (whose code ran when the server died before)
  -> scylla::start, storage::open, cache::open
  -> SessionTable, http::Server, routes, set_forward, set_sockets
  -> data::leases::load, rooms::forget_lost   (before the first port opens)
  -> link::Server + thread, optional webtransport, peers tcp/quic
  -> jobs: usage sharing, homes, rollouts, office, gossip
  -> loops::resume
  -> jobs: billing, operations, jams, mail, game mail, mails over Amazon, alerts, metrics, log of changes, status, telegram, life, rooms net, remote data, watch, files, cache
  -> ticker thread, signal thread
  -> server.run()  (blocks)
```

## Socket routing flow

```
client WebSocket / link message
   |
   +-- query "ticket" non-empty?  yes -> rooms::socket_accept
   |                              no  -> players::socket_accept
   +-- game_id starts with "room:" (rooms::kSocketPrefix)?
          yes -> rooms::socket_message / link_message / socket_closed
          no  -> players::socket_message / link_call / clients_stopped
```

## Stop flow

```
SIGTERM -> signal thread
  game mail request_stop, post::close_door   (no new mails, those on their way have the time of the rooms)
  -> rooms::stop_all(20 s) -> rooms::network::send_beats_now
  -> ticker request_stop + join
  -> write_waiting() (usage, loop logs, room logs), up to 4 tries, 1100 ms apart,
     retry only when DatabaseError::passes()
  -> rooms::remote_data::flush_all (30 s at most) -> rooms::network::send_beats_now
  -> site::alerts::stopping -> game mail join -> post::wait_until_quiet (6 s at most, mails on their way to Amazon)
  -> usage meter flush once more (the mails of these last seconds cost something too)
  -> LSan leak check if present -> cout.flush -> std::_Exit(0)
```

## State and where it lives

- Memory: usage meter, loop and room log buffers, sessions (`link::SessionTable`), rooms, loops. Lost on crash up to about 5 s of numbers (the reason for the ticker and the final write).
- Database: PostgreSQL (migrations in `backend/migrations`), ScyllaDB (`backend/cql`) for usage and logs of a network that has one; without it the servers share usage over the main.
- Files: `.env` and `migrations/` found through the baked absolute path `ANSEKAI_SOURCE_DIR`; `storage/` and `cache/` default under it unless `config.storage_path`/`cache_path` are set. `<storage path>.crashes` holds whose code ran when the server died (`core/crashes`).

## Threads and locks

`main` thread runs `server.run()`. Threads (std::jthread): watchdog, link, webtransport (if created), peers_tcp, peers_quic, usage_sharing, network_jobs, rollouts, office, gossip, billing, operations, jams, mail (it starts four senders of its own), game mail (`game_mail::run`: it has 72 threads for mail servers, 6 for mails from addresses of ours, of which a node uses 2, a clock and a cleaner of its own), mails over Amazon (`game_mail::post::run`: it looks after them on the main and has a thread that hears what became of them; on a node and without the SES settings it ends at once), alerts, metrics, the log of changes (`office::log::run`, only a main has one), status, telegram, life (`network::life::run`), rooms, remote_data, watch, the files (`storage::run`), the cache (`cache::run`), ticker, signal. They are kept by `background()`. Only the ticker and the game mail are joined, in the stop sequence. Threads taking `std::stop_token` end when asked; the others (link, peers, webtransport, gossip) are not stopped by token and die with `std::_Exit`. Signals are blocked in every thread except the signal thread (it uses `sigwait`). The ticker waits on a local `condition_variable_any` so it wakes at once on a stop request. The ticker is joined before the final write so the two never run together. The module has no other locks of its own. Each thread gets its own database connection through `db::thread_connection()`.

## Failure and recovery
- Startup exception before the first port opens: prints `startup failed: ...`, returns `EXIT_FAILURE`. After that: prints `the server ends: ...` and leaves with `std::_Exit(EXIT_FAILURE)`, systemd starts it again at once.
- Startup exception: prints `startup failed: ...`, returns `EXIT_FAILURE`.
- WebTransport creation failure: logged, server continues without it. Link, peers, gossip errors: logged in their thread.
- A failing tick step is logged and skipped (`tick_step`, catches only `std::exception`).
- Hang: systemd watchdog (`WatchdogSec=60`) restarts the process.
- Database away at start: `wait_for_database` waits. Scylla away at start: the server keeps starting.
- Database blink at stop: up to 4 tries; waiting data goes back into memory when a write fails (per the code comment).
- Crash: loops are resumed and lost rooms forgotten at next start.

## Security boundaries

- `ANSEKAI_FRONTEND_SECRET` empty: warning printed; no request counts as "this machine", so setup cannot open.
- `ANSEKAI_SETUP_TOKEN` set: the setup asks for it, being on the machine isn't enough.
- `router().set_gate(site::gate)` runs before routes: before setup only this machine is answered.
- `set_forward` calls `auth::refuse_held` first, so a held account is not forwarded to a game's home.
- Dependency downloads are verified by SHA256. A real game id must never start with `"room:"`, since that prefix routes to rooms.
- Real checks of tokens, limits and the like live in their modules (unclear: not read here).

## Performance limits

- Ticker period 5 s. Box2D `B2_MAX_WORLDS=4096`. Jolt: SSE4.2, no AVX, deterministic. Rooms get 20 s to stop; systemd allows 90 s. LTO on Release builds.

## How it is tested

`backend/tests/CMakeLists.txt` defines unit tests that link `ansekai_core`: `http_test.cpp`, `auth_test.cpp`, `limits_test.cpp`, `tokens_test.cpp`, `realtime_test.cpp`, `rooms_test.cpp`, `billing_test.cpp`, `office_test.cpp`, `thread_pool_test.cpp`, `link_test.cpp`, `shares_test.cpp`, `cache_test.cpp`, `members_test.cpp`, `code_test.cpp`, `game_mail_test.cpp`, `mail_pictures_test.cpp`, `docs_search_test.cpp`, `crashes_test.cpp`, `office_log_test.cpp` (needs a database, `e2e/office_log.py` runs it); and `e2e` (Python, runs the built `ansekai`, needs local PostgreSQL, timeout 900). With `ANSEKAI_FUZZ=ON`, `tests/fuzz` is built (fuzzers: http_request, luau, physics, picture, websocket, wire, world). `main.cpp` itself has no unit test; e2e covers startup. See also `tests/ARCHITECTURE.md`.

## How to add or change

- Bump version: edit `project(ansekai VERSION ...)`. Ask first; add a CHANGELOG line.
- New module with routes: add `src/<m>/*.cpp` and `include/ansekai/<m>/*.hpp`, re-run cmake (glob), include in `main.cpp` and call `add_routes` in the route block.
- New background job: give `background()` a `std::jthread` taking `std::stop_token` before the ticker; or a `tick_step` if cheap. If it holds data to save at stop, also add it to `write_waiting()`.
- New dependency: `pkg_check_modules` or pinned `FetchContent_Declare` with `URL_HASH`, then add to `target_link_libraries(ansekai_core PUBLIC ...)`.
- Upgrade Luau: change URL and hash; if the patch fails, fix both `string(REPLACE ...)`. Only the long cast is verified, so check the int one by hand.
- Do not rename `main.cpp` without fixing `list(REMOVE_ITEM ...)`, or tests get two `main`.
