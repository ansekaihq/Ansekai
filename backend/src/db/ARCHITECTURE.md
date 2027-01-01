# ARCHITECTURE: backend/src/db

The PostgreSQL layer of the Ansekai backend (Ansekai = the game backend; main = its main server process; Tsunagi = the io_uring network engine). Reference guide: [README](../../../guide/en/backend-db/README.md) and [part-1](../../../guide/en/backend-db/part-1.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## Parts and how they talk

```
 callers (http handlers, loops, rooms, usage, ...)
      |  thread_connection()  -> Database&
      v
 +-----------------------------+      +-------------------+
 | database.cpp                |----->| metrics::query()  |  (microseconds, failed?)
 |  globals: g_url g_timeout   |      +-------------------+
 |           g_away_until      |
 |  thread_local t_connection  |
 |  Database / Transaction     |----> libpq (PQsendQueryParams, PQflush, PQconsumeInput, poll)
 +-----------------------------+            |
      ^                                     v
      | Database&                      PostgreSQL
 +-----------------------------+
 | migrations.cpp              |  reads backend/migrations/*.sql, uses Database::query/execute
 +-----------------------------+
```

Headers: `include/ansekai/db/database.hpp` (forward-declares `pg_conn` and `pg_result` so libpq stays out of the header) and `migrations.hpp`.

## Main data flows

Start of the server (`src/main.cpp`):

```
configure(url, timeout) -> wait_for_database(seconds) -> run_migrations(thread_connection(), ANSEKAI_SOURCE_DIR "/migrations")
```

One query:

```
query(sql, values, timeout)
  Timed guard starts (reports to metrics on exit)
  broken_? -> throw 08006        throw_if_away()? -> throw 08006
  PQsendQueryParams (text params, text results)
  results(timeout):  PQflush loop (poll in/out)  ->  PQconsumeInput / PQisBusy / PQgetResult loop (poll in)
  check() every PGresult  (non-OK status -> DatabaseError(message, SQLSTATE))
  last result -> Rows of optional<string>
```

Transaction nesting:

```
depth 0: BEGIN [; SET LOCAL statement_timeout, lock_timeout when it has Limits] ... COMMIT / ROLLBACK
depth n: SAVEPOINT ansekai_n ... RELEASE SAVEPOINT ansekai_n / ROLLBACK TO SAVEPOINT ansekai_n
```

Migrations:

```
sorted *.sql files not in schema_migrations -> none: done, no lock
pg_try_advisory_lock(7262341), again every 2 s -> CREATE TABLE IF NOT EXISTS schema_migrations -> the list again
 -> BEGIN; execute(file); triggers of the log of changes for new columns; INSERT name; COMMIT   (any exception: ROLLBACK, rethrow)
 -> pg_advisory_unlock
```

## State and where it lives

| State | Where | Notes |
|---|---|---|
| `g_url`, `g_timeout` | process globals, no lock | written once by `configure()` before other threads start |
| `g_away_until` | `std::atomic<int64_t>` (steady-clock ns) | shared by all threads |
| `t_connection` | `thread_local std::unique_ptr<Database>` | one connection per thread |
| `broken_`, `transaction_depth` | inside each `Database` | one thread only |
| applied migrations | database table `schema_migrations` (`name`, `applied_at`) | the runner checks names only |
| migration SQL | files in `backend/migrations/` | read at start from the source tree, or by `ansekai --migrate` from a release |

The module writes no other files.

## Threads and locks

- No mutex in the module. Safety comes from one connection per thread and one atomic.
- `configure()` is not locked: call it before threads start.
- Calls block the calling thread, so they never belong on a Tsunagi network thread.
- The only cross-thread signal is `g_away_until`.
- Migrations use a PostgreSQL advisory lock (key `7262341`) so two servers do not migrate at once.
- `line_up(database, name)` takes `pg_advisory_xact_lock` on the hash of a name: limits that are counted and then filled (plugins, loops, templates, deploy keys, folders of a game) hold when many requests come at once. It lasts until the outermost transaction ends.

## How it fails and recovers

- Connect fails, send fails, wait times out, or the socket breaks: `broken_` is set and a `DatabaseError` with state `08006` is thrown. A failed connect and a wait that times out start a 1-second window for every thread (`went_away()`, `kAwayFor`). A connection that broke may be the only one: `connection_broke()` makes a new one first and starts the window only when that fails. The statement is never sent again here, it may have run.
- During that window `query()`, `execute()` and creating a connection throw `08006` at once.
- The next `thread_connection()` finds `alive()` false (also detects a connection closed while idle) and connects again inside the same `Database` (`connect_again`), so references to it stay good. While a `Transaction` is open it throws `08006` in place of that: the work before the break is gone, nothing after it may be kept.
- Statement errors keep PostgreSQL's SQLSTATE; the connection stays usable.
- `unavailable()` (state starts with `08`): there is no database now.
- `passes()`: the same work may go through a little later. That is `unavailable()`, `too_slow()`, `deadlock()`, `40001`, and the classes `53` (no room), `57P` (PostgreSQL stops or starts) and `58` (its files). `http/router.cpp` answers 503 `database_unavailable` for it, `main.cpp` retries the last write at shutdown, rooms and loops count no strike, and a trip of a room comes again. Everything else is wrong for good.
- `Database::failure()` is the statement that failed last since the transaction began: for whoever ran code that kept the error to itself.
- A statement that is only slow is ended by PostgreSQL itself (`statement_timeout`, a tenth of the timeout before the server would give up, 200 ms to 3 s): the caller gets `too_slow()`, the connection goes on and no other thread notices. Only a database that doesn't answer at all runs into the timeout here and counts as away.
- `too_slow()` (states `57014` and `55P03`): a statement passed the `Limits` of its transaction, or the time any statement has. `Limits` are never longer than that time: a held row would look like a database that is away, to every thread. The wait for a row ends a twentieth before the statement would, so `55P03` is a held row and `57014` a statement that is slow itself (`out_of_time()`). Only the transaction is over, a route answers 503 like for a database that is away; the runs of plugins and the steps of loops and rooms have such limits (`plugins::run_limits`, `plugins::step_limits`, `plugins::write_limits`).
- `Transaction` destructor rolls back and swallows `DatabaseError`. A rollback that couldn't be sent marks the connection `broken_`, its open transaction must not end up in the next one.
- `commit()` throws (`25P02`) when a statement of the transaction failed before, also when the code caught that error.
- A failed migration rolls back its file, rethrows, and leaves the advisory lock until the connection closes.
- A migration that needs a table somebody else holds, like the nightly backup, waits 3 s for it (`lock_timeout`), lets the others through and tries again, 24 h at the start of a server and half an hour as a step of a release. PostgreSQL ends the statement of a server that is gone within 5 s.
- A file that takes a column away, or gives it another type, while a trigger of the [log of changes](../office/ARCHITECTURE.md) names it (`2BP01`, `0A000`) runs once more with those triggers out of the way. They are made again in the same transaction. A log that can't follow is no reason to stop a migration.
- A server with nothing to run waits for no lock, so the release before opens while or after a newer one changed the database.

## Security boundaries

- Trusts: the config URL, the `migrations` folder content, and callers' SQL text (it is not checked).
- Checks: values go through the parameter protocol in `query()`, so they cannot alter SQL. `execute()` takes raw SQL with no values and must only get constant text.
- The migration runner trusts file contents and records only names.
- Error messages from PostgreSQL go into `what()`; the router logs them and answers 500 `internal_error` without them.

## Performance limits

- One in-flight statement per connection, one connection per thread.
- Default query timeout 30000 ms (from config), PostgreSQL ends a statement after 27 s of it; connect timeout `max(2, seconds of g_timeout)`.
- Migration timeout 24 hours, without a `statement_timeout`.
- All values are copied to strings; big results sit in memory as `Rows`.
- `execute()` is not counted in metrics; `query()` is.

## How it is tested

- `backend/tests/shares_test.cpp` `ids` tests `db::id`; the rest of the module has no unit test. `check_waits` in `backend/tests/e2e/server_code.py` holds a row from outside and sees a run end with `too_slow`. `test_slow_statement` in `faults.py` holds a table from outside: the call that needs it is told, the others go on.
- `tests/fuzz/machine.hpp` calls `configure()` with a nonexistent socket so database calls fail like an unavailable database.
- The end-to-end tests in `backend/tests/e2e` run a real server, which runs `wait_for_database` and `run_migrations`. The `deploy/test` run is described elsewhere (see [tests guide](../../../guide/en/backend-tests/README.md)).

## How to add / change

- **New table or column:** add `backend/migrations/NNN_name.sql` with the next number (three digits; names sort as text). Never edit an old file. No `BEGIN`/`COMMIT` inside.
- **Atomic work:** `Transaction tx(db); db.query(...); tx.commit();`, with `Limits` when it runs code of a game.
- **An id from outside:** `WHERE id = $1` with `db::id(text)`, a text that is no id finds no row.
- **A new limit of how many:** `Transaction`, `line_up` with a name of the game, count, insert, commit. Slow work before it.
- **Work that may meet another transaction in the opposite order:** `again_on_deadlock` around a transaction of its own, it runs up to three times.
- **Name already taken:** catch `DatabaseError` and test `unique_violation()`.
- **New error helper:** add a method to `DatabaseError` in `database.hpp`, define it in `database.cpp`, compare `state_`.
- **Change timeouts:** config values `database_timeout_seconds` and `database_wait_seconds` (read in `main.cpp`); per call, pass the `timeout` argument.
- **Change the away window:** `kAwayFor` in `database.cpp` (also the retry sleep of `wait_for_database`).
