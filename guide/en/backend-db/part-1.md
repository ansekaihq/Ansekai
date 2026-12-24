# backend-db — part 1: PostgreSQL connection, transactions and migrations

## What this part is

Ansekai is a game backend. It stores accounts, games, rooms, plugins and so on in PostgreSQL. This module is the only door to that database. It has four files: two headers (`database.hpp`, `migrations.hpp`) and two sources (`database.cpp`, `migrations.cpp`).

It gives you four things:

1. `Database`: one connection to PostgreSQL. You call `query()` with SQL and values and get rows back as strings.
2. `Transaction`: a scope guard. Everything between its creation and `commit()` happens at once. Leaving the scope without `commit()` undoes the work. Nested ones become savepoints.
3. Per-thread connections: `configure()`, `thread_connection()` and `wait_for_database()`. Each thread has its own connection, created when first needed.
4. `run_migrations()`: runs the `.sql` files from the `migrations` folder that have not run yet.

Words used here. **main** = the main Ansekai server process (the one with the database; nodes are other servers that do not talk to this database through this code, (unclear: not checked here)). **Tsunagi** = the io_uring network engine; the database code blocks (it waits for PostgreSQL), so it must never run on a Tsunagi network thread. The header says so: "it blocks so it never runs on a network thread". **libpq** = the official PostgreSQL C client library. **SQLSTATE** = a 5-character error code PostgreSQL sends with every error, for example `23505` means "unique constraint violated".

## How it works from start to finish

Start of the server (`src/main.cpp`):

```
configure(url, timeout)          store URL + default timeout in globals
wait_for_database(wait_seconds)  loop: thread_connection() until it works or time is up
run_migrations(thread_connection(), ANSEKAI_SOURCE_DIR "/migrations")
```

Normal request code, on a worker thread:

```
Database &db = thread_connection();      // this thread's own connection (made lazily)
Rows rows = db.query("SELECT ... $1", {value});
{
    Transaction tx(db);                  // BEGIN (or SAVEPOINT if nested)
    db.query("UPDATE ...", {...});
    tx.commit();                         // COMMIT (or RELEASE SAVEPOINT)
}                                        // no commit() -> ROLLBACK
```

Inside `query()`:

```
check broken_ / "away" flag  ->  PQsendQueryParams (non-blocking send)
  -> results(): flush output, poll() for input, collect every PGresult until the deadline
  -> check() each result (throw DatabaseError on error status)
  -> turn the LAST result into Rows of optional<string>
```

The connection is in non-blocking mode and every wait is a `poll()` with a deadline. That is how the timeout works. If the deadline passes, the connection is marked `broken_` and the whole process enters a short "away" state (see below).

## Files

### `include/ansekai/db/database.hpp` — public API of the database

Declares the error class, the value types, `Database`, `Transaction` and the free functions. It forward-declares `pg_conn` and `pg_result` so that libpq headers stay out of the header (include policy: headers include only what they need). All names are in namespace `ansekai::db`.

#### `class DatabaseError : public std::runtime_error`
A failed query. `what()` is the PostgreSQL message. It also keeps the SQLSTATE. Thrown by every function in this module on any failure. Callers across the code catch it; the important ones check `unique_violation()` (many places: `games/games.cpp`, `auth/accounts.cpp`, `auth/routes.cpp`, `loops/loops.cpp`, `players/players.cpp`, `rooms/routes.cpp`, `plugins/routes.cpp`, `site/docs.cpp`, `site/pre_registrations.cpp`) and `unavailable()` (`http/router.cpp`, and `main.cpp` where it retries some writes).

- Constructor `DatabaseError(const std::string &message, std::string state)`: stores message in the base class, the state in `state_`.
- `state()`: returns the SQLSTATE string. It can be empty (when libpq gave no SQLSTATE field).
- `unique_violation()`: true if the state is exactly `23505` (constant `kUniqueViolation`). Use it to turn "this name already exists" into a normal answer instead of a 500.
- `unavailable()`: true if the state starts with `08` (PostgreSQL class "connection exception"). So "database down or not answering" is separated from "your statement is wrong". The router uses it to answer differently when the database is away.
- `too_slow()`: true if the state is `57014` (`query_canceled`) or `55P03` (`lock_not_available`): the statement passed the `Limits` of its transaction. The connection stays good, the transaction can only be rolled back.

