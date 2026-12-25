# backend-tests — part 6: server code tests (plugins, loops, physics), files and cache, soak and stress

## What this part is

These are end-to-end (e2e) tests for the Ansekai backend. Ansekai is the game backend: one server program that gives games accounts, player data, realtime data, rooms, files, a cache and "server code". An e2e test does not call C++ functions. It starts the real server binary, with a real PostgreSQL test database, a fake Google and a fake mail server, and then talks to it over HTTP, WebSocket, TCP, UDP and WebTransport like a game would. The tests are written in Python and live in `Ansekai/backend/tests/e2e`. The runner is `__main__.py` in the same folder. This part covers four files:

- `server_code.py` tests "server code": Luau code that game makers upload and the server runs. A **plugin** is a Luau script that offers RPCs (named functions a client can call), hooks (code that runs when something happens, like a player signing up) and jobs (code that runs every N seconds). A **loop** is a Luau script with a `tick` function that the server calls many times a second (for example 20 times). A **room template** is a Luau script for one match. The file also tests the **physics** API inside Luau (Jolt for 3D, Box2D for 2D), hostile code, per-plugin settings, **deploy keys** (keys for tools like the CLI) and the **CLI** itself.
- `storage.py` tests **files** (the storage module: upload, download, folders, links, three transport roads) and the **cache** (the cache module: key/value with memory and disk tiers).
- `soak.py` is a long test that runs mixed traffic for an hour and watches memory, file descriptors, threads and database connections for leaks.
- `stress.py` is a 30 second test with 64 threads that checks that no HTTP request ever hangs.

Some words you will see. **Module** = one feature switch of a game (auth, data, realtime, plugins, storage, cache...). Each module has settings such as the connection mode (http, websocket, webtransport, tcp, udp). **Main** = the central server of a deployment. **Room** = one running match of a game. **Kumi** = the Luau scripting and visual scripting side; plugin, loop and room code are all Luau. **Lane** = the name of the road a call travelled on (shown in the `X-Ansekai-Lane` header). **Realtime** = a tree of values that clients can subscribe to. **Cloud saves** = the storage space of an account (Player Data, files and disk cache all fill it).

Every test function ends when `check(condition, name)` fails: `check` prints `FAILED in <test>: <name>` and calls `sys.exit(1)`. So every `check` line in these tests is a sentence about what the server must do. The "per test function one line" note of this module is met by the entries below, and I list every check group by its comment.

## How it works from start to finish

```
python3 tests/e2e build/ansekai [names]
        |
   __main__.py: PLAN = list of Step(suite, test, gives, needs, named)
        |                       |
        |   starts server, test DB, fake Google, fake SMTP
        v
   each test_* function  ->  new_account(), give_plan(), create_game()
                              -> call(method, path, body, cookie|extra headers)
                              -> check(...)  (exit 1 on first failure)
```

Order in the default run (from `PLAN`):

1. `test_plugins`, `test_deploy_keys`, then oauth tests, then `test_cli`, `test_loops`, `test_physics`, `test_hostile_arguments`, `test_lost_transaction`.
2. later `test_storage`, `test_file_tunnels`, `test_file_check`, `test_cache`, after `test_exclusive_connections`.
3. later `test_plugin_settings`, after the content tests.
4. `test_soak` and `test_http_stress` have `named=True`: they run only when you name them, for example `python3 tests/e2e build/ansekai soak`. `pick(names)` in `__main__.py` returns non-named steps when no name is given.

