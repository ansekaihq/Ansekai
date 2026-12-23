# 3. A request from start to finish

We follow one real player in one real game: **Inkpop**, the draw-and-guess game in `Inkpop/`. A player named Aylin opens the game on her phone, signs in, joins a room, and types a guess. We follow every step into the code.

Sources: `Inkpop/README.md`, `Inkpop/scripts/main.gd`, `Inkpop/server/sketch.luau`, `Inkpop/ansekai.json`, `SDKs/native/PROTOCOL.md`, `SDKs/native/src/ARCHITECTURE.md`, `backend/src/players/ARCHITECTURE.md`, `backend/src/http/ARCHITECTURE.md`, `backend/src/rooms/ARCHITECTURE.md`, `backend/src/plugins/ARCHITECTURE.md`, `backend/src/link/ARCHITECTURE.md`, `backend/ARCHITECTURE.md`.

Where a step is "my reading of the code" and not written in a document, it is marked.

## Before anything: what was prepared

The developer of Inkpop did this once, with no player around (steps are in `Inkpop/README.md`, "Set up the game on Ansekai"):

1. Created a game in the panel. The game got a **game key**. It is not a secret: it only names the game (`PROTOCOL.md`: "It names the game, it is not a secret").
2. Turned on the **Guest** sign-in and the **Realtime Database** in the panel.
3. Pushed the Luau code with the CLI: `npx ansekai push --publish`, using a **deploy key** from the Settings page. That made a **room template** named `sketch` (`ansekai.json`: 4 ticks a second, 8 players, closes 30 seconds after it empties, lifetime 86400 seconds) and a **plugin** named `lobby`.
4. Put the game key in `scripts/config.gd`.

## The whole trip in one picture

```
 Aylin's phone                                   THE SERVER (her game's home)
 +-------------------+
 | Inkpop (Godot)    |
 |  main.gd          |
 |  addons/ansekai   |  <- the Godot plugin: wraps the native SDK
 |   (native SDK C++)|
 +---------+---------+
           |
   (1) find the home:   GET /api/network/home                   ----> answered by the member she asked
   (2) sign in:         POST /api/players/guest   + X-Ansekai-Key ----> players module -> PostgreSQL -> token
   (3) call a plugin:   POST /api/plugins/call  (lobby: join)    ----> plugins module -> Luau -> rooms
   (4) join the room:   POST /api/rooms/join -> ticket           ----> rooms module
   (5) open socket:     WebSocket ?ticket=...  (or WT/TCP/UDP)   ----> rooms::socket_accept
   (6) send guess:      {"kind":"guess","text":"kopru"}          ----> room inbox -> Luau "message" -> broadcast
   (7) hear answer:     {"kind":"correct",...}                    <---- room sends to every player
```

## Step 0: the game starts and the SDK is ready

In `Inkpop/scripts/main.gd` the game has an `AnsekaiClient` node (from the Godot plugin) with `url` and `game_key` set from `config.gd`. The Godot plugin "builds the native SDK into itself" (`SDKs/godot/README.md`). The native SDK's one object is the `Client` (`native/src/ARCHITECTURE.md`). It starts a few worker threads (3 by default) and keeps a small file (`storage_path`) that remembers the session and the home of the game.

One rule matters for everything below: **calls never block the game**. A call returns at once with a request id, the network work happens on the SDK's threads, and the result comes back when the game calls `ansekai_poll` (the Godot plugin does this for you each frame). That is why `await ansekai.guest().done` in GDScript does not freeze the picture.

## Step 1: finding the home of the game

On the first call the SDK asks `GET /api/network/home` (`native/src/ARCHITECTURE.md`, "worker: run -> locate (GET /api/network/home, once)"). Every member answers this for its own games. The answer is the address of the **home**: the server where this game lives. The SDK remembers it on the device.

If the SDK later asks the wrong server, that server answers **421** with the address of the home, and the SDK moves there (`docs/cluster.md`, "Finding the home of a game").

For a game on a single server the home is just that server.

## Step 2: signing in as a guest

Aylin taps "Try as a guest". `main.gd` runs `await ansekai.guest().done` (line around 540).

**On the phone.** The native SDK builds an HTTP request:

```
POST /api/players/guest
X-Ansekai-Key: <the game key>
Content-Type: application/json
```

It is sent over HTTPS (TLS: the encryption you see as the padlock in a browser). The SDK has its own TLS (Mbed TLS) and its own list of trusted certificate authorities built in, so it works the same on every platform (`native/README.md`).

**On the server, the bytes arrive.** This is the important part, in order (`backend/src/http/ARCHITECTURE.md`, `backend/src/players/ARCHITECTURE.md`):

