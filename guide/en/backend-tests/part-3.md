# backend-tests — part 3: latency, load, metrics and native SDK end-to-end tests

## What this part is

These five files live in `Ansekai/backend/tests/e2e/`. They belong to the end-to-end (e2e) test suite of the Ansekai backend. Ansekai is the game backend (accounts, data, rooms, storage, plugins and so on). An e2e test starts the real server binary, talks to it over HTTP, and checks the answers. Nothing is mocked inside the server.

Four of the files are Python and one is Node.js:

- `latency.py` — tests rooms that run on a far-away **node**. A *node* is an extra server that joins the **main** server (the first server, which holds the main database). A *home* is the main server that owns a game's data; a node borrows ("leases") a player's data while its room runs. The file puts a fake 100 ms network delay between the servers and checks that nothing is lost and the room keeps its tick rate. It also tests a node that stops, crashes, hangs, or has a player move between regions.
- `load.py` plus `load_room.mjs` — a load test. `load.py` opens rooms and starts many Node.js bots (`load_room.mjs`) that use the Web SDK to play in them. It prints tick rate, gaps, ping and CPU numbers. It only runs when named.
- `metrics.py` — tests the graphs (admin and per-game) and the `/metrics` endpoint for Prometheus.
- `native.py` — tests the native SDK (a C++ client library with a C API, built separately under `SDKs/native/build`), plus the Godot plugin and the Unity core, which sit on top of it. It runs small C programs from that build folder and checks their exit code and that their last output word is `ok`.

Words used here. A **room** is one running match on the server, with a Luau script (Luau is the scripting language the server runs for game logic) that handles `join`, `message` and `tick` events. A **template** is a room's definition (source, tick rate, connection mode). A **tick** is one step of the room's loop; `tickRate` is steps per second. **Self packet** is Ansekai's own sealed UDP packet format. **Link** means one connection of a game module (data, realtime, storage) over a mode: http, websocket, tcp, udp, webtransport. **Module** is one part of the backend a game can use (data, realtime, storage, rooms...). **World** is an uploaded physics scene (for synced objects). **Sync** is the physics sync feature (server-run bodies sent to players as snapshots).

## How it works from start to finish

The runner is `__main__.py` (not in this part). It starts the server, a fake Google, a fake mail server, then runs a list of `Step(module, function, needs=..., named=...)` entries. Every test function in this part is one step:

```
__main__.py  -> builds environment: metrics.environment() is merged into server env
             -> Step(native, native.test_native_siv) ... test_unity     (always, if built)
             -> Step(metrics, metrics.test_metrics, needs="admin")
             -> Step(native, native.test_native_reconnect, needs="admin")
             -> Step(load, load.test_room_load, named=True)            (only when named)
             -> Step(latency, latency.test_remote_latency, needs="admin", named=True)
             -> Step(latency, test_remote_shutdown / crash / hang / move, needs="admin")
```

`needs="admin"` means the step receives `admin` (an admin cookie) and `path` (the hidden admin path) arguments. `named=True` means it runs only if you name it on the command line (for example `tests/e2e build/ansekai load`).

Typical flow of a native test:

```
Python test: make an account + game through the panel API
  -> set modules / rules / templates through /api/game/... calls
  -> run C program (ansekai_smoke, _rooms, _links ...) with url, game key, email, password
  -> C program plays as a client, exits 0 and prints "ok" last
  -> Python check(code == 0 and output.endswith("ok"))
```

Typical flow of a latency test:

```
start_node(i) -> forget_member() -> POST /api/setup role=node  (node joins main)
create account, plan "live", game, template, publish, enable region
tc netem delay on loopback ports 4096..4223   (only the node's ports)
open room in region -> players register, join with a ticket, open a Socket to the node
measure tick rate and gaps, write on the home, stop counting
compare what the room counted with what the home stored
```

Shared helpers (`check`, `call`, `new_account`, `create_game`, `game_detail`, `give_plan`, `start_node`, `stop_node`, `forget_member`, `main_sql`, `Socket`, `BASE`, `PORT`, `TLS_PORT`, `TCP_PORT`, `UDP_PORT`, `server_environment`) come from `harness.py`, `clients.py`, `wire.py` and `worlds.py`, which are other parts of this module. They are only used here, not defined here.

## Files

### `Ansekai/backend/tests/e2e/latency.py` — rooms on far nodes with a slow network, and node failures

The file imports everything from `harness`, `clients`, `wire`. Constants are read from environment variables so a developer can tune a run. The slow network is made with Linux `tc` (traffic control) and `netem` on the loopback interface; it needs passwordless `sudo`. The test class `Network` is a helper that starts one or two nodes and a game with a counting room for the crash/hang/move tests.

#### `DELAY_MS`
Delay in milliseconds for each direction, from env `LATENCY_DELAY_MS`, default 100. A round trip is therefore 200 ms or more. Used by `delay` and in the printed report.

#### `EXACT`
True unless env `LATENCY_EXACT` is `"0"`. A build with a sanitizer runs slower than a tick allows, so some ticks end early and counts cannot match exactly; set `LATENCY_EXACT=0` to skip the two exact-count checks.

#### `PLAYERS`
15. Comment says a tick may make 50 calls (3 per player, 3 for the game, 1 for numbers, 1 for a shared counter).

#### `WORK`
A Luau snippet inserted into the room script for every player in every tick: `ansekai.data.increment(player, "steps", 1)`, read `mark`, write `mark + 1`. It is the empty string when env `LATENCY_WORK=none` (measure the room alone). Note: the test also builds a Luau `WORK` boolean inside the script text on its own (see `test_remote_latency`).