#### `using Value = std::optional<std::string>`
One cell. `std::nullopt` means SQL NULL. Everything is text: numbers come back as strings and you convert them yourself. As a parameter, `nullopt` is sent as NULL.

#### `using Row = std::vector<Value>`, `using Rows = std::vector<Row>`
A row is a vector of cells in column order. Rows is a vector of rows. Example: `rows[0][1]` is the second column of the first row. Always check `rows.empty()` first.

#### `class Database`
One live connection. It blocks while waiting, so never use it on a network thread. Not copyable. Not thread safe: one thread uses one `Database` (that is why connections are per thread).

- `explicit Database(const std::string &url)`: connects. Throws `DatabaseError` on failure.
- `~Database()`: closes the connection.
- `Rows query(sql, values = {}, timeout = {})`: runs one statement with parameters `$1`, `$2`, ... The values travel separately from the SQL, so they cannot change the SQL (no SQL injection). `timeout` zero means "use the default from `configure()`". Returns the rows of the last result.
- `void execute(sql, timeout = {})`: runs one or many statements, no parameters, returns nothing.
- `bool alive()`: is the connection still good.
- `int transaction_depth = 0`: public counter of open `Transaction`s on this connection. Other code reads it: `data/leases.cpp` checks `transaction_depth > 0` to decide whether it is inside a transaction (it takes things back differently then).
- `void connect_again()`: connects again after the connection broke. The object stays the same one, so whoever holds a reference to it goes on with the new connection.
- private `connect()`, `transaction_failed()` and `results(timeout)`, `url_`, `connection_` (the `pg_conn *`), `broken_` (set once the connection is known dead). `Transaction` is a friend, it reads and sets them.

#### `struct Limits`
How long the statements of a transaction may take (`statement`) and wait for a row that someone else holds (`lock`), in milliseconds. PostgreSQL ends a statement that takes longer and the transaction with it, the connection stays good. Zero is no limit.

#### `class Transaction`
RAII guard (the object does the cleanup in its destructor). Not copyable. Members: the `Database &`, `depth_` (the depth when it was created) and `finished_`. Used in many places in `src/` (about 57 lines mention `Transaction `).

- `explicit Transaction(Database &, Limits limits = {})`: begins, with the limits of its statements. One inside another has the limits of the outer one.
- `~Transaction()`: rolls back unless `commit()` ran.
- `commit()`: keeps the work.

#### `std::string id(std::string_view text)`
The text of an id for a comparison with a column of ids, in small letters like the database writes it, so code that goes on with the result finds the same id in a map or a lease. A text that is no id becomes the empty id (all zeros), which no row has: it finds nothing, where the text itself would stop the statement with an error. Comparing with the column itself, not with `id::text`, lets the index of the ids find the row.

#### `void line_up(Database &database, const std::string &name)`
Waits in line under a name until the open transaction ends. What counts and then adds does it alone, so two at once can't both take the last place.

#### `void configure(std::string url, std::chrono::milliseconds timeout)`
Sets the global URL and default query timeout. Call once at start before any `thread_connection()`.

#### `Database &thread_connection()`
Returns this thread's connection, reconnecting if it died. Inside a transaction it throws in place of that.

#### `void wait_for_database(std::chrono::seconds at_most)`
Waits at server start until PostgreSQL accepts a connection.

### `src/db/database.cpp` — the implementation

Uses libpq's asynchronous, non-blocking calls plus `poll()` so that every wait has a deadline. It also reports each query to `ansekai::metrics::query` for the graphs.

At the top it makes aliases (`Database`, `DatabaseError`, `Transaction`, `Rows`, `Value`) so the member definitions can be written short.

#### Constants
- `kUniqueViolation = "23505"`: SQLSTATE of unique violation.
- `kStatementTimeout = "57014"`, `kLockTimeout = "55P03"`: SQLSTATEs of `query_canceled` and `lock_not_available`, what PostgreSQL says when a statement passes the limits of its transaction.
- `kUnavailable = "08006"`: SQLSTATE `connection_failure`. The module uses it for every error it makes itself when the connection is lost, times out, or is "away".
- `kAwayFor = 1 second`: how long all threads fail fast after a failure (see `went_away`).

