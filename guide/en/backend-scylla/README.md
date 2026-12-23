# backend-scylla: module index

## What this module is

Ansekai is the game backend platform. It runs as one "main" server plus several "node" servers (more nodes in more regions). Some numbers must be the same on every server: how much each account used, and the log lines of games. These live in ScyllaDB, a database that speaks the Cassandra protocol.

`backend-scylla` is the small client that talks to ScyllaDB. It is one header and one .cpp file wrapped around the DataStax C driver (`cassandra.h`). It does four things:

1. Connects in the background, with a login and TLS when the cluster has them, and builds the keyspace (a Cassandra "database") and the tables from the `.cql` files.
2. Tells the rest of the code if ScyllaDB is usable (`enabled`, `connected`, `probe`) and what is wrong with it (`problem`).
3. Runs one CQL statement (CQL is the Cassandra version of SQL) with bound values (`query`).
4. Turns every returned column into text.

It is not the main database. Postgres is (see `backend-db`). If `.env` has no ScyllaDB host, the module stays off and the servers keep usage and logs for themselves.

## Where it sits

```
main.cpp ---- start() ----> scylla ----> ScyllaDB cluster
usage/usage.cpp, usage/accounts.cpp, usage/shared.cpp --- query(), connected() --->|
network/network.cpp ------------------- probe(), problem(), login_changed()
logs/logs.cpp ------------------------- query(), enabled() ----->|
site/alerts.cpp ----------------------- probe(), enabled(), connected()
site/observe.cpp ---------------------- enabled(), connected()
```

- Who calls it: `main.cpp` (once, at start), `usage` (account and monthly numbers), `network/network.cpp` (the databases of each server and the login on the Network page), `logs` (game log lines), `site/alerts.cpp` (health check and the "scylla" alert), `site/observe.cpp` (admin JSON).
- What it calls: the DataStax driver, `core/config.hpp` (the `scylla_*` settings), `site::settings` (the login of the admin side), and the files in `Ansekai/backend/cql/`.

## Files

| File | What it holds | Where in the parts |
|---|---|---|
| `Ansekai/backend/include/ansekai/scylla/scylla.hpp` | Public API: `Uuid`, `Value`, `Row`, `Rows`, `start`, `login_changed`, `problem`, `enabled`, `connected`, `probe`, `query` | [part-1.md](part-1.md#ansekaibackendincludeansekaiscyllascyllahpp--the-public-api) |
| `Ansekai/backend/src/scylla/scylla.cpp` | The implementation: constants, driver pointer aliases, `Connection`, state, `login`, `error_of`, `went_away`, `done`, `text_of`, `run`, `apply_schema`, `use_tls`, `connect`, `keep_connected`, and the public functions | [part-1.md](part-1.md#ansekaibackendsrcscyllascyllacpp--the-implementation) |
| `Ansekai/backend/cql/001_usage.cql`, `002_logs.cql`, `003_compute.cql`, `004_signed.cql` | The tables (`account_usage`, `monthly_usage`, `game_logs`, `monthly_compute`, `signed_usage`) | listed under [Settings and limits](part-1.md#settings-constants-and-limits); schema design is in `backend-usage` and `backend-logs` |
| Constants table | timeouts, retry, consistency, `.env` names | [part-1.md](part-1.md#settings-constants-and-limits) |
| Pitfalls | blocking, text columns, schema rules | [part-1.md](part-1.md#things-that-bite) |
| Recipes | add a table, a value type, a setting | [part-1.md](part-1.md#how-to-change-it) |

Architecture view (flows, threads, failures): [ARCHITECTURE.md](../../../backend/src/scylla/ARCHITECTURE.md).

## Key concepts

- Keyspace: the Cassandra word for a database. Created with `IF NOT EXISTS` and `NetworkTopologyStrategy`.
- Replication: `ANSEKAI_SCYLLA_REPLICATION` copies per datacenter (default 1, use 3 on a real cluster).
- LOCAL_QUORUM: the consistency of every `query`; a majority of copies in the local datacenter must answer.
- Login: the one the admin typed on the Network page counts, then `ANSEKAI_SCYLLA_USER` and `ANSEKAI_SCYLLA_PASSWORD`. A new one opens a new connection, the old one works until that is ready, and `problem` says when the new one isn't taken. The user needs the right to make the keyspace and its tables.
- TLS: `ANSEKAI_SCYLLA_CA` turns it on, the certificate of the cluster has to be signed by it. Use a CA made for this cluster.
- `ready`: the schema is in place. Before that every `query` returns empty.
- `answering`: the last statement got an answer. Outage-like errors set it false, any success sets it true again. `connected()` is `ready && answering`. After such an error nobody asks the cluster for 2 seconds: a page that needs five answers waits for the first one only.
- Empty optional versus empty `Rows`: no optional means failure (any reason); empty `Rows` means success with zero rows (for example an INSERT).
- Everything is text: numbers and timestamps (milliseconds) come back as strings.
- Append-only schema: every start re-runs all `cql/*.cql` files, so statements must be `IF NOT EXISTS`, and a new table goes into a new numbered file.
- Never call `query` or `probe` from a Tsunagi network thread (Tsunagi is the io_uring network engine). They can block up to 6 seconds.

## Reading order for a newcomer

1. "What this part is" and "How it works from start to finish" in [part-1.md](part-1.md).
2. The header entries (`Uuid`, `Value`, `Row`, `Rows`, the seven functions).
3. The `.cpp`: `done`, then `query`, then `apply_schema`, `connect`, `keep_connected` and `start`.
4. "Things that bite".
5. Then read [ARCHITECTURE.md](../../../backend/src/scylla/ARCHITECTURE.md), and the callers in `backend-usage` and `backend-logs`.
