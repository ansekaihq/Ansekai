# ARCHITECTURE: scylla

Detailed per-symbol notes: [part-1.md](../../../guide/en/backend-scylla/part-1.md). Index: [README.md](../../../guide/en/backend-scylla/README.md).

## Purpose

A thin client for ScyllaDB (Cassandra compatible) used by Ansekai servers ("main" and "node") to share usage numbers and game logs. It logs in and speaks TLS when the cluster asks for it. One .cpp (`scylla.cpp`), one header (`include/ansekai/scylla/scylla.hpp`), plus schema files in `Ansekai/backend/cql/`.

## Parts and how they talk

```
 main.cpp --start()--> [ start ] --spawns--> [ keep_connected thread ] <--login_changed()-- network.cpp
                                                |  connect(login())
                                                v
                        [ connect ] -> [ run ] -> [ apply_schema ] (cql/*.cql)
                                          |             |
                                          +-----> [ done ] <------ [ query ] <-- usage, logs, probe
                                                   |  (sets `answering`)
                                                   v
                                           DataStax driver -> ScyllaDB
```

- `start`: reads `Config`, keeps the login of `.env`, spawns the detached thread `keep_connected`.
- `keep_connected`: connects with the login that counts, again after each new login; the old connection works until the new one is ready.
- `login`: the login of the admin side (`site::settings`), else the one of `.env`.
- `connect`: a new `Connection` with login, TLS (`use_tls`) and timeouts, opens the session, runs `CREATE KEYSPACE IF NOT EXISTS`, `USE`, then `apply_schema`.
- `apply_schema`: lists `*.cql`, sorts by name, strips `--` lines, splits on `;`, runs each piece with `run`.
- `run`: a statement with no bound values and no result.
- `query`: the public statement path with bound values and results as text.
- `done`: the single place that waits on a future, logs errors and updates `answering`.
- `text_of`: column to text.
- `enabled`, `connected`, `probe`, `problem`: status for callers.

## Main data flows

Startup:

```
start -> hosts empty? -> return (enabled() false)
      -> configured=true, login of .env kept
      -> thread: connect(login()) every 5 s until it works;  ready=true; "scylla ready, keyspace X"
                 then sleep until login_changed(); another login -> connect again, swap the connection
```

A query:

```
caller thread -> query(cql, values)
   silent less than 2 s ago, or no connection -> nullopt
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

All state is in memory in `scylla.cpp`, in an anonymous namespace: `current` (a shared `Connection` with its cluster and session), `last_problem`, `login_problem`, `env_login`, atomics `configured`, `ready`, `answering` (starts true), `away_until`. The login of the admin side is in `site_settings` (`scylla_user`, `scylla_password`, locked), the main hands it to its nodes. The data itself lives in ScyllaDB (tables from `cql/001_usage.cql`, `002_logs.cql`, `003_compute.cql`, `004_signed.cql`). The only files read are the `.cql` files, at start. Settings come from `.env` through `core/config`: `ANSEKAI_SCYLLA_HOSTS`, `_PORT` (9042), `_KEYSPACE` (`ansekai`), `_REPLICATION` (1), `_DATACENTER` (empty), `_USER`, `_PASSWORD`, `_CA` (empty).

## Threads and locks

- `mutex` guards `current`, `last_problem`, `login_problem` and `look_again`; it is never held during a call to the cluster by `query`. The flags are `std::atomic`.
- One detached thread, `keep_connected`, for the life of the process; the condition variable `login_wakes` wakes it. It is never joined.
- `query` and `probe` run on the caller's thread and block (the driver itself has its own I/O threads). Callers must not be Tsunagi network threads.
- A `Connection` is shared by pointer: a statement keeps the one it started on, so a new login never frees a session in use. `start` must be called once. (unclear: concurrent `query` calls are safe in the driver per its docs; this code adds no locking of its own.)

## How it fails and recovers

- No hosts: feature off, callers fall back to local storage (for example `logs`).
- ScyllaDB down at boot: server still boots, the thread retries every 5 s (`kRetryPeriod`); `query` returns nullopt until there is a connection. `problem()` says why, like a wrong password; the Network page shows it for every server.
- A new login isn't taken while the old connection works: the servers go on with the one before, `problem()` says so beside "connected" and it is tried again every 5 s. The tries don't touch `answering`.
- Failure while connected: timeouts, "no hosts", unavailable, read/write timeout or overloaded set `answering=false` and nobody asks for 2 seconds (`kRestAfterSilence`), `probe` excepted; the next success sets it true, so `connected()` recovers without restart. The driver reconnects by itself.
- Other errors (a wrong statement) are logged to stderr but do not flip `answering`.
- Schema folder unreadable or file unopenable: `apply_schema` returns false, the attempt is retried, never a crash.
- A failed schema step frees the connection, the next attempt makes a new one.

## Security boundaries

- Values are always bound (`?`), never pasted into CQL. Injection is not possible through values.
- Exceptions that are pasted into CQL: `scylla_keyspace` and `scylla_replication` (from `.env`, trusted) and `.cql` files (from the source tree). Statement text is logged (first 60 characters) on errors, so no secrets in CQL.
- A `Uuid` value is checked with `cass_uuid_from_string`; bad text makes `query` return nullopt without sending anything.
- A cluster with a login gets the user and password of the Network page or of `.env`. `ANSEKAI_SCYLLA_CA` turns TLS on and the certificate of the cluster has to be signed by it: use a CA made for this cluster. The user needs the right to make the keyspace and its tables. The password is never logged and never sent back to the panel.
- What servers say about use is signed row by row (`usage/shared.cpp`), so writing to ScyllaDB is not enough to speak for a server. In a network without ScyllaDB the same rows go over the main (`usage/member_store.cpp`), nothing here is asked then.

## Performance limits

- Driver connect timeout 3000 ms, request timeout 5000 ms, `done` waits 6 s.
- Consistency LOCAL_QUORUM for all queries.
- Every `query` blocks its thread until the answer; results are fully copied into `Rows` as strings (no paging code here).
- Driver log level ERROR to avoid log floods.

## How it is tested

There are no C++ unit test files for this module (the `backend/tests/*_test.cpp` files do not name it). It is covered by the end-to-end suite in `backend/tests/e2e`: `__main__.py` starts the servers with `ANSEKAI_SCYLLA_*` set to a fault proxy (`SCYLLA_PROXY_PORT`) and keyspace `ansekai_test`; `harness.py` has `cql` and `scylla_rows` helpers; `faults.py` has `test_scylla_outage`; `network.py` has `test_databases` (the login on the Network page), `test_scylla_login` (against a cluster that asks for a login, only with `E2E_SCYLLA_LOGIN`) and rows nobody signed in `test_quotas`. CI (`.github/workflows/backend.yml`, `.github/scripts/backend-ci.sh`) starts a `scylladb/scylla` container for them. Set `E2E_NO_SCYLLA` to run without it.

## How to add / change

- New table: new numbered file in `Ansekai/backend/cql/` (for example `005_x.cql`), `CREATE TABLE IF NOT EXISTS ...;`, comments start with `--` at line start, no `;` inside strings. Never edit old files.
- Use it: `ansekai::scylla::query("... ?", {value})` from a non-network thread; test `.has_value()`; parse columns from text.
- New bound type: extend `Value` in `scylla.hpp` and the bind chain in `query`.
- New column type: add a `case` in `text_of`.
- New setting: field in `core/config.hpp`, `env_or` in `core/config.cpp`, use it in `connect`.
- Add a test: extend the e2e steps in `backend/tests/e2e/__main__.py`.
