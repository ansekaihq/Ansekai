# backend-metrics — part 1: metrics.hpp and metrics.cpp

## What this part is

Ansekai is a game backend: a server that game clients talk to. Tsunagi is the io_uring network engine under it. Kura is its object store. This module is the "counter and graph" part of the server. It counts what the server does (requests, database queries, game calls, plugin runs, room and loop steps, bytes) and turns the counts into graphs.

Two things come out of it. First, every minute the counts become one "point" stored in PostgreSQL (tables `metric_server` and `metric_games`, created by `migrations/091_metrics.sql`). The admin side and each game owner read these points as graphs. Second, a route `/metrics` shows the raw counts in the Prometheus text format, for a Prometheus server that scrapes it.

Terms: a "node" or "member" is one server in the network. The "main" is the node that leads the network; the others ask or answer it. A "room" is a live match with players. A "loop" is a plugin step that runs on a timer. A "plugin" is a Luau script of a game. A "tick" is one step of a room or loop. A "home" is the server a game lives on. A "ticket" is a short signed pass one node sends to another.

Counting is cheap: a few atomic adds. Per-game counting takes one short mutex lock.

## How it works from start to finish

```
other modules                    metrics (this module)                      PostgreSQL
-------------                    ---------------------                      ----------
http/server  -> request()  --+
db/database  -> query()    --+-> atomic counters + histograms
usage        -> game_*()   --+-> games map (mutex) of GameCounts
loops/rooms  -> tick()     --+
rooms/network-> remote_*() --+

main.cpp: configure(config) once, add_routes(router), jthread run(stop)

run() every whole minute:
   take()      -> difference to last point -> INSERT metric_server (1 row)
                                           -> INSERT metric_games (1 row per game)
   once per hour: sum_hour() -> fold minute rows into an hour row, delete old rows

Readers:
   GET /metrics               -> prometheus()      (raw totals)
   GET /api/admin/metrics     -> admin_metrics()   (this node, or asks another node)
   GET /api/network/metrics   -> member_metrics()  (answers the main, ticket needed)
   GET /api/game/metrics      -> game_metrics()    (game owner)
```

Details of one minute: `take` reads the live state (open sockets per game, rooms here), asks rooms for the bytes since last time (`take_bytes`), builds the server point with `server_point` (counters are totals since start, so a minute is "now minus last"), swaps the per-game map out under the lock so counting can go on, writes the server row, adds rooms that run on other servers (from the `rooms` table), and writes one row per game.

Details of one hour: when a new hour has passed, `sum_hour` reads the minute rows of that hour, folds them (sum, average or max per key) and writes an hour row. It then deletes minute rows older than 48 hours and hour rows older than 90 days.

## Files

### `Ansekai/backend/include/ansekai/metrics/metrics.hpp` — public API

The header includes only `core/config.hpp` (for `Config`) and `http/router.hpp` (for `Router`). All functions live in namespace `ansekai::metrics`. Everything is a free function; there is no object to create.

#### `void request(int status, std::chrono::microseconds took)`
Counts one answered request. `status` is the HTTP status, `took` the time since the request was read. Callers: `http/server.cpp` (two places: the normal path with queue time, and a second path after `started`). Side effects: atomics only.

#### `void query(std::chrono::microseconds took, bool failed)`
Counts one PostgreSQL query. Caller: `db/database.cpp`, after each query.

#### `void game_call(const std::string &game_id, bool refused)`
A call from a game client reached a module. `refused` is true when a limit said no. Caller: `players/routes.cpp` (passes `verdict.status != 0`).

#### `void game_error(const std::string &game_id)`
Something went wrong for a game (plugin crash, failed call). Caller: `players/routes.cpp`.

#### `void game_run(const std::string &game_id, bool failed)`
One plugin run. Caller: `usage/usage.cpp`.

#### `void tick(const std::string &game_id, std::chrono::microseconds took, bool late, bool failed)`
One step of a room or loop. `late` means it took longer than the time it had. An empty `game_id` counts only for the server (rooms uses this for `remote_room`). Callers: `loops/loops.cpp`, `rooms/rooms.cpp`.