#### `SECONDS`
20. The measuring time; the test sleeps half of it twice.

#### `TICK_RATE`
128 ticks per second for the template.

#### `delay(on)`
Turns the fake delay on or off.
- Parameter `on`: True to install, False to only remove.
- Side effects: runs `sudo -n tc ...` commands (ignored if they fail, `check=False`). First it deletes the root qdisc of `lo`. If `on`, it adds a `prio` qdisc with 3 bands, puts a `netem` qdisc (delay `DELAY_MS` ms, plus `LATENCY_LOSS` percent loss if set) on band 3, and adds two u32 filters that send traffic with destination or source port matching `4096 / 0xff80` (ports 4096 to 4223) to that band. So only the test nodes' ports wait; PostgreSQL and ScyllaDB stay fast.
- Caller: `test_remote_latency` (on and, in `finally`, off). Called twice off on purpose (safe to repeat).
- Trap: if `sudo` is not passwordless, nothing happens silently and the test measures no delay.

#### `test_remote_latency(admin, path)`
Proves: a room on a node with a slow link to its home keeps its tick rate, no tick waits for a round trip, a change on the home reaches the node copy by push within a second, and no player step is lost or counted twice.
Steps:
1. `start_node(0)`, `forget_member` (removes an older member of that name, returns a join code), `POST /api/setup` with role `node` and region `Europe`; expects 201.
2. New account `latency@example.com`, plan `live`, game "Far Rooms", email/password auth on.
3. Creates a template `far` (matchSize 2, matchWait 30, playersOpen, `TICK_RATE`) with a Luau script. The script counts per player in its own memory (`counted`), optionally does `WORK` per tick, increments `lat/seen`, reads `lat/outside` (a value the test writes on the home, with its time, to measure the lag), writes `lat/ticks` with ticks, rate, slowest gap, counts, issued, outside_lag; and calls `ansekai.cache.increment("lat:hits", 1)` (a shared counter that waits for the home's answer while the room ticks on). A `message` handler reacts to `stop` (stop counting) and `reset` (reset the measure).
4. Publishes the template; sets room regions to `Default` and `Europe`.
5. `delay(True)`, then opens a room in Europe (expects 201).
6. For each of `PLAYERS`: register, `POST /api/rooms/join` until it returns a `ticket` (up to 10 s), open a `Socket` to the node port with the ticket (status must be 101), send a `hello` frame, wait for a `reply`.
7. Warm-up 3 s, send `reset`, wait `SECONDS/2`, read `lat/ticks`. Checks: rate above 80% of `TICK_RATE`; slowest gap under 0.1 s.
8. If work is on: three times, the panel writes `lat/outside` on the home with the current time and the test waits for the room to see it; checks all lags exist and the median is under 1 s.
9. A second `reset`; for `SECONDS/2` four players write `bonus` on the home each second (so the home takes data back and the node takes it again). Prints the rate and gap.
10. `finally: delay(False)`. Sends `stop`, waits until `lat/ticks.stopped`, closes the room, closes sockets, waits.
11. Compares `counted` (room memory) with the home's `steps` per player, retrying up to 15 s. On mismatch prints the room logs. Check `not lost or not EXACT`. Same for `mark` (read and write in one tick).
12. If work is on: the shared counter `lat:hits` must satisfy `issued <= hits <= issued + 1` (every increment arrived once; the last one may count).
13. `finally` turns delay off and `stop_node`.
Inner helpers: `panel(where, body)` posts to `/api/game/rooms/<where>` and returns `(status, json)`; `realtime(path_name)` reads `/api/realtime/get` and returns `node.value`; `data(who, name)` reads `/api/data/get`.
Edge: the loop condition for waiting on `outside_lag` has a strange second part (`abs(...) < 0`, always false); it works only through the first part and the 5 s deadline. Caller: `Step(latency, latency.test_remote_latency, needs="admin", named=True)`, so it runs only when named.

#### `test_remote_shutdown(admin, path)`
Proves: a node that stops cleanly sends its last changes and gives its leased player data back to the home before it exits.
Flow: join a node, create a game with a template `busy` (tick rate 64) that counts per player and does `ansekai.data.increment(player, "steps", 1)` and writes `stop/counted`. Waits up to 15 s while opening the room answers `region_unavailable` (a node reusing a dead node's name is pinged again by gossip, the node-to-node health talk, within a few rounds). Three players join. After 2 s the main database table `data_leases` must have 3 rows for the game (the node holds their data). Then `stop_node(node)`. Reads `stop/counted`; each player's home `steps` may differ from the room count by at most 1 (the last tick may or may not have been sent). Then `data_leases` must have 0 rows (given back). `finally` stops the node if it was not stopped.

#### `COUNTING`
A Luau script string used by `Network`. Each tick, for every player in the room, `ansekai.data.increment(player, "steps", 1)` and then count it, so a tick that a busy machine ends in the middle counts nothing it didn't save; write the counts to `count/<room id>`.

#### `Network` (class)
Helper that builds a small multi-region setup.
- `__init__(admin, path, email, regions)`: for node indexes `(0, 2)` zipped with `regions`, starts a node, `forget_member`, and joins it with its region (expects 201). Index 1 is skipped because a node of `test_network` was removed for good under its name. Then makes an owner account, plan `live`, game "Far Rooms", email auth, a template `count` (tick rate 64, `COUNTING`), publishes it, sets regions to `Default` plus the given ones.
- `panel(where, body)`: same as in the tests above, using the owner cookie.
- `open(region)`: opens a room of the `count` template in a region, retrying up to 15 s on `region_unavailable`; checks 201; returns the room id.
- `player(email)`: registers a player; returns `(player id, headers with game key and bearer token)`.
- `join(room, who)`: gets a ticket (retry up to 10 s), picks the node whose url equals the answer's `url` (else the main `PORT`), opens a `Socket`, sends `hello`, waits for `reply`; returns the socket.
- `steps(who)`: the player's `steps` data value from the home, or `None` on a non-200.
- `counted(room, player)`: reads `count/<room>` in realtime and returns that player's count. An empty Luau table arrives as an empty JSON list, so non-dict values give 0.
- `leases(player)`: number of `data_leases` rows for the player (SQL on the main database).
- `stop()`: for each node still running, sends `SIGCONT` (in case it was frozen) and calls `stop_node`.

#### `wait(condition, what, seconds=15)`
Polls `condition()` every 0.2 s until true, else `check(False, what)`. Used by the three tests below.

#### `test_remote_crash(admin, path)`
Proves: when a node dies (SIGKILL) while holding player data, a write on the home does not wait long (under 4 s), takes the data back, stores the write, and the player can continue in a room on the home.
Flow: one Europe node, two players join a Europe room. Waits for both leases and steps above 50. Kills the node. A `/api/data/set` of `steps=1000` must answer 200 in under 4 s; the lease for that player is 0 and steps equal 1000. The second player joins a room in `Default` (home) and its steps must grow by more than 20 beyond the previous value. `finally: network.stop()`.

#### `test_remote_hang(admin, path)`
Proves: a node that stops answering (SIGSTOP, like a broken network) cannot overwrite the home's newer write when it wakes up.
Flow: one player in a Europe room, lease held, steps above 50. SIGSTOP the node, wait 0.5 s, write `steps=100000` on the home (must answer 200 in under 4.5 s). SIGCONT. Waits up to 30 s for steps above 100020 (the room continues from the home's value), then after 2 s checks steps are still above 100000, so the old node data never came back over it.

#### `test_remote_move(admin, path)`
Proves: a player who plays in Europe, then in Asia, loses no steps; data moves node to node through the home.
Flow: two nodes (indexes 0 and 2), regions Europe and Asia. The player joins the Europe room, waits until the room counted over 100, closes the socket, after 2 s records `first` and checks the room stopped counting. Then the same in the Asia room (`second`). Finally waits until the home's `steps == first + second`.
#### `test_home_away(admin, path)`
Proves: the home of a game dies and comes back after more than the life of a lease, and nothing of the room on the node is lost.
Flow: one player in a Europe room, lease held, steps above 50. The home is killed, 35 seconds go by, it starts again. The steps of that time arrive within 20 seconds; 8 seconds later the room is still open; after the player left the home has exactly the steps the room counted.

#### `test_node_comes_back(admin, path)`
Proves: a node that died starts again before its leases ran out and its first changes count like any others; a player has one name.
Flow: the node is killed after 200 steps and started again, the home still knows the lease. A new room counts, and in the end the home has the steps from before plus those of the new room. Then a room whose code writes one key under the id of a player and under the same id in capitals: both read the same value, there is one lease, and "nobody" is no player.

#### `test_remote_gift(admin, path)`
Proves: code of the home that touches two players goes through while a room elsewhere writes one of them all the time.
Flow: the player who gets the gifts is in a Europe room that counts steps. An rpc of the home adds to the giver and then to the taker, five times; each call has to answer 200, and the test prints how long they took. In the end `given` is 5, `coins` is 25 and the home has every step the room counted.


#### `test_remote_open(admin, path)`
Proves: code of the game opens rooms in the middle of its transaction and gets rooms that work.
Flow: an rpc writes a plan, creates a room with one invited player, adds another one, and then writes three values for which a trigger of the test lets the database take 0.7 seconds each. For a node in Europe and for the home: the `start` of the room finds the plan, both players get a ticket and a third one hears `not_invited`, and the record is still open three seconds later. The same rpc with an error at the end leaves no record and no trace of a room, with `ansekai.rooms.close` a closed record and no start, and with a template whose code ends at once a record that says "error". In the end the node is killed: the record closes and the logs of the game say that a room didn't start.

#### `test_remote_flood(admin, path)`
Proves: a room that writes without a pause takes nothing from the others.
Flow: one room writes 40 cache values of 11 KB in every tick, 32 ticks a second. Beside it on the same node run a room of the same game and one of another account; each reads a path it never read before in every tick, so each read waits for the home. Both have to get answers, the other game more than 4 in a second. Then the main is stopped with SIGSTOP for 15 seconds: the node may grow by 150 MB at most, and the rooms go on after SIGCONT.

#### `test_blocked_call(admin, path)`
Proves: a call that can't wait in the background, here inside of `table.sort`, holds its room for ten seconds and no longer. The main is stopped for 25 seconds with SIGSTOP right before it.

#### `test_older_node(admin, path)`
Proves: a real server of an older release loses no write beside the main of now. It runs only with `E2E_OLDER_NODE` (its binary) and `E2E_OLDER_NODE_DIR` (the backend folder it was built from).
Flow: the node joins with the build of now and starts again with the older one. For TCP, QUIC and HTTP a room there writes 500 paths, while the database of the main is away for 6 seconds and the main starts again. All 500 have to be there.

### `Ansekai/backend/tests/e2e/load.py` — room load test driver

Docstring: shows how the tick rate, gaps between ticks and ping hold when rooms fill. It runs only when named. The bots run on the same machine, so numbers are never better than the machine. When there are at least 4 cores and `taskset` exists, the server is pinned to the first half of the cores and the bots to the second half, as if on two machines.

#### `TICK`
Env `LOAD_TICK`, default 32: the template's tick rate.

#### `INPUT_HZ`
Env `LOAD_INPUT_HZ`, default "10": how often each bot sends a move. Passed as a string to the bots.

#### `SECONDS`
Env `LOAD_SECONDS`, default "15": measuring time per stage (string).

#### `STAGES`
Env `LOAD_STAGES`, default `1x250,1x500,1x1000,4x500`. Parsed into tuples `(rooms, players per room)`.

#### `CORES`, `SERVER_CORES`, `BOT_CORES`
`os.cpu_count()` (or 2); the server gets `0-(CORES//2-1)`, bots get the upper half, as `taskset` list strings.

#### `PIN`
True when env `LOAD_PIN` is "1" (default), `CORES >= 4`, and `taskset` is found.

#### `PER_PROCESS`
Env `LOAD_PER_PROCESS`, default 100: players per Node.js bot process (more would make the bots the bottleneck).

#### `ROOM`
The Luau script of the test room: on `join` it sets `p/<player>` to `{x=0,y=0}` in room state; on `message` kind `move` it sets that player's `x`,`y`; each tick it increments `count` and sets `tick` in state. The bots watch `tick`.

#### `server_pid()`
Returns the newest process id matching `build/ansekai` (`pgrep -n -f`) as a string. Used for pinning and CPU reading.

#### `process_cpu(pid)`
Reads `/proc/<pid>/stat` and returns user plus system CPU seconds (fields 11 and 12 after the closing parenthesis, divided by clock ticks). Returns 0 if the file is gone (process ended).

#### `server_cpu_seconds()`
Same for the server pid, but also returns field 17 (the thread count). Raises if the server is gone.

#### `test_room_load()`
Proves: players can join at each stage (the only hard check is `joined > 0` for every row); the rest is a report.
Flow:
1. Account, plan `live`, game "Load Game", guests on. Removes auth limits (all rules, allow and block empty) because every bot comes from one address.
2. Creates and publishes template `arena` with `ROOM`, `TICK`, maxPlayers 1000.
3. If `PIN`, pins the server with `taskset -a -pc`.
4. For each stage: opens `rooms` rooms; for each room, starts `ceil(players / PER_PROCESS)` `node load_room.mjs BASE key room count SECONDS INPUT_HZ` processes (under `taskset -c BOT_CORES` if pinned). Reads server CPU and bot CPU before; sleeps `0.8 * SECONDS` and reads the bot CPU in the window (a finished process has no `/proc`); collects each process's last stdout line as JSON (must start with `{`).
5. Builds one row: joined and lost sums; worst-case combination (minimum of p50 and p5 ticks per second; maximum of gap p95, p99, max; ping p50, p95; join seconds); `server cores` (CPU seconds divided by wall time), `bot cores`, `threads`, merged `errors`, and lists of `closes`, `lost at`, `protocols`. Prints it as JSON. Closes the rooms and waits 3 s.
6. At the end it reads the game's room logs, prints the first 12, and checks every row joined more than 0.
Caller: `Step(load, load.test_room_load, named=True)`.

### `Ansekai/backend/tests/e2e/load_room.mjs` — one bot process for `load.py`

Run as `node load_room.mjs <url> <game key> <room> <players> <seconds> <inputs a second>`. It imports `createClient` from the built Web SDK at `SDKs/web/dist/index.js` (so the Web SDK must be built). It prints one JSON line with what it measured. It is a script, not a module, so its entries are top-level pieces.

#### Top-level setup
Reads the arguments; `joinAtOnce = 40` (join in batches); `closes` and `lostAt` collect why sockets closed and when players were lost. If env `LOAD_WS` names a folder, the WebSocket class comes from the `ws` package there (its errors say what was wrong with a frame); otherwise the global `WebSocket`. It then replaces `globalThis.WebSocket` with a subclass that counts every `error` and `close` event in `closes` under a text key like `1006 - unclean`.

#### `errors`, `bots`
Counters of error codes and the list of connected bots.

#### `note(error)`
Adds one to `errors[code]` where code is `error.code`, else `error.message`, else the string form.

#### `bot()` (async)
Makes a client, `client.auth.guest()`, `client.rooms.join(roomId, { format: env LOAD_FORMAT or "binary" })`. On room event `state` it reads `tick` from room state and, if it changed, pushes the current `performance.now()` into `seen.ticks`. On `lost` it sets `seen.lost` and records `[ms since start, bots.length]` in `lostAt`. Returns the `seen` object (with `room`).

#### Main flow
- Joins bots in batches of 40; a failed bot calls `note` and is dropped. Records `joinSeconds`.
- If `inputHz > 0`, each bot gets an interval sending `{kind: "move", x, y}` random in 0..100.
- Waits 2 s, then clears each bot's ticks and measures for `seconds`.
- For each bot: ticks per second in the window; gaps between consecutive ticks; room ping (`room.ping` seconds times 1000).
- Helpers `sorted`, `at(list, part)` (percentile pick, `null` for empty list), `round` (one decimal).
- Prints JSON: `joined`, `joinSeconds`, `lost`, `ticksPerSecond {p50,p5,min}`, `gapMs {p50,p95,p99,max}`, `pingMs {p50,p95}`, `errors`, `closes`, `lostAt` (first 5 and last 3), `lostCount`, `protocols` (count per `room.protocol`).
- Clears the timers, makes every bot leave (ignoring errors), `process.exit(0)`.
Edge: a bot that failed to join never counts as lost. `LOAD_WS` has no default.

### `Ansekai/backend/tests/e2e/metrics.py` — graphs and Prometheus `/metrics`

Docstring: graphs of the admin side and of a game, and `/metrics`. A minute of the graphs is a second in tests, so an hour is a minute.

#### `TOKEN`
`"test-metrics-token-0123456789"`: the value the server is given as `ANSEKAI_METRICS_TOKEN`.

#### `environment()`
Returns the env vars added to the server process: `ANSEKAI_METRICS_MINUTE=1` (a "minute" of graph data lasts a second) and `ANSEKAI_METRICS_TOKEN`. Caller: `__main__.py`, merged into the server environment.

#### `test_metrics(admin, path)`
Proves, in order:
1. `GET /metrics` from this machine returns 200 with a `text/plain` content type, and contains the series names `ansekai_requests_total{class="5xx"}`, `ansekai_request_duration_seconds_bucket{le="+Inf"}`, `ansekai_db_queries_total`, `process_resident_memory_bytes`, `ansekai_connections`, `ansekai_late_ticks_total`.
2. A request that claims to be from the outside (header `X-Ansekai-Client: 203.0.113.5`) gets 404 without a token and with a wrong bearer, and 200 with the right bearer.
3. A game owner account creates a game "Graphs", gets its API key, and registers 5 players (so the game has calls).
4. `/api/admin/metrics` without the admin header is 404; `range=forever` is 400.
5. For up to 15 s it polls `range=1h` for the server and the game until it finds a point with `requests > 0` and a game point with `calls > 0`. Checks the server body has `node` and `nodes`, the point has keys `p95, queries, cpu, memory, connections, rooms, lateTicks` and `memory > 0`; `queries > 0`; the game point has `calls >= 5`.
6. Another account gets 404 on this game's metrics; `range=7d` for the owner gives 200 (longer ranges are hours).
7. For up to 75 s it polls `range=7d` until points appear; the first point must have `requests > 0` and the series `resolution` must be 60 (a test hour is a minute and its minutes become one point).
Inner helpers: `admin_metrics(query)` (GET `/api/admin/metrics` with the admin cookie and `X-Ansekai-Admin`), `game_metrics(query, cookie=owner)` (GET `/api/game/metrics?id=...`). Both return `(status, json or {})`.
Caller: `Step(metrics, metrics.test_metrics, needs="admin")`, placed before network tests so new games do not go to leftover members.

### `Ansekai/backend/tests/e2e/native.py` — native SDK, Godot and Unity end-to-end tests

Docstring: the native SDK's C API runs a whole session, rooms and a subscription that outlives a cut against the server. It also imports `worlds` (to upload physics worlds). Each test looks for a built C program; if missing it prints "skipped ..." and returns (not a failure), except Godot and Unity, which fail if `ANSEKAI_E2E_REQUIRE_GODOT` / `ANSEKAI_E2E_REQUIRE_UNITY` is set (CI sets them).

#### `BUILT`
Folder of the native build: env `ANSEKAI_E2E_NATIVE`, else `SDKs/native/build` relative to the test folder. Build command in the comment: `cmake -S SDKs/native -B SDKs/native/build -G Ninja && ninja -C SDKs/native/build`.

#### `program(name)`
Returns the path `BUILT/ansekai_<name>`, or prints a skip message and returns `None` if it does not exist. Used by every native test.

#### `native_game(owner, name)`
Creates a game, turns on the `email_password` auth method, returns `(game id, API key)`. Used by most tests here.

#### `test_native_sdk()`
Proves: the whole client session (register, data, etc., done inside `ansekai_smoke`) works over plain HTTP, over TLS with the test certificate, over TLS with "insecure" (developer server, no check) and that an untrusted certificate is refused.
Flow: game with shared realtime path `rooms`, the `data` module on a websocket with chacha20_poly1305 over TLS key exchange (so the client moves data to a WebSocket), and published content with `menu.play` in en and tr. Inner `run(url, email, *extra)` runs `ansekai_smoke url key email password session.json *extra` in a temp folder (timeout 120 s). Four cases: `BASE`; `https://localhost:TLS_PORT` with the certificate; with `("-", "1")` (insecure on); with `("-", "0", "untrusted")`. Each must exit 0 and end with "ok". (Unclear: what the exact meaning of the smoke args after the session file is; they come from the `ansekai_smoke` source, not read here.)

#### `test_native_rooms()`
Proves: rooms work through the C API on every connection mode, with ML-KEM variant, and a UDP room over plain HTTP falls back to the websocket.
Flow: plan `live`; one Luau script (join sets `players/<id>` with `hp=100` and a vector; message `hit` lowers hp, `at` echoes back with `ansekai.room.send`, `done` closes the room). Creates, publishes and opens-to-players six templates: `native_duel` (size 1, websocket), `native_pair` (size 2, wait 600, websocket), `native_duel_tcp`, `native_duel_udp`, `native_duel_kem` (udp, `aes_256_gcm_siv`, `ml_kem_768`), `native_duel_wt` (webtransport). Then runs `ansekai_rooms` seven times (websocket on HTTP, websocket over TLS, tcp, udp, udp with KEM, webtransport, and a udp room over plain HTTP with `("-", "websocket", "native_duel_udp")`), timeout 180 s each.

#### `SYNC_OBJECTS`
What the templates of the SDK tests say about the objects their players make (`Hero`, `Crate` and the scenes of Godot), for `syncObjects`.

#### `test_native_sync()`
Proves: synced objects through the C API: a hero walks to a wall and through it, another player draws it from snapshots, on websocket, webtransport and udp, and over UDP with 25% packet loss.
Flow: uploads `worlds.arena(5)` (wall with its near face at x 4.5; (unclear: exact geometry is in `worlds.py`)). For each mode creates template `sync_<mode>` (tick rate 32), attaches the world, publishes, opens a room, runs `ansekai_sync url key room emailA emailB password ...`. If `libansekai_netfault.so` exists in `BUILT`, runs another UDP room with `LD_PRELOAD` of it and `ANSEKAI_TEST_UDP_LOSS=0.25`, so spawn, correction and despawn each may be lost and must arrive another way.

#### `test_native_links()`
Proves: the data and realtime modules work through every cipher and key exchange combination the server offers, and a UDP-only module falls back to the browser mode.
Flow: `modules(mode, encryption, exchange)` posts `/api/game/module` for both `data` and `realtime`. The runs: each of six ciphers (`chacha20_poly1305`, `aes_256_gcm`, `aes_128_gcm`, `aria_256_gcm`, `aes_256_gcm_siv`, `aes_128_gcm_siv`) over tcp and udp with TLS keys; then ML-KEM 512 on udp, 768 on tcp, 1024 on udp; then webtransport. Each runs `ansekai_links url key email password cert expected_mode`, where the last arg is the mode the client must end up on. Finally the module is set to udp with `exclusive` and `browser: ["websocket"]` and the client is run over plain HTTP, expecting `websocket` (UDP cannot open without TLS).

#### `test_native_faults()`
Proves: network failures made by a test library (`libansekai_netfault.so`, loaded with `LD_PRELOAD`) are handled. Needs the `dns` and `links` programs and the library; otherwise skipped with a message.
Cases:
1. `ansekai_dns http://server.slow:PORT "any key"`: a name that never resolves must end with a timeout and not hold a client thread.
2. Env `ANSEKAI_TEST_BLOCKED_PORTS=TCP_PORT,UDP_PORT`: UDP-only modules with browser list `["webtransport","websocket"]` expect `webtransport`; `["websocket"]` expects `websocket`.
3. Env `ANSEKAI_TEST_UDP_FROM=127.0.0.2`: UDP packets come from another address than the session call (like a phone leaving Wi-Fi); the server sends little until the SDK sends its probe back; the client must still finish on `udp`.

#### `test_native_tls()`
Proves: the SDK's TLS offers X25519MLKEM768 first (a post-quantum hybrid key exchange), uses X25519 where the server lacks it and TLS 1.2 on an old server; a non-trusted certificate is refused; `insecure` mode works only for a server on this machine; session tickets resume; the Ansekai server itself speaks the hybrid on HTTPS and on QUIC.
Needs the tool `ansekai_tls_group` and the `openssl` command. Uses `PICKED_PORT` (`PORT + 60`) for `openssl s_server`, which shows which groups a client asks for.
Steps:
- Inner `group(*args)` runs the tool (timeout 30 s) and returns its trimmed output.
- Three `s_server` runs (`-tls1_3 -groups X25519MLKEM768`, `-groups X25519`, `-tls1_2`) expecting `X25519MLKEM768`, `x25519`, `TLS 1.2`. A failed server is killed in `finally`.
- Untrusted: against the test server with cert `-` the output must start with `FAILED certificate_error`.
- Insecure: finds this machine's outward address with a UDP socket "connected" to 192.0.2.1 (sends nothing); ignores loopback addresses. For TLS 1.3 and 1.2 servers, `insecure` to `127.0.0.1` works; to the outward address it must fail with `certificate_error`.
- Resumption: with tickets, second connection gives `X25519MLKEM768 resumed`; with `-num_tickets 0`, `X25519MLKEM768 full`.
- The real server: HTTPS gives `X25519MLKEM768` and `... resumed` with `twice`; `quic` mode against `/api/webtransport?key=<game key>&module=data` gives the same.
Note the `time.sleep(0.6)` after starting `s_server`: a slow machine could race it.

#### `test_native_files()`
Proves: files (storage) bytes go over HTTP even when the storage module allows only a WebSocket and the game ships no Web SDK; various roads work; docs mention the native SDK.
Flow: sets the game's SDK list to `["native"]` (200), `["unreal"]` is 400, and `game_detail` shows `["native"]`. Sets storage settings (player uploads, 10 MB max file, private access, 100 files per player). Sets the storage module to an exclusive websocket; `POST /api/storage/list` over HTTP must be 403 with error `wrong_connection`. Gives plan `live`. Loops over eight combinations of `(module mode, fileRoad, url, ca)`: http, http over TLS, websocket, websocket over TLS, webtransport, http module with road `webtransport` (own session for files), http with road `websocket`, websocket with road `http`. Each runs `ansekai_files url key email password ca folder mode` (timeout 180 s). Finally checks `/api/docs/page?slug=native-sdk` contains `ansekai_upload_file`, `X25519MLKEM768`, `ansekai_timeline_sample`, `ansekai_on_assigned` and `path.part.etag`, and the introduction page links `(native-sdk)`.

#### `test_native_timeline()`
Proves: the C API's timeline blends room snapshots and rotates angles the short way. Runs `ansekai_timeline` with no server arguments; stdout must be exactly `ok`.

#### `test_godot()`
Proves: the Godot plugin in a real headless Godot works end to end. Skips (prints a message) if env `ANSEKAI_E2E_GODOT` is unset, not existing, or the plugin `bin` folder in `SDKs/godot/demo/addons/ansekai/bin` is empty; fails instead if `ANSEKAI_E2E_REQUIRE_GODOT` is set.
Flow: guest auth, realtime path `godot` shared, storage uploads, a published template `godot_room` (matchSize 1), content with texts and config (`shop.gems` int 120, `match.seconds` float 90.0), plan `live`, a world with a wall, template `godot_sync` with it, a world with a dynamic sphere "ball" on a floor and template `godot_objects`, and a deploy key (scopes read, write) for the editor exporter. Runs Godot `--import` first (so it finds the plugin), then `--script res://test/e2e.gd -- BASE key godot_room gameId secret godot_sync godot_objects` (timeout 240 s); stdout must have an `ok` line and no `SCRIPT ERROR`.
Then the Cube Party demo: reads `cubes.luau` and `cubes.kumi.json` (Kumi is the visual scripting graph that compiles to Luau), creates the template `cubes` (16 ticks, max 16 players, emptyClose 60). Inner `party(*args)` runs `res://test/party.gd`, fails on timeout (120 s) or on error. `party("export", ...)` exports the arena from `main.tscn` and prints `world <uuid>`; the test attaches that world to the template, publishes it, and runs `party("play", BASE, game_key)`.
Trap: the variable `text` is reused. The deploy key response stays in `text`, because the cubes create call stores its answer in `made`, so `json.loads(text)["secret"]` still means the deploy key in the later `party("export", ...)` call. Do not assign `text` between them.

#### `test_unity()`
Proves: the Unity package core (built with `dotnet` outside the editor) passes against the real native library and this server. Skips if no `dotnet` (env `ANSEKAI_E2E_DOTNET` or on PATH), no `SDKs/unity/Tests~/Core.Tests` project, or no `libansekai.so`; fails instead if `ANSEKAI_E2E_REQUIRE_UNITY` is set.
Setup: plan `live`; game with SDKs `["web","unity","unity-webgl"]`; guest auth; shared realtime path `unity`; a published plugin `unity_sum` with an `ansekai.rpc('unity_sum', ...)` public RPC returning `a + b`; storage uploads (100 MB); content with a bool config as well; six room templates like `test_native_rooms` named `unity_duel`, `unity_pair`, `unity_duel_tcp`, `unity_duel_udp`, `unity_duel_kem`, `unity_duel_wt`; `unity_sync` with the arena world; `unity_objects` with the ball world; a deploy key. Three extra games test SDK gating: one with only `["web"]` (Unity off), one with `[]` (everything off), one with only `["unity-webgl"]` (native Unity road refused, browser road allowed).
Runs `dotnet test <project>` with env vars `ANSEKAI_LIB`, `ANSEKAI_URL`, `ANSEKAI_KEY`, `ANSEKAI_KEY_OFF`, `ANSEKAI_KEY_NONE`, `ANSEKAI_KEY_ONLY_WEBGL`, `ANSEKAI_SYNC_TEMPLATE`, `ANSEKAI_SYNC_OBJECTS_TEMPLATE`, `ANSEKAI_GAME_ID`, `ANSEKAI_DEPLOY_KEY`, `ANSEKAI_TLS_URL`, `ANSEKAI_TLS_CA`, `DOTNET_NOLOGO`, `DOTNET_CLI_TELEMETRY_OPTOUT` (timeout 600 s). Passes if the exit is 0 and the output has `Failed:     0` and `Skipped:     0` (exact spacing).

#### `test_native_siv()`
Proves: the AES-GCM-SIV code in the SDK agrees with another implementation (the Python `cryptography` library's `AESGCMSIV`). Runs `ansekai_siv`, writing lines on stdin: the first test vector of RFC 8452, then random vectors for key sizes 16 and 32 and plaintext lengths 0 to 69 plus 255, 1000, 1400 (additional data length is `length % 37`). Each line is `key nonce aad plaintext expected` in hex (`-` for empty). Imports `cryptography` inside the function, so a missing library raises an error rather than skipping.

#### `test_native_reconnect(admin, path)`
Proves: a client's realtime subscription survives the server cutting every socket of the game. Runs `ansekai_live` in the background, which prints `ready` once it hears path `news`. The test writes `news/today = before` first, then suspends the account holding the game (`/api/admin/users/hold` with status `suspended`, 1 day), sleeps 7 s (a hold cuts every socket within a few seconds), lifts the hold (`active`), then keeps writing `after` (up to 10 s, until it answers 200). The client must finish within 90 s with exit 0 and "ok". `finally` kills the process if it still runs. Caller: `Step(native, native.test_native_reconnect, needs="admin")`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `LATENCY_DELAY_MS` | 100 | fake delay per direction on the node's ports |
| `LATENCY_LOSS` | unset | percent packet loss added to the delay |
| `LATENCY_EXACT` | on unless `"0"` | whether exact step counts must match |
| `LATENCY_WORK` | on unless `none` | whether each tick touches data and cache |
| `PLAYERS` (latency) | 15 | players in the latency room |
| `SECONDS` (latency) | 20 | measuring time (half used twice) |
| `TICK_RATE` (latency) | 128 | template tick rate |
| `LOAD_TICK` | 32 | load room tick rate |
| `LOAD_INPUT_HZ` | 10 | moves per second per bot |
| `LOAD_SECONDS` | 15 | measure per stage |
| `LOAD_STAGES` | `1x250,1x500,1x1000,4x500` | rooms x players |
| `LOAD_PIN` | 1 | pin server and bots to core halves |
| `LOAD_PER_PROCESS` | 100 | bots per Node process |
| `LOAD_WS` | unset | folder holding the `ws` package |
| `LOAD_FORMAT` | `binary` | room message format of bots |
| `joinAtOnce` (mjs) | 40 | batch size of bot joins |
| `TOKEN` (metrics) | `test-metrics-token-0123456789` | bearer for `/metrics` |
| `ANSEKAI_METRICS_MINUTE` | 1 | one graph minute lasts a second |
| `ANSEKAI_E2E_NATIVE` | build folder | where the native C programs are |
| `ANSEKAI_E2E_GODOT` | unset | path of the Godot binary |
| `ANSEKAI_E2E_DOTNET` | `dotnet` on PATH | dotnet binary |
| `ANSEKAI_E2E_REQUIRE_GODOT` / `_UNITY` | unset | turns a skip into a failure (CI) |
| `ANSEKAI_TEST_UDP_LOSS` | 0.25 in the sync test | fraction of UDP receives dropped by the fault library |
| `ANSEKAI_TEST_BLOCKED_PORTS` | TCP and UDP port | ports the fault library refuses |
| `ANSEKAI_TEST_UDP_FROM` | 127.0.0.2 | source address faked for UDP |
| `PICKED_PORT` | 4160 | `s_server` in `test_native_tls` |
| `tc` ports | 4096 to 4223 | ports slowed (mask `0xff80`) |

## Things that bite

- `delay()` needs passwordless `sudo -n tc` and a Linux `lo` interface. If it fails, it fails silently and the latency test measures nothing slow. Always turned off in `finally`; if a run is killed, run `sudo tc qdisc del dev lo root` by hand.
- The slow network only covers ports 4096 to 4223. The proxies before PostgreSQL and ScyllaDB (`DATABASE_PROXY_PORT`, `SCYLLA_PROXY_PORT`) are in that range and stay quick by filters of their own, and the test waits until the servers talk quickly over the slow way before it opens the room. The test nodes must listen in that range (the helpers in `harness.py` decide; (unclear: not read here)). Turn the delay on only after the node and the room exist; the comment says turning it on under open connections makes TCP stop for seconds.
- Latency and load tests are `named=True`: they do not run in a default run. The other four latency tests run by default.
- `Network` uses node indexes 0 and 2 on purpose: node 1 was removed for good in `test_network`.
- Opening a room right after a node joined may answer `region_unavailable`; the tests retry for 15 s. Do not remove that loop.
- `test_remote_hang` sends SIGSTOP; `Network.stop` sends SIGCONT first so a frozen node can be stopped. Keep that order.
- The metrics test relies on `ANSEKAI_METRICS_MINUTE=1`; without `metrics.environment()` merged into the server env, the 15 s and 75 s waits fail.
- Native tests silently skip when the C programs are not built, so a green run does not mean the native SDK ran. Look for "skipped" lines. Godot and Unity become failures only with the `REQUIRE` env vars.
- Success of a native program is its exit code 0 and the last output word `ok`. A program that prints `ok` and then crashes fails by exit code.
- `load.py` is only a report; its only assertion is that players joined. It reads `/proc`, so it is Linux only. `server_pid()` takes the newest process matching `build/ansekai`, so a second server started later confuses it.
- Bots in `load.py` all come from one IP, so the test removes the `auth` module limits for the game.
- `load_room.mjs` needs the Web SDK built at `SDKs/web/dist/index.js`.
- `test_unity` success depends on exact text `Failed:     0` and `Skipped:     0`; a dotnet output format change breaks it.
- `test_native_siv` imports `cryptography` lazily: a missing package raises, not skips.
- Email addresses in tests must be unique per account across the whole run (for example `native.tls@example.com` vs `native.tls@example.org`); a repeated one would collide.

## How to change it

1. **Add a new native SDK test.** In `native.py`, write `test_native_x()` starting with `x = program("x")` and `if not x: return`. Build the account and game with `new_account` and `native_game`, set modules or rules with `call(...)`, run the program with `subprocess.run([...], capture_output=True, text=True, timeout=...)`, and check `returncode == 0 and output.endswith("ok")`. Add the C program to the native CMake build named `ansekai_x`, then register `Step(native, native.test_native_x)` in `__main__.py` next to the other native steps.
2. **Add a new link combination.** In `test_native_links`, extend the `ciphers` tuple or append to `runs` as `(mode, encryption, key exchange, expected mode)`. Nothing else is needed.
3. **Add a new node-failure scenario.** In `latency.py`, write `test_remote_y(admin, path)` that creates `Network(admin, path, "y@example.com", ["Europe"])`, uses `network.open`, `network.player`, `network.join`, `network.steps`, `network.leases`, and `wait(...)`, and ends with `network.stop()` in `finally`. Register it in `__main__.py` with `needs="admin"`.
4. **Add a load stage or tune a run.** No code needed: set `LOAD_STAGES="1x2000"` and run `tests/e2e build/ansekai load`. To report a new number, add it to the JSON printed in `load_room.mjs` and to the `rows.append({...})` dictionary in `load.py`.
5. **Add a metric to the test.** Add the series name to the tuple of expected names in `test_metrics`, or the point key to the tuple in the "every number" check.
