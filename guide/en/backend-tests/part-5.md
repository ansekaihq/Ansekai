# backend-tests — part 5: realtime, rooms, Web SDK scripts and security end-to-end tests

## What this part is

This part covers nine files in `Ansekai/backend/tests/e2e/`. They are end-to-end (e2e) tests. "End to end" means the test does not call functions inside the server. It starts talking to a real, running Ansekai server over HTTP, WebSocket, TCP, UDP, QUIC and WebTransport, like a real game client or a real admin would. If the server answers wrong, the test fails.

Some words you need. **Ansekai** is the game backend (the server product). **main** is the central server that holds accounts and the panel; a **node** is an extra server in some region that runs rooms and game traffic. **Tsunagi** is the io_uring network engine under the server. **Realtime** (also "Realtime Database") is a module that stores small values at paths like `config/version` and pushes changes to listeners. A **room** is one running match of a game; it is made from a **template** (Luau code plus settings) and runs with a tick rate. **Luau** is the scripting language (a Lua dialect) used for room and plugin code. **Kumi** is the visual graph scripting that compiles to Luau. A **plugin** is server-side Luau code a game can call by name (RPC). A **module** is one feature of a game backend (auth, data, realtime, storage, rooms...). A **link** is the TCP or UDP connection of a client that is not HTTP or WebSocket. A **sync** (AnsekaiSync) is the opt-in physics-object sync: a client spawns an object and moves it, and the room accepts or corrects it. The **Web SDK** is the JavaScript client library in `SDKs/web`.

The files are of two kinds. Python files (`realtime.py`, `rooms.py`, `admin_gate.py`, `security.py`) hold test functions named `test_*`. The runner `__main__.py` lists them as `Step(...)` entries and runs them in order. The `.mjs` files (`sdk_cubes.mjs`, `sdk_files.mjs`, `sdk_fps.mjs`, `sdk_room.mjs`, `sdk_sync.mjs`) are small Node scripts that use the built Web SDK (`SDKs/web/dist/index.js`). A Python test starts one of them with `subprocess.run`, hands it the URL and game key, and checks its exit code and its last output line (`ok`, or a JSON).

## How it works from start to finish

```
__main__.py  (list of Step(...))
   |
   +-- realtime.test_realtime       -> HTTP + raw WebSocket + TCP/UDP links
   +-- rooms.test_rooms             -> panel API, room sockets, TCP/UDP links, binary format
   |        |-- node sdk_room.mjs   (Web SDK in a room, prints JSON)
   +-- rooms.test_room_fairness
   +-- rooms.test_limit_races       -> many requests at once at a limit
   +-- rooms.test_lost_messages     -> moves, inputs and calls that get lost over UDP and TCP
   +-- rooms.test_webtransport      -> aioquic client (+ optional real Chromium)
   +-- rooms.test_fps_example  ---- node sdk_fps.mjs
   +-- rooms.test_cubes_example --- node sdk_cubes.mjs
   +-- sync.test_web_sync      ---- node sdk_sync.mjs      (called from sync.py)
   +-- storage.py (sdk part)   ---- node sdk_files.mjs     (called from storage.py)
   +-- security.test_*              -> second factor, rate limits, slow clients
```

Every Python test follows the same pattern. It makes accounts with `new_account`, gives a plan with `give_plan`, creates a game with `create_game`, reads the game key with `game_detail`, and then calls the server with `call(method, path, body, cookie=..., extra=headers)`. `check(condition, "name")` records a pass or a failure. The helpers (`harness.py`, `clients.py`, `wire.py`) are star-imported (`from harness import *`) so `Socket`, `TcpLink`, `UdpLink`, `open_link`, `wire_*`, `BASE`, `SECURE_BASE`, `TLS_PORT` and so on appear without a visible import. They are defined outside this part.

Two identities appear everywhere: the **owner** (a panel cookie, talks to `/api/game/...`) and the **player** (a game key header `X-Ansekai-Key` plus a `Bearer` token, talks to `/api/realtime/...`, `/api/rooms/...`).

## Files

### `Ansekai/backend/tests/e2e/realtime.py` — the Realtime Database and the changes it pushes

The file starts with a docstring and a long list of imports (many are unused here; they are shared with `rooms.py`). It has one function.

#### `test_realtime()`
Proves the whole Realtime module, in one long scenario. Called from `__main__.py` as `Step(realtime, realtime.test_realtime)`. No arguments, no return value; failures go through `check`.

Setup: two accounts (`owner`, `stranger`), plan `live`, two games (`Live Game`, `Other Live`), email/password auth turned on, one registered player. Inner helpers: `live(path, body, who)` calls `POST /api/realtime/<path>` with the game key (or a player) and returns status and parsed JSON; `panel(path, body, cookie)` calls `POST /api/game/realtime/<path>` as the owner; `rules(default, paths)` saves access rules.

