# backend-db: the PostgreSQL door

## What this module is

Ansekai is a game backend. It keeps accounts, games, rooms, plugins and more in PostgreSQL. `backend-db` is the only code that talks to that database. Everything else in the backend asks this module.

Words used here:

- **Ansekai**: the game backend product.
- **Tsunagi**: the io_uring network engine. Its threads must never block.
- **main**: the main Ansekai server process, the one that owns the database connection setup.
- **libpq**: the official PostgreSQL C client library.
- **SQLSTATE**: a 5-character error code PostgreSQL sends with each error. `23505` means unique violation; codes starting with `08` mean connection problems.
- **migration**: a `.sql` file that changes the database structure (a new table, a new column).

The module has four files and gives you:

1. `Database`: one connection. `query()` runs SQL with values and returns rows of text.
2. `Transaction`: a scope guard. No `commit()` means the work is undone. Nested ones become savepoints.
3. Per-thread connections: `configure()`, `thread_connection()`, `wait_for_database()`.
4. `run_migrations()`: runs the `.sql` files that have not run yet.

## Where it sits

```
 HTTP handlers, loops, rooms, plugins, usage, storage, site ...   (about 40 callers in src/)
            |  thread_connection(), query(), Transaction
            v
        backend-db  (this module)  --- metrics::query() ---> backend-metrics
            |  libpq (non-blocking + poll)
            v
        PostgreSQL

 src/main.cpp (start): configure -> wait_for_database -> run_migrations
 backend/migrations/*.sql  --read by-->  run_migrations   (see ../backend-migrations/README.md)
```

- Who calls it: almost every folder under `backend/src/` (`auth`, `games`, `rooms`, `loops`, `players`, `site`, `storage`, `usage` ...) and `src/main.cpp`. The HTTP router (`http/router.cpp`) turns an `unavailable()` error into a 503.
- What it calls: libpq, `poll()`, and `ansekai::metrics::query()` to report each query.

## Files

| File | What it holds | Where to read |
|---|---|---|
| `include/ansekai/db/database.hpp` | `DatabaseError`, `Value`/`Row`/`Rows`, `Database`, `Limits`, `Transaction`, `id`, `line_up`, `configure`, `thread_connection`, `wait_for_database` | [part-1](part-1.md#includeansekaidbdatabasehpp--public-api-of-the-database) |
| `src/db/database.cpp` | the implementation: timeouts with `poll()`, the "away" flag, result reading, per-thread connection | [part-1](part-1.md#srcdbdatabasecpp--the-implementation) |
| `include/ansekai/db/migrations.hpp` | declares `run_migrations` | [part-1](part-1.md#includeansekaidbmigrationshpp--migration-entry-point) |
| `src/db/migrations.cpp` | the migration runner, advisory lock, `schema_migrations` table | [part-1](part-1.md#srcdbmigrationscpp--the-migration-runner) |

Also in part-1: [constants and limits](part-1.md#settings-constants-and-limits), [things that bite](part-1.md#things-that-bite), [how to change it](part-1.md#how-to-change-it).

Source files: [database.hpp](../../../backend/include/ansekai/db/database.hpp), [migrations.hpp](../../../backend/include/ansekai/db/migrations.hpp), [database.cpp](../../../backend/src/db/database.cpp), [migrations.cpp](../../../backend/src/db/migrations.cpp). Design: [ARCHITECTURE.md](../../../backend/src/db/ARCHITECTURE.md).

## Key concepts

- **One connection per thread.** `thread_connection()` gives each thread its own `Database`, made the first time it is asked. `Database` is not thread safe. The object stays the same for the life of the thread, a connection that broke connects again inside of it, but never in the middle of a transaction.
- **It blocks.** A query waits for PostgreSQL. Never use it on a Tsunagi network thread.
- **Everything is text.** A `Value` is `std::optional<std::string>`; `nullopt` is SQL NULL.
- **Limits of a transaction.** Code of games runs with `Limits`: PostgreSQL ends a statement that takes too long or waits too long for a row, `too_slow()` says so.
- **Ids are compared as ids.** `WHERE id = $1` with `db::id(text)`, never `id::text = $1`, which can't use the index.
- **Values travel apart from SQL.** `$1`, `$2` ... mean no SQL injection through `query()`.
- **Deadlines.** Every wait is a `poll()` with a deadline. A timeout marks the connection broken.
- **The "away" flag.** After a failure all threads fail fast for 1 second instead of each waiting a full timeout. Callers treat `unavailable()` as "try later".
- **Transactions are RAII.** The destructor rolls back unless `commit()` ran. All or nothing: `commit()` throws when a statement before it failed.
- **`line_up`** puts everyone who counts and then adds under one name in a line, for the rest of their transaction.
- **Migrations are append-only.** Never edit a file that may have run; add the next number.

## Reading order for a newcomer

1. [part-1: What this part is and How it works from start to finish](part-1.md#what-this-part-is).
2. `database.hpp`: the public API is small.
3. `database.cpp`: first the helpers (`went_away`, `throw_if_away`, `check`), then `results()`, then `query()`.
4. `Transaction` and `thread_connection()`.
5. `migrations.cpp` (short).
6. [Things that bite](part-1.md#things-that-bite), then [ARCHITECTURE.md](../../../backend/src/db/ARCHITECTURE.md).

Turkish version: [../../tr/backend-db/README.md](../../tr/backend-db/README.md).
