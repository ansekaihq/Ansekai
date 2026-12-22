# backend-scylla — part 1: the ScyllaDB client (scylla.hpp and scylla.cpp)

## What this part is

Ansekai is the game backend platform. A "main" server and several "node" servers run it. Some data (usage numbers per account and game logs) must be shared by every server in the network. That data lives in ScyllaDB, a Cassandra-compatible database. This module is the small client that talks to it.

It is a thin wrapper around the DataStax C driver (`cassandra.h`). It does four jobs: connect in the background and build the keyspace and tables, tell the rest of the code whether the cluster is usable, run one CQL statement with bound values, and turn every returned column into text. It is not Postgres. Postgres is the main database (see `backend-db`). Scylla is only for the shared usage and log tables.

Words used here. "Keyspace" is the Cassandra word for a database (a namespace of tables). "CQL" is the Cassandra query language, like SQL. "Quorum" means most replicas must answer. "Datacenter" is a group of servers in one place. `.env` is the settings file of the server. Tsunagi is the io_uring network engine, and its threads must never block, which matters below.

## How it works from start to finish

```
main.cpp
  scylla::start(config, ANSEKAI_SOURCE_DIR "/cql")
     |-- no hosts in .env? return (feature off, enabled() = false)
     |-- configured = true, make cluster + session objects
     `-- detached thread: loop { connect() } every 5 s until it works
              connect(): open session -> CREATE KEYSPACE -> USE -> apply_schema(cql/*.cql)
              then ready = true, print "scylla ready"

usage / logs code
  scylla::query("INSERT ... ?", {values})   -> optional<Rows>
  scylla::connected()   -> ready && answering
  scylla::probe()       -> one tiny query, refreshes `answering`
alerts.cpp: every check calls probe() and raises the "scylla" alert after 2 misses
observe.cpp: reports enabled/connected in the admin JSON
```

`start` returns at once. A server whose ScyllaDB is down still boots. The background thread keeps trying every 5 seconds. Until it succeeds, `ready` is false and `query` returns an empty optional.

## Files

### `Ansekai/backend/include/ansekai/scylla/scylla.hpp` — the public API

The header includes only `core/config.hpp` and standard headers. The driver header stays in the .cpp, so no other file needs the driver. Everything lives in `namespace ansekai::scylla`.

#### `struct Uuid`
A wrapper with one field, `text`. It exists so that a plain `std::string` (which binds as CQL text) can be told apart from a string that must bind as a CQL uuid. Example: `Uuid{user_id}` binds a uuid column; `std::string` binds a text column. Used in `usage/accounts.cpp` (the account usage read).

#### `using Value = std::variant<std::string, int64_t, bool, Uuid>`
One bound value for a `?` in a statement. Four kinds: text, 64-bit number, boolean, uuid. There is no double, no null and no timestamp type. Timestamps are set in CQL itself (`now()`, `toTimestamp(now())`).

#### `using Row = std::vector<std::optional<std::string>>`
One result row. Every column is text. An empty optional means SQL-style null (or a column the code could not turn into text).

#### `using Rows = std::vector<Row>`
All rows of a result.

#### `void start(const core::Config &config, const std::string &cql_folder)`
Starts the client (see the .cpp entry). Called once from `main.cpp` with the folder `ANSEKAI_SOURCE_DIR "/cql"`. Returns nothing.

#### `bool enabled()`
True if `.env` names a cluster at all (hosts not empty). It stays true even when the cluster is down. Callers: `logs/logs.cpp` (choose Scylla or local storage), `site/alerts.cpp`, `site/observe.cpp`.

#### `bool connected()`
True if the schema is in place and the last statement got an answer. The driver reconnects by itself, so this can flip back to true. Callers: `usage/usage.cpp` and `usage/accounts.cpp` (skip Scylla when false), `site/alerts.cpp` (the disk and service check) and `site/observe.cpp`.

#### `bool probe()`
Asks the cluster something tiny so `connected()` is fresh. It blocks up to one statement timeout.

#### `std::optional<Rows> query(std::string_view cql, const std::vector<Value> &values = {})`
Runs a statement at LOCAL_QUORUM. An empty optional means "no answer or error". It blocks, so never call it from a network thread.

### `Ansekai/backend/src/scylla/scylla.cpp` — the implementation

The file has file-level constants, then an anonymous namespace of private helpers and state, then the four public functions.

#### Using declarations `Rows`, `Value`
Short names for the types of the header.

#### Constants `kConnectTimeoutMs`, `kRequestTimeoutMs`, `kWaitMicros`, `kRetryPeriod`
See the constants table below.

#### Pointer aliases `FuturePointer`, `StatementPointer`, `ResultPointer`, `IteratorPointer`
`std::unique_ptr` types with the driver free function as deleter. They make sure each driver object is freed on every path, including early returns. Note `ResultPointer` holds a `const CassResult`.

#### State variables `cluster`, `session`, `configured`, `ready`, `answering`
- `cluster` and `session`: the raw driver objects, set once in `start`. Never freed (they live for the whole process).
- `configured`: atomic, true after `start` finds hosts. Backs `enabled()`.
- `ready`: atomic, set true by the background thread when the schema is done. Backs `query` and `connected()`.
- `answering`: atomic, starts true. `done()` sets it false when the cluster looks away and true on every success. Backs `connected()`.

#### `std::string error_of(CassFuture *future)`
Private. Reads the error message of a failed future into a `std::string`. Called only by `done`.

#### `bool done(CassFuture *future, std::string_view what)`
Private and central. Waits up to `kWaitMicros` for the future.
- Timeout: writes `scylla: <what> timed out` to stderr, sets `answering = false`, returns false.
- Error: writes `scylla: <what> failed: <message>`. Only the codes "no hosts available", "request timed out", "server unavailable", "server read timeout", "server write timeout" and "server overloaded" set `answering = false`. Any other error (for example a bad statement) is not an outage, so `answering` stays as it was. Returns false.
- Success: `answering = true`, returns true.
Callers: `run`, `connect`, `query`. `what` is the first 60 characters of the CQL for `run` and `query`, and the word `connect` for the session open, used in the log.
Edge case: log lines can show the start of a statement, so never put secrets in CQL text. Use bound values.

#### `std::optional<std::string> text_of(const CassValue *value)`
Private. Turns one column into text.
- null pointer or null value: empty optional.
- BIGINT, COUNTER, TIMESTAMP: decimal of the 64-bit number (timestamps are milliseconds since epoch).
- BOOLEAN: `"true"` or `"false"`.
- INT: decimal of the 32-bit number.
- UUID, TIMEUUID: usual dashed text via `cass_uuid_string`.
- anything else: tries `cass_value_get_string`; if that fails, empty optional. So text and varchar work; other types (double, blob, list, map) give empty or driver-dependent output. (unclear: what blob or collections return, only text-like types are used in the cql files.)
Called by `query` for each column.

#### `bool run(const std::string &cql)`
Private. Runs a statement with no bound values and no result reading, using the default consistency. It uses `cass_statement_new` (C string). Returns the result of `done`. Used for CREATE KEYSPACE, USE and schema statements. Not used for user data.

#### `bool apply_schema(const std::string &folder)`
Private. Builds the tables.
1. Lists files with extension `.cql` in the folder using an error_code (no exceptions). If the folder cannot be opened (for example no file descriptors left), it writes `scylla schema: can't read ...` and returns false. That makes the start attempt fail and be retried, never crash.
2. Sorts the paths, so files run in name order (`001_`, `002_`, ...).
3. For each file: opens it (failure writes `can't open` and returns false, so tables are never silently missing), drops every line that starts with `--` (comments), joins the rest, splits on `;`, and runs each non-blank piece through `run`. One failed statement stops everything and returns false.
The comment rule: only whole lines starting at column 0 with `--` are removed. An indented comment, or a semicolon inside a comment or string, would break the split. Every statement must end in a semicolon and say `IF NOT EXISTS`, so every server can run all files at every start.

#### `bool connect(const ansekai::core::Config &config, const std::string &folder)`
Private. One connection attempt. Opens the session (`cass_session_connect`), then `CREATE KEYSPACE IF NOT EXISTS <keyspace> WITH replication = {'class': 'NetworkTopologyStrategy', 'replication_factor': <n>}`, then `USE <keyspace>`, then `apply_schema`. The short-circuit `&&` stops at the first failure. The keyspace name is put into the string directly, so it comes from trusted `.env` only. Called by the retry thread in `start`.
Edge case: if connect succeeded but the schema failed, the next retry calls `cass_session_connect` again on the same session. (unclear: how the driver reacts to a second connect on an already connected session; the code does not guard it.)

#### `void start(const core::Config &config, const std::string &cql_folder)`
Public. If `scylla_hosts` is empty, returns and does nothing. Otherwise sets `configured`, sets the driver log level to ERROR (warnings, like a low replication factor on a dev machine, would flood the log), creates cluster and session, and sets contact points, port, connect timeout and request timeout. If `scylla_datacenter` is set, it uses DC-aware load balancing for that datacenter, with 0 hosts from remote datacenters and no remote use for local consistency (`cass_false`). Then starts a detached thread (it gets copies of `config` and the folder) that loops `connect` with a 5 second sleep, sets `ready = true` and prints `scylla ready, keyspace <name>`.
Side effects: a thread that is never joined, network connections, writes to Scylla (keyspace and tables), stdout and stderr lines. Calling `start` twice would leak and create a second thread (unclear: not guarded, called once from main).

#### `bool enabled()`
Returns `configured`.

#### `bool connected()`
Returns `ready && answering`.

#### `bool probe()`
Runs `SELECT now() FROM system.local` through `query` and returns whether an answer came. Because `query` goes through `done`, this updates `answering`. Called by the alert check in `site/alerts.cpp` when Scylla is enabled. Before `ready`, it returns false without touching the network.

#### `std::optional<Rows> query(std::string_view cql, const std::vector<Value> &values)`
Public. Steps:
1. If not `ready`, return empty.
2. Make a statement with `cass_statement_new_n` (pointer and size, so no zero terminator needed) and the number of `?` equal to `values.size()`.
3. Set consistency LOCAL_QUORUM (a majority of copies in the local datacenter).
4. Bind each value by variant type: string (`bind_string_n`), int64, bool, Uuid. For Uuid, the text is parsed with `cass_uuid_from_string`; if parsing fails it returns empty at once (no query is sent, and `answering` is not touched).
5. Execute and wait through `done`. Failure returns empty.
6. Read the result with an iterator; for every row, call `text_of` for every column and collect the texts.
7. Return the rows. A statement with no result rows (an INSERT) returns an empty `Rows`, which still is a value, so `has_value()` is the success test.
Blocks the calling thread up to 6 seconds. Callers: `usage/accounts.cpp` (account usage insert/select, monthly compute and usage inserts), `usage/usage.cpp` (monthly reads), `logs/logs.cpp` (game log insert and select), and `probe`.
Edge cases: the number of `?` must match the values, or the driver reports an error (logged, returns empty). A caller cannot tell a timeout from a bad statement; both are empty. The `string_view` is copied by the driver at bind time, so it needs only live during the call.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kConnectTimeoutMs` | 3000 | Driver connect timeout. |
| `kRequestTimeoutMs` | 5000 | Driver request timeout. |
| `kWaitMicros` | 6,000,000 (6 s) | How long `done` waits; slightly above the request timeout so the driver answers first. |
| `kRetryPeriod` | 5 s | Pause between failed connect attempts. |
| Consistency | LOCAL_QUORUM | For every `query`. |
| Driver log level | ERROR | Set in `start`. |
| `ANSEKAI_SCYLLA_HOSTS` | "" | Comma list of contact points. Empty turns the feature off. Config field `scylla_hosts`. |
| `ANSEKAI_SCYLLA_PORT` | 9042 | Config field `scylla_port`. |
| `ANSEKAI_SCYLLA_KEYSPACE` | `ansekai` | Config field `scylla_keyspace`. |
| `ANSEKAI_SCYLLA_REPLICATION` | 1 | Copies per datacenter; use 3 on a real cluster. |
| `ANSEKAI_SCYLLA_DATACENTER` | "" | Local datacenter. Empty lets the driver choose. |
| Schema folder | `ANSEKAI_SOURCE_DIR "/cql"` | Files `001_usage.cql`, `002_logs.cql`, `003_compute.cql` at the time of writing. |

## Things that bite

- Never call `query` or `probe` from a Tsunagi network thread. They block up to 6 seconds.
- `query` returns an empty optional for many different failures. Do not treat it as "no rows". Empty `Rows` means success with zero rows.
- `ready` becomes true only after the whole schema ran. Before that every query fails, even if the cluster is up.
- `connected()` can be true again later without a restart, because `answering` returns to true after any success.
- Every column is text. Parse numbers yourself. Timestamps are milliseconds as text.
- Schema files: each statement ends with `;` and uses `IF NOT EXISTS`; comment lines must start with `--` at the line start; no `;` inside strings. Once written, a file is run on every start, so add new tables in a new numbered file (the same append-only idea as the migrations).
- The keyspace name and replication number are pasted into CQL. They must come only from trusted `.env`.
- Bound values only support four types. A new type needs a change in both the `Value` variant and the bind chain in `query`.
- `start` has no stop function. The session and cluster are never freed.

## How to change it

1. Add a table: create the next numbered file in `Ansekai/backend/cql/` (for example `004_x.cql`) with `CREATE TABLE IF NOT EXISTS ...;`. Do not edit old files. It is applied at the next start by `apply_schema`.
2. Use it: call `ansekai::scylla::query("... ?", {value, ...})` from a non-network thread, check `.has_value()`, and read `Row` columns as text with `std::stoll` or similar.
3. Add a bound value type (for example double): add it to `Value` in `scylla.hpp`, add an `else if` with `std::get_if` and the right `cass_statement_bind_*` call in `query` in `scylla.cpp`.
4. Read a new column type: add a `case` in `text_of` in `scylla.cpp`.
5. Add a setting: add the field in `core/config.hpp`, read it with `env_or` in `core/config.cpp`, and use it in `start` or `connect`.