What it proves, in order:
1. Paths and values. A new game has empty realtime settings. A missing path gives 404. A path cannot start with a slash, have an empty part (`a//b`), contain a space, be longer than 256 characters, or be deeper than 16 parts (400 each). A wrong key gives 401. Someone else's game gives 404.
2. The panel writes and clients read. A written value is readable by anyone with the key and has access `public` and a `version`. Writing with a stale version (999) or version 0 gives 409. A value over 4096 characters gives 413. A zero character in a string gives 400. The panel validates paths too.
3. Listing. `list` with a prefix is exact: `events` matches `events/...` but not `events-old`, `eventsnew` or `events.old`. A `limit` gives a `next` cursor; `after` gives the next page and `next` becomes null at the end.
4. The panel tree view (`GET /api/game/realtime?id=`): first level names, folder entries have a `paths` count and a null `node`, a deeper level by `path=`. Someone else's game gives 404. A path can have a value and children at the same time; deleting it deletes only that one path.
5. Folder deletion. 205 paths are filled. `delete-tree` removes a folder in parts: first call returns `more: true`, a second returns `more: false`. A neighbor `folder-kept` is untouched. Another owner gets 404.
6. Rules. Clients cannot write `public` paths (`read_only_path`). Unknown default access, or a rule with a bad path, give 400. With rules `events: players`, `events/winter: server`, `rooms: shared`: a guest gets `not_signed_in` on a players-only path; a rule reaches everything under it; the closest rule wins; server paths look missing (404) and are hidden from lists; a page that shows nothing does not name the hidden path it stopped at.
7. Sealed cursors. The test inserts 2500 hidden rows with SQL (via `sql(DATABASE, ...)`) and checks that a list page reads at most a bounded number of paths (the code comment says 2000), answers in under one second, and returns a cursor starting with `~` that does not leak the hidden path name. The sealed cursor continues correctly, is bound to its own prefix, and a tampered cursor gives `invalid_cursor`. The rows are then deleted.
8. Shared paths. A guest cannot write a `shared` path; a player can write and delete it; deleting with an old version gives 409; deleting twice gives 404; players cannot delete `public` paths (403).
9. WebSocket. A socket with a wrong key gives 401, an unknown module 400. A right one upgrades (101) and the `Sec-WebSocket-Accept` hash is checked. `realtime.get` works through the socket and reports `protocol: "http"` because the module's road is HTTP. `realtime.subscribe` returns the current entries and a revision. Changes arrive as events (`realtime`, `path`, `value`, `deleted`, `revision`). A neighbor path (`configs`) is silent, a child arrives, a delete arrives with `deleted: True`. After `realtime.unsubscribe` the socket is quiet. A parent and child subscription still give one event. At 30 subscriptions the next one gives `too_many_subscriptions`.
10. Rules reach events. A guest and a signed-in member subscribe to `events`; the member sees what the rules allow, the guest nothing. A change is heard by the member only. Server paths are heard by nobody. A ping with a bad token stops the member's events.
11. `sync`. A client that comes back with `since: revision` gets only the missed changes, filtered by the rules. A revision from the future gives `reset: True`; a negative one gives 400. After 205 more writes, an old revision gives `reset: True` (too much missed).
12. Isolation. A socket of another game hears nothing.
13. Protocol rules. Frames that break the rules (unmasked, binary opcode, continuation without start, oversize text of 17000 bytes, opcode 3) close the connection. A ping gets a pong. A message can be split in fragments with a ping in between. A bad JSON gets a 400 reply, not a close. Five pipelined calls are answered in order. A 3000 character value travels. A close frame gets a close frame.
14. Other modules on a socket and through TLS: `auth.me`, `data.set`, and realtime events work on a TLS socket.
15. Module mode. Setting the module to `websocket` makes HTTP answers carry `X-Ansekai-Protocol: websocket`, and the replies on the socket no longer carry `protocol`. Setting `sdkAccess: False` makes the module quiet and refuses calls with `sdk_disabled`, ends the old listening, and refuses new sockets with 403. Turning it back on restores new sockets but not the old listens.
16. TCP and UDP. For `("tcp", TcpLink, "reliable")` and `("udp", UdpLink, "reliable_unordered")`, the module is switched, a link is opened with `open_link`, subscribe works, a change arrives as a push, and `realtime.ping` returns the same revision.
17. A client that closes its socket takes its listens with it; the next write does not fail.
18. Per-module limits. A rule `{scope: ip, windowSeconds: 60, maxRequests: 1, blockSeconds: 1}` on realtime gives 200 then 429; the `auth` module has its own limit (a player `GET /api/players/me` still works). After a pause the limit is cleared.

Edge to know: the test relies on direct SQL access to the game database (`DATABASE`) and on exact limit numbers (4096, 256, 16, 30, 200 changes). If the server changes any of these limits, this test fails on purpose.

#### `test_realtime_and_data()`
Eight threads call a plugin that writes data of a player and then the database, four write the database as clients, all of it in one game for five seconds. Every write works, and PostgreSQL counts no deadlock.

### `Ansekai/backend/tests/e2e/rooms.py` — rooms, templates, matching, lag compensation, state formats, WebTransport

Same long import list. Five test functions.

#### `test_rooms()`
The biggest test in this part. Called by `Step(rooms, rooms.test_rooms)`. It has many inner helpers. `player(email)` registers a player and returns headers and id. `panel(path, body, cookie, game)` calls `/api/game/rooms/<path>`. `make(name, source, **settings)` creates and publishes a template and returns its id. `listing()` reads the panel rooms list. `read(path)` reads a Realtime value as a client. `wait_for(condition, what, seconds)` polls every 50 ms and fails with `check(False, ...)`. `join(who, room)` calls `/api/rooms/join`. `enter(who, room)` joins and opens the room WebSocket with the one-time ticket. `say(sock, kind, data)` sends a framed JSON message `{id, type, data}` and waits for the reply with the same id, storing events on the side. `event(sock, name)` waits up to 5 s for a named event. `client(path, body, who)` calls `/api/rooms/<path>`.

