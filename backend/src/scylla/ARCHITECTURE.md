# ARCHITECTURE: scylla

Detailed per-symbol notes: [part-1.md](../../../guide/en/backend-scylla/part-1.md). Index: [README.md](../../../guide/en/backend-scylla/README.md).

## Purpose

A thin client for ScyllaDB (Cassandra compatible) used by Ansekai servers ("main" and "node") to share usage numbers and game logs. One .cpp (`scylla.cpp`), one header (`include/ansekai/scylla/scylla.hpp`), plus schema files in `Ansekai/backend/cql/`.

## Parts and how they talk

```
 main.cpp --start()--> [ start ] --spawns--> [ retry thread ]
                                                |  connect()
                                                v
                        [ connect ] -> [ run ] -> [ apply_schema ] (cql/*.cql)
                                          |             |
                                          +-----> [ done ] <------ [ query ] <-- usage, logs, probe
                                                   |  (sets `answering`)
                                                   v
                                           DataStax driver -> ScyllaDB
```

- `start`: reads `Config`, builds `cluster` and `session` objects, spawns the detached retry thread.
- `connect`: opens the session, runs `CREATE KEYSPACE IF NOT EXISTS`, `USE`, then `apply_schema`.
- `apply_schema`: lists `*.cql`, sorts by name, strips `--` lines, splits on `;`, runs each piece with `run`.
- `run`: a statement with no bound values and no result.
- `query`: the public statement path with bound values and results as text.
- `done`: the single place that waits on a future, logs errors and updates `answering`.
- `text_of`: column to text.
- `enabled`, `connected`, `probe`: status for callers.

## Main data flows

Startup:

```
start -> hosts empty? -> return (enabled() false)
      -> configured=true, cluster/session, timeouts, optional DC-aware balancing
      -> thread: while(!connect()) sleep 5 s;  ready=true; "scylla ready, keyspace X"
```

A query:

```
caller thread -> query(cql, values)
   ready? no -> nullopt
   statement + LOCAL_QUORUM + bind (string/int64/bool/Uuid; bad uuid -> nullopt)
   execute -> done(): wait <= 6 s
        timeout/error -> nullopt (answering may become false)
        ok -> rows: for each row, each column -> text_of -> Row
   -> Rows (possibly empty = success)
```

Health:

```
alerts.cpp check -> probe() = query("SELECT now() FROM system.local")
   two misses in a row -> alert "scylla"; first hit -> clear
```

## State and where it lives

All state is in memory in `scylla.cpp`, in an anonymous namespace: `cluster`, `session` (raw driver objects, never freed), atomics `configured`, `ready`, `answering` (starts true). The data itself lives in ScyllaDB (tables from `cql/001_usage.cql`, `002_logs.cql`, `003_compute.cql`). The only files read are the `.cql` files, at start. Settings come from `.env` through `core/config`: `ANSEKAI_SCYLLA_HOSTS`, `_PORT` (9042), `_KEYSPACE` (`ansekai`), `_REPLICATION` (1), `_DATACENTER` (empty).

## Threads and locks

- No mutex. The flags are `std::atomic<bool>`.
- One detached retry thread, alive only until the first successful connect. It is never joined.
- `query` and `probe` run on the caller's thread and block (the driver itself has its own I/O threads). Callers must not be Tsunagi network threads.
- `cluster` and `session` are plain pointers written in `start` before the thread starts and never changed after. `start` must be called once. (unclear: concurrent `query` calls are safe in the driver per its docs; this code adds no locking of its own.)

## How it fails and recovers

- No hosts: feature off, callers fall back to local storage (for example `logs`).
- ScyllaDB down at boot: server still boots, the thread retries every 5 s (`kRetryPeriod`); `query` returns nullopt until `ready`.
- Failure while connected: timeouts, "no hosts", unavailable, read/write timeout or overloaded set `answering=false`; the next success sets it true, so `connected()` recovers without restart. The driver reconnects by itself.
- Other errors (a wrong statement) are logged to stderr but do not flip `answering`.
- Schema folder unreadable or file unopenable: `apply_schema` returns false, the attempt is retried, never a crash.
- Reconnect after a failed schema step calls `cass_session_connect` again on the same session. (unclear: the driver's reaction is not guarded in code.)

## Security boundaries

- Values are always bound (`?`), never pasted into CQL. Injection is not possible through values.
- Exceptions that are pasted into CQL: `scylla_keyspace` and `scylla_replication` (from `.env`, trusted) and `.cql` files (from the source tree). Statement text is logged (first 60 characters) on errors, so no secrets in CQL.
- A `Uuid` value is checked with `cass_uuid_from_string`; bad text makes `query` return nullopt without sending anything.
- No TLS or authentication is configured in this file. (unclear: no credentials or SSL setters appear in the code.)

## Performance limits

- Driver connect timeout 3000 ms, request timeout 5000 ms, `done` waits 6 s.
- Consistency LOCAL_QUORUM for all queries.
- Every `query` blocks its thread until the answer; results are fully copied into `Rows` as strings (no paging code here).
- Driver log level ERROR to avoid log floods.

## How it is tested

There are no C++ unit test files for this module (the `backend/tests/*_test.cpp` files do not name it). It is covered by the end-to-end suite in `backend/tests/e2e`: `__main__.py` starts the servers with `ANSEKAI_SCYLLA_*` set to a fault proxy (`SCYLLA_PROXY_PORT`) and keyspace `ansekai_test`; `harness.py` has `cql` and `scylla_rows` helpers; `faults.py` has `test_scylla_outage`. CI (`.github/workflows/backend.yml`, `.github/scripts/backend-ci.sh`) starts a `scylladb/scylla` container for them. Set `E2E_NO_SCYLLA` to run without it.

## How to add / change

- New table: new numbered file in `Ansekai/backend/cql/` (for example `004_x.cql`), `CREATE TABLE IF NOT EXISTS ...;`, comments start with `--` at line start, no `;` inside strings. Never edit old files.
- Use it: `ansekai::scylla::query("... ?", {value})` from a non-network thread; test `.has_value()`; parse columns from text.
- New bound type: extend `Value` in `scylla.hpp` and the bind chain in `query`.
- New column type: add a `case` in `text_of`.
- New setting: field in `core/config.hpp`, `env_or` in `core/config.cpp`, use it in `start` or `connect`.
- Add a test: extend the e2e steps in `backend/tests/e2e/__main__.py`.
