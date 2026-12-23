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
     |-- configured = true, remember the login of .env
     `-- detached thread keep_connected(): connect(login()) every 5 s until it works
              connect(): cluster + session with login and TLS -> CREATE KEYSPACE -> USE -> apply_schema(cql/*.cql)
              then it becomes the current connection, ready = true, print "scylla ready"
              sleeps until login_changed(), a new login makes a new connection

usage / logs code
  scylla::query("INSERT ... ?", {values})   -> optional<Rows>
  scylla::connected()   -> ready && answering
  scylla::probe()       -> one tiny query, refreshes `answering`
network.cpp (Network page)
  scylla::login_changed(), scylla::problem()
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

#### `void login_changed()`
The login may be another one now, typed on the Network page or sent by the main. The background thread looks and connects again when it is. Callers: `store_join`, `node_rekey`, `refresh_key` and `admin_scylla` in `network/network.cpp`.

#### `std::string problem()`
What the cluster said last while it takes nothing, at most 200 letters. While a connection works it is empty, or says that the login typed last isn't taken and the one before is still in use. Shown on the Network page.

#### `bool enabled()`
True if `.env` names a cluster at all (hosts not empty). It stays true even when the cluster is down. Callers: `logs/logs.cpp` (choose Scylla or local storage), `site/alerts.cpp`, `site/observe.cpp`.

#### `bool connected()`
True if the schema is in place and the last statement got an answer. The driver reconnects by itself, so this can flip back to true. Callers: `usage/usage.cpp` and `usage/accounts.cpp` (skip Scylla when false), `site/alerts.cpp` (the disk and service check) and `site/observe.cpp`.

#### `bool probe()`
Asks the cluster something tiny so `connected()` is fresh. It blocks up to one statement timeout.

#### `std::optional<Rows> query(std::string_view cql, const std::vector<Value> &values = {})`
Runs a statement at LOCAL_QUORUM. An empty optional means "no answer or error". It blocks, so never call it from a network thread.

### `Ansekai/backend/src/scylla/scylla.cpp` — the implementation

The file has file-level constants, then an anonymous namespace of private helpers and state, then the public functions.

#### Using declarations `Rows`, `Value`
Short names for the types of the header.

#### Constants `kConnectTimeoutMs`, `kRequestTimeoutMs`, `kWaitMicros`, `kRetryPeriod`, `kRestAfterSilence`
See the constants table below.

#### Pointer aliases `FuturePointer`, `StatementPointer`, `ResultPointer`, `IteratorPointer`
`std::unique_ptr` types with the driver free function as deleter. They make sure each driver object is freed on every path, including early returns. Note `ResultPointer` holds a `const CassResult`.

#### `struct Connection`
One login on the cluster: its own `CassCluster` and `CassSession`, freed together in the destructor. Shared by pointer: statements that still run on an old one end on it.

#### State variables `current`, `last_problem`, `login_problem`, `look_again`, `env_login`, `configured`, `ready`, `answering`, `away_until`
- `mutex` guards `current` (the connection that works), `last_problem` (why the cluster takes nothing), `login_problem` (why the login of now isn't taken while the connection of the one before works) and `look_again` (the login may have changed); `login_wakes` wakes the background thread.
- `env_login`: user and password of `.env`, set once in `start`.
- `configured`: atomic, true after `start` finds hosts. Backs `enabled()`.
- `ready`: atomic, set true by the background thread when the schema is done. Backs `connected()`.
- `answering`: atomic, starts true. `went_away()` sets it false, `done()` sets it true on every success. Backs `connected()`.
- `away_until`: atomic time, until then no statement is tried.

#### `connection()` and `login()`
`connection()` gives the current connection under the mutex. `login()` gives the pair user and password that counts: the one of the site settings when it has a user, else `env_login`.

#### `went_away()`
The cluster stays silent: `answering` is false and nobody asks for `kRestAfterSilence`, so threads of the server don't all wait for it.

#### `keep_problem(future)`
Keeps the first 200 letters of the error of a failed future, or "it didn't answer in time", for `problem()`.

#### `std::string error_of(CassFuture *future)`
Private. Reads the error message of a failed future into a `std::string`. Called by `done` and `keep_problem`.

#### `bool done(CassFuture *future, std::string_view what, bool in_use = true)`
Private and central. Waits up to `kWaitMicros` for the future. With `in_use` false it is a try with a new login (`connect` and `run`): it says nothing about the connection in use, so `answering` and `away_until` stay as they are.
- Timeout: writes `scylla: <what> timed out` to stderr, calls `went_away()`, returns false.
- Error: writes `scylla: <what> failed: <message>`. Only the codes "no hosts available", "request timed out", "server unavailable", "server read timeout", "server write timeout" and "server overloaded" call `went_away()`. Any other error (for example a bad statement) is not an outage, so `answering` stays as it was. Returns false.
- Success: `answering = true`, the rest is over (`away_until`), returns true.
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

#### `bool run(CassSession *session, const std::string &cql)`
Private. Runs a statement with no bound values and no result reading, using the default consistency. It uses `cass_statement_new` (C string). Returns the result of `done`; a failure goes to `keep_problem`. Used for CREATE KEYSPACE, USE and schema statements. Not used for user data.

#### `bool apply_schema(CassSession *session, const std::string &folder)`
Private. Builds the tables.
1. Lists files with extension `.cql` in the folder using an error_code (no exceptions). If the folder cannot be opened (for example no file descriptors left), it writes `scylla schema: can't read ...` and returns false. That makes the start attempt fail and be retried, never crash.
2. Sorts the paths, so files run in name order (`001_`, `002_`, ...).
3. For each file: opens it (failure writes `can't open` and returns false, so tables are never silently missing), drops every line that starts with `--` (comments), joins the rest, splits on `;`, and runs each non-blank piece through `run`. One failed statement stops everything and returns false.
The comment rule: only whole lines starting at column 0 with `--` are removed. An indented comment, or a semicolon inside a comment or string, would break the split. Every statement must end in a semicolon and say `IF NOT EXISTS`, so every server can run all files at every start.