What it proves, section by section:
- Templates. Someone else's game gives 404; a bad name 400; a tick rate that is not a power of two (10) 400; maxPlayers 1001 400; lifetime 5 400 (a room lives at least ten seconds); duplicate name 409; opening a draft gives `template_not_published`; opening a missing template 404. Publishing checks the code: a template that listens to an unknown event is refused with a message that mentions "join, leave, message and cheat"; two `join` handlers give a message with "twice"; a template without a tick is fine. A saved template keeps `tickRate`, `emptyClose`, one live version. Delete works.
- Plan rates. On plan `solo`, `tickRate: 16` gives `tick_rate_over_plan` and 8 works.
- A room runs code. The `arena` template (tickRate 32, maxPlayers 2) uses `ansekai.start`, `ansekai.tick`, `ansekai.on("join"/"message"/"leave")`, `ansekai.stop`, `ansekai.room.broadcast/send/kick/close/players` and `ansekai.realtime.set`. Opening from the panel gives 201; the room writes `room/opened` with its id and data, ticks at least 16 times in 3 s; the panel list shows region and tick rate and the plan limits (`maxTickRate` 128, `maxRooms` 1000, rates 1..128).
- Joining. Missing room 404; no player 401; a socket without a ticket 401. The first message before `hello` gives 409; `hello` returns the players list. Message types that are not text (5, object, list, null, true) give `{status 404, unknown_type}` and the server stays up. The room greets the player with a broadcast. A ticket works once. A second player joins; the third gets `room_full`. A message returns 202; the room answers one player; a message of 13000 characters gives 400.
- Metrics. The game graphs count `roomSent` and `roomReceived` bytes in both directions.
- `rooms/current`: a room opened from the panel is not given to anyone. A kick sends `room.kicked`, closes the socket and the room hears `leave`. Code ending a room gives `room.closed` with reason `code` and the result; sockets close; the stop handler runs; the room leaves the open list; the recent list stores `closeReason`.
- Code opens rooms. A plugin `matcher` uses `ansekai.rooms.create`, `ansekai.rooms.add`, `ansekai.rooms.list`. A friend finds the room by `rooms/current`, with `closesIn` between 25 and 30. A non-invited player gets `not_invited`. Creating from a missing template in code gives an error containing `template_not_found`.
- End by emptiness, panel and time. A lone player who leaves closes the room with reason `empty`. Panel `close` gives reason `panel`; only the owner can close (404 for others). A room with `lifetime: 10` ends with reason `lifetime`; lifetime 5 gives `invalid_lifetime`.
- Connection settings. Unknown mode gives `invalid_mode`; unknown encryption `invalid_encryption`. A saved TCP template gets defaults `{mode tcp, delivery reliable, encryption chacha20_poly1305, keyExchange tls}`. For `over_tcp` and `over_udp`: the join says how to connect; `/api/rooms/link` over plain HTTP gives 403 (needs TLS), over `SECURE_BASE` gives 201 with the cipher the template picked (`aes_256_gcm` for UDP); the link ticket works once; hello-first rule (409); messages work; the room can end over the link (`room.closed`, reason `code`). A browser can still join the same room with a WebSocket. A WebSocket room asked for a link gives `room_wants_websocket`.
- Matching. Template `duel` (matchSize 2, matchWait 1). Missing template 404; region `Mars` gives `region_not_allowed`. A player waits (`waiting: True`, default region); `cancel` stops it; two players get one room (url empty = this server); a third player not invited gets `not_invited`; a lone player gets a room of its own after the wait.
- Players opening rooms. `create` gives `players_cant_open` until the template has `playersOpen: True`; region is checked; the created room appears in `list` for others; rooms for matched players are not listed; list by region `Mars` is empty.
- Regions. Panel `regions`: initially none selected, active = home, max 10; unknown region gives `unknown_region`; picking the home region works; opening in `Mars` is refused.
- Fast room and lag compensation. Template `range` (128 Hz) records hit shapes with `ansekai.history.record` each tick and answers shoot messages using `history.raycast`, `history.at`, `history.overlap`, `history.newest/oldest`, `room.ping`, `room.time`. Proves: a ping event carries the room clock and rtt is None at first; a pong for an unsent ping is ignored; the next ping has an rtt; the room keeps 110 to 140 ticks in one second on its own thread; a shot 0.3 s back hits where the target was (`body`, distance about 9.6); `head` is a separate part; a high shot hits `wall`; a shot of now hits now; a player cannot look back further than its ping allows (`held` hit is `wall`, rewound under 0.4).
- 2D room. Template `arcade` uses `history.raycast2d`, `overlap2d` and circles and rects: z is ignored, a rect without size gives an error text containing "rect side needs a size".
- Hostile state. Template `hostile` tries huge shared tables (`doubled`, `same`, `send`) and deep tables. Too-big values are refused with text such as "KB at most" or "too big", within one second. Tables 32 deep are fine.
- State delivery. Template `board` sets state on join and changes it on messages. JSON player: the first `room.state` event is `full` with all keys; the next has only what changed and a larger `seq`. Binary player: it uses framed opcode-2 packets (`0x81` call, `0x91` reply, `0x82` input, `0x83` ack, `0x84` pong, `0x92` event, `0x93` state, `0x94` ping) built with `wire_*` helpers. Local helpers `packet`, `call_binary`, `next_binary`, `read_state` (it keeps a `names` table that maps key numbers to names). Proves: the full state comes with key names; later states come by number only; a vector travels both ways; a binary ping has the clock and a pong gives an rtt.
- Web SDK in a room. If `node` and `SDKs/web/dist/index.js` exist, `sdk_room.mjs` runs three times (binary and json on WebSocket; binary on a TCP template `board_tcp` with `NODE_TLS_REJECT_UNAUTHORIZED=0`). Otherwise it prints "skipped".
- Last: logs of the `arena` template exist; usage still reads.

