# backend-plugins — part 3: plugin HTTP routes, runs, jobs and hooks

## What this part is

This part is one file: `backend/src/plugins/routes.cpp` (its public declarations live in `backend/include/ansekai/plugins/routes.hpp`). It is the glue between the outside world and the plugin virtual machine.

Some words first. **Ansekai** is the game backend. A **game** is one customer game. A **plugin** is a small Luau script (or a **Kumi** visual graph that turns into Luau) that a game developer writes to run code on the server. A plugin exposes **handlers** of three kinds: `rpc` (a client calls it by name), `hook` (runs when something happens, for example `player.signed_in`) and `job` (runs every N seconds). A **version** is a published copy of the source. The **live version** is the one that runs. **Bytecode** is the compiled form of the source. The **panel** is the admin website where the game owner edits plugins. A **Self packet**/**node**/**main** are transport words and do not matter here.

The file has three jobs. First, the panel routes (`/api/game/plugins/...`) to list, create, save, publish, roll back, enable, delete, test plugins and change their settings. Second, the client route (`/api/plugins/call`) and the shared function `client_call` that runs an rpc for a player. Third, background work: `fire` (hooks) and `run_due_jobs` (jobs) that queue runs on a small thread pool.

## How it works from start to finish

```
Panel editor --save--> plugins.source/graph (draft, not running)
Panel editor --publish--> put_live: compile + inspect -> new plugin_versions row
                          -> plugin_handlers rebuilt -> plugins.live_version set
Client --POST /api/plugins/call--> http_call
          call_access (own settings?) -> check_gate -> client_call
          client_call: find rpc handler -> session check -> bytecode_of (cached)
                       -> execute (transaction + VM) -> answer_of -> HTTP reply
Player signs in --> players routes call fire() --> run_later --> thread pool --> execute
Main loop tick "jobs" --> run_due_jobs --> moves next_run, run_later --> execute
```

`execute` is the heart. It opens one database transaction, runs the VM (`ansekai::plugins::run`), and commits only if the run ended `Done` and it is not a dry run. Realtime changes (`HeldChanges`) are held and released only after a successful commit, so nobody hears about changes that got rolled back. After that, logs are written and usage is metered.

## Files

### `backend/src/plugins/routes.cpp` — routes, execution and scheduling of plugins

Callers outside the file: `src/main.cpp` calls `add_routes` at startup and `run_due_jobs` inside the "jobs" tick step. `src/players/routes.cpp` calls `fire` after register or sign-in, and calls `call_access`, `lane_of` and `client_call` for calls that arrive over other connections (the generic client call path).

#### Constants (top of file, global scope)
- `kMaxSourceSize` = 64 KiB. Longest plugin source accepted.
- `kMaxNameSize` = 64. Longest plugin name.
- `kMaxPlugins` = 50. Plugins per game.
- `kKeptVersions` = 30. Old versions older than this many behind the newest are deleted on publish.
- `kMaxHandlers` = 1000. Handlers of one plugin the panel reads, more than a version can have.
- `kBackgroundThreads` = 8. Threads of the background pool.
- `kBackgroundQueue` = 8192. Queue size of the pool.
- `kBackgroundLane` = 256. Hooks of one game that wait, and as many jobs of it next to them.
- `kBackgroundRunning` = 2. Threads that run hooks and jobs of one game at once.

#### `struct Target` (anonymous namespace)
Says which plugin a call lands in: `id`, `name`, `version` (which code), `public_call` (true if the rpc may be called without signing in). Built in `client_call`, `fire`, `run_due_jobs`.

#### `is_uuid(text)`
Returns true if the text is 36 characters with dashes at positions 8, 13, 18, 23 and hex digits elsewhere. Used to reject bad ids before they reach the database. Example: `"123e4567-e89b-12d3-a456-426614174000"` passes, `"abc"` does not.

#### `text_field(body, name)`
Reads a string field from JSON. Returns `""` if the field is missing or not a string. Never throws.

