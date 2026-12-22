# ARCHITECTURE of `metrics`

Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md). Reading guide: [guide/en/backend-metrics/README.md](../../../guide/en/backend-metrics/README.md) and [part 1](../../../guide/en/backend-metrics/part-1.md).

Files: `src/metrics/metrics.cpp`, `include/ansekai/metrics/metrics.hpp`, `migrations/091_metrics.sql`. Namespace `ansekai::metrics`. Everything is free functions and file-local globals; there is no class to construct.

Words: **Ansekai** is the game backend. **Tsunagi** is the io_uring network engine under it. **Kura** is the object store. **main** is the central server, a **node** (or member) another server of the network, a **home** the server a game lives on, a **room** a live match, a **loop** a timed plugin step, a **plugin** a Luau script of a game, a **tick** one step of a room or loop, a **ticket** a short signed pass between nodes, a **point** one JSON object of numbers for one minute or one hour.

## 1. The parts and how they talk

```
 event side (hot, many threads)                 time side (one thread)              read side (HTTP handlers)
 ------------------------------                 ----------------------              -------------------------
 request()  query()  tick()                     run(stop)                           prometheus()       -> text
 game_call() game_error() game_run()              |  wait whole minute              admin_metrics()    -> JSON (own or member)
 game_bytes() remote_ticks()                      |  take(last, minute start)       member_metrics()   -> JSON
 remote_room_bytes()                              |  sum_hour(hour start) once/hour game_metrics()     -> JSON
        |                                         v
        v                                      PostgreSQL
 atomics + Histogram + games map (mutex)       metric_server, metric_games
        ^                                         ^
        +---------- read by take() / prometheus() +---- read by series()
```

Parts inside `metrics.cpp`:

- Counting: `Histogram`, `GameCounts`, global atomics, `games` map, `count_game`.
- Reading the process: `process` (`/proc`), `disk_used`, `live_games` (hub and rooms).
- Making a point: `server_point`, `take`, `Last`, `quantile`, `minus`.
- Folding: `fold`, `sum_hour`, `kServerKeys`, `kGameKeys`.
- Serving: `range_of`, `series`, `may_scrape`, `prometheus`, `admin_metrics`, `member_metrics`, `game_metrics`.
- Wiring: `configure`, `run`, `add_routes`.

Who calls the public API (checked by grep):

| Function | Called from |
|---|---|
| `request` | `http/server.cpp` (two places) |
| `query` | `db/database.cpp` |
| `game_call`, `game_error` | `players/routes.cpp` |
| `game_run`, `game_bytes` | `usage/usage.cpp` |
| `tick` | `loops/loops.cpp`, `rooms/rooms.cpp` (empty game id for a remote room) |
| `remote_ticks`, `remote_room_bytes` | `rooms/network.cpp` |
| `configure`, `add_routes`, `run` | `main.cpp` (`run` in a `std::jthread`) |

Outside users of the routes: `/api/game/metrics` is also read by `frontend/src/app/dashboard/games/[gameId]/activity-panel.tsx`, by `mcp/mcp.cpp` and has the OAuth scope `metrics:read` in `oauth/oauth.cpp`. `/api/admin/metrics` is read by `frontend/src/app/[admin]/admin-metrics.tsx`. `network/homes.cpp` forwards `/api/game/...` requests on the main to the home of the game (so `game_metrics` runs on the home).

## 2. Main data flows

### 2.1 Count (hot path)

```
HTTP answer      -> metrics::request(status, took)
                      requests++, server_errors/client_errors++, request_times.add(took)   (atomics only)
plugin run       -> metrics::game_run(game, failed) -> runs++, run_errors++, count_game(...)
room/loop step   -> metrics::tick(game, took, late, failed) -> ticks++, late_ticks++, tick_times.add,
                                                               count_game(...) if game id not empty
count_game: empty id -> return; lock games_mutex; if games.size() < kMaxGames or id known -> change(entry)
```

### 2.2 One minute (`run` -> `take`)

```
run:  next = next whole minute of wall clock; wait (condition_variable_any, wakes on stop)
take(last, at = next - minute):
  live = live_games()               hub().open_by_game() (uuid keys only) + rooms::counts_here()
  room_bytes = rooms::take_bytes()  bytes since last time (resets in rooms)
  point = server_point(...)         totals minus last totals; quantiles from bucket differences
  room_sent/room_received += room_bytes
  lock games_mutex: add room bytes per game; counted.swap(games)   (map is now empty for new counting)
  INSERT metric_server (resolution=minute seconds, at, values) ON CONFLICT DO UPDATE
  game_points from counted
  SELECT open rooms of other nodes (rooms table, beat_at within 30 s) -> live[game] += rooms, players
  for each live game: zero point if missing; set connections, rooms, roomPlayers
  INSERT metric_games per uuid game, only if the game still exists, ON CONFLICT DO UPDATE
```

