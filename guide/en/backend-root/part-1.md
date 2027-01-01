# backend-root — part 1: build files and the server entry point

## What this part is

Ansekai is a game backend: one C++ server program that gives games accounts, data, rooms, plugins, files and more. This part covers the three top-level files of the backend folder (`Ansekai/backend`): the build recipe `CMakeLists.txt`, the two patch scripts for the Luau library `cmake/luau-saturate.cmake` and `cmake/luau-time.cmake`, the one for Box2D `cmake/box2d-pairs.cmake`, and the program start `src/main.cpp`.

Some words first. **Tsunagi** is the io_uring network engine that Ansekai sits on (a sibling folder, `Tsunagi`). **Kura** is the object store (a sibling folder, `Kura`) that holds the files of the Storage module. **main** is the one server of a network that is the boss (it signs releases and owns the main database); a **node** is any other server of the network. A **home** is the server where a game lives; other servers reach that game through its home. A **room** is a live match of players. A **plugin** is a Luau script (Luau = a small safe scripting language, like Lua) that a developer uploads; a **loop** is code that runs again and again on the server. A **module** is one feature folder under `src/` (auth, rooms, storage...). A **Self packet** and the **link** server belong to the game-client transport: the "link" is the TCP/UDP server that game clients connect to.

The CMake files decide how everything is compiled and linked. `main.cpp` has no game logic. It only wires modules together: read settings, open the database, register every HTTP route, start every background thread, then wait. It also decides how the server stops.

Note: the plan lists `include/ansekai/version.hpp`, but that file does not exist in the tree. The version number comes from CMake instead (see `ANSEKAI_VERSION` below).

## How it works from start to finish

Build time:

```
CMakeLists.txt
  |- add Tsunagi (../../Tsunagi) and Kura (../../Kura)
  |- find system libs (OpenSSL, libpq, curl, ngtcp2/nghttp3, cassandra)
  |- download nlohmann_json, Luau (patched by luau-saturate.cmake and luau-time.cmake), Jolt (patched by jolt-trees.cmake), Box2D (patched by box2d-pairs.cmake and box2d-hits.cmake)
  |- ansekai_core  = every src/*.cpp except main.cpp  (static library)
  |- ansekai       = main.cpp + ansekai_core          (the server program)
  |- tests/        = unit tests + e2e   (and tests/fuzz when ANSEKAI_FUZZ=ON)
```

Run time (`main()` in `src/main.cpp`), in order:

```
block SIGTERM/SIGINT in this thread (all later threads inherit it)
load .env, load Config, set frontend secret
read release state, configure updating + network
curl_global_init
start watchdog thread  (so slow migrations still count as "starting")
configure DB -> wait for DB -> run migrations
load site settings, start network, load homes
configure billing/alerts/operations/metrics
start Scylla, open storage, open cache
create SessionTable, HTTP server, add ALL routes
set socket callbacks (WebSocket)
load leases, forget lost rooms   (before the first port opens)
create link server
start threads: link, webtransport, peers tcp/quic, usage sharing, homes jobs,
               rollouts, gossip
resume loops
start threads: billing, operations, jams, mail, game mail, mails over Amazon, alerts, metrics, log of changes, status, telegram,
               rooms network, remote data, watch, files, cache, ticker
start signal thread (waits for SIGTERM/SIGINT)
server.run()   <- blocks here, serving HTTP
```

Stop: the signal thread wakes, asks the mails of games to end, stops rooms, stops the ticker, writes waiting numbers and logs to the database with a few retries, flushes remote data, tells the alerts it is stopping, waits for the mails of games and for those on their way to Amazon, writes the counted use once more, then calls `std::_Exit` (no destructors).

## Files

### `backend/CMakeLists.txt` — the build recipe

One CMake project called `ansekai`, version 1.25.0, language C++ only. It has no functions; it is a list of steps. Each step is described below in source order.

#### `cmake_minimum_required(VERSION 3.25)`
The first line. CMake older than 3.25 refuses to configure the project.

#### `project(ansekai VERSION 1.25.0 LANGUAGES CXX)`
Names the project and sets `PROJECT_VERSION`. This number is later passed to the code as the macro `ANSEKAI_VERSION`. It is used in `network/protocol.cpp` (the software text members tell each other, sometimes followed by " · release N") and in `mcp/mcp.cpp` (the `serverInfo` version sent to MCP clients). To release a new version you change this one line.

#### `CMAKE_EXPORT_COMPILE_COMMANDS ON`
Writes `compile_commands.json` so editors and tools (clangd) know the compile flags.

#### `TSUNAGI_DIR` (cache variable)
Path of the Tsunagi source, default `../../Tsunagi` relative to the backend folder. You can override it on the cmake command line.

#### `CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON`
Turns on link-time optimization for Release builds. A comment says Tsunagi leaves this choice to the project that uses it.

