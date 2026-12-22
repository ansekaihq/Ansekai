# backend-logs — part 1: the log keeper (logs.hpp and logs.cpp)

## What this part is

Ansekai is a game backend: a server that game studios use for accounts, rooms, scripts and data. Developers write **plugins** (small Luau scripts that run on the server on a hook or a timer), **loops** (scripts that run again and again on a schedule) and **rooms** (live match instances made from a room **template**). When such code calls `print`, or crashes, somebody must be able to read what happened. This module is that place. It stores short text lines per game and gives the newest ones back to the admin panel.

A line has a game id, a name (the plugin, the loop or the room template), a "failed" flag (true if it is an error that stopped the code) and a message. The module also keeps a fourth kind, **cheat** reports: lines from rooms where the anti-cheat saw something suspicious. Each cheat line is one JSON text in the message.

There are two storage back ends. If **ScyllaDB** (a separate replicated database, optional) is turned on, lines go there and expire by themselves after 30 days. If not, the server keeps lines in its own PostgreSQL database (the `db::Database` class), in one table per source, and trims them by hand: at most 500 lines per game per source, and anything older than 30 days is removed by a sweep. Lines are "a help, not data": if ScyllaDB is down they are dropped, and `write` tells the caller with `false`.

## How it works from start to finish

```
plugin / loop / room code prints
        |
        v
 caller collects std::vector<Line> in memory (rooms: under a mutex)
        |
        v
 logs::write(database, "plugin"|"loop"|"room"|"cheat", lines)
        |-- clean every name and message with readable()  (only valid UTF-8, no zero byte)
        |-- ScyllaDB on?  -> one INSERT per line into game_logs, partition = (game, source, day)
        |-- ScyllaDB off? -> INSERT into <source>_logs, then keep only the newest 500 per game
        v
 panel / MCP asks logs::recent(database, source, game_id)
        |-- ScyllaDB on?  -> read day by day, today backwards, up to 30 days, up to 100 lines
        |-- ScyllaDB off? -> SELECT ... ORDER BY id DESC LIMIT 100
        v
 JSON array, newest first: {name, failed, message, at}

 main.cpp tick loop (every guest-sweep interval) -> logs::sweep(): delete rows older than 30 days (PostgreSQL only)
```

Callers (found by grep): `src/loops/loops.cpp` (writes "loop" lines, reads them for the panel), `src/plugins/routes.cpp` (writes "plugin" lines, including a "queue was full" notice; reads them), `src/rooms/network.cpp` and `src/rooms/rooms.cpp` (write "room" and "cheat" lines; rooms keeps them in `logs_` and `cheats_` and flushes with `flush_logs`), `src/rooms/routes.cpp` (reads "room" and "cheat"), `src/mcp/mcp.cpp` (reads lines for the remote MCP tool) and `src/main.cpp` (calls `sweep`).

## Files

### `backend/include/ansekai/logs/logs.hpp` — the public interface

The header includes `ansekai/db/database.hpp` (the PostgreSQL wrapper), `nlohmann/json.hpp` (JSON type), `<string>` and `<vector>`. Everything lives in the namespace `ansekai::logs`. (It uses `std::string_view` but does not include `<string_view>` itself; it gets it through the other includes.)

#### `struct Line`
One log line to store. Fields:
- `game_id` (string): UUID of the game the line belongs to.
- `name` (string): the plugin, the loop, or the room template name.
- `failed` (bool, default false): true when this is an error that stopped the code.
- `message` (string): the text.
Used by every writer listed above. It is a plain data holder, no side effects. Example: `Line{"d73e...", "welcome_plugin", false, "hello"}`.

#### `bool write(db::Database &database, std::string_view source, const std::vector<Line> &lines)`
Stores the lines. `source` is `"plugin"`, `"loop"`, `"room"` or `"cheat"`. Returns true if all lines were kept, false if ScyllaDB refused some of them. On the PostgreSQL path it always returns true. Declared here, defined in `logs.cpp`. Callers: loops, plugin routes, room network and rooms code. Callers such as loops use the return value to decide whether to retry later (see "Things that bite").

#### `nlohmann::json recent(db::Database &database, std::string_view source, const std::string &game_id)`
Returns a JSON array of the newest lines of one game for one source, newest first. Each item has `name`, `failed`, `message`, `at` (an ISO time in UTC). Max 100 lines.

#### `void sweep(db::Database &database)`
Deletes this server's lines older than 30 days from the four PostgreSQL tables. Needed because a game that stopped printing would otherwise keep its last 500 lines forever (the 500 cap is only applied when something is written).

### `backend/src/logs/logs.cpp` — the implementation

The file starts with `using` lines (`Database`, `Line`, `json`), then three constants, then an anonymous namespace with private helpers, then the three public functions.