### 2.3 One hour (`sum_hour`)

```
if hour_start != summed: summed = hour_start; sum_hour(hour_start)
  server: if no hour row -> read minute rows in [hour_start, +1h) -> fold(kServerKeys) -> INSERT ... DO NOTHING
  games : minute rows without an hour row -> group by game -> fold(kGameKeys) -> INSERT ... DO NOTHING
  delete minute rows older than kMinutesKept minutes, hour rows older than kHoursKept hours (both tables)
```

### 2.4 Read

```
Prometheus --GET /metrics--> may_scrape (local, or Bearer token) --> text from live atomics + process() + live_games()
Admin panel --GET /api/admin/metrics?range=&node=--> admin_of? -> own series(range)
                                                    or call_member(node, GET /api/network/metrics, ticket "-"/"-", 60 s)
Main --GET /api/network/metrics--> member_metrics: read_ticket with user "-" and game "-" -> series(range)
Owner --GET /api/game/metrics?id=&range=--> signed in? uuid? owns it? -> series(range, game_id)
```

## 3. State and where it lives

| State | Where | Lifetime |
|---|---|---|
| `requests`, `server_errors`, `client_errors`, `queries`, `failed_queries`, `query_micros`, `ticks`, `late_ticks`, `runs`, `run_errors`, `room_sent`, `room_received` | memory, `std::atomic<uint64_t>` | totals since process start |
| `request_times`, `tick_times` | memory, `Histogram` (atomic buckets + `micros`) | since process start |
| `games` (`GameCounts` per game id) | memory, `std::unordered_map` under `games_mutex` | one minute, swapped out by `take` |
| `minute`, `disk_folder`, `token` | memory, set once by `configure` | process |
| `Last` | local variable in `run` | process (the thread) |
| `summed` | local variable in `run` | process |
| Points | PostgreSQL `metric_server (resolution, at, values)` and `metric_games (game_id, resolution, at, values)`, index `metric_games_at` | minute rows 48 h, hour rows 90 days |
| Files | none written; reads `/proc/self/*` and the disk space of `storage_path` | |

All memory state is lost on restart; the minute of a crash is lost, rows already in PostgreSQL stay. Every node keeps its own rows; the main asks members.

## 4. Threads and locks

- Event functions run on any thread (HTTP workers, loop and room threads). They use atomics or `games_mutex` only.
- `games_mutex` guards the `games` map. It is held only around map changes. `take` copies the room bytes into the map and swaps the map out under the lock, then does all database work without the lock. Never call out (database, other modules) while holding it.
- `run` owns one thread (`std::jthread` from `main.cpp`). It holds its own private `wait_mutex` just for the condition variable; nobody else takes it.
- `Histogram::read` and the counter reads are not one atomic snapshot, so a point may be off by a few events between buckets and totals.
- Route handlers for `/api/...` use `RouteMode::Blocking` (they run on the blocking pool because they use the database). `/metrics` uses the default mode and does not touch the database.
- Each thread uses `db::thread_connection()`; no connection is shared.

## 5. How it fails and recovers

- `run` catches `std::exception` around `take` and `sum_hour`, prints "metrics failed: ..." to stderr, and waits for the next minute. A failed minute is simply a missing point.
- `take` has no per-game try block: an exception while writing one game's row ends that minute's remaining game rows (the comment in the code says one failing game should not stop the others; the code does not do that. Unclear: whether `database.query` throws or returns an error).
- `summed` is set before `sum_hour`; if `sum_hour` throws, that hour is not retried until restart.
- Hour rows are never updated (`ON CONFLICT DO NOTHING`), so a minute row written after its hour was summed is not in the hour row.
- A game deleted meanwhile gets no row (the INSERT checks `games`).
- Games past `kMaxGames` in one minute are silently dropped for that minute.
- `process()` can throw from `std::stod`/`std::stoll` on odd `/proc` text; inside `take` this is caught by `run`. Inside `prometheus` it is not caught here (unclear: whether the route layer catches it).
- A node that is down: `admin_metrics` returns the error of `call_member`, or 502 `node_failed` on a non-200 or non-object answer.
- Time jumps: `run` uses the wall clock for minute boundaries, so a clock step makes a gap or a repeat (a repeat overwrites the row via `ON CONFLICT DO UPDATE`).