#### Option `ANSEKAI_FUZZ` (default OFF)
Builds the fuzzers in `tests/fuzz`. When ON it forces `TSUNAGI_SANITIZE` ON and adds `-fsanitize=fuzzer-no-link` to every compile. Needs clang (libFuzzer).

#### Option `TSUNAGI_SANITIZE` (default OFF)
Adds `-fsanitize=address,undefined -fno-omit-frame-pointer` to compile and link flags. It must be the same in this project and in Tsunagi, otherwise they cannot link together. Note the order: the `ANSEKAI_FUZZ` block runs first and sets it with FORCE, so this `if` sees it.

#### `add_subdirectory(${TSUNAGI_DIR} tsunagi)`
Builds the Tsunagi engine as target `tsunagi`.

#### `KURA_DIR` and `add_subdirectory(${KURA_DIR} kura)`
Same for Kura, default `../../Kura`. It is added after the sanitizer flags so it receives them too. Kura uses the same loops as Tsunagi.

#### `ANSEKAI_SOURCES`
`file(GLOB_RECURSE ... CONFIGURE_DEPENDS src/*.cpp)` finds every .cpp under `src/`, then `main.cpp` is removed from the list. So a new .cpp file is picked up automatically (CONFIGURE_DEPENDS makes the build notice new files). main.cpp is kept out because the tests link `ansekai_core` and each has its own `main`.

#### System dependencies
- `Threads` and `OpenSSL 3.2` (required; the comment says Argon2 password hashing comes with 3.2).
- `ZLIB` (`ZLIB::ZLIB`: packs and unpacks the PNG pictures of mails, see `game_mail/pixels.cpp`).
- `PkgConfig`, then `pkg_check_modules` for: `libpq` (PostgreSQL, target `PkgConfig::PQ`), `libcurl` (`CURL`), `libngtcp2 libngtcp2_crypto_ossl libnghttp3` (`QUIC`: WebTransport, which is HTTP/3 over QUIC, using the TLS of OpenSSL), and `cassandra` (`CASSANDRA`: the DataStax driver that talks to ScyllaDB, where usage and logs go).
All are REQUIRED, so configure fails if one is missing.

#### nlohmann_json (FetchContent)
Downloads JSON library 3.12.0 from GitHub as a tarball (`json.tar.xz`), checked with a SHA256 hash. Every download here sets `DOWNLOAD_EXTRACT_TIMESTAMP TRUE` (extracted files get the time of extraction, so a changed download triggers a rebuild). Used all over the code for JSON.

#### Luau (FetchContent)
Plugins run in Luau. Sets `LUAU_BUILD_CLI` and `LUAU_BUILD_TESTS` OFF so only the interpreter libraries are built. Version 0.746, hash-checked, `EXCLUDE_FROM_ALL` (only what is linked gets built). `PATCH_COMMAND` runs `cmake/luau-saturate.cmake` and `cmake/luau-time.cmake` on the downloaded source (see the next two files). Targets used: `Luau.VM`, `Luau.Compiler`. Comment: only the interpreter is built, nothing makes machine code (no JIT).