Each test builds its own account (`new_account("...@example.com")`), usually gives it a plan with `give_plan(owner, "live")`, creates a game with `create_game`, reads the game API key with `game_detail(...)["apiKey"]` and sends requests with the header `X-Ansekai-Key`. A signed in player adds `Authorization: Bearer <token>`. The panel (the owner's web admin) is simulated by sending the owner's session `cookie`.

Helpers used by all four files come from `harness.py`, `clients.py` and `wire.py` through `from ... import *`: `call`, `check`, `new_account`, `give_plan`, `create_game`, `game_detail`, `sql_count`, `main_sql`, `mail_to`, `mail_text`, constants `PORT` (4100), `TLS_PORT` (4102), `BASE`, `PANEL`, `ADMIN`, `DATABASE`, and client classes `Socket`, `TcpLink`, `UdpLink`, plus `open_link` and `rule`. (They are described in the other parts of this module; here I only say how they are used.) The big import block at the top of `server_code.py` and `storage.py` (base64, hashlib, cryptography ciphers and so on) is shared boilerplate; most of it is unused in these two files.

## Files

### `Ansekai/backend/tests/e2e/server_code.py` — tests for plugins, loops, physics, hostile code, plugin settings, deploy keys and the CLI

The module docstring says: "Luau on the server: plugins, loops, physics and the settings of plugins." It has seven test functions. Most of them define small inner helper functions (`panel`, `create`, `publish`, `install`, `rpc`, `data`, `logs`, `player`...). Inner helpers are short entries below.

#### `test_plugins()`
The biggest test. Called by `PLAN` as `Step(server_code, server_code.test_plugins)` after the billing tests. It proves that plugins behave correctly from writing to billing. It makes an owner with the "live" plan, a stranger, two games (`Plugin Game` and `Plugin Other`), enables the `email_password` auth method on both, and registers players alice and bob (game 1) and carol (game 2). Inner helpers:

- `player(email, game_key_header=key)`: registers a player and returns (headers with the bearer token, player id).
- `panel(path, body, cookie=owner)`: POST to `/api/game/plugins/<path>` with the game id; returns (status, parsed JSON or `{}`).
- `create(name, source)`: panel create, checks status 201, returns the plugin id.
- `publish(plugin, source=None)`: optionally saves a draft first, then publishes; returns (status, body).
- `install(name, source)`: create + publish, checks 200, returns the id.
- `rpc(name, params=None, who=alice)`: POST `/api/plugins/call` as a client; returns (status, JSON).
- `data(path, body, who=alice)`: POST `/api/data/<path>` (player data), returns JSON.
- `logs()`: GET `/api/game/plugins?id=...` as the owner and returns the `logs` list (the owner sees plugin log lines in the panel).

Check groups, in source order:

1. Writing and publishing: a stranger cannot create in someone else's game (404); a bad name is 400; a 70000 byte source is 413; a name is unique per game (409); a plugin of another game is 404 (also GET `/api/game/plugin` with the wrong game). Publishing validates the code by running its top level: a syntax error returns 400 `code_error` with the line (`:3:`); `error('boom')` at the top stops publish; `ansekai.data.get` at the top level is refused ("inside a handler"); an unknown hook name (`ansekai.on('moon', ...)`) is refused ("no hook"); `ansekai.every('fast', 5, ...)` is refused (a job cannot run that often); the same RPC name twice is refused ("twice"); `while true do end` at the top is refused (time). A draft is not live (`rpc("hello")` is 404).
2. A plugin with a 30000 char comment plus four handlers publishes fine (`liveVersion == 1`, 4 handlers): the plugin route has a bigger body limit than a normal request, and another route (`/api/game/limits`) with a 20000 char body keeps the small limit (not 200).
3. Calling RPCs: `hello` returns `ctx.player`, `ctx.plugin`, a computed value, and `nothing = nil` is dropped from JSON. Calling without a player gives `not_signed_in`; a `public = true` RPC works without a player and sees `ctx.player` when there is one; an unknown RPC is `rpc_not_found`; an RPC stays inside its game (other game key gets 404); `ansekai.fail("not_enough_gold")` becomes status 422 with that error code; a Luau crash (`nothing.field`) is status 500 with only `plugin_error` (nothing leaks) while the owner sees the crash with its line in `logs()` (entries have `failed` and `message` like `first: ...`), and `ansekai.log` lines show up too.
4. Log retention: it inserts old rows straight into `plugin_logs`, `loop_logs`, `room_logs` and `cheat_logs` (one 31 days old, one 7 days old, per table), then polls up to 10 seconds until the 31 day old rows are gone and the 7 day old ones remain (4 rows, one per table). This proves a server without ScyllaDB deletes log lines older than 30 days.
5. The fence (sandbox): plugin `fence` reads `os.exit`, `os.execute`, `os.getenv`, `io`, `debug`, `load`, `loadstring`, `dofile`, `require`, `package`: all must be nil (`escape` returns an empty list). `locked` tries six writes to standard libraries and metatables (`string.rep = nil`, `ansekai.data = nil`, `math.pi = 3`, `setmetatable(string, {})`, ...): every `pcall` must fail (0 broke). `memory` proves nothing stays between runs: a global `count` and a table both start fresh each call, so the second call still returns `[1, 1]` (each run gets a fresh sandbox).
6. Bombs: a `bombs` table maps a name to (expected error, Luau code). Plugin `bombs` publishes one RPC per bomb. Expected results: infinite loops, `pcall` in a loop, a coroutine loop, catastrophic patterns (`string.match` and `gsub`), and a huge `table.sort` end with `plugin_timeout`; memory growth, `string.rep('x', 1e9)` and `buffer.create(1e9)` end with `plugin_out_of_memory`; `table.create(1e9)`, infinite recursion, a 100000 char result, a self-referencing table result, returning a function, yielding (`coroutine.yield`), 1000 realtime reads in one run, and "doubling" tables (30 levels of `{t, t}`, as result and as `realtime.set` value) and 200 copies of one 100 KB text end with `plugin_error`. Every bomb must answer status 500 with that error in under 2 seconds. Then 16 threads call `bomb_loop` at once and a `GET /api/hello` still answers 200 (the server is alive during an attack).
7. Non-text bytes: plugin `bytes` prints `\xff` and `\0` and logs a 300 letter multibyte string. The log line must contain the replacement character U+FFFD for bad bytes and a cut multibyte letter at the end of a line also becomes U+FFFD; the lines after it are still stored.
8. One run is one transaction (plugin `bank`): writes with `ansekai.data.set` stay after a normal return; `buy` fails with `not_enough_gold` and changes nothing. A crash after writes (`buy_then_crash`) undoes the data writes and the realtime write `shop/news` (404), and a realtime listener (`Socket`, `listener.quiet()`) hears nothing for the undone change. `ansekai.fail` after `increment` also rolls back. `pcall` cannot hide a `fail` (`hide_fail`) or a timeout (`hide_timeout`): both still roll back. A kept realtime write is readable in the same run and the listener gets the event.
9. Rules are for clients, walls between games stay: with data rules `defaultAccess = private` and key `gold` set to `server`, a client writing `gold` gets 403, while a plugin can write it. A plugin can read other players of its own game (`steal`), but not a player of another game, not write one, and a bad id like `' OR 1=1 --` is just an error (500); a plugin can catch the error "no such player in this game". JSON types go both ways (`types`), and saving a function (`save_function`) fails.
10. Plan wall: the test sets `users.storage_bytes` to 500 GB with SQL, then an RPC that writes data fails with 500 (the plan limit applies to plugins too); it then resets to 100.
11. Panel `test`: runs an RPC from a draft source without publishing: outcome `done`, value 7, logs `["in the test"]`; the data write is undone (404), the RPC is not published (404); a syntax error is 400; without `playerId` the run `crashed` (no player); a player of another game is 404.
12. Versions: publish twice gives `liveVersion` 2 and new code runs at once; `rollback` to unknown version 9 is 404, to version 1 works; the draft source stays and the versions list is `[2, 1]` while `liveVersion` is 1. A second plugin trying to publish an RPC name already owned by another plugin gets `rpc_taken` and changes nothing. `enable` false makes the plugin answer `rpc_not_found`; true brings it back; `delete` makes it 404.
13. Hooks and jobs: plugin `events` has `player.registered` (sets `starter` = 500), `player.signed_in` (increments `visits`) and an `every("tick", 60, ...)` job that increments `clock/ticks`. After registering `dave`, `starter` is 500 after 0.5 s; after login `visits` is 1. The test forces the job due by SQL (`UPDATE plugin_handlers SET next_run = now() - interval '1 second' WHERE kind = 'job'`), waits 5.5 s, expects `clock/ticks == 1`, waits 5.5 s more and expects it still 1 (a job runs once per due time).
14. Every connection: `plugins.call` works over a WebSocket (`Socket(game_key, module="plugins")`), TCP (`TcpLink(open_link(key, {"module": "plugins"}))`) and UDP (`UdpLink`). Closing the module (`POST /api/game/module` with `sdkAccess: False`) makes RPCs return `sdk_disabled`; opening it again restores them.
15. Usage and money: after 5.2 s the usage endpoint `plugins` section must show runs > 40, errors > 10, micros > 0, `includedRuns` 100000000, `paidRuns` 0, `runDollars` 0, CPU seconds and megabyte-minutes > 0, and `dollars` equals `runDollars + cpuDollars + memoryDollars` within 1e-12. Then SQL adds 105000000 runs to `plugin_usage`; now `paidRuns` > 5000000 and `runDollars == paidRuns / 1000000 * dollarsPerMillion`. Going over the plan never stops a game (an RPC still answers 200).

Side effects: creates accounts, games, plugins, players, SQL updates on `users`, `plugin_logs` and friends, `plugin_handlers`, `plugin_usage`. Takes more than 20 seconds because of sleeps.

#### `test_loops()`
Proves loops: Luau scripts with `ansekai.start`, `ansekai.tick(ctx, seconds)` and `ansekai.stop`, started by the owner and run by the server at a tick rate (1 to 60 per second, limited by plan). Called by `PLAN` after `test_cli`. Inner helpers: `panel(path, body, cookie)` (POST `/api/game/loops/<path>`), `make(name, source, rate=10)` (create, save, publish, returns id), `read(path)` (read a realtime node value, or None for 404), `detail(loop)` (GET `/api/game/loop`), `logs()` (loop log lines from GET `/api/game/loops`), `wait_for(condition, what, seconds=5)` (polls every 0.05 s and fails with `what`), `live()` (the `live` block of the usage endpoint), and later `small_panel` and `small_loop` for a second game on the "solo" plan.

Check groups:
1. Writing: stranger 404, bad name 400, `tickRate` 61 is 400, 0 is 400, a 70000 byte source is 413. Creating with source `ansekai.tick(function() end)` works and can be published.
2. The panel sees the last second of loops: `rate` then `start` a loop at 10 Hz; `live()` must show `loops == 1`, `ticksPerSecond` between 5 and 12 and `loopMemory > 0`; after `stop` all three go back to 0.
3. Publish rules: name unique (409); `start` of a draft is `not_published`; publishing without a tick is `code_error`; an `ansekai.rpc` in a loop is refused ("only has start"); two ticks refused ("twice"); data access at the top refused ("inside a handler"); delete works. A plugin that uses `ansekai.tick` is refused at publish ("only a loop").
4. Runs and keeps memory: loop `counter` at 20 Hz with start/tick/stop handlers. Publishing does not start it (`running` False, `stats` None, nothing written). After `start` and ~2 s the count must be between 32 and 44; `loop/started == 1`; `ctx.rate == 20` and `ctx.loop == "counter"`. A realtime listener on `loop/count` gets events. `stats` has `ticks >= count`, `errors == 0`, `memory > 0`. Changing the rate to 60 while running gives between 40 and 66 more ticks in one second and `ctx.rate` becomes 60; rate 61 is 400; back to 20.
5. New version takes over: publishing while running makes the new code run and the old code's `stop` handler run (`loop/stopped` set); `rollback` to version 1 while running calls its start again (`loop/started == 2`). After `stop` the count stops changing and `running` is False.
   A version whose `stop` handler breaks: the new code goes on, the loop counts as running and has no `lastError`.
6. A tick is a transaction: loop `undone` writes then `error`s; five crashes in a row stop the loop (`running` False), `lastError` contains "after the write", and the write is undone. Loop `failing` calls `ansekai.fail`: the tick is undone but the loop keeps running.
7. Bombs: `spin`, `hide` (pcall in loop), `grow` (memory), `pattern`: each loop is stopped by the server and `lastError` contains "ran out of time" or "memory"; `/api/hello` stays 200.
8. Four loops that burn CPU at 60 Hz do not stop the API: `/api/hello` and a realtime get answer in under 1 second.
9. Log limit: a loop that logs every tick at 60 Hz for 1.2 s produces more than 0 and at most 45 log lines (rate limit per second) and a `stopped` line exists.
10. Garbled bytes in a loop log (`\xff`) become U+FFFD and later lines such as `stopped` are still stored. The comment explains the old bug: a line the database refused came back on every flush and blocked the lines and usage after it.
11. Plans: an account on "solo" cannot create a loop with `tickRate` 6 (400); loops `burner` (5 Hz, burns 30 ms per tick) and `other` publish; raising burner to 6 is 403; start works; starting the second is `too_many_running`; after 2.2 s `stats.skipped > 0` and `ticks <= 6` (a game cannot use more than its CPU share).
12. Downgrade: two loops running (60 Hz and 10 Hz) in the main game; SQL deletes the owner's other games, then the owner moves to "solo": the fast loop's `tickRate` becomes 5 and it keeps running; the second loop stops with `stats` None.
13. Panel `test` run: returns outcome `done` and logs `["up", "tick"]`, undoes the realtime write, syntax error 400, infinite loop gives outcome `timeout`.
14. Usage: after 5.2 s, `loops.ticks > 50`, errors > 0, micros > 0; memory cost equals `megabyteMinutes * dollarsPerMegabyteMinute`; `dollars` equals memory + CPU + tick dollars. A loop `idle` with `table.create(100000, 1)` held at 1 Hz for 6 s reports `memory > 1000000`; after stop, the megabyte-minutes gained is within 0.8x to 1.3x of `memory/1e6*6/60`; 5.5 s later nothing more is counted (a stopped loop pays nothing and nothing is counted twice).

#### `test_physics()`
Proves the physics API inside Luau: `ansekai.physics.world` (Jolt, 3D) and `ansekai.physics2d.world` (Box2D, 2D). Inner helpers: `install(kind, name, source, extra=None)` (create and publish a plugin or a loop; `kind` is `"plugins"` or `"loops"`), `rpc(name)`, `pile(count)` (calls RPC `pile` and returns status, body, seconds), `height()` (reads `physics/y`), `cpu()` (the `cpuPercent` of the live block).

Check groups:
1. Plugin with RPCs `drop`, `fall`, `mistakes` (3D). `fall`: a sphere dropped from y=5 on a static ground box for 180 steps rests between 0.46 and 0.51 and is not active (asleep). `drop`: a raycast finds the ground (`point.y` 0, `normal.y` 1, hit body is the ground), contacts report the ground and a sensor box ("gate"), `bodyCount` is 2 after removing the ball, `ball:valid()` is false after `remove`, `world:body(id) == ball`, and `tostring(ground)` starts with `body `. `mistakes` shows errors a script can catch with `pcall`: unknown `motion`, size zero ("size must be"), position 1e9 ("position must be"), "world is full" with `maxBodies = 1`, "was removed" for a removed body, "only a kinematic" for `moveTo` on a dynamic body, `getmetatable(world)` is allowed ("ok"), assigning `world.step = nil` fails ("attempt to index World"), and a fifth world fails with "at most 4 worlds".
2. 2D plugin `flat`/`flatMistakes`: same shape of API with `addCircle`, `addBox`, `size` with 2 numbers. Rest y between 0.48 and 0.51, ray finds ground, `touched` has ground and gate, `world:body(12345) == nil` (gone), `tostring(ground)` starts with `body2d `. Mistakes: kinematic `moveTo` is ok in 2D, and 2D and 3D worlds share the limit of 4 worlds.
3. `pile`: thousands of circles on one spot would make millions of contacts. With 100 circles the number of contacts is more than 0 and at most 200 (a world keeps twice its bodies); with 4000 the call returns in under 1 second (`SLOWER` seconds under a sanitizer) with status 200 or `plugin_timeout` or `plugin_out_of_memory`.
4. Loop `falling` at 30 Hz keeps its world between ticks and writes `physics/y`. The test starts it and polls `height()` up to 80 times (0.1 s apart) until it is below 0.52; the last value must be between 0.4 and 0.52 and some value > 1 must have been seen. The `loopMemory` of the live usage must be > 100000 (the world counts as loop memory). The bill estimate `estimate.loops` must be at least `held * 60 * 0.00005` (a running loop is billed to the end of the month) and `estimatedDollars` >= 0.99 * the loops estimate. `cpuPercent` > 0. Then the loop is stopped.
5. CPU of the game: after 2.2 s `cpu() == 0`; after six client calls of `fall`, `cpu() > 0` (client-called plugins count for CPU too).
6. `casts`: `world:castShape` moves a shape along a line. A capsule through a wall hits its near face (`fraction` 0.41, point x 4.5, normal x -1, hit body is the wall); a cast beside it returns nil; a sphere starting inside reports `fraction` 0 and `depth > 0`; a long box straight at the wall hits, the same box turned with `rotation` passes (nil); an unknown shape `teapot` is an error mentioning "box" (it lists the valid shapes).

#### `test_hostile_arguments()`
Proves that a game, even on a free plan, cannot crash the server by passing nasty arguments to host functions. Inner helpers: `install(name, source)` (plugin create + publish) and `rpc(name, timeout=5)` returning status, body, seconds (the `timeout` argument is not used in the body: unclear why it exists).

Check groups:
1. `hooks`: six vectors whose `__index` removes the body being read (`setPosition`, `setVelocity`, `moveTo` in 2D and 3D). The server must refuse each with "must be" (the vector is checked without running its Luau code) and the body stays valid. For `options2d` (a table passed to `addCircle` with a hostile `__index`) options are read without `__index`, so the code never runs and the body is valid. The call returns 200 with 6 results.
2. `loud`: `print` with 300 copies of a 6 MB text, 20 times: the log line must be capped; call returns true in under 2 seconds and `hooks` still answers 200.
3. `sensors`: a 2D world of 4096 bodies accepts only 16 sensors ("at most 16 sensors"); removing a sensor gives its place back; stepping with 2048 overlapping circles stays under 1 second.
4. 70 jobs in one plugin: publish is 400 with "at most 64 jobs" (otherwise each job takes a place in the run queue every minute and starves other games' hooks).
5. `numbers`: `moveTo` with a time of 1e-300 is refused ("between 1/240 and 3600"); `ansekai.realtime.set` with a version of NaN or 1e300 is refused ("a version is a whole number"); `ansekai.storage.url(id, NaN)` is refused ("expiresIn is between").

#### `check_waits(owner)`
Called at the end of `test_hostile_arguments`. A run that waits for a row someone else holds must end soon, say why, and leave the database usable. A plugin with `waits.add` (increments a player's `coins` inside a `pcall`) and `waits.nobody` (reads the data of "nobody"). The text that is no id is "no such player" and the run is fine. Then `psql` holds the row of the player for four seconds: the call answers 500 in under 2.5 seconds although the code caught the error. When the row is free the next call is 200, and the log of the game has a line with "took too long".

#### `test_lost_transaction()`
Proves that a run whose connection to the database breaks in the middle leaves nothing behind. A plugin has `quick` (one increment) and `slow` (a write, 40 increments each in a `pcall`, another write). Four times `psql` holds the row of the player, four runs of `slow` wait for it, and `pg_terminate_backend` ends their connections. Afterwards `turns` is 40 for every run that answered 200 and nothing for the others, the marks before and after are there only when a run was kept, and twelve runs of `quick` on the same threads work.

#### `test_code_rests(admin, path)`
Writes a record of deaths beside the files of the main and starts it again, twice. Two deaths a day ago but some seconds: the loop of that game waits with its reason and runs once the rest is over, the one of another game runs all the time. Three deaths of the account: both games rest, publishing says why, `/api/admin/network/databases` names the rests, and `/api/admin/network/lift` ends the one of the account for an admin only. The start after that knows of nothing.

#### `test_plugin_settings()`
Proves per-plugin module settings: a plugin normally follows the settings of the `plugins` module, but can get its own settings under module key `plugin:<pluginId>`. Inner helpers: `install(name, rpc)` (a public plugin with one RPC returning its own name), `rpc(name)` (returns status, headers, JSON), `module(name, cookie, **settings)` (POST `/api/game/module`, returns status), `own(plugin, value, cookie)` (POST `/api/game/plugins/settings` with `own`), `detail(plugin)`.

Checks: at first an RPC answers 200 and `X-Ansekai-Lane` is None; `ownSettings` is False; setting a module `plugin:<id>` for a plugin without own settings is 400; closing module `plugins` (`sdkAccess=False`) makes `a` return `sdk_disabled`. `own(first, True)` returns settings that start as a copy of the module (`sdkAccess` False), a stranger gets 404, then opening only `plugin:<first>` lets `a` pass and the response header `X-Ansekai-Lane` is `plugin:<first>`; plugin `b` still follows the closed module; a stranger gets 404 on that module key; `plugin:<second>` (no own settings) and `plugin:nothing` are 400. A rate limit rule (`rule("ip", 60, 1, 0)` from `clients.py`) on `plugin:<first>` returns 429 on the second call, while module `plugins` has its own count (`b` still 200). The plugin can take `mode="websocket"`; then `b` still has no `X-Ansekai-Protocol` header (stays HTTP). A WebSocket opened with `module=plugin:<first>` returns 101; on it `plugins.call` of `b` returns status 200 without a `lane` and of `a` returns `lane == "plugin:<first>"`. Switching `own` off removes the row from `game_modules` (`sql_count` 0) and the plugin follows the module again; turning it on and deleting the plugin also removes the row.

#### `test_deploy_keys()`
Proves deploy keys: secret keys (prefix `ansekai_dk_`) a game owner makes for tools such as the CLI or CI, tied to one game, with scopes `read`, `write`, `publish`, `delete`. Inner helpers: `make(scopes, name="ci", cookie=owner, game=game_id)` (POST `/api/deploy-keys/create`), `with_key(secret, method, path, body=None)` (a call with `Authorization: Bearer <secret>`).

Checks: empty scopes or unknown scope is 400; empty name is 400; a stranger gets 404; a key is returned once as `secret` starting with `ansekai_dk_`, scopes come back in order `["read","write"]`, and `secret` starts with the `prefix` shown in the key; the database keeps only a hash (`main_sql` finds 0 rows with `key_hash = secret`); the owner gets a `security_changed` mail ("A new deploy key was made" and the scopes). `GET /api/deploy/whoami` returns the game id, game name, key name and scopes; a wrong key or none is 401. Scopes: `write` makes (201) and saves a plugin; `read` lists plugins and reads source; publish and delete without those scopes are 404. Walls: another game of the same owner is 404; the "game_mismatch" case: the key is checked against the game in the query (`?id=`), and a different `gameId` in the body is 400 `game_mismatch`; same with `?gameId=`, and with a number as game id; no plugin is created in the other game; the owner's panel with a cookie gets 400 for the same mismatch (one game per request). The rest of the game (`/api/game`), account (`/api/games`, `/api/auth/me`) are 401; a delete of the game is 401 or 404; listing keys is 404 and creating a stronger key is 404. The owner can change scopes (`/api/deploy-keys/scopes`), a stranger gets 404, and the new `publish` scope works; the panel list shows `lastUsedAt` and never the secret; deleting the key makes it 401 and 404 on the plugin list.

#### `test_cli()`
Proves the command line tool `SDKs/cli/bin/ansekai.mjs` (run with `node`) against this server. It needs `node` and the CLI file; it creates a deploy key with `read, write, publish`, a temp repository (`tempfile.mkdtemp`), writes `ansekai.json` (url, game, plugin `hello`, room template `lobby` with tickRate 16 and maxPlayers 8, loop `clock` with tickRate 2) and three Luau files. Inner helpers: `write(name, text)` (writes a file creating folders) and `run(*args, key=secret)` (runs the CLI with env `ANSEKAI_DEPLOY_KEY`, returns code, stdout, stderr). The repository is removed in a `finally`.

Checks: `whoami` prints the game name and `read, write, publish`; `push` prints exactly `made plugin hello`, `made room template lobby`, `made loop clock` and the room template has the settings of `ansekai.json` with `liveVersion` None; `push --publish` prints "published" three times; running it again prints `Everything is saved and live.`; `status` prints each item as `live`; after the panel saves different source, `status` says `plugin hello: changed here`; `pull` exits 1 (keeps the differing file), `pull --force hello` writes the panel's code to the file; bad Luau pushed with `--publish` exits 1, the error names `plugin hello:` and a line `:1:`, and the live version stays 1; a wrong key prints "isn't one of" (the known key shapes) on stderr.

### `Ansekai/backend/tests/e2e/storage.py` — tests for files (storage module) and cache

Docstring: "Files and the cache." Three tests.

#### `test_storage()`
Proves the files module over HTTP and the panel. Called by `PLAN` after `test_exclusive_connections`. Inner helpers: `sql(text)` (psql on the test database, returns trimmed output; this shadows the `harness.sql` name inside the test), `player(email)`, `raw(method, path, body, headers, connection)` (a raw `http.client` call with the `PANEL` headers added; returns status, headers, bytes; can reuse a connection), `upload(data, name, who, access, file_id, content_type, extra)` (POST `/api/storage/upload` with the file as the raw body and name/access/id in the query), `files(path, body, who)` (JSON call to `/api/storage/<path>`), `download(file_id, who, headers, query)` (GET `/api/storage/file`), `storage_limits(**limits)` (sets module `storage` limits through `/api/game/limits`), `settings(cookie, **values)` (POST `/api/game/storage/settings`), `folder(path, body)` (panel folder calls).

Check groups:
1. Streaming a 5,000,017 byte random file: upload gives 201, `size`, `etag` (sha256 hex), `access` default `private`, `ownerId`; download returns the same bytes with `Content-Length`, `ETag` in quotes and `Content-Disposition: attachment; filename="level.pak"` and `Content-Security-Policy: sandbox`.
2. Content type decides inline versus download: html and svg download (attachment), png and `text/plain` open inline; all have the sandbox CSP.
3. Ranges: `bytes=100-199` gives 206 with `Content-Range`; `bytes=-10` gives the last bytes; a start after the end is 416; `If-None-Match` with the etag gives 304.
4. Keep alive: one connection carries an upload, a download and a JSON call in a row.
5. Upload validation: empty file allowed (size 0); a broken content type, empty name, control characters in the name and unknown `access` are 400; no player token is 401; a wrong key is 401.
6. Plan size: a request with `Content-Length: 60000000` and no body gets 413 `file_too_large` at the head (the server does not wait for the bytes).
7. Who reads what: private file hidden (404) from another player and from no player; info is hidden too; `update` by another player is 404; the owner sets `players` and then other signed in players can read but not without signing in; only the owner deletes (403 for another player); `public` allows reading with `&key=<game key>` in the address and `Cache-Control` starting with `public`; without any key it is 401.
8. Signed links: `files/url` with `expiresIn` returns a `url` starting `/api/storage/file?id=`; it works without a key. A blocked address (limits `block=["127.0.0.1"]`) gets 403 even with a link; works again when unblocked. A link is bound to the file as it was: changing access makes older links 403; a changed signature or `expires=1` is 403; links for files you cannot read are 404; `expiresIn` of 999999999 is 400 (a week at most).
9. Uploads in flight hold their room: the test pads `users.storage_bytes` so only 1500 bytes remain, starts a raw upload that declares 1000 bytes but sends 10, then a second 1000 byte upload gets 403 `storage_full`; after the first connection closes, the second succeeds. The padding is removed in a `finally`.
10. Replace: uploading with `id=` keeps the id and the name (empty `name`), old links stop working, new bytes are served, the old object row waits in `storage_trash` for the sweep, and another player cannot replace it (404).
11. Listing: files of the player newest first (`empty.bin`, `a.txt`, `public.pak`), another player sees only shared ones, `limit` gives a `next` cursor, a list needs a player (401).
12. Module settings (`playerUploads`, `maxFileSize`, `defaultAccess`, `maxFilesPerPlayer`): stranger 404, bad value 400; `defaultAccess=players` is applied; the fifth file gives `too_many_files`; too large gives `file_too_large`; `playerUploads=False` gives `uploads_disabled`.
13. Panel: lists every file (`count` 4, `bytes` total), is hidden from strangers, downloads private files with a cookie, uploads a file of the game with `ownerId` None, renames and signs links.
14. Plugins reach files: a plugin RPC `look` uses `ansekai.storage.info`, `read`, `setAccess` and `list`; the result shows name, text, `missing` true for an unknown id and count 4; access becomes `public`.
15. Delete: a deleted file is 404 and the sweep empties the trash (the test polls `storage_trash` rows due now for up to 10 seconds).
16. Money and room: `usage.files.gameBytes`, `downloadBytes >= 3 * len(big)`; `storage` block shows files counted into cloud saves and `accountLimit` 1000000000; Player Data and files fill the same room (a 100 byte upload gets 403 `storage_full` when only 5 bytes remain); `dollars > 0` and `dollarsPerGb == 0.08`.
17. Folders: `folder=a/../b` and a path 17 levels deep are 400; slashes at the ends of `folder` are trimmed; list shows files and subfolders with counts and bytes; root list shows `three.dat` and folder `levels` (2 files, 7 bytes); another player sees nothing of a private folder and no cursor that would leak a private file id; `update` with `folder` moves a file keeping id and bytes; panel makes empty folders (`/api/game/storage/folder`), rejects `../x`, hides nothing from the panel while players do not see empty folders; `folder/move` into itself is 400, a move works and carries files; `folder/delete` returns the file count.
18. How many: 62000 rows of empty files (written with SQL, past one file per 16 KB of the plan) make the next empty upload 403 `too_many_files`, and after they are gone it works again; with 10000 empty folders the next one is 403 `too_many_folders`.
18. Deleting a player removes their files and the `file_bytes` of the owner equals the sum of the game's file sizes.

#### `test_file_tunnels()`
Proves that file bytes can travel on a WebSocket of their own (`/api/socket/file`) and on a WebTransport stream, with the same checks as HTTP. Inner class `FileSocket(Socket)` opens a WebSocket (optionally TLS with verification off) and has `move(head, body)`: sends a JSON head as text frame, the body in 16384 byte binary frames, reads the JSON answer, then reads `length` bytes of binary frames. `over_socket(head, body, wrap)` opens one and checks status 101. `files_road(mode, road)` sets the storage module mode and `fileRoad` and returns the `X-Ansekai-Files` response header plus what a socket call reports; `FileSocketCall(key, player)` calls `storage.list` on a `Socket` and returns its `files` field. Inside `play()` (async) a `Client(QuicConnectionProtocol)` class from aioquic with `quic_event_received` and async `move(head, body)` does the same on a WebTransport stream (head framed with a QUIC varint via `wire_quic_varint_bytes` and read back with `wire_quic_varint`).
Sizes: 2^64-1, 2^63, 2^63-1, 2^48+1 and 2^48 give 413 over the socket and 413 or 431 over HTTP, on a WebTransport stream too; 2^64 and -1 are no size (400); a small file still goes in after them. One WebTransport session gives up 80 streams before a byte of them and 70 uploads in the middle, and then downloads 150 files one after the other, more than the 64 streams it may have at once.

#### `test_file_check()`
Proves the comparison of the store with the database. Two files are uploaded. For one a row in `storage_trash` names its bytes although the file is there, like after an answer that got lost. The row of the other one is taken away with the triggers off (`session_replication_role = replica`), like a backup that was put back. Within a minute the bytes of the second are gone (its row is put back for a moment to look), the trash is empty, and the first file still reads.

Checks: upload of 3 MB + 5 bytes over a WebSocket returns 201 with size and folder; a client that sends all bytes at once before the head is checked still works (4 MB); a 64 MB flood with `maxFileSize` raised to 200 MB works (reading pauses and TCP slows the client; nothing is dropped), then the setting returns; download over TLS (`TLS_PORT`) returns the same bytes; `offset`/`length` gives 206 and `Content-Range: bytes 10-14/...`; no token is 401 `not_signed_in`; declared size 9 MB is 413 `file_too_large` before bytes; an unknown file is 404 `file_not_found`; method `delete` is `unknown_method`; a head with CRLF in `contentType` is 400 (no header injection); sending more bytes than the head said closes the socket. Road table: for `(mode, road, expected)` in `(http, auto, http)`, `(websocket, auto, websocket)`, `(webtransport, auto, webtransport)`, `(websocket, http, http)`, `(http, webtransport, webtransport)` both the HTTP header and the socket report must equal `expected`; `fileRoad: "udp"` is 400; storage refuses modes `tcp` and `udp` (400) while `data` still accepts them (200). If `node` and `SDKs/web/dist/index.js` exist, `sdk_files.mjs` runs twice (storage on websocket; storage on http with road websocket) and must print `ok`; otherwise it prints a skip message. The docs pages `web-sdk` and `native-sdk` must contain "a WebSocket of its own" and "a stream of its own". If `aioquic` is missing the function prints "skipped files over WebTransport: no aioquic" and returns; otherwise it opens a session at `/api/webtransport?key=...&module=storage` and checks upload (201), download (200, same bytes), a part (206), a too big file (413, bytes thrown away) and that the session continues after a refusal.

#### `test_cache()`
Proves the cache module: a key/value store per player (and per game with `shared`), with a memory tier and a disk tier. Inner helpers: `player(email, game_key_header)` returns (headers, id, token), `cache(path, body, who)` (POST `/api/cache/<path>`), `usage(cookie, game)` (GET `/api/game/cache`), `disk_limit(value)` (POST `/api/game/cache/settings` with `maxDisk`), `filler(email)` (an account + game + one player for the lending checks).

Check groups: needs a token (401); bad key name 400; missing key `key_not_found`; `set` returns tier `memory` and `expiresAt` None by default; a player's key is private to him; unknown `tier` 400; `ttl` beyond 30 days or a string is 400; value of 12288 chars is 413; missing value 400; `onlyIfAbsent` gives 409 `key_exists` and keeps the old value; `ttl: 1` expires (`expiresAt` ends with `Z`, gone after 1.2 s); `increment` starts at 0, adds `2.5`, rejects a string amount (400) and a non-number value (`not_a_number`). Disk tier: write and read a 5000 char value, increment checks disk values, counters on disk stay on disk. The panel sees `disk > 5000`, `memory > 0`, `keys == 5`; disk is counted against cloud saves; setting a key without tier moves it to memory. Race: 20 threads incrementing the same key, both memory and disk, must all return 200 and total 20. Disk limit: `maxDisk` -1 or 10^12 is `invalid_limit`; at first the plan is the limit (`ownDiskLimit` False); a game limit of 12000 drops what does not fit; three 5000 char disk keys leave only the newest (oldest `map1` dropped); a limit of 0 empties the disk and disk sets return `cache_full` while memory still works; `None` restores the plan limit. `delete` works once. WebSocket `cache.set` works. Shared keys: client write to a game key (`shared: True`) is `read_only_key`; plugin `cache` uses `ansekai.cache.set/get/increment/delete` (with `ttl`, `onlyIfAbsent`, `player`, `tier`); the client reads the game key and the plugin-chosen tier is `disk`. `cache/clear` is 404 for a stranger and empties everything for the owner. Memory lending: tests memory is 3 MB; a small plan keeps 1 MB and can borrow free memory. The lender fills 250 keys of 10000 chars (memory > 2000000); the keeper's 60 keys evict the lender's borrowed oldest keys (k0 gone, k249 present); the keeper then borrows back to 400 keys, the lender keeps between 900000 and 1000000 bytes (its own part is never taken) and the keeper's oldest (k60) is dropped; deleting the keeper's game gives the memory back (lender above 2000000 again).

### `Ansekai/backend/tests/e2e/soak.py` — hours of steady mixed traffic with leak watching

Docstring: runs only when named (`python3 tests/e2e build/ansekai soak`). Environment: `SOAK_SECONDS` (default 3600), `SOAK_RATE` requests per second (default 120), `SOAK_OUT` directory for `samples.csv` (default a temp dir `ansekai-soak-*`). It imports `csv`, `statistics`, `Counter`, `Path` and the `Socket` client.

#### Constants `WORKERS`, `SAMPLE_EVERY`
`WORKERS = 16` threads of simulated players; `SAMPLE_EVERY = 5` seconds between samples of the server process.

#### Constants `PLUGIN`, `LOOP`, `ROOM`
Luau sources installed in the soak game. `PLUGIN` is a public RPC `work` that sums 1..500 and echoes `params.n`. `LOOP` is a tick that counts and writes `soak/ticks` in realtime. `ROOM` has an `ansekai.on("message", ...)` handler that replies with `ansekai.room.send(player, { echo = message })`.

#### `class Soak`
Holds the whole run. Fields: `out` (output path), `random` (seeded `random.Random(1)`), `lock`, `done` (request counter), `failures` (dict of what answered 5xx or broke), `answers` (Counter keyed by (name, status)), `stopped` (None or a reason string), plus `owner`, `game`, `key`, `room` set in `setup`.

- `__init__(out)`: stores fields and calls `setup()`.
- `setup()`: makes the account `soak.owner@example.com` on plan "studio", a game `Soak`, enables the `guest` auth method, sets realtime rules `defaultAccess public` and path `soak` as `shared` (so players can write it), then uses an inner `install(kind, name, source, extra)` (kinds `plugins`, `loops`, `rooms/templates`, with id field names `pluginId`, `loopId`, `templateId`) to publish plugin `work`, loop `ticker` (20 Hz, then started) and room template `soak` (16 Hz, 64 players, `emptyClose` 3600), and opens one room with `open_room()`.
- `open_room()`: POST `/api/game/rooms/open`; returns the room id on 201, else "".
- `guest()`: POST `/api/players/guest`; returns headers with bearer token, or None if it did not return 201.
- `count(name, status)`: under the lock adds to `done` and to `answers`; any status >= 500 is added to `failures` under `"<name> <status>"`. Called by `act` and friends.
- `act(player, rng)`: picks one action by weight: under 0.2 `data/set` + `data/get` on one of 51 keys with up to 500 chars; to 0.35 realtime set + get on `soak/p<0..200>`; to 0.55 plugin call `work`; to 0.65 cache set; to 0.72 a raw upload of 1 byte to 64 KB, then if 200/201 a download and a delete (files come and go, the trash sweep takes them later); to 0.82 `room_visit`; to 0.9 a module socket for `auth` that opens, calls `auth.guest` and closes (always closed in `finally`); to 0.95 a panel call GET `/api/game`; else `players/me`.
- `room_visit(player, rng)`: POST `/api/rooms/join` for the room; if 404 or 410 the room is gone and a new one is opened (under the lock); if not 200 it returns; otherwise it opens a room socket with the ticket, sends a `hello`, then 1 to 20 `message` frames 20 ms apart, and closes the socket in `finally`.
- `worker(until, rate)`: one thread. Its own `random.Random`, a `pause = WORKERS / rate`. In a loop until `until` or `stopped`: with probability 1% (or if there is no player) gets a new guest, calls `act`, catches `OSError`, `ConnectionError`, `KeyError`, `ValueError` (counted as `error <TypeName>` failures), then sleeps the rest of the pause. This is how the request rate is steered.
- `sample(pid)`: reads `/proc/<pid>/status` and `/proc/<pid>/stat` and returns `rss_mb` (VmRSS), `fds` (entries of `/proc/<pid>/fd`), `threads` and `cpu_seconds` (utime + stime from stat fields 11 and 12 after the closing parenthesis, divided by `SC_CLK_TCK`). Linux only.
- `database_connections()`: runs `psql` and returns the count of `pg_stat_activity` rows for the test database.
- `watch(until, pid, samples)`: a thread. Every 5 s it takes a sample plus database connections and request count, appends it to `samples` and writes a row to `samples.csv` (header: seconds, rss_mb, fds, threads, cpu_seconds, database, requests; flushed each row). If `/proc/<pid>` is gone it sets `stopped` to "the server went away after N requests"; if `/api/hello` is not 200 it sets "the server stopped answering".
- `run(seconds, rate, pid)`: starts 16 worker threads (daemon) and one watcher, joins them, returns the sample list.

#### `raw_upload(who, data)`
Makes a fresh `HTTPConnection` to `127.0.0.1:PORT`, POSTs bytes to `/api/storage/upload?name=soak.bin`, returns (status, headers, text), always closes the connection. Used only by `Soak.act`.

#### `raw_get(who, path)`
Same but GET; returns (status, bytes). Used only by `Soak.act`.

#### `trend(samples, field)`
Takes the median of the first third and of the last third of the samples, and computes a least squares slope (value per second, times 3600 for "per hour"). Returns (first, last, hourly). If all times are equal the spread divisor falls back to 1.

#### `test_soak()`
The test (named only). It reads the environment, builds `Soak`, runs for `seconds` at `rate` using `server_process["pid"]` (from `harness`; the pid of the running server), prints the totals, the failures sorted by count, and the status counts per action. Then: `soak.stopped` must be None. Warm up: only samples at or after `max(300, seconds * 0.2)` seconds count, and at least 12 of them are needed. The growth limits from first third to last third are `rss_mb`: 10% of the first plus 20 MB; `fds`: 20; `threads`: 4; `database`: 4. A field that grows more is a leak. The last check is that no failure key ends in a number (no 5xx answers). Note: failures named `error <TypeName>` do not end in a digit, so they are printed but do not fail the test (this is how the code reads; it may be on purpose).

### `Ansekai/backend/tests/e2e/stress.py` — 64 clients on kept connections, no request may hang

No docstring. It imports only `http.client`, `json`, `threading`, `time` and `harness`.

#### Constants `THREADS`, `SECONDS`, `STUCK`
`THREADS = 64`, `SECONDS = 30`, `STUCK = 3.0` (a request that takes longer than 3 seconds is reported as stuck).

#### `test_http_stress()`
Named-only test. Makes an owner and a game, enables `email_password`, registers 64 players (`stress0..63@example.com`) and keeps their tokens. Each of the 64 threads runs `client(index)`: even indexes keep one connection (`kept`), odd indexes ("fresh") send `Connection: close` and open a new connection per request, like `urllib` does in the other tests. It rotates three requests by `step % 3`: `data/set` (key `k<step%5>`), `data/get`, and GET `/api/players/me`. If the request raises, it records (path, seconds, error name, "fresh" or "kept", step), closes and reopens; if it succeeds but took more than `STUCK` it records `slow`. The connection timeout is 10 seconds. After 30 seconds it prints how many requests ran and how many got stuck, then `check(not stuck, ...)`. The comment says it exists because e2e runs now and then hit a request that hangs.

## Settings, constants and limits

All numbers below are what the tests expect; the real limits live in the server code (other parts of this guide).

| Name | Value | Meaning |
|---|---|---|
| Plugin source limit | 70000 bytes refused (413); 30000 comment + code accepted | Plugin routes accept a body bigger than a normal request |
| Normal request limit | a 20000 char field on `/api/game/limits` is not 200 | Other routes keep the small limit |
| Tick rate | 1 to 60 per second (0 and 61 give 400); "solo" plan max 5 (6 gives 400/403) | Loop and room tick limits |
| Jobs per plugin | at most 64; minimum period above 5 s | `ansekai.every` |
| Bomb time | each bomb answers in under 2 s | RPC time and memory fence |
| Log retention | 30 days (31 day old rows removed, 7 day old kept) | plugin_logs, loop_logs, room_logs, cheat_logs |
| Loop log rate | at most about 45 lines in a second at 60 Hz | Limit of log lines per second |
| Loop crash rule | 5 crashes in a row stop a loop | Auto-stop |
| Included plugin runs | 100000000 | Runs inside the plan are free |
| Physics worlds | at most 4 per run (2D and 3D together) | `ansekai.physics.world` and `physics2d.world` |
| Sensors | at most 16 in a world of 4096 bodies | Box2D sensors |
| `moveTo` time | between 1/240 and 3600 seconds | Kinematic move |
| Contacts | a world keeps twice its bodies in contacts | Pile-up guard |
| File size over HTTP | 60 MB declared is 413 at the head | Plan limit |
| Signed link life | at most one week (999999999 is 400) | `expiresIn` |
| Download price | 0.08 dollars per GB | `dollarsPerGb` |
| Cloud saves of the test plan | 1000000000 bytes | `accountLimit` |
| Folder depth | 17 levels is 400 | Folder path check |
| Cache value | 12288 chars is 413 | Value size |
| Cache ttl | more than 40 days is 400 (the test uses 40*24*3600) | End of a key |
| Test cache memory | 3 MB total, a small plan keeps 1 MB | Memory lending |
| Soak: `WORKERS`, `SAMPLE_EVERY` | 16, 5 s | Threads and sample gap |
| Soak: `SOAK_SECONDS`, `SOAK_RATE`, `SOAK_OUT` | 3600, 120, temp dir | Environment settings |
| Soak growth limits | rss 10% + 20 MB, fds 20, threads 4, database 4 | Leak check |
| Soak warm up | `max(300, 20% of seconds)`, at least 12 samples | Ignored start |
| Stress: `THREADS`, `SECONDS`, `STUCK` | 64, 30, 3.0 | Stress shape |
| Ports | `PORT` 4100, `TLS_PORT` 4102 | From `harness.py` |

## Things that bite

- `check` exits the whole run on the first failure (`sys.exit(1)`), so one failing line hides everything after it in the same test, and in the default order the tests after it never run.
- Order matters. `PLAN` runs `test_plugins` before `test_loops`; `test_cli` needs the deploy key route, so it comes after `test_deploy_keys`. `test_physics` uses plugins and loops that share the realtime tree of its own game only; the per-game realtime keeps tests apart.
- Many checks depend on time: `time.sleep(5.2)` waits for the usage flush (counts appear after about 5 seconds), `time.sleep(5.5)` twice for the job, and loop checks use tick counts like `32 <= count <= 44`. On a busy machine these can flake; the test code has comments about this (for example the physics ball "sinks a little" on a busy machine).
- Tests edit the database directly (`UPDATE users SET storage_bytes`, `plugin_handlers.next_run`, `plugin_usage.runs`, deleting games). They need `psql` access with `ADMIN` and `DATABASE`. Padding of `storage_bytes` in `test_storage` is removed in a `finally`; other edits are reset by hand. If a test crashes in the middle, the account state is left behind, which is fine because every test makes its own accounts.
- Inner function `sql` in `test_storage` shadows `harness.sql(database, text)`: inside that test `sql(text)` takes one argument.
- `test_deploy_keys` relies on the rule "one request names one game or none": the same gameId in query and body must match, else `game_mismatch`.
- `test_file_tunnels` skips parts quietly (prints "skipped ...") when `node`, `SDKs/web/dist/index.js` or `aioquic` are missing, so a green run may not have run them.
- `test_soak` needs `server_process["pid"]` and Linux `/proc`. It prints but does not fail on `error <Type>` failures. The room, loop and plugin it makes never stop on their own for an hour; the room has `emptyClose` 3600.
- `test_http_stress` and `test_soak` are `named=True`: they never run in the default run, so a regression there is only found when someone runs them.
- The CLI test shells out to `node`; its output strings (`made plugin hello`, `Everything is saved and live.`, `plugin hello: changed here`, `isn't one of`) are matched exactly, so a change of wording in the CLI breaks the test.
- The tests mix English "bomb" error codes (`plugin_timeout`, `plugin_out_of_memory`, `plugin_error`): they are part of the public error surface; changing them in the server must change the tests.

## How to change it

1. To add a new check to plugins: open `test_plugins` in `server_code.py`, find the section comment closest to your topic (for example `# One run is one transaction`), and add an `rpc` to the Luau source of the plugin there (use `install(...)` for a new plugin), then add `check(...)` lines. Use `rpc(name)` for client calls and `panel(path, body)` for owner calls. Keep the Luau inside the triple-quoted string.
2. To add a new "bomb" (hostile Luau code): add an entry to the `bombs` dict in `test_plugins` as `"name": ("expected_error", "luau code")`. The loop `for name, (expected, _) in bombs.items()` will check that it returns 500 with that error in under 2 seconds. For loops, add to the `bombs` dict in `test_loops` as `(source, reason)` where `reason` appears in `lastError`.
3. To add a new test function: write `def test_x():` in the right file, import nothing new (the `from harness import *` line is enough), then register it in `PLAN` in `Ansekai/backend/tests/e2e/__main__.py` as `Step(module, module.test_x)`. Add `named=True` for long ones, `needs="admin"` when it needs the admin session, and `gives="..."` if later tests need what it creates. Put it in the right place in the order.
4. To change the soak traffic mix: edit the weights in `Soak.act` in `soak.py` (the `pick < 0.2`, `0.35`... chain). Keep every branch calling `self.count(name, status)` so the answer table and the 5xx check see it. To change what is watched, add a field to `sample`, add it to the CSV header in `watch` and to `limits` in `test_soak`.
5. To add a file or cache rule: in `storage.py` add `files(...)` or `cache(...)` calls in `test_storage` / `test_cache` near the matching comment; for a new transport, extend the tuple list in `test_file_tunnels` (`for mode, road, expected in (...)`) and the `files_road` helper.
6. To change stress size: edit `THREADS`, `SECONDS` and `STUCK` at the top of `stress.py`.
