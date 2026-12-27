# Architecture of the migrations module

Plain words first. Ansekai (the game backend) keeps data in PostgreSQL and ScyllaDB. This module is the set of numbered SQL files (`backend/migrations/*.sql`, 001 to 198) and CQL files (`backend/cql/*.cql`, 001 to 004) that make and change the tables, plus the two small runners that apply them at start. Detailed per-migration notes: [part 1](../../guide/en/backend-migrations/part-1.md) and [part 2](../../guide/en/backend-migrations/part-2.md). Index: [README](../../guide/en/backend-migrations/README.md).

## 1. The parts and how they talk

| Part | Where | Job |
| --- | --- | --- |
| PostgreSQL runner | `ansekai::db::run_migrations` in `backend/src/db/migrations.cpp`, declared in `backend/include/ansekai/db/migrations.hpp` | applies new `.sql` files |
| Scylla runner | `apply_schema` (called by `connect`) in `backend/src/scylla/scylla.cpp` | applies all `.cql` files |
| SQL files | `backend/migrations/NNN_name.sql` | schema, triggers, data fixes, docs pages |
| CQL files | `backend/cql/NNN_name.cql` | Scylla keyspace tables |
| Caller | `backend/src/main.cpp` | runs both at start |
| Packaging | `deploy/release.sh` | copies `migrations`, `cql`, `mail` into the release |

Kinds of migration: (a) schema (tables, columns, CHECKs, indexes), (b) trigger and function (`add_storage`, `leave_storage`, `start_counters`, `keep_plan_history`, `world_file_gone`...), (c) data fix (069, 092, 103), (d) docs text (`*_docs.sql`, `UPDATE docs SET body = replace(...)` or `INSERT ... ON CONFLICT (slug) DO NOTHING`).

Constants in `migrations.cpp`: `kCreateTable` (creates `schema_migrations`), `kLock` / `kUnlock` (`pg_advisory_lock(7262341)`), `kMigrationTimeout` (24 hours; a migration may rewrite a big table or wait for another server's lock).

## 2. Main data flow

PostgreSQL, at every start of the server:

```
main.cpp
  db::configure -> db::wait_for_database
  -> run_migrations(thread_connection(), ANSEKAI_SOURCE_DIR "/migrations")
       pg_advisory_lock(7262341)         (waits up to 24 h)
       CREATE TABLE IF NOT EXISTS schema_migrations
       list *.sql, sort by file name
       for each file:
         SELECT 1 FROM schema_migrations WHERE name=$1  -> found: skip
         read the whole file
         BEGIN
           execute(file text)
           INSERT INTO schema_migrations(name)
         COMMIT            (exception -> ROLLBACK, rethrow)
         print "migration applied: <name>"
       pg_advisory_unlock(7262341)
  -> site::load, network::start ... (they need the tables)
```

Scylla, only if `config.scylla_hosts` is set:

```
scylla::start -> background std::thread
   loop: connect(...) until it returns true, sleep kRetryPeriod between tries
   connect: CREATE KEYSPACE IF NOT EXISTS (NetworkTopologyStrategy, replication from config)
            -> USE keyspace -> apply_schema(folder)
   apply_schema: *.cql sorted by name; drop lines starting with "--";
                 split by ';'; run each non-empty statement
```

## 3. State and where it lives

- Database: `schema_migrations` (one row per applied file) is the only state of the runner. All other tables are the product of the files.
- Files: the `.sql` and `.cql` folders, read from `ANSEKAI_SOURCE_DIR` (the source tree, or the copied folders of a release).
- Memory: only the sorted file list during a run. Scylla has no applied list.

## 4. Threads and locks

- PostgreSQL migrations run on the start thread (`thread_connection()`), one connection.
- The advisory lock `7262341` makes two servers that share one database migrate one after another. The second one sees every file already in `schema_migrations` and skips them.
- Scylla schema runs in its own thread, retried until it works. Servers may run the same `IF NOT EXISTS` statements at the same time.
- Note: `kUnlock` is called only on success. On an exception the lock is held by the connection until it closes (the server stops at that point; unclear: what closes the connection is not in this file).

## 5. How it fails and recovers

- A statement fails: `ROLLBACK`, the exception goes out of `run_migrations`, the server does not finish starting. Fix with a NEW migration only if the broken one already ran elsewhere; if it never committed, the file may be corrected (nothing recorded it).
- Crash in the middle: the transaction is gone, the name was not inserted, the file runs again next start.
- A migration that runs long: the 24 hour timeout covers it.
- Scylla not reachable: the server runs, the thread retries. Unreadable cql folder or file: `apply_schema` returns false and the thread retries.
- Docs `replace` that finds no text: nothing happens, no error (on purpose).
- Re-runnable pieces: triggers are dropped then created (139, 143, 177); columns use `IF NOT EXISTS` (041 repeats 040's column for this reason).

## 6. Security boundaries

- The files are trusted code: they run with the database account of the server. Nobody sends text to them at runtime.
- Names come from `directory_iterator` and go to the query as a parameter (`$1`), not into the SQL text.
- The schema stores secrets as hashes where it can (`sessions.token_hash`, OAuth hashes, `email_codes`); keys the server has to read again are columns. Those of the network (`member_private`, `ticket_private` and others, see `site/secrets.cpp`) and the passwords of the mail accounts of games (188) are locked with the key file of the server. A code of a player isn't stored at all (189).
- Only the main has `site_settings.ticket_private` and `network_members.secret`.

## 7. Performance limits

- Every start reads the list of files and does one `SELECT 1` per file. With 198 files this is small.
- A migration that rewrites a big table (backfills in 014, 020, 143) holds locks while it runs; others wait on `kLock`.
- Scylla: one partition is one game and one day for logs (`game_logs`), with a 30 day TTL and a 1 day compaction window, so partitions stay small.

## 8. How it is tested

(unclear: no unit test file names migrations.) What exists:
- `backend/tests/e2e/*.py` start the real server against a database, so every migration runs there. Which file covers what is not stated here.
- `deploy/test/run.sh` (Debian 13 docker pair) runs a full deploy, which includes the folders above.
- The unit tests in `backend/tests/` (`auth_test.cpp`, `billing_test.cpp`, `http_test.cpp`, `limits_test.cpp`, `realtime_test.cpp`, `rooms_test.cpp`, `thread_pool_test.cpp`, `tokens_test.cpp`) do not exercise the runner.

## 9. How to add or change

1. Next table or column: create `backend/migrations/197_name.sql` (next free three-digit number). Begin with a one-line `--` reason. Use `IF NOT EXISTS` when it is cheap. Update the C++ of the module that uses it.
2. Never edit a written migration, even to fix a typo; the dev server may have run it. This is why 041 exists.
3. Docs page change: new `NNN_name_docs.sql`, `UPDATE docs SET body = replace(body, $old$...$old$, $new$...$new$) WHERE slug = '...'`. Copy the old text exactly. New page: `INSERT INTO docs (slug, title, section, position, body, published) ... ON CONFLICT (slug) DO NOTHING`.
4. Widen a CHECK: drop and re-add it in a new file (see 006, 013, 051, 055, 079, 121).
5. Count new stored bytes: a bytes column and a helper like in 143, triggers for each statement like in 177 (a trigger for each row changes the same counter again for every row of a large delete), a backfill, and replace `leave_storage()` as a whole.
6. New Scylla table: new `backend/cql/00N_name.cql`, each statement ends with `;` and says `IF NOT EXISTS`, comments start a line with `--`. Never alter an old file.
7. Do not rely on Scylla for ALTERs; there is no applied list.