#### `test_room_fairness()`
Proves that one game flooding its rooms does not stop the rooms of another game. Inner helpers `game(email, name, plan)`, `make(owner, game_id, name, source, **settings)`, `open_room(owner, game_id, template)`, `ticks()`. A free game opens four `hog` rooms (each message busy-waits 18 ms with `os.clock`) and each gets 1000 messages at once. A `calm` room of another game (16 Hz, writes `calm/ticks`) must still add at least 30 ticks in 3 seconds. Then the hogs are closed and the same game opens five `slow` rooms of 8 ticks a second whose every tick works 40 ms, together more than the 500 ms a second of its plan: `calm` keeps its 30 ticks, the log of the slow game says "more time than the plan", and its rooms stay open. Each of their ticks also sets a state key that isn't UTF-8 (`"\xff"`) and finds it refused. Called as `Step(rooms, rooms.test_room_fairness)`.

#### `test_limit_races()`
Proves that limits hold when many requests come at once, because counting and adding is one step (`db::line_up`, `take_place` for rooms). A Solo game gets 24 requests to open a room at the same time: five are 201 and five rooms are open. Then rows written with SQL bring the game close to a limit and 16 requests come at once: three of 16 templates, plugins and loops fit under 50, and of 30 deploy keys twenty. Inner `at_once(count, path, body_of)` posts from a thread pool and returns the statuses.

#### `test_join_at_once()`
Two players get a match, and the connection that saved its room reads slowly once (a trigger, a view and `search_path`, only for that connection), so the room starts 0.7 seconds after its record. A player who joins meanwhile waits and gets a ticket, a guess is answered at once, and closing the room takes no time: it closes when its start is over.

#### `class RawLink`
A player over UDP or TCP whose packets the test can lose: it says which number a message has, sends it when it wants (`send`, `number`), keeps every answer and event (`hear`) and asks like an SDK, the same message again every 250 ms over UDP (`ask`). It answers the pings of the room.

#### `test_lost_messages()`
Over UDP and over TCP a player sends a hundred inputs in both formats and three never leave: the other 97 arrive in the room. They keep their order. A call behind a lost input is answered within two seconds, inputs and calls sent in turns arrive in turns, and after 11 seconds the player is still in the room. A leave of an old connection that comes after the player joined again takes nothing from the new one. Over UDP two calls whose first packet got lost keep their order, a call nobody waited for any more runs once however often it comes, an input that comes twice counts once, and one that comes after a newer one doesn't run any more. A module over UDP is strict: a write waits until the one before it came. At last 200 calls at once on one TCP connection each get an answer, done or `busy`, and ninety connections that ask for something slow at once, more than one address has places in line, all go on with their next packet. Before the fix 10 of the 97 arrived.

#### `test_fps_example()`
Loads the FPS example from `SDKs/web/examples/fps` (`arena.luau`, `arena.kumi.json`, `profile.luau`, `profile.kumi.json`), publishes the arena as a room template (tick 32, max 12 players, `playersOpen`) and the profile as a plugin, sets Player Data rules (`kills`, `deaths`, `wins` are `server` keys), checks the docs page `kumi` mentions "(lag-compensation)" and "Get damage", then runs `sdk_fps.mjs` with a 120 s timeout. Passes when exit code is 0 and the last line is `ok`. Skipped with a printed message when node or the built SDK is missing.

#### `test_cubes_example()`
Same idea for Cube Party, the Godot demo room (`SDKs/godot/demo/cubes.luau` and `cubes.kumi.json`): a template with tick 16, max 16, `emptyClose` 60, `playersOpen`. Runs `sdk_cubes.mjs`. Skipped if node or the build is missing.

#### `test_webtransport()`
Tests rooms and modules over WebTransport (QUIC/HTTP3 in a browser) using the `aioquic` Python library; skipped if it is not installed. Template `browser` with `connection.mode = "webtransport"`. The join reply must say `webtransport.port == TLS_PORT` and a 64-hex `certificateHash` a browser can pin. A local `Client(QuicConnectionProtocol)` class holds an `H3Connection`, futures for status and close, and queues for stream packets and datagrams. Its methods: `quic_event_received` (feeds H3, collects headers, splits stream bytes by QUIC varint length into `packets`, queues datagrams), `open_session(ticket)` (sends an extended CONNECT to `/api/rooms/webtransport?ticket=`), `send_stream(packet)` (length-prefixed on one stream), `send_datagram(packet)`.
Inside `play()`: a bad ticket gives 401; a good one 200; `hello` on the stream gives a `0x91` reply with the player list; the state comes as a datagram (`0x93`, full); an input as a datagram (`0x82`) changes hp to 90 and the key name is repeated because no ack was sent; after an ack (`0x83`) the next state uses only the key number (`names` empty); a ping datagram (`0x94`) and pong (`0x84`) give an rtt; the client ends its CONNECT and keeps the connection, the room has no player after a moment, and another session on the same connection says hello again; closing the room from the panel sends `room.closed` on the stream and ends the connection. Then the modules over WebTransport: `/api/webtransport?key=&module=realtime` gives 401 for a wrong key and 200 for the right one; two `realtime.get` calls come back in order with `path_not_found` and without a `protocol` field. The module is first set to `webtransport` with `POST /api/game/module`. At the end, if `ANSEKAI_E2E_CHROMIUM` is set and node exists, `webtransport_browser.cjs` (a file outside this part) runs a real Chromium with the Web SDK and its JSON is checked (`protocol` webtransport, hp 100 then 90, ping and clock sane, modules on webtransport and `node` None).