#### Anonymous-namespace globals
- `g_url`: the connection string set by `configure()`. Plain string, no lock: it is written once at start.
- `g_timeout`: default query timeout, starts at 30000 ms, replaced by `configure()`.
- `g_away_until`: `std::atomic<int64_t>`, steady-clock nanoseconds until which the database counts as away. Shared by all threads.
- `t_connection`: `thread_local std::unique_ptr<Database>`, this thread's connection.

#### `now_nanos()`
Private helper. Current steady-clock time as nanoseconds. Used for the away flag.

#### `went_away()`
Private helper. Sets `g_away_until` to now + `kAwayFor`. Called when a connect fails, a send fails, or a wait times out or breaks. Why: if PostgreSQL hangs, without this every thread would each wait its own full timeout. With it, the other threads fail at once for one second.

#### `throw_if_away()`
Private helper. If now is before `g_away_until`, throws `DatabaseError("the database is unavailable", "08006")`. Called at the start of `query()`, `execute()` and before making a new connection in `thread_connection()`.

#### `check(PGresult *result, PGconn *connection)`
Private helper. Passes if the status is `PGRES_TUPLES_OK` or `PGRES_COMMAND_OK`. Anything else throws `DatabaseError` with `PQerrorMessage(connection)` and the SQLSTATE from the result (empty string if absent). Note: the message comes from the connection, not from the result.

#### `DatabaseError::DatabaseError`, `state()`, `unique_violation()`, `unavailable()`, `too_slow()`
As described in the header section. `unavailable()` uses `starts_with("08")`, `too_slow()` compares with the two constants.

#### `Database::Database(const std::string &url)`
Keeps the URL and calls the private `connect()`, which connects with `PQconnectdbParams`. It passes two keys: `connect_timeout` (seconds, computed from `g_timeout`, at least 2) and `dbname` (the URL, which libpq accepts as a connection string). The last argument `1` means "expand `dbname` as a connection string", and because `connect_timeout` is listed first, a `connect_timeout` inside the URL wins. After connecting it switches the connection to non-blocking mode with `PQsetnonblocking`. On any failure it copies the message, closes the connection (`PQfinish`), marks it `broken_`, calls `went_away()` and throws `DatabaseError(message, "08006")`. Note: the connect itself (`PQconnectdbParams`) is a blocking call; the timeout is libpq's `connect_timeout`.

#### `Database::~Database()`
`PQfinish`. Frees the connection.

#### `void Database::connect_again()`
Closes the old connection, starts again with a `transaction_depth` of 0 and connects. `thread_connection()` calls it, never inside a transaction.

#### `bool Database::transaction_failed() const` (private)
True when a statement of the open transaction failed (`PQTRANS_INERROR` of libpq). PostgreSQL then refuses every other statement and answers a `COMMIT` with a rollback.

#### `bool Database::alive()`
Called by `thread_connection()` before it hands the connection out. Returns false if `broken_` is set or libpq says the status is not OK. Otherwise it does a zero-time `poll()` for readable data. An idle connection should have nothing to read; if there is something, `PQconsumeInput` reads it, which reveals that PostgreSQL closed the connection. If that fails, `broken_` is set and it returns false. Why: a connection closed by the server while idle is found here, before a real statement fails on it.

#### `std::vector<PGresult *> Database::results(std::chrono::milliseconds timeout)`
Private. The heart of the timeout. Called by `query()` and `execute()` after they sent a statement. Returns all `PGresult` objects; the caller owns them and must `PQclear` them.