#### `void remote_ticks(const std::string &game_id, int64_t ticks, int64_t late, int64_t failed)`
Steps that a room of this game ran on another server, as reported by its beat (a periodic message). They count for the game only; the other server counts them for itself. Caller: `rooms/network.cpp`.

#### `void remote_room_bytes(const std::string &game_id, int64_t sent, int64_t received)`
Bytes the players of a remote room sent and got. Caller: `rooms/network.cpp`.

#### `void game_bytes(const std::string &game_id, int64_t read, int64_t written)`
Bytes read from and written to game clients. Caller: `usage/usage.cpp` (called once with read only, once with written only).

#### `void configure(const core::Config &config)`
Reads settings. Caller: `main.cpp`, once at start.

#### `void run(std::stop_token stop)`
The loop that takes a point each minute. Blocks the current thread until stop is requested. Caller: `main.cpp` runs it in a `std::jthread`.

#### `void add_routes(http::Router &router)`
Registers the four routes. Caller: `main.cpp`.

### `Ansekai/backend/src/metrics/metrics.cpp` — all the code

Global constants sit outside the anonymous namespace; helpers inside it; public functions at the bottom, defined as `ansekai::metrics::name`.

#### Constants `kBuckets`, `kBucketMs`, `kMinutesKept`, `kHoursKept`, `kMaxGames`
See the table below. `kBucketMs` are the histogram upper bounds in milliseconds; there is one extra bucket after the last that holds everything bigger.

#### `enum class Fold { Sum, Average, Max }`
How the numbers of 60 minutes become one hour number. Example: requests are summed, memory takes the max, p50 takes the average.

#### `kServerKeys` and `kGameKeys`
Lists of (key, Fold) for the server point and the game point. `fold` uses them, so a key not listed here is lost in hour rows. Server keys: requests, errors, clientErrors, p50, p95, p99, queries, queryFailed, queryMs, cpu, memory, fds, threads, disk, connections, rooms, roomPlayers, ticks, lateTicks, tickP95, runs, runErrors, roomSent, roomReceived. Game keys: calls, refused, errors, runs, ticks, lateTicks, read, written, connections, rooms, roomPlayers, roomSent, roomReceived.

#### `struct Histogram`
Counts of times in buckets, with the same bounds as a Prometheus histogram. Members: `counts` (array of atomic, kBuckets+1) and `micros` (sum of all times).
- `add(took)`: turns the time into ms, finds the first bucket whose bound is >= the value (`upper_bound` with `value <= bound`), increments it, and adds microseconds to `micros` (negative values become 0 for the sum). Lock free.
- `read()`: copies all counts into a plain array. Not one atomic snapshot, so numbers may differ by a hair between buckets.

#### `double quantile(counts, share)`
Gives a quantile (such as 0.95) of a minute from bucket counts. It returns the upper bound of the bucket where the wanted rank falls. So p95 is a bucket bound, not an exact time. Empty counts return 0. The overflow bucket returns `kBucketMs.back() * 2` (20000 ms). Example: 100 requests, 95 under 5 ms: p95 is 5.

#### `struct GameCounts`
Plain int64 counters per game for the current minute: calls, refused, errors, runs, ticks, late_ticks, read, written, room_sent, room_received. Room sent/received are for the players of its rooms wherever they run.

#### Global state
`request_times`, `tick_times` (histograms); atomics `requests`, `server_errors`, `client_errors`, `queries`, `failed_queries`, `query_micros`, `ticks`, `late_ticks`, `runs`, `run_errors`, `room_sent`, `room_received`. These are totals since process start (Prometheus wants totals). `games_mutex` guards the `games` map. `minute` (60 s default), `disk_folder` ("storage") and `token` are set by `configure`.

#### `GameCounts &game(const std::string &game_id)`
Returns (creating) the entry in `games`. Caller must hold `games_mutex`.

#### `template count_game(game_id, change)`
Skips an empty id. Locks, and runs `change` on the game's entry only if the map has fewer than `kMaxGames` entries or already has this game. So a flood of fake game ids cannot grow the map without limit; extra games are dropped for that minute.