## 6. Security boundaries

- `/metrics`: allowed if `site::is_local(request)` or the header `Authorization: Bearer <token>` equals `ANSEKAI_METRICS_TOKEN`, compared with `auth::same_text`. An empty token never matches. Everyone else gets 404 `not_found`, so the route hides itself.
- `/api/admin/metrics`: needs `site::admin_of(request)` (hidden admin path and login), else 404. `node` must be one of `network_members` (or this node), else 404 `node_not_found`.
- `/api/network/metrics`: needs a ticket that `homes::read_ticket` accepts, with user `-` and game `-`, and a valid range; otherwise 404. The main creates this ticket with a 60 s life.
- `/api/game/metrics`: needs a signed-in user (`auth::request_user`, else 401), a uuid-shaped `id` and `games::find_game` for that user (the owner only), else 404 `game_not_found`.
- `range` is checked by `range_of` (fixed names) and gives 400 `invalid_range` otherwise. SQL always uses bound parameters; the only formatted SQL is the table name from a fixed two-item list in `sum_hour`.
- Trusted input: the numbers pushed by other modules and the `rooms` table. Game ids from callers are only used as map keys and checked with `is_uuid` before a row is written. `is_uuid` is a loose check (36 chars of hex and dashes); the SQL cast `::uuid` is the strict one.
- `admin_metrics` forwards the raw `range` text into the member URL without encoding; it was already validated by `range_of`, so only fixed names get through.

## 7. Performance limits

- Counting costs a few atomic adds; per-game counting costs one short mutex lock.
- Memory: `games` holds at most `kMaxGames` (10000) entries per minute.
- One minute writes 1 server row + up to one row per active game. The queries are sequential, one per game.
- Retention: 48 hours of minute rows and 90 days of hour rows, deleted by `sum_hour` once per hour.
- `quantile` is exact only to the bucket: 15 bounds from 0.25 ms to 10000 ms; the overflow bucket reports 20000 ms.
- `process()` reads `/proc` and counts entries of `/proc/self/fd` each time `/metrics` is scraped and each minute.
- `/metrics` reads `live_games()` (hub and rooms) on every scrape.
- `ansekai_room_sent_bytes_total` and `ansekai_room_received_bytes_total` only grow once per minute.
- Linux only (`/proc`, `sysconf`).

## 8. How it is tested

- `backend/tests/e2e/metrics.py` (`test_metrics`, `environment`): runs with `ANSEKAI_METRICS_MINUTE=1` and a token. Checks `/metrics` content, local access, stranger 404, wrong and right token, points with requests and queries, game points with calls, admin-only graphs (404 without admin), invalid range 400, another account 404, `7d` gives hour points with resolution 60.
- `backend/tests/e2e/rooms.py`: game graphs count the bytes of a room both ways (`roomSent`, `roomReceived`).
- `backend/tests/e2e/network.py`: the main counts a room that runs on a node (`rooms`, `roomPlayers`, `ticks` from beats, room bytes).
- `backend/tests/e2e/__main__.py` registers the step and passes `metrics.environment()`.
- Unit tests in `backend/tests/*_test.cpp`: none for metrics (grep found no match).

## 9. How to add / change

1. **New server number** (for example cache hits): add an atomic in the anonymous namespace, a public function in `metrics.hpp` and `metrics.cpp`, a field in `Last` and a line in `server_point` with `difference`, the key with a `Fold` in `kServerKeys`, a `counter(...)` in `prometheus`, and the call in the module that sees the event. Teach the frontend (`frontend/src/lib/metrics.ts`, admin and activity panels) the new key.
2. **New per-game number**: field in `GameCounts`, put it in the map in `take` (both the counted loop and the zero default in the live loop), add to `kGameKeys`, add a public function using `count_game`.
3. **New range**: add a branch in `range_of`; keep the span inside the retention (`kHoursKept`, `kMinutesKept`).
4. **Change retention**: edit `kMinutesKept` or `kHoursKept`.
5. **New Prometheus metric**: add `counter(...)`/`gauge(...)` in `prometheus`, or `histogram(...)` for a new `Histogram`.
6. **Schema change**: migrations are append-only. Never edit `091_metrics.sql`; add the next number.
7. Run `backend/tests/e2e` metrics step after any change.