#### Constants `kKeptLines`, `kShownLines`, `kDaysBack`
See the constants table below. They are file-private (`constexpr` at global scope in the .cpp).

#### `std::string day_of(std::chrono::system_clock::time_point time)` (private)
Turns a time into a `YYYY-MM-DD` text in UTC, by flooring to whole days and formatting with `std::format`. Used for the ScyllaDB partition key `day`, both when writing (today) and reading (today minus N days).

#### `std::string_view table_of(std::string_view source)` (private)
Maps source to a PostgreSQL table: `loop` -> `loop_logs`, `room` -> `room_logs`, `cheat` -> `cheat_logs`, anything else (including `plugin`) -> `plugin_logs`. An unknown source silently means plugin. The result is pasted into SQL text, so it must only ever be one of these fixed names (it is: it never echoes the input).

#### `std::string_view name_column(std::string_view source)` (private)
The name column differs per table: `loop_name` for loops, `template_name` for rooms and cheats, `plugin` for everything else. Needed because the old tables were made at different times with different column names. (The `loop_logs` table is not created in the files of this chunk; it comes from `backend/migrations/016_loops.sql`, with the column `loop_name`.)

#### `std::size_t letter_size(std::string_view text, std::size_t index)` (private)
Looks at the bytes at `index` and says how many bytes the UTF-8 letter there takes (1 to 4), or 0 if the bytes are not a valid letter. It checks: the first byte pattern, that enough bytes remain, that every following byte starts with bits `10`, that the letter is not an "overlong" form (encoded in more bytes than needed, checked with the `kSmallest` table), that it is not above U+10FFFF, and that it is not a surrogate (U+D800 to U+DFFF). Pure function, no side effects.

#### `std::string readable(std::string_view text)` (private)
Makes any bytes safe to store. Code can print anything, and a message cut at a size limit can end in half a letter. The databases accept only UTF-8 text without a zero byte. If one bad line were refused, it would be retried on every flush and block the lines behind it. So each invalid byte, and each `\0`, is replaced by the Unicode replacement sign (bytes `EF BF BD`, shown as a question-mark diamond). Walks the text letter by letter with `letter_size`. Example: the bytes `"ab" 0xC3` (a cut letter) become `ab` plus one replacement sign. Note: one bad byte gives one sign, so a long garbage blob grows (1 byte becomes 3).

#### `std::string iso_time(int64_t milliseconds)` (private)
Converts epoch milliseconds to `YYYY-MM-DDTHH:MM:SSZ` text (seconds only, milliseconds dropped). Used by `recent` on the ScyllaDB path, where `toTimestamp(at)` returns milliseconds.

#### `bool ansekai::logs::write(Database &database, std::string_view source, const std::vector<Line> &given)`
Steps:
1. Copy the lines and run `readable` on every `name` and `message`.
2. If `ansekai::scylla::enabled()`: compute today's `day`; for each line run `INSERT INTO game_logs (game, source, day, at, name, failed, message) VALUES (?, ?, ?, now(), ?, ?, ?)` with `at` set by ScyllaDB's `now()` (a time-based UUID, which sorts by time). The game id is passed as `ansekai::scylla::Uuid`. `kept` becomes false if any insert has no value (failed), but the loop goes on, so one failure does not stop the later lines. Returns `kept`. The `database` argument is not used on this path.
3. Otherwise (PostgreSQL): build one insert text `INSERT INTO <table> (game_id, <namecol>, failed, message) SELECT id, $2, $3, $4 FROM games WHERE id = $1`. Selecting from `games` means a deleted game inserts nothing, so lines of a dead game do not pile up (and the foreign key does not fail). Each line is one `database.query` call; `failed` is passed as the text "true"/"false".
4. For every game that got lines in this call, run a trim query: delete rows of that game with `id` smaller than the id at offset 500 when ordered newest first. That keeps the newest 500. (If a game has 500 or fewer rows, the sub-select returns nothing, the comparison is NULL and nothing is deleted.)
5. Returns true.
Side effects: database or ScyllaDB writes. May throw whatever `database.query` throws (callers such as loops wrap it in try/catch). Not transactional: the inserts and the trim are separate statements.

#### `json ansekai::logs::recent(Database &database, std::string_view source, const std::string &game_id)`
Builds the array of newest lines.
- ScyllaDB path: walk back from today, one day at a time, up to `kDaysBack` days, stopping once 100 lines are collected. Each read is `SELECT name, failed, message, toTimestamp(at) FROM game_logs WHERE game = ? AND source = ? AND day = ? LIMIT n` where n is what is still missing. Because the table is clustered `at DESC`, each day comes newest first, and days go newest first, so the whole list is newest first. If a query fails (`!rows`) the loop stops and what was found so far is returned. A quiet game needs up to 30 small reads. Each row becomes `{name, failed (text "true"), message, at}`; missing values become empty text, a missing time becomes "0".
- PostgreSQL path: one `SELECT <namecol>, failed, message, to_char(created_at AT TIME ZONE 'UTC', ...) FROM <table> WHERE game_id = $1 ORDER BY id DESC LIMIT $2`. The boolean comes as `"t"` in text form, so `failed` is `*row[1] == "t"`. The code dereferences the columns directly (`*row[0]`), so it relies on them never being NULL (the tables declare them NOT NULL).
Callers: loops (panel), plugin routes, room routes (twice: "room" and "cheat"), MCP.