#### `struct Process` and `Process process()`
Reads the process state from Linux `/proc`: CPU seconds (utime + stime from `/proc/self/stat`, divided by `sysconf(_SC_CLK_TCK)`), thread count, resident memory (`/proc/self/statm` pages times page size) and number of open file descriptors (entries of `/proc/self/fd`). The stat line is parsed after the last `)` because the program name may hold spaces. If parsing fails, values stay 0. `std::stod/stoll` could throw on odd input; `take` is inside a try block, but `prometheus` is not (unclear: whether the route layer catches it).

#### `double disk_used()`
Percent of the disk used where `disk_folder` is, via `std::filesystem::space`. Returns 0 on error or zero capacity.

#### `bool is_uuid(std::string_view)`
True for a 36 character string of hex digits and dashes (a loose check, not a strict UUID parse). Used to keep non-game keys out of game rows and to validate the `id` query.

#### `struct Live` and `live_games()`
`Live` holds connections, rooms, room_players for one game. `live_games` fills a map from `realtime::hub().open_by_game()` (only uuid keys; a socket of a room has a key made of room and player, which is not a uuid, so it is skipped and counts with the room) and `rooms::counts_here()`.

#### `struct Last`
What the previous point saw: last totals, both bucket arrays, last CPU seconds and a steady clock time. A minute is the difference.

#### `minus(now, before)`
Element-wise subtraction of bucket arrays.

#### `double rounded(double)`
Rounds to two decimals.

#### `json server_point(Last &last, live, room_bytes)`
Builds the JSON of one server minute. Uses lambda `difference`, which returns `now - last` and updates `last` in the same step (`std::exchange`). CPU percent is CPU seconds used divided by elapsed seconds divided by core count (`hardware_concurrency`, at least 1). `queryMs` is average query time in ms, 0 if no queries. Rooms and room players are summed from `live`. `connections` comes from `hub().open()`. Bucket arrays, CPU and time are saved into `last` at the end. Note the bucket and CPU fields are updated at the end while counters are updated as they are read.

#### `std::string timestamp(Clock::time_point)`
Epoch seconds as text, used as the parameter of `to_timestamp($n)`.

#### `void take(Last &last, Clock::time_point at)`
Writes the point of one minute (see flow). Steps: live games; `rooms::take_bytes()`; server point; add room bytes to the global room counters and to each game's entry (respecting `kMaxGames`); `games.swap` into a local map under the lock; INSERT into `metric_server` with `ON CONFLICT (resolution, at) DO UPDATE`; build a game point per counted game; query `rooms` table for open rooms with `node <> this node`, non-empty node and `beat_at` within 30 s, grouped by game, and add them to `live` (these count only for the game, not the server); for every game in `live` make sure it has a point (zeroed) and fill connections, rooms, roomPlayers; then INSERT per game into `metric_games` only if the game still exists (`WHERE EXISTS (SELECT 1 FROM games ...)`), upsert on conflict. Non-uuid ids are skipped. Uses `db::thread_connection()`. Comment says a failing game should not stop the others (unclear: the code has no per-game try block, so a thrown exception would stop the rest of that minute and be caught in `run`).

#### `json fold(points, keys)`
Folds many points into one. For each key, sums, tracks the highest, counts the numbers seen. Sum gives the total, Max the highest, Average the mean (rounded to 2 decimals; others rounded to integers). Points missing the key are ignored.

#### `void sum_hour(Clock::time_point hour_start)`
Makes the hour row for the hour starting at `hour_start`. Server: if no hour row exists, read the minute rows of the hour, fold with `kServerKeys`, insert with `ON CONFLICT DO NOTHING`. Games: select minute rows of games that do not yet have an hour row, group by game, fold with `kGameKeys`, insert. Then delete: minute rows older than `kMinutesKept` minutes and hour rows older than `kHoursKept` hours, in both tables. The table name is formatted into the SQL from a fixed two-item list, so it is not user input. `json::parse(..., false)` does not throw on bad text; it gives a discarded value (which `fold` ignores).

#### `struct Range` and `std::optional<Range> range_of(name)`
Maps a range name to a resolution and a span. "1h": minute points, 1 hour. "24h" or empty: minute points, 24 hours. "7d", "30d", "90d": hour points. Anything else gives `nullopt`. Note: `minute` can be changed by config (tests make it one second), so "an hour" is `minute * 60`.