#### `bool use_tls(CassCluster *cluster, const std::string &path)`
Private. Reads the PEM file of `ANSEKAI_SCYLLA_CA`, trusts it and turns TLS on with `CASS_SSL_VERIFY_PEER_CERT`: the certificate of the cluster has to be signed by it, so it is a CA made for this cluster. A file that can't be read becomes the problem of `problem()` and returns false.

#### `std::shared_ptr<Connection> connect(const core::Config &config, const std::string &folder, const Login &login)`
Private. One connection attempt with one login. Makes a new `Connection`; sets contact points, port, connect timeout and request timeout; the credentials when the login has a user; DC-aware load balancing when `scylla_datacenter` is set, with 0 hosts from remote datacenters and no remote use for local consistency (`cass_false`); TLS when `scylla_ca` is set. Opens the session (`cass_session_connect`), then `CREATE KEYSPACE IF NOT EXISTS <keyspace> WITH replication = {'class': 'NetworkTopologyStrategy', 'replication_factor': <n>}`, then `USE <keyspace>`, then `apply_schema`. Returns null at the first failure, and what was made is freed. The keyspace name is put into the string directly, so it comes from trusted `.env` only.

#### `void keep_connected(const core::Config &config, const std::string &folder)`
Private, the background thread. While the login that counts isn't the one in use it calls `connect`, every `kRetryPeriod` until it works; then the new connection takes the place of `current`, the problems are cleared, `ready` and `answering` are true and it prints `scylla ready, keyspace <name>`. With a connection the driver finds the cluster again by itself, so the thread sleeps until `login_changed`. Until a new login works the old connection stays, and `login_problem` says why the new one isn't taken; typing the old login again clears it. The old connection is closed after the mutex is free, because that waits for its last answers.

#### `void start(const core::Config &config, const std::string &cql_folder)`
Public. If `scylla_hosts` is empty, returns and does nothing. Otherwise sets `configured`, sets the driver log level to ERROR (warnings, like a low replication factor on a dev machine, would flood the log), keeps the login of `.env` in `env_login` and starts `keep_connected` on a detached thread (it gets copies of `config` and the folder).
Side effects: a thread that is never joined, network connections, writes to Scylla (keyspace and tables), stdout and stderr lines. Calling `start` twice would create a second thread (unclear: not guarded, called once from main).

#### `void login_changed()`
Sets `look_again` under the mutex and wakes `keep_connected`.

#### `std::string problem()`
`login_problem` when there is one: a connection that works with an old login ends with the next start, the admin has to know before that. Else `last_problem` while the cluster isn't `ready` or not answering, else empty.

#### `bool enabled()`
Returns `configured`.

#### `bool connected()`
Returns `ready && answering`.

#### `bool probe()`
Runs `SELECT now() FROM system.local` through `query` and returns whether an answer came. Because `query` goes through `done`, this updates `answering`. It ends the rest after a silence first (`away_until`): it is what finds out that the cluster is back. Called by the alert check in `site/alerts.cpp` when Scylla is enabled and by `databases_here` in `network/network.cpp`. Without a connection it returns false without touching the network.