#### `params_of(body)`
Returns `body["params"]`, or an empty JSON object if missing or null. These are the arguments handed to the plugin.

#### `bytecode_of(database, target)`
Returns the compiled bytecode of one published version as a shared pointer, or `nullptr` if the version row is missing or the source does not compile. It asks `plugins::compiled` under the key `plugin <id> <version>`, which reads `plugin_versions.source` only when the cache of the server doesn't have it. Reason: a published version never changes, so it is compiled once. Callers: `client_call`, the lambda in `run_later`.

#### `write_logs(database, game_id, plugin, result)`
Writes the run's log lines into the `plugin` log table via `ansekai::logs::write`. Each `result.logs` line is a normal line. If the outcome is neither `Done` nor `Failed` (so timeout, out of memory or crash) it adds one extra line flagged as an error with `result.error`. A `Failed` outcome (the plugin raised a deliberate error code) is not an error line. It runs after the transaction is closed, so logs of a rolled-back run are still kept. Nothing is written if there are no lines.

#### `execute(access, plugin, bytecode, kind, name, params, player, dry)`
Runs one handler and returns a `RunResult`. Steps: start a CPU meter scope for the game (`usage::cpu::Scope`, needed because jobs and hooks have no HTTP request around them); get the thread's database connection; open a `Transaction` with `plugins::run_limits()` (three seconds for a statement, one for a row that another run holds); create `realtime::HeldChanges`; call `plugins::run`. If outcome is `Done` and not `dry`, commit and release the held changes. If commit throws `DatabaseError`, the outcome becomes `Crashed` with error "the database refused the changes". If the transaction object leaves scope without commit, it rolls back (so Failed, TimedOut, etc. and dry runs write nothing). When not dry: write logs and add a run to the usage meter (flag "bad" if outcome is not Done or Failed, plus micros, cpu micros and byte-seconds). Dry runs are not logged or metered. Callers: `client_call`, `run_later`'s job, `panel_test` (dry = true).

#### `answer_of(result)`
Turns a `RunResult` into an HTTP response. `Done` gives 200 with `{"result": value}`. `Failed` gives 422 with the plugin's own error code. `TimedOut` gives 500 `plugin_timeout`. `OutOfMemory` gives 500 `plugin_out_of_memory`. Anything else (`Crashed`, which in `vm.hpp` means an error in the code) gives 500 `plugin_error` with no detail: only the owner reads the reason, in the logs.

#### `http_call(request)`
Handler of `POST /api/plugins/call`. Parses the JSON body (400 `invalid_request` if not JSON content type or not an object). Gets game access with `players::request_access(request, "plugins")` (401 `invalid_key` if none). Then `call_access` picks the settings the rpc follows, `lane_of` gives the lane name. The inner lambda `answer` adds the header `X-Ansekai-Lane` when the lane is not empty and runs `players::name_protocol`. Then `players::check_gate` (rate, limits, peer rules) may stop the call; otherwise `client_call` with method `"plugins.call"` and the player's token.

#### `background()`
Returns the static `core::ThreadPool` with `kBackgroundThreads` threads and queue `kBackgroundQueue`. A lane holds `kBackgroundLane` waiting runs, and the lanes of one game together run on `kBackgroundRunning` threads. Reason: one game's jobs cannot fill the queue or take every thread and block other games' sign-in hooks.

#### `run_later(game_id, target, kind, name, params, player)`
Queues a hook or job. First, if the game is over its overage limit (`usage::over_limit`) the run is silently skipped. Otherwise it submits a task to the pool; the lane is the kind and the game (`hook <game>` or `job <game>`), the group is the game, so many jobs don't push out the hooks of the same game. The task, on a pool thread: gets the connection, finds the game's access with `players::find_access_by_id(..., "plugins")`, gets bytecode, and if both exist calls `execute` (not dry). Exceptions are caught and printed to stderr. If `submit` returns false (the lane or the queue is full) the run is lost, and a log line is written telling the developer, but at most once a minute per game (a static mutex and map of last-told times). Beware: that log write happens on the caller's thread (the sign-in thread or the job tick).