1. **Tsunagi** receives bytes from the network. One of the HTTP server's worker threads, each with its own Tsunagi Loop, gets them from the kernel through io_uring. No copy is made that does not have to be.
2. `backend/src/http/request.cpp` parses the bytes into a request (method, path, headers, body). These files are "pure: bytes in, values out".
3. `router.cpp` finds the route that matches `/api/players/guest`. Before the route runs, a **gate** function runs (`router().set_gate(site::gate)` in `main.cpp`). Before the server is set up, the gate only answers the same machine.
4. The route handler in `players/routes.cpp` runs. It is a "blocking" route, so it runs on a worker pool thread, not on the event loop, because it will wait for the database. It then:
   - reads the key from `X-Ansekai-Key` and looks the game up in PostgreSQL (`find_access`); no game gives 401 `invalid_key`
   - runs the **gate for players** `refused()`: is the game stopped? is the SDK turned off? is the game over its plan? is this a rate-limited address? Any "yes" gives an error answer
   - makes the guest player and a **session**: it creates a random **token**, and stores in the database only its SHA-256 hash (so a stolen database does not give working tokens)
   - fires the plugin event `player.signed_in`, which runs any hook the developer wrote (hooks run later on a thread pool, `run_later`)
5. The answer goes back: `200 {player, token, expiresAt}`.

**On the phone again.** The native SDK saves the token in `storage_path` and puts it as `Authorization: Bearer <token>` on every later call. `ansekai_poll` runs the game's callback. GDScript's `await` finishes. Aylin is signed in.

> Why can the server trust the token? It is checked on every call: either by its signature (a token with a dot in it is checked without a database query, `check_token`) or by looking up the hash in `player_sessions` joined with the game id, so a token of game A never works on game B (`players/ARCHITECTURE.md`, 2.2).

## Step 3: a plugin call asks for a room

Inkpop lists rooms and joins them through its `lobby` plugin. `main.gd` line 590:

```
ansekai.request("plugins.call", {"name": name, "params": params})
```

Over HTTP this is `POST /api/plugins/call` (`PROTOCOL.md`). On the server (`plugins/ARCHITECTURE.md`, 2.2):

1. Checks that the body is JSON, finds the game, checks the module `plugins` is on and its settings.
2. `lane_of`: a header `X-Ansekai-Lane` names a **lane**, which keeps calls of one game in order and limited (the thread pool keeps a queue per address of a game, and a game has a share of its threads).
3. Finds the `rpc` handler named `join`, `create`, `enter` or `rooms`, checks the session.
4. Takes the compiled **bytecode** from a cache (or compiles the source) and **runs it in a fresh Luau sandbox**, inside **one database transaction**. If the code finishes well, the transaction is committed. If it fails or runs out of limits, everything it wrote is rolled back, as if it never ran.
5. The Luau code can open a room or let a player into one: `ansekai.rooms.*` goes to `rooms::open` and `rooms::add_player` (`rooms/README` of the guide: "plugins/vm.cpp (Luau ansekai.rooms.*) -> rooms::open, add_player, close, open_rooms"). The Inkpop README says a room lets in only the players that the `lobby` plugin adds.

Luau is "a sandboxed Lua dialect": the code cannot touch the disk or the network by itself. It can only do what `ansekai.*` functions allow, and each run has limits on time and memory.

## Step 4: joining the room

To join a room, the client calls `rooms.join` (`POST /api/rooms/join`). The server answers with a **ticket**.

- A ticket is valid 60 seconds and works **once**, and lives in memory of the server that runs the room (`rooms/ARCHITECTURE.md`: "rooms::join -> ticket (60 s, one use...)").
- A ticket is like a cinema ticket: it proves you may enter this one room now, and is torn when used.

The room itself may not be on the home. `rooms::open` calls `place()`: the room runs on this member, or `network::pick(region)` picks another member of the region. The record of the room is always written in the **home** database. If the room runs elsewhere, the home sends the node a signed call (`/api/network/rooms/start`), and the node and the home talk over small "beat" messages every second. We stay in the simple case here.

## Step 5: opening the room's own connection

In `main.gd` line 1016: `room = ansekai.join(room_id)`. The native SDK now opens a **socket** to the room. It can be a WebSocket, WebTransport, or TCP or UDP "link", depending on what the room template allowed. For a WebSocket, the ticket goes in the address: `?ticket=...`.

On the server, in `main.cpp`, every socket message goes through one fork (`backend/ARCHITECTURE.md`, "Socket routing flow"):

```
 WebSocket / link message
    |
    +-- query "ticket" is not empty?  yes -> rooms::socket_accept   (a new room player)
    |                                  no -> players::socket_accept (an ordinary module socket)
    +-- game_id starts with "room:" ?  yes -> rooms::socket_message / link_message
                                       no  -> players::socket_message / link_call
```

For a TCP or UDP link, a different path opens it (`POST /api/rooms/link` with the ticket). The server answers with a session id and a key, and both sides then seal every packet (see below).

The client then sends `{"kind":"hello", "name": ...}` (`main.gd` around line 1018). The room answers, and the Luau `join` event is queued. In `sketch.luau` the join handler makes a `players[...]` entry, sends the current canvas, and so on (line 522 onwards).

## Step 6: Aylin types a guess

She types "köprü" (bridge) and taps send. `main.gd` line 1430:

```
room.send({"kind": "guess", "text": text})
```

**On the phone.** The native SDK's `Room` writes a message on its road (the socket). If the road is a UDP link, the message is sealed first:

```
packet = [version 1][session id 16 bytes][counter 8 bytes][ sealed( kind | message id | JSON ) + tag 16 bytes ]
```

This is "the Self protocol" (`link/ARCHITECTURE.md`, 2.2 and `PROTOCOL.md`). The sealing is an AEAD cipher (for example ChaCha20-Poly1305): it hides the message and a **tag** at the end proves that nobody changed it. The counter makes sure an old copy of a packet cannot be replayed. A bad packet is dropped in silence, with no answer, so a scanner learns nothing.

**On the server.**

1. The bytes come into the link server (or the WebSocket code). The packet is opened and checked: size, version, session id, tag, counter. Any failure drops it.
2. The message goes to `rooms::link_message` or `rooms::socket_message` (see the fork above). It is **put into the room's inbox**, a waiting list inside the `Room` object. It is not run on the spot.
3. The room has a **tick**: its heartbeat. Inkpop's `sketch` runs **4 ticks a second** (`ansekai.json`). On each tick the room's job runs in a thread pool: it takes everything from the inbox and turns it into events (`join`, `message`, `leave`), calls the Luau handlers, then runs the tick function, then the sync step, then sends state changes to the players (`rooms/ARCHITECTURE.md`, "Host timer -> pool job -> work(room)"). So, my reading of the code: Aylin's guess waits for the next tick, at most a quarter of a second for this room, before it is looked at.
4. The Luau handler `ansekai.on("message", function(ctx, id, message) ...)` in `sketch.luau` (line 589) looks at `message.kind`. For a guess it calls `guess(id, text)` (line 438):
   - if the drawing phase is not on, or she is the drawer, or she already guessed, it is just chat (`say`), and chat of players who know the word goes only to the other players who know it;
   - otherwise the word is compared (lowercased and without accents, so "Köprü", "kopru" and "KÖPRÜ" are the same);
   - if right, she gets points, and `ansekai.room.broadcast({kind="correct", ...})` tells everybody, while `ansekai.room.send(id, {kind="word", ...})` tells only her the word;
   - if one letter away, only she hears `close`.

   The **server is the referee**: the phone never decides if a guess is right (`Inkpop/README.md`: "the word goes only to the drawer... guesses are checked in the room").
5. `ansekai.room.send` and `ansekai.room.broadcast` put outgoing messages on the room's players' connections. The room sends them in the format of the room: JSON text, or the compact binary **wire** format (`backend/src/wire`).

## Step 7: the answer comes back

Every player's SDK has a socket reader thread. It receives the `correct` message and hands it to `Client::later`, then `ansekai_poll` runs it on the game thread. In Godot this becomes the signal `room.message` (`main.gd` line 1028 connects `on_message`). `on_message` (line 1476) updates the screen: Aylin sees her name turn green and the points go up.

## Step 8: the game ends and points are kept

When the three rounds end, `sketch.luau` gives the season points of a finished game. The boards live in the **Realtime Database** under `seasons/`, `champions/` and `hall` (`Inkpop/README.md`). The Luau in the room reaches the database through `ansekai.realtime`, `ansekai.data` and similar functions that the plugin machine opens for the code (`plugins/ARCHITECTURE.md`). Those go to PostgreSQL of the home.

At the end the room closes when it has been empty for 30 seconds (`emptyClose: 30`), or when its lifetime is over. When the server stops, rooms get 20 seconds to stop in order.

## What each layer did

| Layer | Did | Looked at |
| --- | --- | --- |
| Godot game (`main.gd`) | Drew buttons, called `ansekai.*` | Nothing about the network |
| Godot plugin + native SDK | Opened connections, encrypted, retried, kept the token, moved to the home | Bytes, JSON, sockets |
| Tsunagi | Received and sent the bytes without wasting copies | Only bytes |
| http / link / webtransport modules | Parsed the format, opened the packets | The protocol |
| players module | Checked the key, the token, the gate | Who is calling and may they |
| plugins / rooms modules | Ran the developer's Luau safely | The game logic |
| PostgreSQL | Kept the data | Rows |

## What could go wrong, and what then

From the `ARCHITECTURE.md` files:

| Problem | What happens |
| --- | --- |
| Network drops | The SDK returns `network_error` or `timeout` with status 0. A UDP request is resent every 250 ms. Realtime reconnects with waiting 1 s up to 30 s |
| Asked the wrong server | 421 with the home address; the SDK moves |
| Home is busy | 503 `busy`; the SDK retries 3 times with a short random wait |
| Token is old | `token_expired` or `not_signed_in`; the SDK tells the game the session ended |
| Bad or old packet on a link | Dropped in silence; the client resends |
| Developer's Luau fails or uses too much | The transaction is rolled back; the call returns an error |
| The server restarts | Link sessions (in memory) are gone and a new session opens; sessions in the database survive; loops resume; lost rooms are forgotten |
| The game is deleted or the account is held | Clients get `game_stopped` and their connections close within about two seconds |

## Next

[04-repos-and-folders-map.md](04-repos-and-folders-map.md) shows where every part you just met lives on disk.