Steps:
1. Deadline = now + `timeout` (or `g_timeout` when the argument is zero or less).
2. A small local struct `Owner` frees the already collected results if anything throws (exception safety). On success the vector is swapped into `done` and returned, so `Owner` frees nothing.
3. Lambda `lost(why)`: sets `broken_`, calls `went_away()`, returns a `DatabaseError` (message is libpq's message if the connection is not OK, otherwise `why`; state `08006`).
4. Lambda `wait(events)`: computes the time left; if none, or if `poll()` returns 0, throws `lost("the database didn't answer in time")`.
5. Flush loop: `PQflush` returns 1 while data is still unsent. It waits for read or write and calls `PQconsumeInput` each time. A `-1` from flush throws "the connection to the database broke".
6. Read loop: `PQconsumeInput`, then while not `PQisBusy`, take `PQgetResult`. A null result means "no more results": if the connection is not OK it throws, otherwise it returns everything. If still busy, `wait(POLLIN)` and repeat.

Edge cases: after any throw from here the connection is `broken_` and cannot be reused. The thread's next `thread_connection()` call sees `alive()` is false and connects again. A query that times out leaves the server possibly still working on it (the connection is just dropped, no cancel is sent: (unclear: no `PQcancel` in this file)).

#### `Rows Database::query(sql, values, timeout)`
Runs one statement with parameters.

1. A local struct `Timed` records the start time. Its destructor calls `ansekai::metrics::query(microseconds, failed)`. It decides `failed` by comparing `std::uncaught_exceptions()` with the count at the start, so a throwing query counts as failed.
2. If `broken_`, throws "the connection to the database broke" (08006). Then `throw_if_away()`.
3. Builds the `const char *` array from the values (`nullptr` for NULL).
4. `PQsendQueryParams` with text parameters and text results. If it returns 0, marks broken, `went_away()`, throws.
5. `results(timeout)`, wraps them in `unique_ptr`s with `PQclear` so they are freed even if `check()` throws.
6. `check()` on every result. If there are no results, returns empty rows.
7. Reads the last result: for each tuple and column, `nullopt` for NULL or the text value.

Note: `PQsendQueryParams` only allows one statement, so one SQL command per call. Example: `db.query("SELECT name FROM games WHERE id = $1", {id})` gives `rows[0][0]` as an optional string.

#### `void Database::execute(sql, timeout)`
Same pre-checks as `query`, but uses `PQsendQuery` (simple protocol), which allows many statements in one string, but no parameters. Checks every result, returns nothing. It does not count into metrics (no `Timed`). Used for `BEGIN`, `COMMIT`, savepoints and migration files.

#### `void ansekai::db::configure(std::string url, std::chrono::milliseconds timeout)`
Moves the URL into `g_url`, sets `g_timeout`. No lock: call it before other threads start. Called once in `src/main.cpp` with `config.database_url` and `config.database_timeout_seconds`.

#### `Transaction::Transaction(Database &database, Limits limits)`
Remembers the current depth. At depth 0 runs `BEGIN`, with limits `BEGIN; SET LOCAL statement_timeout = ...; SET LOCAL lock_timeout = ...` in one trip: `SET LOCAL` ends with the transaction, so the next one on this connection has none of them. Deeper it runs `SAVEPOINT ansekai_<depth>`. Then increments `transaction_depth`. If `execute` throws, the counter is not increased (the increment comes after).

#### `Transaction::~Transaction()`
If `commit()` already ran, does nothing. Otherwise decrements `transaction_depth` and runs `ROLLBACK` (depth 0) or `ROLLBACK TO SAVEPOINT ansekai_<depth>`. A `DatabaseError` during rollback is swallowed and the connection is marked `broken_`: a lost one undoes the work by itself, and one that is still there but wasn't told, because the database was away for a moment, still has the transaction open. The next one on it would keep this work with its own. Note that `ROLLBACK TO SAVEPOINT` keeps the savepoint alive in PostgreSQL, but the same name is reused only by a new transaction at the same depth, which is fine.

#### `void Transaction::commit()`
Throws a `DatabaseError` with state `25P02` when a statement of the transaction failed before, whatever the code did with that error: PostgreSQL would answer the `COMMIT` without an error and keep nothing. Otherwise runs `COMMIT` (depth 0) or `RELEASE SAVEPOINT ansekai_<depth>`, decrements the depth, sets `finished_`. If it throws, `finished_` stays false, so the destructor then tries the rollback and decrements the depth.

#### `std::string ansekai::db::id(std::string_view text)`
A text of 36 characters with dashes at 8, 13, 18 and 23 and hex digits everywhere else comes back as it is, anything else as `00000000-0000-0000-0000-000000000000`. Used where an id comes from outside or from code: `auth`, `billing`, `data/leases.cpp`, `mcp`, `metrics`, `plugins/vm.cpp`, `rooms/network.cpp` and `site/users.cpp`. Ids that come from the database are compared without it.

#### `void ansekai::db::line_up(Database &database, const std::string &name)`
`SELECT pg_advisory_xact_lock(hashtextextended($1, 0))`: a lock on the hash of the name, held until the outermost transaction of the connection ends (or until a rollback to the savepoint it was taken in). It needs an open `Transaction`, and the slow work comes before it, because everyone else under the name waits; one that waits longer than the query timeout fails like any slow query. So it is for short panel requests, not for code that a plugin calls in its own transaction (rooms count with `take_place`). Names in use: `deploy_keys:`, `plugins:`, `loops:`, `templates:` and `folders:` plus the game id. Callers: `auth/deploy_keys.cpp`, `plugins/routes.cpp`, `loops/loops.cpp`, `rooms/routes.cpp`, `storage/storage.cpp`.

#### `void ansekai::db::wait_for_database(std::chrono::seconds at_most)`
Called in `main.cpp` at start. Loops calling `thread_connection()`. On `DatabaseError`: if the deadline passed, rethrows; else prints "waiting for the database: ..." to stderr at most every 10 seconds and sleeps `kAwayFor` (1 s), which is exactly when the "away" flag ends. Side effect: the calling thread (main thread) ends up with a live connection stored in its `t_connection`.

#### `Database &ansekai::db::thread_connection()`
If this thread has no connection, `throw_if_away()`, then creates `Database(g_url)`. If it has one that is not `alive()`: inside a transaction it throws `DatabaseError` (`08006`), because what was done before the connection broke is gone and nothing after it may be kept; outside of one it calls `throw_if_away()` and `connect_again()`. Returns the reference. It stays valid as long as the thread lives, the object is never replaced. About 41 files in `src/` use it.

### `include/ansekai/db/migrations.hpp` — migration entry point

Includes `database.hpp` and `<string>`. Declares one function.

#### `void run_migrations(Database &database, const std::string &folder)`
"Run the `.sql` files of the folder that didn't run yet, in the order of their names."

### `src/db/migrations.cpp` — the migration runner

A migration is a `.sql` file that changes the database structure (create a table, add a column). The folder in the repo is `Ansekai/backend/migrations` (files like `001_accounts.sql`, `002_games.sql`). Main passes `ANSEKAI_SOURCE_DIR "/migrations"`, so the files are read from the source tree at start.

#### `kCreateTable`
SQL: `CREATE TABLE IF NOT EXISTS schema_migrations (name TEXT PRIMARY KEY, applied_at TIMESTAMPTZ NOT NULL DEFAULT now())`. This table records the file names that ran.

#### `kLock`, `kUnlock`
`SELECT pg_advisory_lock(7262341)` and `pg_advisory_unlock(7262341)`. A PostgreSQL advisory lock is a lock on a number you choose, held per connection. It stops two servers from running the same files at once. The second server waits at the lock, then sees the files are already recorded and skips them.

#### `kMigrationTimeout`
24 hours. A migration may rewrite a big table, or wait for the lock another server holds, so it does not use the normal request timeout.

#### `void ansekai::db::run_migrations(Database &database, const std::string &folder)`
1. Takes the advisory lock (`query` with the 24 h timeout).
2. Creates `schema_migrations` if missing.
3. Lists files in `folder` whose extension is `.sql` with `std::filesystem::directory_iterator` (throws `filesystem_error` if the folder is missing), and sorts the paths. The sort is by full path text, so names like `001_...` must keep zero-padded numbers to order right.
4. For each file: if its name is already in `schema_migrations`, skip. Otherwise read the whole file, then `BEGIN`, run the file with `execute` (many statements allowed), insert the name into `schema_migrations`, `COMMIT`. On any exception it runs `ROLLBACK` and rethrows. So a file runs whole or not at all (PostgreSQL DDL is transactional). Then it prints `migration applied: <name>`.
5. Releases the lock with `kUnlock`.

Edge cases: if a migration throws, the function exits without running `kUnlock`; the lock is held until the connection closes (the exception normally stops server start-up, so the process ends). The `ROLLBACK` itself uses the default timeout. A migration file containing its own `COMMIT` or `BEGIN` would break the "whole or not at all" rule. If the file cannot be opened, the stream is empty and an empty SQL is run and recorded as applied (unclear: no check for open failure in the code). Caller: `src/main.cpp` only.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kUniqueViolation` | `"23505"` | SQLSTATE checked by `unique_violation()` |
| `kUnavailable` | `"08006"` | SQLSTATE this module uses for its own connection errors |
| `kStatementTimeout` / `kLockTimeout` | `"57014"` / `"55P03"` | SQLSTATEs checked by `too_slow()` |
| `kAwayFor` | 1 s | how long all threads fail fast after a failure; also the retry sleep in `wait_for_database` |
| `g_timeout` | 30000 ms default | default query timeout; set by `configure()` from `config.database_timeout_seconds` |
| connect timeout | `max(2, g_timeout seconds)` | libpq `connect_timeout` (a value inside the URL wins) |
| `kCreateTable` | SQL | creates `schema_migrations` |
| advisory lock key | `7262341` | migration lock number |
| `kMigrationTimeout` | 24 h | timeout for lock, migration file and its COMMIT |
| savepoint name | `ansekai_<depth>` | nested transaction savepoints |
| print interval | 10 s | how often `wait_for_database` writes its waiting message |
| `config.database_url`, `database_timeout_seconds`, `database_wait_seconds` | from config | the settings fed in by `main.cpp` (defined outside this module) |

## Things that bite

- Never use `Database` on a Tsunagi network thread. It blocks.
- One connection per thread (`thread_local`). Never share a `Database &` between threads. Do not store the reference long: it can be reset when found dead.
- `configure()` must run before the first `thread_connection()`, and the globals have no lock.
- `query()` takes one statement only. For many statements use `execute()`, which takes no parameters.
- All values are strings. A `Value` that is `nullopt` is NULL; `*value` on NULL is undefined behavior, so check first.
- A timeout or lost connection marks the connection broken and triggers a 1-second "away" for all threads: other threads get `unavailable()` errors even if their own connection was fine. Handle `unavailable()` as "try again later".
- `Transaction` destructor rolls back; forgetting `commit()` silently loses work. Nested `Transaction` only undoes its own part with a savepoint; an inner `commit()` does not persist anything until the outer commits.
- If `commit()` throws, the destructor still rolls back.
- `transaction_depth` is per connection. A connection that broke connects again only after the outermost `Transaction` ended, and starts at 0.
- Code that catches a `DatabaseError` in the middle of a transaction can't go on as if nothing was: `thread_connection()` or `commit()` throws after it. To try something that may fail, put a `Transaction` of its own around it, its savepoint takes only that part back.
- Migrations are append-only (project rule): never edit a file that may have run; add the next number. The runner only checks the file name, never the content.
- Migration file names sort as text: keep three-digit zero padding.
- A failing migration stops start-up and leaves the advisory lock until the connection closes.
- `execute()` is not counted in metrics, `query()` is.

## How to change it

- **Add a new table or column:** create a new file in `Ansekai/backend/migrations/` with the next number (for example the one after the highest `NNN_name.sql`). Do not change old files. Do not put `BEGIN`/`COMMIT` in it. It runs at the next start through `run_migrations`.
- **Run code atomically:** `auto &db = ansekai::db::thread_connection(); ansekai::db::Transaction tx(db); db.query(...); db.query(...); tx.commit();`
- **Keep a limit when requests come at once:** open a `Transaction`, call `line_up(db, "things:" + game)`, count, insert, commit.
- **Handle a "name taken" case:** wrap the `INSERT` in `try { ... } catch (const ansekai::db::DatabaseError &error) { if (!error.unique_violation()) throw; ... }`, as in `src/auth/accounts.cpp`.
- **Change the default timeout or wait:** these come from the config (`database_timeout_seconds`, `database_wait_seconds`) read in `src/main.cpp`; a per-call timeout is the third argument of `query()` / second of `execute()`.
- **Add a new error check helper:** add a method to `DatabaseError` in `database.hpp`, define it in `database.cpp` next to `unavailable()`, comparing `state_` to the SQLSTATE (list: PostgreSQL docs, "Error Codes").