#### `json series(const Range &range, const std::string &game_id = "")`
Reads the points since now minus span, in time order, from `metric_server` (no game id) or `metric_games` (one game). Each point gets `at` in epoch milliseconds. Returns `{resolution, span, points}`.

#### `bool may_scrape(const Request &)`
True if the request is local (`site::is_local`), or has `Authorization: Bearer <token>` equal to the configured token, compared with `auth::same_text` (constant-time style compare, by its name). An empty token never matches.

#### `Response prometheus(const Request &)`
Route `/metrics`. Returns 404 `not_found` if not allowed (so the route does not show itself). Builds text with lambdas `line` (HELP and TYPE lines), `histogram`, `counter`, `gauge`. Metric names: `ansekai_requests_total{class=ok|4xx|5xx}`, `ansekai_request_duration_seconds`, `ansekai_tick_duration_seconds` (bucket bounds converted to seconds, with `+Inf`, `_sum`, `_count`), `ansekai_db_queries_total`, `ansekai_db_query_failures_total`, `ansekai_db_query_seconds_total`, `ansekai_ticks_total`, `ansekai_late_ticks_total`, `ansekai_plugin_runs_total`, `ansekai_plugin_failures_total`, `ansekai_room_sent_bytes_total`, `ansekai_room_received_bytes_total` (these two only grow once per minute), gauges `ansekai_connections`, `ansekai_rooms`, `ansekai_room_players`, `ansekai_disk_used_ratio` (0 to 1), `process_cpu_seconds_total`, `process_resident_memory_bytes`, `process_open_fds`, `ansekai_threads`. Content type is `text/plain; version=0.0.4; charset=utf-8`. The "ok" class is total minus 4xx minus 5xx, so 1xx/3xx count as ok.

#### `Response admin_metrics(const Request &)`
Route `/api/admin/metrics`, Blocking mode. Needs `site::admin_of(request)` else 404. Query `range` (400 `invalid_range` if unknown) and optional `node`. Lists node names from `network_members` (ordered by role, joined_at, name); if empty, uses this node's name. If `node` is empty or this node, returns `{node, nodes, series}` from local data. If the node is not in the list, 404 `node_not_found`. Otherwise calls that member via `network::homes::call_member` with `GET /api/network/metrics?range=...` and a 60 s ticket with user `-` and game `-`. A failed call returns its error; a non-200 status or non-object body gives 502 `node_failed`. Note the range text is forwarded as given (not URL-encoded).

#### `Response member_metrics(const Request &)`
Route `/api/network/metrics`, Blocking. Used by the main to ask a member. Needs a valid ticket from `homes::read_ticket` with user and game both `-`, and a valid range; otherwise 404. Returns this node's `series` as JSON.

#### `Response game_metrics(const Request &)`
Route `/api/game/metrics`, Blocking. 401 `not_signed_in` if no user (`auth::request_user`). `id` must be uuid-shaped and owned by the user (`games::find_game`), else 404 `game_not_found`. Range invalid gives 400. Returns the series of that game. The comment says the main sends the request to the home of the game (the routing happens elsewhere; unclear where).

#### `metrics::request`, `query`, `game_call`, `game_error`, `game_run`, `tick`, `remote_ticks`, `remote_room_bytes`, `game_bytes`
Definitions of the API above. Details that matter: `request` adds to `server_errors` for status >= 500 and `client_errors` for 400-499. `game_run` also bumps the global `runs` and `run_errors`, and adds an error to the game when failed. `tick` bumps global ticks, late ticks and the tick histogram always, and the game counts only if `game_id` is not empty; a failed tick adds a game error. `remote_*` touch only the game map. Others only count for the game.

#### `metrics::configure`
Sets `minute` from `config.metrics_minute_seconds`, `disk_folder` from `storage_path` (default "storage"), `token` from `metrics_token`.