### `Ansekai/backend/tests/e2e/sdk_cubes.mjs` — two Web SDK players play Cube Party

Run by `rooms.test_cubes_example` as `node sdk_cubes.mjs <url> <game key>`. Imports `createClient`, `memoryStorage`, `Vector3` from the built SDK and `assert` from Node.

#### `sleep(ms)`
Promise that resolves after `ms`.

#### `until(test, what, ms = 8000)`
Polls `test()` every 20 ms; fails with `assert.fail("waited for ...")` after `ms`. Used for every asynchronous expectation.

#### `player(name)`
Creates a client with memory storage, signs in as a guest (`ansekai.auth.guest()`), returns `{ansekai, id, name, heard}`.

Main script: Red and Blue are created; Red creates a `cubes` room; both join, listen to `message` events and send `hello`. They wait until both see `players/<red id>` with name Red and `gems/1` exists. Red spawns a synced cube (`syncSpawn` with prefab, a box shape and `maxSpeed 11`) and walks it toward the first gem in steps of about 0.15 m every 25 ms (`syncMove`), then keeps sending its position for up to 20 frames until Blue hears a `pick` message. Checks: Blue hears that Red got the gem; Red's score is at least 1; the gem moved (or more picks came); Blue's score equals the number of `pick` messages where Blue is `by`. Then both leave and close, and it prints `ok`. Why: it proves the room reads the position of a synced object, scores, and moves the gem.

### `Ansekai/backend/tests/e2e/sdk_files.mjs` — Web SDK file transfer on the storage road

Run from `storage.py` as `node sdk_files.mjs <url> <game key> <email> <protocol of storage>` (the last defaults to `websocket`). It wraps `fetch` to record every HTTP path in `overHttp`, registers a player, and:
- Uploads a small file; asserts the first upload went over HTTP (`/api/storage/upload`), then waits up to 50 times 50 ms until `ansekai.protocolOf("storage")` equals the lane (the HTTP answer names the road of files).
- Clears the record, uploads 3 MB + 7 random bytes with a folder, checks size and folder, downloads it and compares bytes, downloads a range (offset 5, length 4) and compares.
- `storage.replace` keeps the id and `storage.text` reads the new text.
- Downloading an unknown id rejects with `file_not_found` / 404. Uploading 9,000,000 bytes rejects with `file_too_large` / 413 (the plan limit; the exact limit lives in the storage settings, not here).
- An upload aborted by `AbortController` rejects with `code: "aborted"`.
- No bytes went over HTTP: no `/api/storage/upload` or `/api/storage/file` in the record.
- The player's list has `level.bin` and not `stopped.bin`.
It closes and prints `ok`.

### `Ansekai/backend/tests/e2e/sdk_fps.mjs` — two players play the FPS example