#### Jolt physics (FetchContent)
3D physics for loops and plugins; single threaded inside the step of the code that asks for it. The settings:
- `USE_SSE4_1` and `USE_SSE4_2` ON, and a loop turns OFF `USE_AVX`, `USE_AVX2`, `USE_AVX512`, `USE_LZCNT`, `USE_TZCNT`, `USE_F16C`, `USE_FMADD` and others (`GENERATE_DEBUG_SYMBOLS`, `OVERRIDE_CXX_FLAGS`, `ENABLE_ALL_WARNINGS`, `DEBUG_RENDERER_IN_DEBUG_AND_RELEASE`, `PROFILER_IN_DEBUG_AND_RELEASE`, `ENABLE_OBJECT_STREAM`, `ENABLE_INSTALL`, `FLOATING_POINT_EXCEPTIONS_ENABLED`, `INTERPROCEDURAL_OPTIMIZATION`, `USE_ASSERTS`). Reason from the comment: it runs on any x86-64 server of the last decade, and the same steps give the same result on every one of them.
- `CROSS_PLATFORM_DETERMINISTIC` ON: same simulation result on any machine (matters for sync and anti-cheat that replay steps).
- `CPP_RTTI_ENABLED` follows `TSUNAGI_SANITIZE`: the vptr check of UBSan needs type information, a normal build keeps it out.
- Version v5.3.0, hash-checked, `SOURCE_SUBDIR Build` (Jolt's CMake lives in its `Build` folder), `EXCLUDE_FROM_ALL`.
- After it is made available: if `TSUNAGI_SANITIZE`, the `Jolt` target gets `-fno-sanitize=vptr`. The comment explains that Jolt calls a `SimShapeFilterWrapper` on a plain `ShapeFilter` on purpose; the vptr check would flag that, and a suppression file cannot hide it (it needs a pipe to look at memory and dies without one), so the check stays out of Jolt and in our code.

#### Box2D (FetchContent)
2D physics, v3.1.1, hash-checked, `EXCLUDE_FROM_ALL`. `PATCH_COMMAND` runs `cmake/box2d-pairs.cmake`. `BOX2D_AVX2` OFF (SSE2 only, to keep old machines working), `BOX2D_SANITIZE` OFF. Then `target_compile_definitions(box2d PRIVATE B2_MAX_WORLDS=4096)`: Box2D keeps every world of the whole process in one array and the default 128 would be too few when each loop has a world on a busy server.

#### Target `ansekai_core` (static library)
Holds all sources except main.cpp.
- Public include folder: `include` (so headers are used as `"ansekai/..."`).
- Public link libraries: `tsunagi kura Threads::Threads OpenSSL::SSL OpenSSL::Crypto ZLIB::ZLIB PkgConfig::PQ PkgConfig::CURL PkgConfig::QUIC PkgConfig::CASSANDRA nlohmann_json::nlohmann_json Luau.VM Luau.Compiler Jolt box2d`. PUBLIC so the executable and the tests get them too.
- Private warnings: `-Wall -Wextra`.
- Private define `ANSEKAI_SOURCE_DIR` = the backend folder path. Code uses it to find `.env`, `migrations/`, `cql/`, `mail/*.png` and default `storage/` and `cache/` folders.
- Public define `ANSEKAI_VERSION` = project version string, as the comment says: "Members tell each other which build they run".

#### Target `ansekai` (the executable)
Built from `src/main.cpp`, links privately to `ansekai_core`, warnings on, and has its own `ANSEKAI_SOURCE_DIR` define (main.cpp uses it). Systemd runs `build/ansekai` (see `deploy/systemd/ansekai-backend.service`: `ExecStart=/opt/ansekai/src/Ansekai/backend/build/ansekai`, `WatchdogSec=60`).

#### Tests
`enable_testing()` and `add_subdirectory(tests)`. If `ANSEKAI_FUZZ` is ON, `tests/fuzz` is added too. (`tests/CMakeLists.txt` defines unit tests that link `ansekai_core`, and an `e2e` test that runs the built `ansekai` with Python; it needs a local PostgreSQL.)

### `backend/cmake/luau-saturate.cmake` — a patch for Luau

This is a CMake script (not a normal target). It is run by `FetchContent_Declare(luau ... PATCH_COMMAND ...)` after Luau is downloaded, with the working directory being the Luau source. It has no functions; it runs top to bottom.

Why it exists: Luau turns a double into an int with a plain C cast. In C++ that is undefined when the number is out of range. The comment gives a real case: `buffer.create(2^31)` gave `INT_MAX` on ARM and `INT_MIN` on x86. The fuzzer of the plugins found it. The patch makes both casts a clamp, and NaN becomes 0, the same on every machine.

Steps:
1. `file(READ VM/src/lnumutils.h text)` reads the Luau header.
2. First `string(REPLACE ...)` swaps the macro `luai_num2int(i, d) ((i) = (int)(d))` for an inline function `luai_saturate_int(double)`: NaN gives 0, at or above 2147483647.0 gives INT max, at or below -2147483648.0 gives INT min, else the normal cast. The macro now calls it.
3. Second `string(REPLACE ...)` does the same for `luai_num2long` with `int64_t` and a function `luai_saturate_long` (limits are plus/minus 2^63).
4. `string(FIND "${text}" "luai_saturate_long" patched)`: if the text is not found, the replacements did not match. Then `message(FATAL_ERROR ...)` tells you to look at the script again. This catches a Luau upgrade that changed those lines. (Only the long replacement is checked; if only the int line changes, the failure would pass silently: see "Things that bite".)
5. `file(WRITE VM/src/lnumutils.h ...)` writes the patched header back.

Called by: only `CMakeLists.txt`, once per fresh download of Luau.

### `backend/cmake/luau-time.cmake` — the library keeps the time too

Code of a game stops when its time is over: Luau asks for that (the `interrupt` of its callbacks) in every loop and call of the code. Some functions of its library run long loops of their own. This script makes them ask too. It runs after `luau-saturate.cmake`, in the source directory of Luau, and a second run changes nothing.

- `patch(file old new)`: puts `new` in the place of `old` in a file of Luau. It does nothing when `new` is there already and stops with a FATAL_ERROR when `old` isn't found, like after an upgrade of Luau.
- `VM/src/lstrlib.cpp` gets `ask_time(L, work, more)`: it adds up what a loop did and calls the interrupt after every 64 KB. `max_expand` (a pattern like `x*`), `lmemfind` (`string.find` of a plain text) and `str_split` (`string.split`) call it.
- `VM/src/ltablib.cpp`: `sort_less` (`table.sort`) calls the interrupt every 64 comparisons, and for each comparison of texts longer than 4 KB.

The functions give the same results as before.

### `backend/cmake/box2d-pairs.cmake` — a world that has its pairs

A 2D world of the code has a limit of pairs (`allow_pair` in `src/plugins/physics2d.cpp`). Box2D asks its filter about a pair last, after it looked at every two bodies that are near each other. This script puts a question before that look into `src/broad_phase.c`: it calls the filter without shapes, or with the first one alone when one side of the pair is a wall or a platform, and a filter that says no then ends the search. The pairs are the same as without it. It runs in the source directory of Box2D, a second run changes nothing, one over an older version of itself puts the new question in the place of the old one, and it stops with a FATAL_ERROR when it doesn't find its place, like after an upgrade of Box2D.

### `backend/cmake/box2d-hits.cmake` — a fast body stops looking

A body that moves far in a step looks for everything in its way, and nothing ends that. This script changes that look in `src/solver.c`: it asks the filter of the world with the fast shape alone before every look, and a filter that says no ends the search. `allow_pair` says no once the time of the step is over. The look takes no pair of the world any more.

### `backend/cmake/jolt-trees.cmake` — trees that stay shallow

Jolt splits the bodies of a tree in the middle of the room they take and walks its trees with arrays of a fixed size. How deep such a tree gets depends on where the bodies lie. From a depth that no ordinary level has on, this script lets every split halve the count: in the tree of the bodies (`QuadTree.cpp`), of the parts of a level (`StaticCompoundShape.cpp`) and of the triangles of a mesh (`AABBTreeBuilder.cpp`). The builder of convex shapes (`ConvexHullBuilder.cpp`) gets an array that grows. It stops with a FATAL_ERROR when it doesn't find its places, like after an upgrade of Jolt; read there again how deep a tree may get.

### `backend/src/main.cpp` — the program start and stop

Includes headers of nearly every module, then defines its constants, one weak symbol, three helpers and `main`. Nothing else in the project calls into this file; it is the entry point.

#### `using ansekai::http::Request` / `Response`
Short names used by the `/api/hello` lambda and the forward and socket lambdas.

#### `kTickPeriod` (`constexpr std::chrono::seconds`, 5)
How often the ticker thread runs its jobs.



#### `kLastWriteTries` (`constexpr int`, 4)
How many times the stop sequence tries to write waiting numbers to the database. They are one second apart (a sleep of 1100 ms in the loop).

#### `kRoomsStopFor` (`constexpr std::chrono::seconds`, 20)
How long `rooms::stop_all` may take. The comment: systemd waits 90 seconds for a stop, and the last writes must still fit after the rooms.

#### `__lsan_do_recoverable_leak_check` (weak extern "C" function)
Declared with `__attribute__((weak))`. In a build with a sanitizer (LeakSanitizer) it points to a real function; in a normal build it is a null pointer. The stop code checks for null before calling it.

#### `tick_step(const char *name, Step step)` (template, in anonymous namespace)
Runs one step of the ticker inside try/catch. If the step throws a `std::exception`, it prints `tick failed at <name>: <what>` to stderr and goes on. Why: one failing step (for example a database that refuses a log line) must not keep other steps, like writing usage, from running. Returns nothing. Called only by the ticker thread. Only `std::exception` is caught; other exception types would escape (and end that thread's lambda with a terminate).

#### `write_waiting()` (anonymous namespace)
Writes what waits in memory to the database: `usage::meter().flush(...)` first (usage is what bills), then `loops::flush_logs(...)`, then `rooms::flush_logs(...)`. It uses `db::thread_connection()` (one database connection per thread). It can throw `db::DatabaseError`; the caller handles that. Called only by the signal thread at stop.

#### `background(std::jthread thread)` (anonymous namespace)
Keeps a thread that runs as long as the server and gives a reference to it. The list is never destroyed, so nobody joins these threads: the server ends with `std::_Exit`, and what has to be saved is written in the stop sequence before that. A thread that is a local variable of `main` would be joined when an error leaves its scope, and most of them never end.

#### `watch_deaths(config)` (anonymous namespace)
Reads the deaths of the last days from the file `<storage path>.crashes` (`core::crashes::watch`). Prints a line for each new death and tells the admins, each death once, and whether the code of that game rests now.

#### `usage()`, `migrate_only(folder)`, `from_shell(failed, work)`, `on_database(failed, work)`, `admin_code(database)`
`usage` prints the ways to call the program and gives 2. `migrate_only` is `ansekai --migrate [folder]`: loads the settings, connects and runs `db::migrate` on the folder (the migrations of the source tree without one), with `ANSEKAI_MIGRATE_SECONDS` or 30 minutes (`kMigrateStep`) of patience. It gives 0 when every migration ran, else 1, and opens no port and no store. `deploy/scripts/migrate.sh` calls it before a release takes over.

#### `int main(int argc, char **argv)`
`from_shell` runs what somebody asks for in a shell of the server: it reads `/etc/ansekai/ansekai.env` (root and the server may) and gives the settings to `work`. `on_database` connects as well and gives it the database.

`admin_code` is `ansekai --admin-code`: it makes a new code for the newest ticket of the admin side that is open (`site::critical::renew_code`), and prints it with its words and who asked. It gives 1 when nothing waits. It is for mails that don't arrive.

`ansekai --undo` and `--forget` belong to the [log of changes](../backend-office/part-2.md), `--office`, `--after-restore` and `--gap` to the [papers of the main](../backend-office/part-1.md#restorecpp-the-command-line). `--objects` and `--put-objects` are `storage::objects::serve` and `put`: the first gives nothing but the files of the store to `ansekai-backup`, for a server that was stopped to be moved, the second takes the files of a copy from stdin. Neither runs beside a server, the store is locked.

`serve_closed` is what runs when another machine is the main: every request gets a 503, nothing else starts.

Before the database is opened `life::set_aside` looks whether root says that this machine isn't the server now, and once the network is loaded `life::over` asks the name of this server whether it lives on another machine. Both end the process with 78, and systemd leaves it at that.

Any other argument ends in `usage`: an option this build doesn't know must not start a server beside the one that runs.

Returns `EXIT_FAILURE` if startup throws a `std::exception` before the first port opens (prints `startup failed: ...`). An error after that prints `the server ends: ...` and leaves with `std::_Exit(EXIT_FAILURE)`, so systemd starts the server again at once: the threads that run by then never end. In normal life it never returns: `server.run()` blocks, and the stop path ends with `std::_Exit(EXIT_SUCCESS)`.

Step by step:

1. **Signals.** Builds a signal set with SIGTERM and SIGINT and blocks it with `pthread_sigmask`. Threads created later inherit the block, so only the dedicated signal thread (via `sigwait`) receives them. This must happen before any thread is created.

2. **Settings.** `core::load_env_file(ANSEKAI_SOURCE_DIR "/.env")` loads the .env file, then `core::load_config()` builds a `Config` object from the environment. `http::set_frontend_secret(config.frontend_secret)` stores the shared secret with which Caddy (the web proxy) and the panel (the web admin site) name their visitors. If it is empty, a warning goes to stderr: nobody can be recognized as "this machine", so the setup cannot open and a private site shows to no one. The text says `install.sh` writes it.

3. **Network settings.** `network::protocol::read_release(config.release_state_path)` finds the release this server runs, from the folder its program lies in; `network::updating::configure(config)` and `network::configure(config)` give those modules their settings.

4. **curl.** `curl_global_init(CURL_GLOBAL_DEFAULT)`. It must run before any thread uses curl, so it is early, before the threads below.

5. **Watchdog thread.** A `std::jthread` runs `core::watchdog::run(stop, config)`. systemd restarts the server when it hangs (it reads `WATCHDOG_USEC` and sends `WATCHDOG=1` messages, see `core/watchdog.cpp`). It starts before the database work so that slow migrations count as "starting", not as a hang.

6. **Database.** `db::configure(url, timeout)`, then `db::wait_for_database(config.database_wait_seconds)` (PostgreSQL may restart at the same time, for example after its own update, so the start waits instead of failing), then `office::papers::start` asks the other servers whether another machine is the main by now (when one is, `serve_closed` runs and nothing below does), then `db::run_migrations(conn, ANSEKAI_SOURCE_DIR "/migrations", kMigrationsWait)` applies the SQL files of `backend/migrations` that didn't run yet. On a server from a release they ran before the switch and there is nothing left to do.

7. **Loading state.** `site::load` (site settings), `network::start(conn, config)` (join/identify the network), `network::life::over` (does this server live on another machine), `network::homes::load` (which game lives on which server), `office::round::begin` (is there something to catch up on, like after an older database was put under this server), then `configure` calls for `billing`, `site::alerts`, `site::operations`, `metrics`, and `site::alerts::started()`. Then `watch_deaths` finds out whose code ran when the server died before.

8. **ScyllaDB.** `scylla::start(config, ANSEKAI_SOURCE_DIR "/cql")`: usage and logs of the whole network. The comment says a server keeps starting while the cluster is away.

9. **Storage and cache.** `storage::open(path)` and `cache::open(path, config.cache_memory)`. If `config.storage_path` / `config.cache_path` is empty, the defaults are `<source dir>/storage` and `<source dir>/cache`.

10. **Sessions and HTTP server.** `link::SessionTable sessions;` is shared by the HTTP side and the link server. `http::Server server({...})` is built from the address, port, `socket_quiet`, `address_limit`, TLS certificate and key, TLS address (`config.link_address`) and TLS port.

11. **Routes.** Registered on `server.router()`:
    - `GET /api/hello` returns `{"message":"Hello from Ansekai"}` (a simple health/hello route).
    - `set_gate(site::gate)`: before setup only this machine is answered; a private site keeps the panel on it too.
    - `site::` routes: `add_routes`, `add_user_routes`, `add_doc_routes`, `add_pre_registration_routes`, `add_plan_request_routes`, `add_status_routes`, `add_numbers_routes`, `add_observe_routes`; and `jams::add_routes`.
    - `network::add_routes`, `network::releases::add_routes`, `network::copies::add_routes`, `network::life::add_routes`, `network::rollouts::add_routes`, `network::homes::add_routes`, `office::papers::add_routes`, `office::round::add_routes`.
    - `set_forward(...)`: a lambda for requests the panel of the main sends toward games on other servers. It first calls `auth::refuse_held(request)`; if that returns a response (the account is held), that is returned. Otherwise `network::homes::forward(request)` sends the request to the game's home.
    - Then `auth` (routes, deploy keys, second factor), `oauth`, `mcp`, `billing`, `site::alerts`, `site::notify`, `site::operations`, `metrics`, `games`, `players` (takes `sessions`), `data`, `realtime`, `storage`, `cache`, `content`, `game_mail` (the mail page of a game, `add_choice_routes` for the page below its mails, and `post::add_routes` for the addresses of ours), `usage`, `plugins`, `loops`, `rooms` (takes `sessions`), `worlds`.
    - The order matters only where two modules could claim the same path (unclear: the router rules for duplicates are in `http/`, not read here).

12. **WebSocket callbacks.** `server.set_sockets({...})` gives nine callbacks:
    1. accept: if the query has a non-empty `ticket`, `rooms::socket_accept` (the socket belongs to a room), else `players::socket_accept` (a game's modules).
    2. message: if `game_id` starts with `rooms::kSocketPrefix` (`"room:"`), `rooms::socket_message`, else `players::socket_message`.
    3. closed: `rooms::socket_closed` or `players::clients_stopped`.
    4. `storage::open_tunnel` (file streams over the socket).
    5. quick accept: `rooms::socket_accept_quick`.
    6. quick message: for room sockets `rooms::socket_quick`, else `std::nullopt`.
    7. refusal: `rooms::socket_refusal(message, binary)`.
    8. game of a key: `players::game_of_key`, the HTTP server sorts its jobs by game with it.
    9. game a socket counts for: `rooms::game_of_socket`, the messages of a room count for its game.
    So the `game_id` string doubles as a marker: the room code puts `"room:"` in front of it.

13. **What the last run left.** `data::leases::load` and `rooms::forget_lost` run on the main thread before the first port opens. A member that brings the changes of a player finds the lease of its room, and a room that opens now is never one of those that ended with the last run.

    **Link server and threads.** `link::Server link({address, tcp_port, udp_port, address_limit}, sessions, handlers)` is the TCP/UDP server for game clients. The `Handlers` split by `kSocketPrefix`: `run` is `rooms::link_message` for rooms and `players::link_call` for modules; `quick` and `turn` are `rooms::link_quick` and `rooms::link_turn` for rooms, a module takes nothing quickly and all of its messages are ordered; `refusal` is `rooms::link_refusal`. Its thread runs `link.run()` and prints `link server failed` on an exception. From here on every thread goes through `background`, inside a `try` that ends the process.

14. **WebTransport.** Created only if `config.tls_certificate` is non-empty and `config.webtransport_port != 0`: a `webtransport::Server` for rooms in browsers, on UDP, using the TLS certificate; it binds `config.link_address`, takes `config.address_limit` connections of one address, and its `files` callback is `storage::open_tunnel`. A failure to create it is only logged (`webtransport failed`), the server goes on without it. A thread runs it if it exists.

15. **Peer threads.** If `config.peer_port != 0`, one thread runs `network::peers::serve_tcp(gossip_address, peer_port, router)` and one `serve_quic(... certificate, key, router)`. Other members call this server on these ports; HTTP stays open for them too. Errors are logged.

16. **Background jobs (stop-token threads).** `usage::share` (every `config.spend_check_seconds`: tell others what accounts use, learn usage elsewhere, hold back games over their overage limits), `homes::run` (the main finishes games whose home did not answer at once), `rollouts::run` (the main takes each signed release to its nodes), `office::round::run` (the main asks the others whether it still is one, and catches up after a restore), `gossip::run` (members watch each other; a server not in a network waits inside).

17. **Resume.** `loops::resume` restarts the loops that were running, on the main thread.

18. **More threads.** `billing::run` (plans paid through Paddle; the main charges use of a month that ended), `operations::run`, `jams::run` (jams that end, and gifts for their people), then `mail::configure(config)` and `mail::run` (mails go out in the background on four threads it starts, none while the mail server is not set), `game_mail::configure(config)` and `game_mail::run` (the mails of games to their players, through the mail accounts of their developers; it is kept as `mail_thread` for the stop), `game_mail::post::configure(config)` and `game_mail::post::run` (the ones from addresses of ours, which the main hands to Amazon: it looks at the account there, hears which mails came back and stops who has to be; on a node and without the SES settings it returns at once), `alerts::run`, `metrics::run` (a graph point every minute), `office::log::run` (what changes on a main stands in its log for a week), `site::run_status` (interval `config.status_minute_seconds`: the main counts minutes of every region for the status of the landing), `notify::run_telegram` (Telegram bot for alerts), `network::life::run` (every `config.life_check_seconds`: does this server live on another machine by now), `rooms::network::run` (matching, beats, and rooms on other servers), `rooms::remote_data::run` (rooms of games on other servers send writes and keep copies fresh), `rooms::watch::run` (homes tell room servers what changed), `storage::run` (bytes of deleted files, compaction and the comparison of the files with the database, with `config.keep_deleted_seconds` and `config.file_check_seconds`), `cache::run` (keys of the cache that ran out and their objects). The last two have threads of their own because a compaction may take long.

19. **Ticker thread.** Every `kTickPeriod` (5 s) it waits on a `condition_variable_any` with the stop token (so a stop request wakes it at once), then runs, each in `tick_step`: `plugins::run_due_jobs` (name "jobs"), `loops::meter_memory` + `rooms::meter_memory` ("memory"), an alert while the cache is too small for the plans of its accounts (`cache::keeps_promises`, "cache"), `network::updating::refresh(rooms::running())` ("updating"), `usage::meter().flush` ("usage"), `loops::flush_logs`, `rooms::flush_logs`. Why: numbers of the last seconds would be lost in a crash, and the database does not pay for every message. Also, every `config.guest_sweep_seconds` it runs `players::delete_idle_guests` and `logs::sweep`, `usage::costs::sweep` (days older than the twelve months before this one) (log lines older than 30 days, per the comment). `guests_swept` starts at "now minus the period", so the first sweep is on the first tick.

20. **Signal thread.** `sigwait` blocks until SIGTERM or SIGINT, prints `stopping on SIGTERM/SIGINT`, then:
    - `mail_thread.request_stop()`: no new mail of a game is taken. The ones on their way have the time the rooms need. A mail nobody wrote down would go out once more after the next start.
    - `game_mail::post::close_door()`: the main takes no more mails for Amazon, neither from its own games nor from a node. Whoever asks hears "later".
    - `rooms::stop_all(kRoomsStopFor)`: rooms end as they would on their own, their code saves what it holds in `stop`, homes hear they ended.
    - `rooms::network::send_beats_now()`.
    - `ticker_thread.request_stop()` and `join()` so no tick runs at the same time as the last write.
    - Retry loop over `write_waiting()`. On `db::DatabaseError`: if `passes()` is false or attempts reached `kLastWriteTries`, print `the last write failed` and give up; else sleep 1100 ms and retry. Other `std::exception` gives up at once. A comment says what waits goes back when a write fails, so a retry loses nothing.
    - `rooms::remote_data::flush_all()` (rooms of games on other servers send their last changes and give back the data of their players, for 30 seconds at most), `rooms::network::send_beats_now()` once more, `site::alerts::stopping()`, `mail_thread.join()`, and `game_mail::post::wait_until_quiet()`: it waits 6 seconds at most until no mail is on its way to Amazon.
    - `usage::meter().flush(...)` once more. The mail thread counted mails until its end, after the last write above, and each one from an address of ours costs something. This is one try: when it fails, `the last mails couldn't be counted` is printed and the stop goes on.
    - If the leak check symbol exists, run `__lsan_do_recoverable_leak_check()` (done before exit since destructors will not run).
    - `std::cout.flush()` then `std::_Exit(EXIT_SUCCESS)`. The other threads still run, so the process exits without destructors. A request that runs at that moment ends with its connection; the client or a proxy retries.

21. **Serve.** Prints `listening on http://<address>:<port>` and calls `server.run()`, which blocks. When it ever returns that is an error like any other here: the process ends.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `PROJECT_VERSION` / `ANSEKAI_VERSION` | 1.25.0 | Version string baked into the build |
| `ANSEKAI_SOURCE_DIR` | backend folder path | Where `.env`, `migrations`, `cql`, `mail`, default `storage`/`cache` live |
| `TSUNAGI_DIR` | `../../Tsunagi` | Tsunagi source path, overridable |
| `KURA_DIR` | `../../Kura` | Kura source path, overridable |
| `ANSEKAI_FUZZ` | OFF | Build fuzzers; forces sanitizers; clang only |
| `TSUNAGI_SANITIZE` | OFF | ASan + UBSan everywhere |
| OpenSSL minimum | 3.2 | For Argon2 |
| nlohmann_json | 3.12.0 | Hash-pinned download |
| Luau | 0.746 | Hash-pinned, patched |
| Jolt | v5.3.0 | Hash-pinned, SSE4.2 max, deterministic |
| Box2D | v3.1.1 | Hash-pinned, `B2_MAX_WORLDS=4096` |
| `CROSS_PLATFORM_DETERMINISTIC` | ON | Same physics on every machine |
| `kTickPeriod` | 5 s | Ticker interval |
| `kLastWriteTries` | 4 | Tries to write waiting data at stop |
| retry sleep | 1100 ms | Wait between those tries |
| `kRoomsStopFor` | 20 s | Time given to rooms at stop (systemd allows 90 s) |
| `WatchdogSec` (service file) | 60 | systemd restarts if no watchdog message in time |
| `config.*` used | see list below | `frontend_secret`, `release_state_path`, `database_url`, `database_timeout_seconds`, `database_wait_seconds`, `storage_path`, `cache_path`, `cache_memory`, `address`, `port`, `tls_certificate`, `tls_key`, `link_address`, `tls_port`, `tcp_port`, `udp_port`, `address_limit`, `socket_quiet`, `webtransport_port`, `peer_port`, `gossip_address`, `spend_check_seconds`, `status_minute_seconds`, `guest_sweep_seconds`, `keep_deleted_seconds`, `file_check_seconds` (their defaults are in `core/config`, not read here) |

## Things that bite

- Signals are blocked at the very start of `main`. Any thread created before that block would receive SIGTERM by default. Keep the block above everything else.
- `curl_global_init` must run before any thread uses curl. Do not move thread creation above it.
- The watchdog thread starts before the database wait and migrations on purpose. If you add slow work before it, systemd (`WatchdogSec=60`) can kill the server during startup.
- Stop order matters: the mails of games are asked to end first (`close_door` closes the way to Amazon) and joined last, after them the mails still on their way to Amazon. Rooms stop first of the rest (they save into the database), then the ticker is joined (so no tick races the final write), then the final write, then remote data flush. The meter is written once more at the very end, because the mail thread still counts after the final write. Do not call `write_waiting` while the ticker can still run.
- The process leaves with `std::_Exit`, so destructors never run. Anything that must be saved has to be saved in the stop sequence. The 20 s room stop, the beats, 4 retries (about 3 s of sleeps), the 30 s of `remote_data::flush_all` and the 6 s of `wait_until_quiet` stay below systemd's 90 s.
- After the first port is open an error must not leave `main` by a `return`: the background threads never end. Keep new start code inside the inner `try`, or before the first port.
- What the last run left in the database has to be read before the first port opens.
- `tick_step` catches only `std::exception`.
- The WebSocket callbacks split on the `"room:"` prefix of `game_id` (`rooms::kSocketPrefix`). A real game id must never start with it.
- `main.cpp` is excluded from `ansekai_core` by name. If you rename or move it, update the `list(REMOVE_ITEM ...)` line or every test will get two `main` functions.
- `luau-saturate.cmake` only verifies the long cast (`luai_saturate_long`). If a Luau upgrade changes only the int cast line, the check would still pass (the second string was found) although the int clamp is missing. After upgrading Luau, check both replacements by hand.
- Dependencies are downloaded at configure time with pinned hashes. Changing a version also needs the new SHA256 or configure fails.
- Sanitizer flags must match between Ansekai, Tsunagi and Kura. The sanitize option must come before `add_subdirectory` of those; it is already so.
- `ANSEKAI_SOURCE_DIR` is an absolute path baked into the binary. The binary expects `migrations/`, `cql/`, `.env` there at run time (the deploy puts the source at `/opt/ansekai/src/Ansekai/backend`).
- `include/ansekai/version.hpp` does not exist even though the plan names it; do not look for it, the version is the CMake define.

## How to change it

- **Bump the version:** edit the `project(ansekai VERSION ...)` line in `backend/CMakeLists.txt`. `ANSEKAI_VERSION` follows by itself. (Project rule from the maintainer: ask before bumping, and add a CHANGELOG line.)
- **Add a new module with HTTP routes:** create `src/<module>/*.cpp` and `include/ansekai/<module>/*.hpp` (the glob finds the .cpp after a re-configure), give it an `add_routes(http::Router &)` function, include the header at the top of `main.cpp` and call it in the route block with the others. If it needs settings, add a `configure(config)` call before it is used.
- **Add a new background job:** add `background(std::jthread([](std::stop_token stop) { ansekai::mymodule::run(stop); }));` in `main` next to the others, and make `run` return when the stop token fires. If it only needs to run every few seconds and is cheap, add a `tick_step("name", [] { ... });` in the ticker instead. If it holds data in memory that must reach the database at stop, also add its flush to `write_waiting()` and the ticker.
- **Add a new library dependency:** add `pkg_check_modules(X REQUIRED IMPORTED_TARGET ...)` (or a pinned `FetchContent_Declare` with `URL_HASH`) in `CMakeLists.txt` and add the target to `target_link_libraries(ansekai_core PUBLIC ...)`.
- **Upgrade Luau:** change the URL and `URL_HASH` in `FetchContent_Declare(luau ...)`, configure, and if `luau-saturate.cmake` fails with its FATAL_ERROR, read `VM/src/lnumutils.h` of the new version and update the two `string(REPLACE ...)` patterns. `luau-time.cmake` stops too when it doesn't find a place it changes and prints the lines it searched for. Look at the libraries of the new version for other functions with long loops that never ask for the time; `code_test.cpp` tries the ones that are patched.
- **Add a unit test:** add `ansekai_add_test(name name.cpp)` in `backend/tests/CMakeLists.txt`.