#### `metrics::run`
Loop: compute the next whole minute boundary from the wall clock (so all nodes line up), wait until it with a condition variable that wakes on stop; if stopped, return. Then `take(last, next - minute)` (the point is stamped with the start of the minute that just ended). Then compute the start of the last full hour; if it differs from `summed`, call `sum_hour`. Any `std::exception` is printed to stderr as "metrics failed: ..." and the loop goes on. Note the `summed` variable is set before `sum_hour` runs, so if `sum_hour` throws, that hour is not retried until restart (the missing hour row is then not made, unless restart).

#### `metrics::add_routes`
Registers `GET /metrics` (default mode), and the three `/api/...` routes with `RouteMode::Blocking` (they use the database).

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kBuckets` | 15 | Number of bounded histogram buckets (one more overflow bucket) |
| `kBucketMs` | 0.25 ... 10000 ms | Upper bounds of buckets |
| `kMinutesKept` | 48*60 | Minute points kept two days |
| `kHoursKept` | 90*24 | Hour points kept three months |
| `kMaxGames` | 10000 | Max games counted in one minute |
| `ANSEKAI_METRICS_MINUTE` (`metrics_minute_seconds`) | 60, min 1 | Length of a "minute" in seconds; tests make it 1 |
| `ANSEKAI_METRICS_TOKEN` (`metrics_token`) | empty | Bearer token for a remote Prometheus; empty means only local |
| `storage_path` | "storage" if empty | Folder whose disk use is reported |
| Remote room window | 30 s | Only rooms with a beat in the last 30 s count |
| Member ticket life | 60 s | Ticket for member metrics calls |
| Range names | 1h, 24h (default), 7d, 30d, 90d | 1h and 24h use minute points, the rest hour points |

## Things that bite

- Counters are totals since start; a point is the difference. After a restart `Last` starts at zero while the counters also restart, so it is fine. But `Last` is created in `run`, so counts before the first minute are in the first point.
- `quantile` gives a bucket bound, so p50 of fast requests is always 0.25, 0.5 and so on, not a real time. Hour p50 is an average of those.
- `kServerKeys` and `kGameKeys` must hold every key that `take` writes, or hour rows lose it. If you add a key to a point, add it to the list with the right Fold.
- Migrations are append-only: never edit `091_metrics.sql`; use a new number for schema changes.
- `games_mutex` is held only around map changes; never call out (database, other modules) while holding it. `take` swaps the map out first so it does not hold the lock during queries.
- Games past `kMaxGames` in a minute are silently not counted.
- Rooms on other servers are counted for the game via the `rooms` table, but their ticks/bytes arrive through `remote_ticks`/`remote_room_bytes`; the server totals do not include them.
- `room_sent`/`room_received` global counters grow only once per minute, because rooms give their bytes then.
- `/proc` reading is Linux only.
- A game deleted meanwhile gets no row (the INSERT checks `games`).
- The hour sum runs in the same loop turn as the take that happens right at the hour boundary, just after the last minute row of the hour was written, so normally nothing is missing. But the hour row is never updated (`ON CONFLICT DO NOTHING`), so a minute row written later (for example after a failed turn or a late restart) is missed. Also, `summed` starts empty, so the first turn after a start always sums the previous hour (a no-op if its hour row already exists).
- `/metrics` answers 404, not 401/403, to outsiders on purpose.

## How to change it

1. Add a new server number (for example "cache hits"): add an atomic global in the anonymous namespace, add a public function in `metrics.hpp` and define it in `metrics.cpp`; add a field to `Last` and a line in `server_point` using `difference`; add the key with a `Fold` to `kServerKeys`; add a counter in `prometheus`; call the function from the module that sees the event. The admin Docs/frontend graph must be taught the new key (unclear: where the frontend reads keys).
2. Add a new per-game number: add a field to `GameCounts`, add it to the map built in `take` (both the counted loop and the zeroed default in the `live` loop), add to `kGameKeys`, and add a public function that calls `count_game`.
3. Add a new range (for example "14d"): add a branch in `range_of` with the resolution and span; keep the span within the retention (`kHoursKept` for hour points, `kMinutesKept` for minute points).
4. Change retention: edit `kMinutesKept` or `kHoursKept`; `sum_hour` deletes by them.
5. Add a Prometheus metric: add a `counter(...)` or `gauge(...)` call in `prometheus`; use the `histogram` lambda for a new `Histogram`.
