# Architecture of logs

Detailed explanation of each symbol: [guide/en/backend-logs/part-1.md](../../../guide/en/backend-logs/part-1.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

Terms: **Ansekai** is the game backend. A **plugin** is a Luau script run on a hook or timer, a **loop** is a script run again and again, a **room** is a live match made from a template. **ScyllaDB** is an optional replicated database. `db::Database` is the PostgreSQL wrapper.

## Parts

Files: `backend/include/ansekai/logs/logs.hpp` (public API) and `backend/src/logs/logs.cpp`.

- Public: `struct Line {game_id, name, failed, message}`, `write`, `recent`, `sweep`.
- Private helpers in an anonymous namespace: `day_of`, `table_of`, `name_column`, `iso_time`. `readable` comes from `core/text.hpp`.
- Constants: `kKeptLines` = 500, `kShownLines` = 100, `kDaysBack` = 30.
- No class, no state. Every function is stateless.

Callers: `src/loops/loops.cpp`, `src/plugins/routes.cpp`, `src/rooms/network.cpp`, `src/rooms/rooms.cpp` (write); `src/rooms/routes.cpp`, `src/mcp/mcp.cpp`, plus the first three (read); `src/main.cpp` (`sweep`). It calls `ansekai::scylla::enabled`, `ansekai::scylla::query` and `Database::query`.

## Data flows

Write:
```
caller -> write(db, source, lines)
            copy lines; readable(name), readable(message)
            scylla::enabled()?
              yes: per line INSERT INTO game_logs (...now()...)   -> returns false if any insert failed
              no : per line INSERT INTO <table> ... SELECT id ... FROM games WHERE id=$1
                   per game touched: DELETE rows older than the 500th newest
                   -> returns true
```
Read:
```
recent(db, source, game)
   scylla: for back in 0..29 while <100 lines: SELECT ... WHERE (game,source,day) LIMIT missing
   pg    : SELECT ... ORDER BY id DESC LIMIT 100
   -> JSON array [{name, failed, message, at}] newest first
```
Sweep: `main.cpp` tick step "old logs" calls `sweep`, which deletes rows older than 30 days from `plugin_logs`, `loop_logs`, `room_logs`, `cheat_logs`.

## State and where it lives

- No memory state in this module. Rooms keep pending lines in their own `logs_` and `cheats_` vectors (in `rooms.cpp`) and flush them through `write`.
- ScyllaDB table `game_logs` (`backend/cql/002_logs.cql`): key `((game, source, day), at)`, TTL 30 days.
- PostgreSQL tables `plugin_logs`, `loop_logs`, `room_logs`, `cheat_logs` (migrations 015, 016, 038, 156).
- No files.

## Threads and locks

The module takes no locks. It uses whatever connection the caller passes (`main.cpp` passes `db::thread_connection()`). Rooms must not hold their log mutex while calling `write`; they take the lines first (`take_logs`, `take_cheats`), then write.

## Failures and recovery

- ScyllaDB down: `scylla::query` gives no value, `write` keeps going and returns false; lines are lost. `recent` stops at the first failed read and returns what it has.
- PostgreSQL errors: `database.query` may throw; callers wrap it. Insert and trim are separate statements, so a crash only delays the trim.
- Bad bytes: `readable` replaces them, so a line is never refused and retried forever.
- A game that went silent is cleaned by `sweep`.

## Security boundaries

- `source` is pasted into SQL text, but only through `table_of` and `name_column`, which return fixed names (unknown means plugin). All values go as parameters. The LIMIT in the ScyllaDB read is a computed number.
- `write` does not check who the caller is or the size of messages; callers do that.
- On PostgreSQL a deleted game's lines are dropped (`FROM games WHERE id`). On ScyllaDB they are written and expire in 30 days.
- `game_id` passed to `ansekai::scylla::Uuid` (unclear: what happens on a malformed UUID; check `scylla.cpp`).

## Performance limits

- 100 lines per read, 500 kept per game per source on PostgreSQL.
- `write` is one statement per line, plus one trim per game.
- `recent` on ScyllaDB makes up to 30 sequential reads for a quiet game. Keep it out of hot paths.
- `readable` grows text up to 3x on garbage.

## Tests

No unit test file for this module. Covered by e2e: `backend/tests/e2e/server_code.py` (plugin and loop logs, failed lines, replacement sign for bad bytes and cut letters, log rate limit, old line sweep over the four tables) and `backend/tests/e2e/worlds.py` (cheat_logs removal on game delete).

## How to add or change

1. New source: new migration (next number) with the `plugin_logs` columns; add to `table_of`, `name_column` and the list in `sweep`. ScyllaDB needs no change.
2. Retention: change `kDaysBack`, and the TTL in a new CQL file (do not edit `002_logs.cql`).
3. Counts: change `kShownLines` or `kKeptLines`.
4. New field on a line: add to `Line`, new migration and CQL `ALTER`, extend INSERT, SELECT and JSON in `recent`, fill it in each caller.
5. Stricter cleaning: change `readable`; output must stay valid UTF-8 without `\0`.
6. Never edit an existing migration.