#### `void ansekai::logs::sweep(Database &database)`
For each of `plugin`, `loop`, `room`, `cheat`, runs `DELETE FROM <table> WHERE created_at < now() - make_interval(days => $1)` with 30. Runs on every server, also those with ScyllaDB on (harmless then: the tables are simply empty or unused). Called from the periodic tick in `src/main.cpp` inside the "old logs" step, together with the guest sweep, wrapped by `tick_step`.

### Related files outside this chunk (read only for context)
- `backend/cql/002_logs.cql` creates the ScyllaDB table `game_logs` with primary key `((game, source, day), at)`, `at` as `timeuuid` ordered descending, TTL 2592000 seconds (30 days) and a one-day time-window compaction so whole days are dropped at once. Its comment says source is "plugin or loop", but the code also writes "room" and "cheat" into it.
- `backend/migrations/015_plugins.sql` (`plugin_logs`), `016_loops.sql` (`loop_logs`), `038_room_logs.sql` (`room_logs`) and `156_cheat_logs.sql` (`cheat_logs`) define the PostgreSQL tables: `id BIGSERIAL`, `game_id` with `ON DELETE CASCADE`, name column, `failed`, `message`, `created_at`, plus an index on `(game_id, id DESC)`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kKeptLines` | 500 | Lines kept per game per source on a server without ScyllaDB. |
| `kShownLines` | 100 | Most lines `recent` returns. |
| `kDaysBack` | 30 | Days that count as "recent" and age at which `sweep` deletes; equals the ScyllaDB TTL of 2592000 s. |
| replacement sign | bytes `EF BF BD` | What `readable` puts in place of bad bytes and zero bytes. |
| `kSmallest` | {0, 0, 0x80, 0x800, 0x10000} | Smallest code point allowed per UTF-8 length (rejects overlong forms). |
| sources | plugin, loop, room, cheat | The values `source` may take; others fall back to the plugin table. |

## Things that bite

- The 30 in `kDaysBack` and the TTL in `002_logs.cql` are two separate places; change both together.
- `write` returning false means "some lines were lost on ScyllaDB". Callers decide what to do (loops keeps a `kept` flag). Some callers ignore the result (rooms, plugin queue notice).
- Never pass user input as `source` into table names: `table_of` and `name_column` are safe only because they return fixed strings.
- The 500 trim happens only on write, so the age sweep is what clears a game that went silent.
- On ScyllaDB the `LIMIT` is built into the query text with `std::format`; it is a number we computed, not user input.
- `readable` makes text longer when it replaces bytes; message length limits must be applied by the caller beforehand and may be exceeded slightly.
- Multi-statement non-atomic work: a crash between the insert and the trim only delays the trim.
- Lines of a deleted game are dropped silently on PostgreSQL (the `SELECT ... FROM games` trick), but on ScyllaDB they are written anyway (no check) and just expire after 30 days.
- `recent` on ScyllaDB does up to 30 sequential reads for a quiet game; do not call it in a hot path.
- Rooms write lines under a mutex and flush from the tick; do not call `write` while holding that lock (the `rooms.cpp` pattern is take-then-write with `take_logs` / `take_cheats`).

## How to change it

1. **Add a new log source (for example "job")**: add its table in a new migration (never edit an old one; use the next number) with the same columns as `plugin_logs`; add it to `table_of` and `name_column` in `logs.cpp`; add it to the list inside `sweep`; the ScyllaDB path needs no change because `source` is just a column value. Update the comment in `002_logs.cql` only in a new CQL file if needed.
2. **Change how long lines live**: change `kDaysBack` in `logs.cpp`, and the `default_time_to_live` in a new CQL change (the existing file should not be edited once run).
3. **Change how many lines the panel shows or a server keeps**: edit `kShownLines` or `kKeptLines`. Remember the panel and MCP consume the result as is.
4. **Add a field to a line** (for example a level): add it to `Line` in `logs.hpp`, a column in a new SQL migration and a new CQL `ALTER`, extend the INSERT statements and the SELECT lists and the JSON built in `recent`, then fill it at each caller (`loops.cpp`, `plugins/routes.cpp`, `rooms/network.cpp`, `rooms/rooms.cpp`).
5. **Stricter text cleaning**: change `readable` (for example to also drop control characters); keep the rule that the output must be valid UTF-8 without `\0`.