Run by `rooms.test_fps_example`. Constants: `eye = 1.6`. Helpers: `sleep`; `player(name)` (guest client); `stateOf(room, id)` (reads `players/<id>` from the room state); `until(test, what, ms = 5000)`; `walk(bot, x, z)` (sends `move` inputs of 0.2 m every 30 ms, under the 8 m/s the room allows, then waits until the state matches); `shoot(bot, target)` (sends a `shoot` input with `at: room.renderTime()` and a direction to the target's eye).
Scenario: Ash (shooter) and Rook (target) join an `arena` room made by Ash. Checks in order: both in state with names, hp 100; a "jump across the map" input is ignored; both walk behind the cover at -14, a shot ends at the cover (`to.z` between 11.5 and 12.5) and nobody is hurt; both walk to the open side at x=-26, a shot kills with `head: true` (`kill` message has `by`, `victim`, `head`), the shooter hears a `hit`, score `kills === 1`, victim `deaths === 1`; the dead one respawns with hp 100; the `profile` plugin returns `{kills:1, deaths:0, wins:0}` for the shooter and `{kills:0, deaths:1, wins:0}` for the target; the target writing `kills` itself is rejected with `read_only_key`. Prints `ok`.

### `Ansekai/backend/tests/e2e/sdk_room.mjs` — the Web SDK inside a room, prints what it saw

Run by `rooms.test_rooms` as `node sdk_room.mjs <url> <game key> <email> <room> <format>` where format is `binary` or `json`. It is not an assert script: it prints one JSON line and Python checks it.

#### `until(check, what)`
Returns a promise that polls every 10 ms and rejects with `no <what>` after 5 s.

Flow: log in, join the room with the format, wait for `players/<id>` state, send input `{kind: hit, damage: 10}`, wait for hp 90, send `echo` with a Vector3 (binary) or a plain object (json), wait for the echo message, wait for `room.ping`. Prints `{format, protocol, first, hit, echo, round, ping, clock}` where clock is `room.serverTime() - Date.now()/1000`. Leaves and exits with `process.exit(0)`.

### `Ansekai/backend/tests/e2e/sdk_sync.mjs` — synced objects of the Web SDK

Run by `sync.test_web_sync` (in `sync.py`) as `node sdk_sync.mjs <url> <game key> <email a> <email b> <room with a wall> <room with a ball>`. The wall has its near face at x 4.5; a world ball with key `ball` lies at x 0. Throws with the failed step, or prints `ok`.

Local helpers: `pause(ms)`; `until(check, what, ms = 8000)`; `walk(to, speed, ms)` (moves the hero along x using `syncMove` at about 30 steps per second; it stops when a correction arrives and then takes the corrected position).
Part one (the wall): Alice and Bob join the wall room. Alice spawns a `Hero` (data name Alice, `maxSpeed 6`). Bob must hear `syncSpawned` with prefab and data. A fair walk to x=4 at 4.5 m/s is drawn for Bob by `syncSample(hero, renderTime(0))` within 0.05 and with no corrections. Then Alice walks toward 7 at 6 m/s: the wall must put the hero back, `syncCorrected` arrives and its x is under 4.5. `syncDespawn` makes Bob hear `syncDespawned`; moving a despawned hero returns falsy.
Part two (the ball): Alice joins the ball room; the ball arrives with `authority === "server"`. Alice spawns a runner at x=-3 and runs into the ball: a `syncAuthority` event gives the ball to Alice (`owner === me.id`) and `syncMove(ball, ...)` then works. For 400 ms the held ball must not be despawned for her. When she runs away, a second authority event has `owner === null` and moving the ball fails (server has it back). Leaves and prints `ok`.

### `Ansekai/backend/tests/e2e/admin_gate.py` — the gate of the admin side

The shared server of the tests runs with `ANSEKAI_ADMIN_SECOND_STEP=false`, so each test starts one of its own (`gated_server`) that asks for everything, sets it up and turns the second step on. `Admin` holds one session and goes through the steps like the panel: `unlock`, `ask` (a ticket and the code of its mail), `do` (all the way), `sign_in` (another session). A code of the app works once in half a minute, so `app()` sets `totp_last_step` back; `forget_mails` empties `admin_confirms`, five mails in ten minutes are too few for a test.

- `test_admin_unlock`: what a closed side tells, each of the three missing or wrong, ten minutes after a sign in, eight hours over, locking, another session, Google, a new email and a new password in between, a sign out.
- `test_admin_confirm`: a critical action without, with a wrong, a used, an expired code, the code of another change, session or admin, eight at once, the same request once more after it ran, six tries, six mails, a switch of the settings another admin moves after the mail, what every admin hears.
- `test_admin_guesses`: ten wrong ones, the mail to every admin, and that the sign in stays open. Then signing in is closed: a forgotten password gives every address the same answer, only the admin gets a mail, and the new password ends its old session.
- `test_admin_lost_things`: an admin without an email, `ansekai --admin-code`, and a lost phone.
- `test_admin_table`: reads `kTable` from `critical.cpp`. `walk_bodies` has a body for each critical route; a route without one fails the test. Each waits for its code and names its thing, in both languages.
- `test_every_mail`: every kind of mail in both languages.

### `Ansekai/backend/tests/e2e/security.py` — second factor, rate limits and slow-client defences

Imports only `harness`. Called from `__main__.py` in the order shown there. Tests with `needs="admin"` get the admin cookie and the hidden admin path as arguments (`admin`, `path`); the ones with `_admin, _path` ignore them.

#### `totp(secret, step=None)`
Local helper, not a test. Makes a 6-digit authenticator code: base32-decode the secret, HMAC-SHA1 of the 30-second time step, dynamic truncation, modulo 1,000,000. Used by the second factor tests so the test can act as the authenticator app.

#### `test_second_factor(admin, path)`
Proves the admin's second step (TOTP plus recovery codes). Inner `admin_call(route, body)` calls `/api/admin/second-factor<route>` with the `X-Ansekai-Admin: <path>` header. Checks: off at first (`enabled False, recoveryLeft 0`); the route is 404 without the admin header; `/start` needs the password (`password_required`), a wrong one gives `wrong_password`; a right one returns a 32-char secret and an `otpauth://totp/` link; a wrong first code at `/confirm` gives 401 and changes nothing; a right code turns it on, returns 10 recovery codes, leaves `users.totp_secret` of `root` locked in the database (starts with `enc1:`), keeps this session and closes every other admin session (`/api/auth/me` 401); a second `/start` gives 409. After that, password login returns a `secondFactor.ticket` and no session cookie. The same TOTP code cannot be used twice (401), a recovery code (16 letters in four groups, any case) finishes the sign in, a used ticket is gone (410), a recovery code works once, a ticket allows five tries then 410, recovery count drops to 9, `/recovery` makes a fresh set (old ones stop working). Twenty wrong codes at once on four tickets get ten 401 and ten 429; after that even a right code of a browser without the device cookie is 429, while the browser that signed in before gets in with it. `/disable` needs a code (wrong gives 401; a recovery code works) and then password-only login works again so later tests are not affected.

#### `test_secrets_locked()`
Proves that the database holds the secrets of the network only locked. For each of the columns `network_secret`, `gossip_key`, `ticket_private` and `member_private` of `site_settings` it reads the value with `sql_count` and checks that it starts with `enc1:` and is longer than 40 letters. Then every non-empty `secret` of `network_members` (the secrets the main keeps for its nodes) must start with `enc1:`. The rest is proved by the other suites: the server still reads the locked values (a node can join with the key, a ticket still checks). Listed in `__main__.py` as `Step(security, security.test_secrets_locked)`. The runner gives the server `ANSEKAI_SECRET_KEY_FILE` (a file in the temp folder) so there is a key.

#### `test_account_steps()`
For a normal account with an authenticator secret (set directly with `main_sql` on `users.totp_secret`): a password reset through `/api/auth/forgot` and `/api/auth/reset` returns a second-factor ticket and no session; the TOTP code finishes it. Changing the account email needs the password (`password_required`, `wrong_password`), the right one gives 202 and sends a code, the code moves the email, and the old address gets an `email_changed` mail naming the new address. Helpers `code_mails`, `new_code`, `mail_to`, `mail_text` come from the harness.

#### `test_email_move_ends_sessions()`
A second session of the account must stop working (401) after the email moves, while the session that did the move continues.

#### `test_hash_fairness(_admin, _path)`
Password hashing is expensive, so there is a pool for it. 96 threads flood `/api/players/login` with the key of a game `Flooded`. Meanwhile 5 admin logins and 5 player logins of the `Quiet` game are timed. Passes when all those return 200, the slowest takes under 2.5 s, and the flooded game itself sees at least one 503 (it waits for its own hashes). Uses `urllib` directly for the flood so a timeout does not dump server stacks.

#### `test_local_needs_secret(_admin, _path)`
The "local" flag of `/api/site` is true only for a connection with the right frontend secret. A wrong `X-Ansekai-Frontend`, an empty one with `X-Ansekai-Client: 127.0.0.1`, or empty both, are not local. Why: otherwise a proxy that passes headers could make every internet visitor look local.

#### `test_protocol_limits(_admin, _path)`
Uses `aioquic` (and imports `asyncio`, `ssl` inside). Local `Client` class records a `ConnectionTerminated`. `handshakes()` opens 40 QUIC connections from one address to `TLS_PORT`; all must connect and at least one must have gone through a Retry. `stranger(first, pieces, end)` connects to `PEER_PORT` with ALPN `ansekai-peer/2` and sends the start of a call; the server must close the connection for a name that never ends followed by 16 KB pieces, for the name of the main with a signature that isn't its own, and for a call that ends before its start does. `old_member()` offers the ALPN `ansekai-peer` of older servers and gets no connection. `crowd()` opens 300 connections from one address at once, exactly 256 of them open. Also: an idle TCP socket on `TCP_PORT` and a file WebSocket opened and left silent must be closed by the server within about 50 s; a head sent in 97-byte pieces (2000 bytes of filler) still gets `HTTP/1.1 200`; the file socket first gets 101.

#### `test_site_limits()`
The panel names its visitor with `X-Ansekai-Client`. From one address, about thirty sign-in tries a minute are allowed (the 31st is 429; the first 25 are not); then `Retry-After` is above 60. Another address, and the panel without a client header, are not limited. `/api/site` has its own limit and 3500 requests from one visitor must all be 200 (the frontend asks it before every page).

#### `test_account_limits()`
Ten wrong passwords from one address for one account are 401, the eleventh is 429 with `too_many_logins` and `Retry-After` over 600. Another account from the same address goes on. After fifty wrong ones from everywhere on one account, an address that never tried has three (a non-existing account counts the same, so nothing leaks). This machine counts too: the eleventh wrong one of the panel itself is 429. Fifteen right passwords in a row from one address are all 202, they don't count.

#### `test_player_guesses()`
A game without limits of its own counts the wrong passwords of its players. Fifteen right ones from one address are all 200. Ten wrong ones of one player from one address are 401, the eleventh is 429 `rate_limited` with `Retry-After` over 600, and the player signs in from another address. From one address, fifty wrong passwords of fifty players are 401 and the next is 429, others go on. Inner `login(body, address)` signs a player in from an address.

#### `test_foreign_origin()`
A cookie request carrying `Origin: https://sg-1.public.test` or `Origin: null` to `/api/account/name` gives 403. The panel's own `PUBLIC` origin and a request without Origin give 200. Without a session another origin does not matter (login still 401). Why: SameSite cookies are sent from other pages on the same domain.

#### `test_slow_clients()`
A silent socket and a half-written request to `PORT` are closed by the server (checked with a 50 s timeout); a normal request still works.

#### `test_slow_body()`
A head of 20 KB on `/mcp` gets 431. A head near its limit (15000 filler) followed by a 600,000 byte body sent 20 bytes at a time still arrives whole and gets a 4xx answer that is not 431 (the plugins save route). Why: the head is parsed once; parsing it again per piece kept a worker busy.

#### `test_unread_answers()`
3000 pipelined `GET /api/site` requests are sent with no answer read. Other clients must still get `/api/hello` 200, and the flooding connection must be closed by the server within 6 s (when its unread answers pass the per-connection limit).

#### `test_slow_readers()`
400 clients with a receive buffer of 4 KB each send 900 pipelined `GET /api/site` requests and read nothing, 64 at a time. Meanwhile, and 50 times after it, `/api/hello` is asked: every answer must be 200. The clients that hold the most of the shared write memory go, the one that asks doesn't.

#### `test_slow_downloads()`
Uploads a file of 3 MB and opens it twice with `Connection: close` and a receive buffer of 16 KB. The first client reads at once for 2 MB and then 16 KB every quarter of a second: it must get the whole file, although the end takes longer than the server waits for bytes that nobody takes (over 14 s in all). The second one takes nothing meanwhile: when it reads at last it must not get the whole file.

#### `test_quiet_sockets()`
Starts a node with `ANSEKAI_SOCKET_QUIET=15` and writes a game into its database by hand. Two `realtime` WebSockets open and say nothing. The first answers each ping (`opcode` 9) with a pong: in 27 seconds it gets at least three, and a call on it still works. The second never answers and must be closed.

#### `test_code_race()`
40 wrong reset codes of one ticket are sent at the same moment (a `threading.Barrier`). At most five may be answered 401, and then the right code is too late (410). Each try takes its try before the comparison.

#### `test_reset_spam()`
Six reset requests for one address are 202 each; the owner still gets a `sign_in_code` on login (202) and can sign in. Reset codes have their own count.

#### `test_known_device()`
A sign in sets an `ansekai_device` cookie with `HttpOnly`. After fifty wrong passwords from five addresses, the owner still gets in from an address of its own (202, code step), a new address of the stranger has three tries, and the browser with the cookie has all of its own (202). The cookie does not open the password (a wrong password is still 401/429). The cookie belongs to one account: on another account that got fifty wrong ones it has three tries like any stranger. A password reset ends the devices, so the old cookie counts like a stranger.

## Settings, constants and limits

All of these are checked by the tests, not defined here. If the server changes them, update the tests.

| Name | Value | Meaning |
|---|---|---|
| Realtime path length | 256 characters | longer paths give 400 |
| Realtime path depth | 16 parts | deeper gives 400 |
| Realtime value size | 4096 characters | bigger gives 413 |
| Subscriptions per socket | 30 | the 31st gives `too_many_subscriptions` |
| Sync catch-up window | about 200 changes | more missed means `reset: True` |
| List scan bound | 2000 hidden paths | past it a sealed `~` cursor is returned |
| WebSocket text frame | 17000 bytes is refused | rule-breaking frames close the connection |
| Room tick rates | 1, 2, 4, 8, 16, 32, 64, 128 | powers of two; plan `solo` max 8 |
| Max players per template | 1000 | 1001 gives 400 |
| Room lifetime floor | 10 seconds | 5 gives 400 / `invalid_lifetime` |
| Room message size | 12000-13000 characters bound | 13000 gives 400 |
| Room state value | "KB at most" bound, depth 32 | doubled or huge values refused |
| Region max per game | 10 | from the panel regions reply |
| Panel plan limits (live) | `maxTickRate` 128, `maxRooms` 1000 | from the rooms list |
| Admin recovery codes | 10 | set at turn-on |
| Second factor tries per ticket | 5 | then 410 |
| QUIC connections of one address | 256 | 300 are opened, 256 stay |
| `ANSEKAI_SOCKET_QUIET` of the node in `test_quiet_sockets` | 15 s | a ping after 5 s |
| Sign-ins per minute per address | about 30 | then 429, `Retry-After` over 60 |
| Wrong logins per account per address | 10 | 11th is 429, `Retry-After` over 600 |
| Wrong logins per account in total | 50 | then 3 from each address |
| Wrong logins of players | 10 per player and address, 50 per game and address | then 429 `rate_limited` |
| Wrong second-step codes | 10 per 15 minutes | strangers and the browsers of the admin apart |
| Header size | under 20 KB | 20 KB gives 431 |
| `/api/site` | 3500 requests must pass | never counted as a limit |
| Reset code tries | 5 | at most five 401 |
| Env `ANSEKAI_E2E_CHROMIUM` | path | enables the real browser WebTransport check |

## Things that bite

- The tests are order dependent. `__main__.py` runs them in a fixed order and some need the admin (`needs="admin"`). Running a test alone may need its helpers' accounts to not exist yet; names like `live.owner@example.com` are reused and `new_account` expects a fresh database.
- `test_security` rate-limit tests use fake addresses through `X-Ansekai-Client`. They only work because the panel is trusted with the frontend secret. If you change how client addresses are read, they all break.
- `test_known_device` and `test_account_limits` change real counters. A failed run may leave an address blocked for a quarter of an hour; the harness normally starts from a fresh server.
- Timing checks (`< 2.5 s`, `110..140` ticks, `after - before >= 30`) can fail on a very slow machine or under sanitizers (the `sdk_fps.mjs` comment mentions TSan). Prefer waiting with `until`/`wait_for` and not with fixed sleeps.
- Node scripts need `SDKs/web/dist/index.js` built. If missing, the Python tests print "skipped" and return, which looks like a pass.
- `sdk_room.mjs` is not self-checking; if you change its JSON shape, change the checks in `rooms.test_rooms` too.
- `sdk_files.mjs` first upload must be over HTTP: the HTTP answer tells the client which road storage uses. Changing that handshake breaks it.
- `test_realtime` inserts rows directly with SQL and deletes them; if it fails between, the leftovers could change later list checks. They are deleted right after the check.
- Binary packet opcodes (`0x81`, `0x82`, `0x83`, `0x84`, `0x91`, `0x92`, `0x93`, `0x94`) are duplicated here and in the server and SDK. They must stay in step.
- Several mismatch-sensitive strings (error codes such as `room_full`, `not_invited`, `read_only_path`, `sdk_disabled`) are asserted by exact text.

## How to change it

1. To add a new Realtime check: open `realtime.py`, find the matching section comment in `test_realtime` and add a `check(...)` using `live(...)` for client calls or `panel(...)` for panel calls. Keep it before the "Limits work here" block so the limit rule is cleared at the end.
2. To add a new room scenario: in `rooms.py`, write a Luau template with `make(name, source, tickRate=..., ...)` inside `test_rooms`, open it with `panel("open", {"template": name})`, join with `enter(player, room)` and talk with `say` and `event`. For a separate concern create a new `test_*` function and add a `Step(rooms, rooms.test_new)` line in `__main__.py`.
3. To add a new Web SDK script: put a `.mjs` file next to the others, take `process.argv.slice(2)`, use `until`, end with `console.log("ok")`, and start it from a Python test with `subprocess.run(["node", script, BASE, game_key], capture_output=True, text=True, timeout=120)`; skip when `shutil.which("node")` or the built `dist/index.js` is missing, like `test_fps_example`.
4. To add a security test: add a `test_*` function in `security.py` and a `Step(security, security.test_name)` line in `__main__.py` (add `needs="admin"` if it needs the admin cookie, and take `(admin, path)` or `(_admin, _path)` arguments). Use a fresh fake `X-Ansekai-Client` address so limits do not collide with other tests.
5. If a server limit changes (for example a new tick rate list), search the tests for the old number and update both the value and the message in `check(...)`.