#### `panel_game(request, game_id)`
Panel guard. Returns the game id if the logged-in panel user exists, `game_id` is a UUID and the user owns that game (`games::find_game`). Otherwise `nullopt`. Every panel route starts here.

#### `handlers_json(database, plugin_id)`
Returns a JSON array of the plugin's handlers: `kind`, `name`, `public` (bool), `everySeconds` (0 for non jobs). Ordered by kind then name, `kMaxHandlers` at most.

#### `plugin_json(database, row)`
Builds the JSON of one plugin from a row of `ANSEKAI_PLUGIN_COLUMNS`: `id`, `name`, `enabled`, `updatedAt`, `ownSettings`, `handlers`, and `liveVersion` (integer or null if never published).

#### `ANSEKAI_PLUGIN_COLUMNS` (macro)
The column list used by list and detail queries: id, name, enabled, live_version, updated_at formatted as UTC ISO text, own_settings. The row index order in `plugin_json` depends on this order.

#### `panel_list(request)`
`GET /api/game/plugins?id=<gameId>`. 404 `game_not_found` if not the owner. Returns `plugins` (all plugins of the game ordered by name) and `logs` (recent plugin logs; each log's `name` field is renamed to `plugin`).

#### `panel_detail(request)`
`GET /api/game/plugin?id=<gameId>&pluginId=<id>`. 404 `plugin_not_found` for a bad id or a plugin of another game. Returns the plugin JSON plus: `source`, `graph` (via `kumi::graph_json`), `savedIsLive` (true if the saved source equals the live version's source, since tools like the CLI publish only what changed), `webSdk` (the game lists the `web` SDK), `settings` (module settings, own `plugin:<id>` ones if `ownSettings`, else the `plugins` module), and `versions` (newest first, each with `version`, `createdAt`, `kumi` flag meaning the version has a graph).

#### `struct PanelCall`
Holds the parsed `body`, the checked `game` id and the checked `plugin` id for panel routes working on one plugin.

#### `read_panel_call(request, call)`
Shared start of save, publish, rollback, enable, settings, delete and test. Returns `nullopt` on success (and fills `call`), otherwise a ready error response: 400 `invalid_request`, 404 `game_not_found`, 404 `plugin_not_found` (not a UUID, or not in this game).

#### `code_error(message)`
Builds a 400 response `{"error":"code_error","message":...}` for compile or inspect failures, so the editor can show the message.

#### `panel_create(request)`
`POST /api/game/plugins/create` with `gameId`, `name`, `source`, optional graph. Checks: valid name (length at most 64 and `data::valid_key`), else 400 `invalid_name`; source size, else 413 `source_too_large`; graph valid via `kumi::read_graph`, else 400 `invalid_graph`; fewer than `kMaxPlugins` plugins, else 403 `too_many_plugins`. Inserts and returns 201 `{id}`. A unique violation gives 409 `name_taken`. The source is not compiled here; errors show on publish. Counting and inserting are one transaction after `db::line_up("plugins:" + game)`, so the limit holds when many requests come at once.

#### `panel_save(request)`
`POST /api/game/plugins/save`. Stores `source` and graph as the draft, sets `updated_at`. If the body has no graph (`graph.present` false) the existing graph is kept, so an old panel cannot turn a Kumi plugin into plain code. Saving does not change what runs. Returns `{}`.

#### `put_live(database, game, plugin, name, source, version)`
Makes a version live. `version` empty means publish (new version), a number means rollback to that stored version. Steps: compile (error gives `code_error`), `inspect` the bytecode to find the handlers (error gives `code_error`), open a transaction. On publish: new number is max+1, a `plugin_versions` row is inserted with the plugin's current graph, and versions up to `live - kKeptVersions` are deleted. Then it remembers each job's `next_run`, deletes all `plugin_handlers` of the plugin, and re-inserts the new handlers. A job that existed keeps its old `next_run` so a publish does not run a nightly reward again; a new job starts at now plus its interval. Finally sets `live_version` (and `updated_at`), commits and returns `liveVersion` and `handlers`. A unique violation (another plugin of the game already owns that rpc name; the unique index `plugin_handlers_rpc` on game and name for rpc handlers) gives 409 `rpc_taken`. On a rollback the version insert and the old-version cleanup are skipped. Note on rollback: the stored source is recompiled and the graph of the version row is not copied back into `plugins.graph`.

#### `panel_publish(request)`
`POST /api/game/plugins/publish`. Reads the saved name and source from the database and calls `put_live` with no version. It publishes the saved draft, so save first.

#### `panel_rollback(request)`
`POST /api/game/plugins/rollback` with integer `version`. 400 `invalid_version` if not an integer, 404 `version_not_found` if the row is missing, else `put_live` with that version.

#### `panel_enable(request)`
`POST /api/game/plugins/enable` with boolean `enabled`. Sets the flag. A disabled plugin's handlers are skipped by rpc lookup, `fire` and `run_due_jobs`. Else 400 `invalid_request`.

#### `panel_settings(request)`
`POST /api/game/plugins/settings` with boolean `own`. In one transaction: deletes the `game_modules` row `plugin:<id>`; if `own` is true, inserts a copy of the game's `plugins` module row (mode, delivery, encryption, key exchange, limits, settings, sdk access, exclusive_from) under that key; sets `own_settings`. Returns the settings now in force. Turning own settings off throws them away.

#### `panel_delete(request)`
`POST /api/game/plugins/delete`. Deletes the plugin row (versions and handlers are expected to go with it by the database's foreign keys; `migrations/015_plugins.sql` declares `ON DELETE CASCADE` on `plugin_versions` and `plugin_handlers`).

#### `panel_test(request)`
`POST /api/game/plugins/test`. Runs the editor's text (not the saved one) as a dry run: compile, inspect, optional `playerId` (must be a player of this game, else 404 `player_not_found`), `kind` (default `rpc`), `name`, `params`. `execute` with `dry = true` means the transaction is never committed and nothing is logged or metered. Returns `outcome` (`done`, `failed`, `timeout`, `memory`, `crashed`), `value`, `code`, `error`, `logs`, `micros`. Unlike the real path, the full error text is returned because the caller is the owner. Edge: it dereferences the result of `find_access_by_id` without checking; this is fine only while the game has a `plugins` module access row.

#### `ansekai::plugins::call_access(general, params)`
Public. Looks for an enabled plugin with own settings that owns the rpc named in `params["name"]`. If found, returns the access for module `plugin:<id>` (falling back to `general`). Otherwise returns `general`. Called before the gate so a plugin with own settings is let in by its own rules.

#### `ansekai::plugins::lane_of(access)`
Public. Returns `access.module` if it is a plugin key (`games::plugin_key`), else an empty string. The client sends calls of such plugins on a separate road.

#### `ansekai::plugins::client_call(access, method, params, token)`
Public. Every connection ends here. Only `"plugins.call"` is known (else 404 `unknown_method`). Finds the enabled rpc handler of the game by name (404 `rpc_not_found`). If a token is given, or the rpc is not public, a session is required: `Missing` gives 401 `not_signed_in`, `Expired` gives 401 `token_expired`, `Active` supplies the player id. Gets bytecode (500 `plugin_error` if missing) and returns `answer_of(execute(...))`. Note: a plugin never published has a null `live_version`, and `std::stoi` on that could fail, but an unpublished plugin has no handler rows (handlers are created on publish).

#### `ansekai::plugins::fire(game_id, hook, player_id)`
Public. Finds enabled hook handlers of the game with that hook name and queues each with `run_later`, passing `{"player": player_id}` as params. Called from `src/players/routes.cpp` with `player.registered` and `player.signed_in` (one route picks between them depending on whether the player was just created). Does not wait for results.

#### `ansekai::plugins::run_due_jobs()`
Public. One SQL `UPDATE ... RETURNING` moves `next_run` forward by `every_seconds` for every due job of an enabled plugin, then queues each with `run_later`. The turn moves before the run: a crash loses one run instead of paying twice. Called by the "jobs" step of the main tick.

#### `ansekai::plugins::add_routes(router)`
Public. Registers `POST /api/plugins/call` via `players::add_client_route`, and the panel routes as `RouteMode::Blocking` (they use the database): GET `/api/game/plugins`, GET `/api/game/plugin`, POST `create`, `save`, `publish`, `rollback`, `enable`, `delete`, `settings`, `test` under `/api/game/plugins/`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kMaxSourceSize` | 65536 bytes | Max source size (413 above) |
| `kMaxNameSize` | 64 | Max plugin name length |
| `kMaxPlugins` | 50 | Plugins per game |
| `kKeptVersions` | 30 | Versions kept behind the newest |
| `kMaxHandlers` | 1000 | Handlers of a plugin the panel reads |
| `kBackgroundThreads` | 8 | Hook and job threads |
| `kBackgroundQueue` | 8192 | Pool queue |
| `kBackgroundLane` | 256 | Waiting hooks of a game, and waiting jobs of it |
| `kBackgroundRunning` | 2 | Threads of one game at once |
| "full queue" log | once per minute per game | Notice to the developer |
| Module key `plugins` | module | Default settings; `plugin:<id>` for own settings |
| Header `X-Ansekai-Lane` | lane name | Tells the client a call has its own road |

## Things that bite

- One run is one transaction. Only `Done` commits. A `Failed` run (deliberate error) rolls back too.
- Realtime changes are held until commit, so keep `HeldChanges` and `Transaction` in that order inside `execute`.
- The bytecode cache has no invalidation; this is safe only because a version never changes. Rollback reuses an old version number, which is also immutable.
- `put_live` deletes and rebuilds all handlers. Job turns are preserved by name only; renaming a job restarts its timer.
- Hooks and jobs are dropped when the game is over its limit or its lane is full. Nothing retries.
- `run_due_jobs` moves `next_run` first: a failing job is not retried until its next turn.
- Panel responses carry full error text; client responses never do.
- Order of checks in `http_call`: access, then `call_access`, then the gate, then the call. Do not move the gate before `call_access`.
- Column order in `ANSEKAI_PLUGIN_COLUMNS` must match the indexes in `plugin_json` and `panel_detail`.

## How to change it

1. **Add a new panel route.** Write a function in the anonymous namespace that starts with `read_panel_call` (for one-plugin routes) and returns a `Response`; register it in `add_routes` with `add("/api/game/plugins/<name>", handler)`.
2. **Add a new hook name.** Call `ansekai::plugins::fire(game_id, "<hook.name>", player_id)` from the place where the event happens (see `src/players/routes.cpp`). The Luau side must declare a hook handler with that name, and the name must be in the fixed `kHooks` list inside `src/plugins/vm.cpp`, otherwise `add_hook` raises "there is no hook with this name".
3. **Change a limit.** Edit the constants at the top of `routes.cpp` (`kMaxPlugins`, `kMaxSourceSize`, `kKeptVersions`, pool sizes). The panel editor may show its own copy of the source limit; check the web panel code.
4. **Add a field to the plugin JSON.** Add the column to `ANSEKAI_PLUGIN_COLUMNS` at the end (to keep indexes stable), then read it in `plugin_json`. A new column needs a new migration (never edit an old one).
5. **Add a new outcome.** Extend `Outcome` in `vm.hpp`, then update `answer_of`, `write_logs`, the "bad run" test in `execute`, and the outcome string in `panel_test`.