#### `std::optional<Rows> query(std::string_view cql, const std::vector<Value> &values)`
Public. Steps:
1. Before `away_until`, or without a connection, return empty. Else take the current connection and keep it until the end.
2. Make a statement with `cass_statement_new_n` (pointer and size, so no zero terminator needed) and the number of `?` equal to `values.size()`.
3. Set consistency LOCAL_QUORUM (a majority of copies in the local datacenter).
4. Bind each value by variant type: string (`bind_string_n`), int64, bool, Uuid. For Uuid, the text is parsed with `cass_uuid_from_string`; if parsing fails it returns empty at once (no query is sent, and `answering` is not touched).
5. Execute and wait through `done`. Failure goes to `keep_problem` and returns empty.
6. Read the result with an iterator; for every row, call `text_of` for every column and collect the texts.
7. Return the rows. A statement with no result rows (an INSERT) returns an empty `Rows`, which still is a value, so `has_value()` is the success test.
Blocks the calling thread up to 6 seconds. Callers: `usage/accounts.cpp` (account usage insert/select, monthly compute and usage inserts), `usage/usage.cpp` (monthly reads), `usage/shared.cpp` (signed rows), `logs/logs.cpp` (game log insert and select), and `probe`.
Edge cases: the number of `?` must match the values, or the driver reports an error (logged, returns empty). A caller cannot tell a timeout from a bad statement; both are empty. The `string_view` is copied by the driver at bind time, so it needs only live during the call.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kConnectTimeoutMs` | 3000 | Driver connect timeout. |
| `kRequestTimeoutMs` | 5000 | Driver request timeout. |
| `kWaitMicros` | 6,000,000 (6 s) | How long `done` waits; slightly above the request timeout so the driver answers first. |
| `kRetryPeriod` | 5 s | Pause between failed connect attempts. |
| `kRestAfterSilence` | 2 s | How long nobody asks a cluster that just stayed silent. |
| Consistency | LOCAL_QUORUM | For every `query`. |
| Driver log level | ERROR | Set in `start`. |
| `ANSEKAI_SCYLLA_HOSTS` | "" | Comma list of contact points. Empty turns the feature off. Config field `scylla_hosts`. |
| `ANSEKAI_SCYLLA_PORT` | 9042 | Config field `scylla_port`. |
| `ANSEKAI_SCYLLA_KEYSPACE` | `ansekai` | Config field `scylla_keyspace`. |
| `ANSEKAI_SCYLLA_REPLICATION` | 1 | Copies per datacenter; use 3 on a real cluster. |
| `ANSEKAI_SCYLLA_DATACENTER` | "" | Local datacenter. Empty lets the driver choose. |
| `ANSEKAI_SCYLLA_USER`, `ANSEKAI_SCYLLA_PASSWORD` | "" | The login of the cluster. The one of the Network page counts before it. Config fields `scylla_user`, `scylla_password`. |
| `ANSEKAI_SCYLLA_CA` | "" | PEM file of the certificate that signed the one of the cluster, turns TLS on. Use a CA made for this cluster. Config field `scylla_ca`. |
| Schema folder | `ANSEKAI_SOURCE_DIR "/cql"` | Files `001_usage.cql`, `002_logs.cql`, `003_compute.cql`, `004_signed.cql` at the time of writing. |

## Things that bite

- Never call `query` or `probe` from a Tsunagi network thread. They block up to 6 seconds.
- `query` returns an empty optional for many different failures. Do not treat it as "no rows". Empty `Rows` means success with zero rows.
- `ready` becomes true only after the whole schema ran. Before that every query fails, even if the cluster is up.
- `connected()` can be true again later without a restart, because `answering` returns to true after any success.
- Every column is text. Parse numbers yourself. Timestamps are milliseconds as text.
- Schema files: each statement ends with `;` and uses `IF NOT EXISTS`; comment lines must start with `--` at the line start; no `;` inside strings. Once written, a file is run on every start, so add new tables in a new numbered file (the same append-only idea as the migrations).
- The keyspace name and replication number are pasted into CQL. They must come only from trusted `.env`.
- Bound values only support four types. A new type needs a change in both the `Value` variant and the bind chain in `query`.
- `start` has no stop function. A connection is freed when a new login took its place and the last statement on it ended, the current one never.
- The login needs the right to create the keyspace and its tables, `connect` runs the schema with it.

## How to change it

1. Add a table: create the next numbered file in `Ansekai/backend/cql/` (for example `005_x.cql`) with `CREATE TABLE IF NOT EXISTS ...;`. Do not edit old files. It is applied at the next start by `apply_schema`.
2. Use it: call `ansekai::scylla::query("... ?", {value, ...})` from a non-network thread, check `.has_value()`, and read `Row` columns as text with `std::stoll` or similar.
3. Add a bound value type (for example double): add it to `Value` in `scylla.hpp`, add an `else if` with `std::get_if` and the right `cass_statement_bind_*` call in `query` in `scylla.cpp`.
4. Read a new column type: add a `case` in `text_of` in `scylla.cpp`.
5. Add a setting: add the field in `core/config.hpp`, read it with `env_or` in `core/config.cpp`, and use it in `connect`.
