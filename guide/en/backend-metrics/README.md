# backend-metrics: module index

Turkish: [../../tr/backend-metrics/README.md](../../tr/backend-metrics/README.md). Architecture of the module: [backend/src/metrics/ARCHITECTURE.md](../../../backend/src/metrics/ARCHITECTURE.md).

## What the module is, in plain words

Ansekai is a game backend: a server that game clients talk to. Tsunagi is the io_uring network engine under it. Kura is its object store. `metrics` is the "counter and graph" part of the server.

Other modules call tiny functions here ("one request was answered", "one query ran", "one plugin run failed"). The module adds those up. Every minute it freezes the numbers into one **point** and writes it to PostgreSQL. The admin panel and the game owners read the points as graphs. The same module also serves `/metrics`, the raw totals in the Prometheus text format, for a Prometheus server that scrapes them.

Source: `backend/src/metrics/metrics.cpp` and `backend/include/ansekai/metrics/metrics.hpp`. Table definitions: `backend/migrations/091_metrics.sql` (`metric_server`, `metric_games`). Everything is free functions in namespace `ansekai::metrics`; there is no object to create.

Words used here:

- **main**: the node that leads the network. **node** or **member**: one server of the network.
- **home**: the server a game lives on.
- **room**: a live match with players. **loop**: a plugin step run on a timer. **plugin**: a Luau script of a game. **tick**: one step of a room or loop.
- **ticket**: a short signed pass one node sends to another.
- **point**: one JSON object of numbers for one minute (or one hour).

## Where it sits in the system

```
callers (they push events in)                   this module                      readers
-----------------------------                   -----------                      -------
http/server.cpp   request()        -->
db/database.cpp   query()          -->   atomic counters, histograms,    GET /metrics              (Prometheus)
players/routes    game_call/error  -->   per-game map under a mutex      GET /api/admin/metrics    (admin panel, main may ask a member)
usage/usage       game_run/bytes   -->        |                          GET /api/network/metrics  (main asks a member)
loops, rooms      tick()           -->        v every minute             GET /api/game/metrics     (game owner, panel, MCP)
rooms/network     remote_*()       -->   PostgreSQL: metric_server, metric_games
main.cpp          configure, run, add_routes
```

What it calls: `realtime::hub()` (open sockets), `rooms::counts_here()` and `rooms::take_bytes()`, `db::thread_connection()`, `site::settings()`, `site::is_local`, `site::admin_of`, `auth::same_text`, `auth::request_user`, `games::find_game`, `network::homes::call_member`, `ticket` and `read_ticket`.

## Files, contents, and where to read

| File | What it holds | Detail |
|---|---|---|
| `backend/include/ansekai/metrics/metrics.hpp` | Public API: `request`, `query`, `game_call`, `game_error`, `game_run`, `tick`, `remote_ticks`, `remote_room_bytes`, `game_bytes`, `configure`, `run`, `add_routes` | [part-1.md, public API](part-1.md#files) |
| `backend/src/metrics/metrics.cpp` | Constants, `Fold`, `kServerKeys`, `kGameKeys`, `Histogram`, `quantile`, `GameCounts`, counters, `Process`, `disk_used`, `is_uuid`, `Live`, `Last`, `server_point`, `take`, `fold`, `sum_hour`, `Range`, `series`, `may_scrape` | [part-1.md, metrics.cpp](part-1.md#files) |
| same file, route handlers | `prometheus`, `admin_metrics`, `member_metrics`, `game_metrics`, public function definitions, `run`, `add_routes` | [part-1.md, routes](part-1.md#files) |
| `backend/migrations/091_metrics.sql` | Two tables for points, one index | [part-1.md, intro](part-1.md#how-it-works-from-start-to-finish) |
| Settings and limits | `ANSEKAI_METRICS_MINUTE`, `ANSEKAI_METRICS_TOKEN`, `storage_path`, retention, ranges | [part-1.md, settings](part-1.md#settings-constants-and-limits) |
| Pitfalls | Counters, p50 as a bucket bound, key lists, 404 on purpose | [part-1.md, things that bite](part-1.md#things-that-bite) |
| Recipes | New number, new range, new Prometheus metric | [part-1.md, how to change it](part-1.md#how-to-change-it) |
| Whole picture | Flows, locks, failure, security, tests | [ARCHITECTURE.md](../../../backend/src/metrics/ARCHITECTURE.md) |

## Key concepts

- **Totals vs points.** Counters only grow since process start (Prometheus wants that). A point is "now minus last point", computed by `server_point` with the `Last` struct.
- **Histogram buckets.** Times fall into 15 fixed buckets (0.25 ms to 10000 ms) plus an overflow one. p50, p95, p99 are bucket upper bounds, not exact times.
- **Two kinds of point.** `metric_server` rows describe this server. `metric_games` rows describe one game each.
- **Two resolutions.** Minute rows are kept 48 hours. Every hour `sum_hour` folds the minutes into an hour row (kept 90 days) using `Fold::Sum`, `Average` or `Max` per key.
- **Whole-minute alignment.** `run` waits for the next whole wall-clock minute, so the points of all nodes line up in one graph.
- **Game cap.** At most `kMaxGames` (10000) games are counted per minute, so fake game ids cannot grow memory.
- **Quiet 404.** `/metrics` answers 404 to outsiders; it does not reveal that it exists.
- **Ranges.** `1h`, `24h` (default) use minute points; `7d`, `30d`, `90d` use hour points.

## Reading order for a newcomer

1. This README, then the "What this part is" and "How it works from start to finish" sections of [part-1.md](part-1.md#how-it-works-from-start-to-finish).
2. The public API in `metrics.hpp`, then see who calls each function (the table in [ARCHITECTURE.md](../../../backend/src/metrics/ARCHITECTURE.md)).
3. `Histogram`, `quantile`, `GameCounts`, `count_game` in `metrics.cpp`.
4. `server_point` and `take`, then `run`.
5. `fold` and `sum_hour`.
6. The routes: `prometheus`, `admin_metrics`, `member_metrics`, `game_metrics`.
7. `backend/tests/e2e/metrics.py` to see the behavior as a test.
8. "Things that bite" before you change anything.
