# backend-rooms — part 3: rooms.cpp (the room host, tickets, sockets and cross-server rooms)

## What this part is

This part is one file: `Ansekai/backend/src/rooms/rooms.cpp` (its public face is `include/ansekai/rooms/rooms.hpp`). It is the heart of the "rooms" feature.

Some words first.

- **Ansekai** is the game backend (this whole project). A **game** is one customer game that runs on it.
- A **room** is one live session of a game, for example one match of 8 players. A room runs a **template**: a Luau script (Luau is the small scripting language of the project; **Kumi** is the visual/Luau scripting layer on top). The script has hooks named `start`, `join`, `message`, `leave`, `tick` and `stop`. A "plugin" is this kind of server-side script, and a "loop" is a script that runs on a timer without players. Rooms are the loop-like thing that has players.
- A **node** is one server process of the network. **main** is the node that holds the main database. The **home** of a game is the server that keeps the game's records (database rows, usage, logs). A room can run on the home or on another node in another region (a **remote room**).
- **Tsunagi** is the io_uring network engine under the HTTP and socket servers. This file does not call it directly. The servers call into this file through callbacks wired in `main.cpp`.
- A **Self packet** and **Kura** (the object store) do not appear in this file. The **world** is a level (shapes used for physics checks) that is published with a template. **Sync** (`ansekai::rooms::Sync`, in `sync.cpp`, another part) is the opt-in system that keeps player-owned objects in step and checks their moves against the world (anti-cheat).

What this file does:

1. It keeps every running room of this server in memory in a class called `Room`.
2. A `Host` object runs the rooms. One timer thread decides when each room is due. A thread pool runs the room's step. A room that ticks very fast gets a thread of its own.
3. It opens, joins, closes and describes rooms. These functions are used by the HTTP routes, by Luau code and by the node-to-node network.
4. It speaks to the players over WebSocket, WebTransport and TCP/UDP "link" sessions, in JSON text or in the compact binary format.
5. It lets a home start rooms on other servers and collects "beats" (usage, logs, ended rooms) back from them.

Everything lives in memory. The `rooms` table in the home database is only the record. `forget_lost` closes the records of rooms that were open when the server stopped, at its next start and before the first port opens.

## How it works from start to finish

Opening a room:

```
HTTP route / Luau code / matching  -->  rooms::open(database, game, template, options)
    reads template + plan, checks region, limits, players
    place()  -> picks the node that will run it (this one or another)
    INSERT INTO rooms (...)                       (the record, lives in the home database)
    if node is another server:  network::call(node, "/api/network/rooms/start", spec)
         -> that server runs start_remote(spec, home)  -> host().start(room)
    else: build Room object -> host().start(room)
```

Joining and playing:

```
client: rooms::join()  -> gives a ticket (60 s, one use)
client: opens WebSocket with ?ticket=...  -> socket_accept() takes the ticket,
        sets socket_game = "room:<room>:<player>"
   (WebTransport: the CONNECT shows the ticket to socket_accept too)
   (TCP/UDP: POST /api/rooms/link -> open_link() takes the ticket, makes a link session
        keyed by the same "room:<room>:<player>")
client sends "hello"  -> answer(): the player is "connected", a "join" event is queued
every later message   -> socket_message / session_message / link_message  -> answer()
        or (inputs, acks, pongs, moves) socket_quick() on the network thread -> inbox
```

Running a room, each time it is due:

```
timer thread (Host::schedule) -> pool_.submit(lane, work_in_turn(room))     (or run_own thread)
work_in_turn(room): the rooms of the game have time left on the threads? work(room), else this turn is skipped
work(room):
   first time: build world, history, LoopMachine, run "start"
   take_inbox(), drop expired/silent players, take up to 256 events
   run join/leave/message events (each is one step, one DB transaction)
   decide if the room must close (code asked, lifetime, empty, update)
       yes: run "stop", finish()  -> tell players, delete from memory,
            UPDATE rooms ... (home) or queue an "end" for the beat (remote)
   ping players every second
   run "tick"
   sync_step() -> cheats are logged/kicked;  sync_state() -> send the state delta
```

Remote rooms (a home hands a room to another server):

```
home:   open() ... network::call(.../rooms/start)        <-- spec JSON with the Luau source
remote: start_remote() compiles the source (cached by hash), fetches the world by hash,
        makes Room with remote_room = true, home = <home name>
remote: every step counts usage in beat_* counters, logs go to beat_logs
        every second: collect_beats() -> network.cpp sends them to the homes
        if the call fails: return_beat() puts the numbers back
        when the room ends: its last data goes in ends[home] and rides the next beat
```

## Files

### `Ansekai/backend/src/rooms/rooms.cpp` — the room host: rooms in memory, the clock that runs them, tickets, and every socket entry point

The file has four layers. (1) Constants and an anonymous namespace with the private `Room`, `Host` and helpers. (2) The "control" functions (`open`, `join`, `close`, ...) that live in `ansekai::rooms`. (3) A second anonymous namespace with the message handling (`answer`, `binary_answer`, ...). (4) The socket and link entry points and the small periodic jobs (`flush_logs`, `meter_memory`).

Anything called "under the mutex" below means `Room::mutex`, the one lock of the room, unless another lock is named.

#### The `using` lines

`Database`, `DatabaseError`, `Transaction`, `Request`, `Response`, `error_response`, `LoopMachine`, `Outcome`, `Tick`, `TickResult`, `Channel`, `Clock` (= `std::chrono::steady_clock`) and `json` (= `nlohmann::json`) are shortcuts. `Channel` is the object that sends a message to one connected client (`send` for text, `send_binary` for bytes).

#### Constants (the top of the file)

All of them are listed with values in the table near the end. Short notes in source order: `kThreads` and `kQueue` size the thread pool, `kThreadsOfGame` is what one game has of it at once; `kMaxRemoteRooms` and `kMaxRemoteRoomsOfHome` cap rooms this server runs for other homes; `kMaxEvents`, `kLeastMessages`, `kMaxMessageBytes`, `kNotesOfPlayer`, `kInboxOfPlayer`, `kMaxNotes`, `kEventsInStep`, `kEventsTime` limit how many player events a room takes, all together and of one player; `kKickedFor` is how long a kicked player waits; `kMaxStrikes` is how many crashes in a row kill a room; `kMaxTickBudget`, `kEventBudget`, `kStartBudget` are the time budgets of Luau steps; `kQuietCheck` is how often a tickless room looks at its players; `kTicketLife` is the life of a socket ticket; `kMaxWaitingLogs`, `kMaxWaitingLogsOfGame` and `kLogsInSecond` limit log lines; `kOwnThreadRate` and `kSpin` are for rooms with their own thread; `kPingEvery`, `kPingsKept`, `kSilentFor`, `kMaxPing`, `kPingSmoothing` are the ping system; `kSyncFullEvery` is how often sync sends a full snapshot; `kRemoteBudget` and `kMostBudget` are the time on the threads of remote rooms, `kTellSlowEvery` how often the log says that a game takes more than its time, `kQuietTurn` how long a room may be without a turn before it goes in front.

#### Anonymous namespace, part 1

##### `sessions` (atomic pointer)
Points to the `link::SessionTable` that holds TCP and UDP clients of rooms. Set once by `watch_sessions`. Null until then. Read by `run_drops` and `open_link`.

##### `socket_key(room, player)`
Builds the string `room:<room>:<player>` (prefix `kSocketPrefix` from the header). This string is the "game id" of the socket of a player. The network layer checks `starts_with("room:")` to know that a socket belongs to a room and not to a game's modules. Used in `room_kick`, `drop_sessions`, `socket_accept`, `open_link`.

##### `drops_mutex`, `drops`, `drop_sessions(room, players)`, `run_drops()`
A WebSocket closes by itself when `socket_closed` says so, but a TCP or UDP session must be removed on purpose. `drop_sessions` does not remove at once: it queues each player's key with a time one second in the future. The reason (in the code comment): the last push (for example `room.closed` or `room.kicked`) may still wait in the link server and needs the session. `run_drops` (called from `flush_logs`, so about every ticker round) takes all due keys out of the list under `drops_mutex` and calls `table->remove_game(key)` outside the lock. If `sessions` is null, nothing is removed. Callers of `drop_sessions`: `room_kick`, `Host::finish`, `Host::work` (silent players).

##### `wall_seconds()`
Seconds since 1970 as a double, from the system clock. The room tells this clock to its players so every server of the network says the same time. Used for pings, history, sync, and move arrival time.

##### `event_bytes(name, data)`
Builds one binary event: byte `replica::kEvent`, then the name, then the JSON. This is what a player who said hello in binary receives for events like `room.message`, `room.closed`, `room.kicked`, `sync.spawned`.

##### `struct Event`
One thing the room's code must hear: `phase` ("join", "leave", "message" or "cheat"), `player`, `message` (a JSON text). Waits in `Room::events`.

##### `struct Note`
An input, an ack or a pong that arrived on a network thread. Fields: `type` ("message", "ack", "pong", "move"), `player`, `message` (the JSON of an input), `seq` (of an ack), `time` (of a pong, the ping time the client echoes), `came` (when the pong reached the server, so inbox waiting is not counted as ping), `move` (a `rooms::Move` of a synced object). Waits in `Room::inbox` until the room's next step.

##### `class Room` (final, implements `plugins::RoomLink`)
One running room. It is both the data of the room and the object the Luau code talks to (`RoomLink` is the interface the Luau VM uses: `room.send`, `room.broadcast`, `room.kick`, ...). Held by `shared_ptr` in `Host`, in the timer queue and in jobs.

Public data (source order). Plain settings: `id`, `game_id`, `template_name`, `region`, `bytecode` (shared compiled Luau), `data` (JSON text the code reads as `ansekai.room.data`, default "null"), `rate` (ticks per second), `max_players` (default 16), `empty_close` (optional seconds after which an empty room closes), `connection` (how players talk to it), `closes_at` (lifetime end), `budget_ms` (time of the shared threads that all rooms of its game have in a second), `access` (the `GameAccess` of its game).

Remote-room data: `remote_room`, `home`, and atomic counters `beat_ticks`, `beat_errors`, `beat_micros`, `beat_cpu_micros`, `beat_byte_seconds`, `beat_late`, `beat_sent`, `beat_received`. These collect usage for the home, which reads and zeroes them with `exchange(0)` in `collect_beats`. `sent_bytes` and `received_bytes` are the same count for every room here and are taken by `take_bytes` for the graphs of this server. `beat_logs` and `beat_cheats` are line lists under the mutex. `waited_calls` and `waited_micros` count calls that waited for the home.

Job-only data (only the job that holds `busy` touches it): `world_shapes` (the shared built world), `world` (a `RoomWorld`, declared before `machine` on purpose, so the machine that references it is destroyed first), `machine` (the `LoopMachine` that runs Luau), `started`, `strikes`, `late_worlds` (steps of the world in a row that ran out of time), `ticks`, `last_tick`, `log_window`, `log_lines`, `history`, `pinged_at`, `replica`, `cheat_logged`, `last_turn` (when it last had a turn on a shared thread).

Flags: `busy` (a job is running this room right now), `finished` (the room is over), `quiet` (the code has no tick, set by the job and read by the scheduler), `memory` and `metered_at` (for memory billing).

Locks: `mutex` (the room lock) and `inbox_mutex` (a second lock only for `inbox`, `inbox_of`, `greeted` and `out`). They have their own lock so that network threads never wait behind a step of the room. `inbox_of` counts what waits of each player (`Waits`: notes and bytes), `out` has the kicked players whose sockets close.

State under the mutex: `allowed` (empty means every player of the game may join), `connected` (player id to `weak_ptr<Channel>`; weak so a closed socket just expires), `kicked` (player to when), `events` with the counts of what waits in it (`messages`, `message_bytes`, `messages_of`, `cheats_waiting`), `empty_since`, `closing`, `close_reason`, `close_result` (JSON text, default "null"), `pings`, `lowest_pings`, `heard`, `ping_times`, `seats`, `sync`, `sync_greet`, `sync_full_at`, `sync_stepped_at`, `kick_suspicion`.

##### `Room::count_bytes(sent, received)`
Adds to `sent_bytes` and `received_bytes`; for a remote room also to `beat_sent` and `beat_received`. Called by `deliver` and by the message handlers.

##### `Room::deliver(channel, binary, data)`
Sends one message to a player (`send_binary` or `send`) and counts the bytes sent. Every send in this file goes through it. It does not check that the channel is still open; the channel object handles that itself (unclear: what `Channel::send` does on a closed channel, it is in the realtime module).

##### `Room::greet(player, in)`
Under `inbox_mutex`, adds or removes the player in `greeted`. Only players in `greeted` may use the quick path (`socket_quick`). Called when a player says hello (`in = true`), leaves, is kicked or expires (`in = false`).

##### `struct Seat` and `seats`
How one player talks to the room: `binary` (said hello in binary), `acked` (newest change number it confirmed), `viewer` (the `replica::Viewer`, what that player already has of the room's state; `viewer.reliable` is false for datagram sessions so a state counts as "had" only when acked).

##### `room_id()`, `room_data()`
Interface methods: return `id` and `data`.

##### `room_players()`
Locks the mutex, returns the ids of players in `connected`. Used by Luau, by `finish`, `counts`, `open_rooms`, `describe`, `collect_beats`.

##### `room_send(player, text)`
Sends `room.message` with the `text` (already JSON) to one player. Looks the channel up under the lock, sends outside the lock. In text form it builds `{"event":"room.message","data":<text>}`; in binary form it parses `text` as JSON and uses `event_bytes`. Returns false if the player is not connected, true if the channel was still alive. Edge: `json::parse(text)` can throw in the binary case if the text is not JSON (unclear: the Luau side is expected to pass valid JSON; the exception would end the step as a crash).

##### `room_broadcast(text)`
Same message to everybody. It builds the binary and the text version at most once each (lazily) and reuses them. Uses `targets()`.

##### `room_kick(player)`
Notes the player and the time in `kicked`, calls `gone`, and notes it in `out` for the network threads, then (outside the lock) sends `room.kicked` and schedules the session drop. Returns false when the player was not connected. `join` lets the player in again after `kKickedFor`. Callers: Luau via the interface, and `Host::cheat` when suspicion is too high.

##### `gone(player)`
Everything a player that is out leaves behind: `connected`, `seats`, `heard`, `pings`, `lowest_pings`, `sync_greet` and its synced objects (`sync.forget`, what it held goes back to the server), `greet(false)` and a "leave" for the code. Used by a kick, a leave and a lost connection. The caller holds the mutex.

##### `tell(phase, player)`
Queues a "join" or a "leave". The same one twice in a row is told once, and a leave takes back a join that still waits when nothing of the player came between them: the code never heard of it. So a player that comes and goes fast has two of these waiting at most.

##### `takes_message(player, size)`, `add_message(player, text)`, `took(event)`
The share of the messages. A room holds `kMaxEvents` messages of `kMaxMessageBytes` together, and one player has `kMaxEvents / (players + 1)` of them, `kLeastMessages` at least: one that floods waits behind its own, the others still find room. Joins, leaves and cheats don't count. `add_message` queues one and counts it, `took` counts an event out that a step takes. The caller holds the mutex.

##### `room_close(result)`
From Luau: sets `closing` with reason "code" and the result JSON, only if not already closing. The real closing happens in `work`.

##### `remote()`, `room_time()`, `room_ping(player)`
`remote()` says if this is a remote room. `room_time()` is `wall_seconds()`. `room_ping` returns the smoothed ping (seconds, there and back) or nothing.

##### `room_history()`, `room_state()`, `room_world()`
Return raw pointers to `history`, `replica` and `world` for the Luau side (history is for lag-compensation style rewind, `replica` is the state replicated to players, `world` is for casts). `room_world()` is null when the template has no world.

##### `room_object_holder(key)`, `room_object_reclaim(index)`, `room_synced(owner)`, `room_spectate(player, on)`
Pass-throughs to `Sync` (`holder`, `reclaim`, `listing`, `spectate`), each under the mutex. `room_object_reclaim` does nothing without a world, `room_spectate` returns false for a player that isn't connected.

##### `targets()`
Under the mutex, returns the open channels with the format (binary or not) each player asked for. Dead (expired) weak pointers are skipped.

##### `sync_state()`
Called by the job after its steps. Flushes the replica, then for every seat that has a live channel: confirms the player's `acked` change to the replica, asks the replica for the delta since the player's viewer, and if a packet exists queues it. Sends happen after the lock is released.

##### `ping_players()`
Called about every `kPingEvery`. Records the current time in `ping_times` (keeps the last `kPingsKept`). To every connected player sends the room clock plus that player's current ping (`rtt`): binary as `kPing` with two f64 (NaN when no ping yet), text as `{"event":"room.ping","time":..,"rtt":..}`. The client must answer with a pong carrying the same `time`.

##### `take_inbox()`
(The comment above it in the source about pongs is a leftover; ignore it.) The caller must hold the mutex. It swaps the inbox out under `inbox_mutex` and clears `inbox_of`, and for each note: skips it if the player is not connected or is kicked; "message" goes to `events` when `takes_message` says so; "ack" raises `seats[player].acked` (max, clamped to 32 bits); "pong" calls `take_pong`; "move" calls `sync.move`.

##### `sync_step()`
Runs after the tick. Under the mutex: returns at once when sync is idle and nobody waits for a greeting. Otherwise it computes `seconds` since the last sync step (clamped 0..0.25), runs `sync.step(world, now, seconds, pings, lowest_pings)`, ends the room when its world ran out of time `kMaxStrikes` steps in a row ("error: the world of the room takes too long to move"), decides whether this round is a "full" round (`kSyncFullEvery` passed), and for each binary player asks `sync.view(...)` and queues: `sync.spawned` and `sync.despawned` events, `sync.authority` events for objects that player sees, and the state packets. Owners also get `sync.correction` events. Sync works in binary only; text players get nothing. It then calls `sync.sent()`, clears `sync_greet`, and for each cheat report pushes a "cheat" event (`kMaxEvents` of them wait at most) so the room's Luau code hears it (and decides what a cheat costs). Returns the reports. Sends happen after the lock.

##### `take_pong(player, time, came)`
Caller holds the mutex. A pong is accepted only if `time` is one of the last `ping_times`, and `0 <= came - time <= kMaxPing`. Then it marks the player `heard`, updates `lowest_pings` (min), and `pings` (first sample as is, then an exponential average with factor `kPingSmoothing`).

##### `call_home(module, name, arguments, later)`
For remote rooms: a Luau call to the player data / database modules goes to the home through `remote_data::call` (part 2). If the call had to wait (`waited_micros > 0`) it counts into `waited_calls/waited_micros`, which `tell_waits` later turns into a log line. Returns the value and the `later` token.

##### `channels()`
Returns the open channels (no format). (unclear: no caller found in this file; it may be unused.)

#### Anonymous namespace, part 1 (continued)

##### `struct Ticket`
`room`, `player`, `expires`. One-use pass to open a socket.

##### `clock_milliseconds()`
Milliseconds of the steady clock.

##### `meter_room(room)`
Memory billing. Swaps `metered_at` to now (atomic `exchange`, so a regular count and the last count of a room never count the same moment twice) and adds `memory * elapsed_ms / 1000` byte-seconds: for a remote room into `beat_byte_seconds`, otherwise into `usage::meter().add_loop_memory(game, ...)`. Called by `collect_beats`, `meter_memory`, `finish`.

##### `tell_waits(room)`
Takes and zeroes `waited_calls` and `waited_micros`; if there were calls, adds a log line (if fewer than `kMaxWaitingLogsOfGame` are waiting) saying how many calls waited for the home server of the game, and how long. The text also explains which calls wait (first read of a key, increments, versions, onlyIfAbsent, storage, rooms). Called by `collect_beats` and by `finish` for remote rooms.

##### `ends_mutex`, `ends`
Map from home name to a list of JSON "end records" of remote rooms that finished here. `collect_beats` empties it; `return_beat` refills it.

##### `class Host`
The scheduler. One global instance through `host()`. Members: `pool_` (a `core::ThreadPool` of `kThreads` threads, queue size `kQueue`, per-lane limit `kQueue/4`, per-group limit `kQueue/2`, `kThreadsOfGame` threads for one lane), `held_` (a `core::Allowance`: the time the rooms of a game hold the threads), `slow_told_` (when the log last said that the rooms of a game take more, under `log_mutex_`), `timer_` (a `jthread` running `schedule`), `queue_` (a multimap from due time to room), `rooms_` (id to room) under `rooms_mutex_`, a shared mutex, because the network threads look rooms up all the time and must not wait behind the scheduler; `tickets_`, `ticket_of_` (room and player to its ticket) and `given_` (tickets by the end of their time) under `tickets_mutex_`; the log lists with what each game has in them (`logs_of_`, `cheats_of_`) and their mutex, `own_` (rooms with their own thread), `max_own_` (= max(2, hardware threads)).

- `Host()` builds the pool and starts the timer thread.
- `start(room)`: false once the server stops (`stopping_`), a room that opened after the others were told would end without its `stop`. Otherwise registers the room in `rooms_`, then under `mutex_`: erases finished `Own` entries (this joins their threads); if `room->rate >= kOwnThreadRate` and there are fewer than `max_own_` own threads, starts an own thread running `run_own`; otherwise puts the room in the queue due now and wakes the timer. Called by `open` and `start_remote`.
- `stop()`: from here on `start` refuses every room; returns the ones there are. Called by `stop_all`.
- `find(id)`: the room or null. Used everywhere.
- `of_game(game_id)`: rooms of one game (no caller found in this file; unclear if used elsewhere, it is a private-namespace class so probably unused).
- `remote(home*)`: counts unfinished remote rooms, of one home or (null) of all. Used by `start_remote` for the limits.
- `all()`: copy of every room pointer. Used by `collect_beats`, `take_bytes`, `running`, `stop_all`, `meter_memory`.
- `give_ticket(room, player)`: makes a 24-byte random token (`auth::random_token(24)`), erases the expired ones at the front of `given_` (no sweeper thread: old ones go when a new one is made), stores a ticket valid `kTicketLife`, returns the token. A player has one ticket for a room, a new one takes the place of the one before.
- `take_ticket(ticket)`: finds it, returns nothing if missing or expired, else erases it (one use) and returns it. This is the one-use guarantee. Tickets are per server, in memory: a restart loses them. Private `forget_ticket(ticket)` takes one out of `tickets_` and `ticket_of_`.
- `cheat(room, report)`: called by the job for each sync report. If the template has `kick_suspicion` and the report's suspicion reaches it, and `room_kick` works, it logs "kicked ..." and keeps a cheat report with `kicked = true`, and returns. Otherwise it keeps at most one cheat report per second per player for the panel and writes a log line for it. The line counts for the `kLogsInSecond` of the room (`log_lines`), the report doesn't; a room without a tick opens the window of a second here.
- `tell_unknown(room)`: a line in the log for each prefab a player made, or wanted to make, that the template says nothing about (`Sync::take_unknown`), once in the life of the room. It says whether players can't make it or only its speed is checked.
- `keep_cheat(room, report, kicked)`: builds a `logs::Line` whose message is a JSON text (room, player, object, kind, by, suspicion rounded to 2 decimals, kicked). A remote room puts it in `beat_cheats` (under the room mutex, up to `kMaxWaitingLogsOfGame`); a local room puts it in `cheats_` (under `log_mutex_`, with the same limits as `log`).
- `take_cheats()`, `take_logs()`: swap out the lists. Used by `flush_logs`.
- `log(room, failed, message)`: remote room: into `beat_logs`; local: into `logs_`. A room drops lines past `kMaxWaitingLogsOfGame` (1000) in `beat_logs`, a game has as many in `logs_` and all games together `kMaxWaitingLogs` (10000): one game can't push the lines of others out.
- `counts()`: copies the rooms under the lock, then counts rooms and players per game. Used by `counts_here`.
- private `struct Own { room, thread }`: a room and its dedicated `jthread`.
- private `ends_now(room)`: is there something the room ends for: it was closed, its lifetime is over, or the server takes a new release and the deadline passed or nobody is in the room.
- private `tells_slow(game)`: true once in `kTellSlowEvery` for all rooms of a game together; forgets the games it told longer ago.
- private declarations of `run_own`, `schedule`, `work_in_turn`, `work`, `step`, `finish`, defined below.

##### `host()`
Function-local static `Host`. Built on first use (the timer thread starts then).

##### `period_of(room)`
Time between two runs: `1 / rate` seconds; for a `quiet` room (no tick) at most `kQuietCheck` (250 ms), so a tickless room still hears its players often.

##### `Host::schedule(stop)`
The timer thread. Loops under `mutex_`: waits if the queue is empty; waits until the first due time (and wakes if an earlier one is inserted); when due, takes the room out. Finished rooms are dropped. Otherwise it submits `work_in_turn(room, lane)` to the pool, but only if `busy` was not already set (the room is not running); the "lane" is the game id for local rooms and `home <home> <game>` for remote rooms, whose group is the home (a lane has `kThreadsOfGame` threads at once, lanes take turns, and one home can't fill the queue with many games). If the pool refuses (queue full) `busy` is reset and that tick is skipped. Then it re-queues the room at `due + period`; if that is already in the past (server behind), at `now + period`. Late ticks are dropped, never replayed.

##### `Host::run_own(room, stop)`
The loop of a room with its own thread: sleeps until `kSpin` (300 microseconds) before the due time, then spin-waits with `yield()` for the rest (sleep alone wakes up to a millisecond late), runs `work` if not busy (its time isn't counted in `held_`, the thread is its own), advances `next` by the period, and does not catch up when late. Ends when stopped or `finished`.

##### `Host::step(room, tick)`
One Luau step is one database transaction. The `Tick.before_data` callback takes the thread's DB connection and opens the `Transaction` with `plugins::step_limits(phase)` (a statement takes one second at most, the wait for a row included; four in "leave" and "stop", which come once) and a `HeldChanges` (realtime changes are held back) only when the code first touches data. After `machine->step`, if the result was `Done` and a transaction exists it commits and releases the held changes; a `DatabaseError` turns the result into `Crashed` ("the database refused the changes"), with `waited_for_data` when the database was slow or away. A step that never reaches data doesn't notice that the database is away. Then:

- `crashed` = outcome is neither Done nor Failed. `late` = a "tick" phase that timed out or took longer than its budget.
- Counts usage: remote room into its `beat_*` counters; local room `usage::meter().add_tick(...)`. For "tick" phases also `metrics::tick` (with an empty game id for remote rooms, so only this server's graph counts it).
- Refreshes `room->memory` (machine + history + replica + world).
- Log rate limit: a window of one second; at most `kLogsInSecond` (20) lines per second per room. Code logs, a "fail: <code>" line, and the error line are all counted in this limit.
- Not crashed: `strikes = 0`. A step that was lost because the database or the home of the game was slow or away, or another run held the data (`waited_for_data`): logged, no strike, the room goes on. Crashed: `OutOfMemory` closes the room at once; others close it after `kMaxStrikes` in a row. The close sets `closing` and reason "error: <text>"; the real end is in the next `work`.

##### `Host::finish(room, reason, result)`
Ends a room. Sends `room.closed` (reason and result) to every player in the right format, schedules the session drops, does the last memory count, destroys the machine (`machine.reset()`), sets `finished`, erases it from `rooms_`, logs "closed: <reason>". For a remote room: builds an "end" JSON with id, reason, result, the leftover logs and cheats and the usage counters, and appends it to `ends[home]` (the home hears it with the next beat) and returns. For a local room: `UPDATE rooms SET open = false, closed_at = now(), close_reason, result, players = 0`; a failure is only printed to stderr. The result text is JSON the server made itself; it is read with `core::parse_json`.

##### `Host::work_in_turn(room, game)`
The job of the pool. Asks `held_` whether the rooms of the game still have time on the shared threads: `budget_ms` of thread time in a second, work and waits for the database together. Without time left this turn is skipped and the tick comes late; the log of the game says so (`tells_slow`). A room that had no turn for `kQuietTurn` (`last_turn`) has twice the line, so it goes before the busy ones, and one that starts or ends (`ends_now`) always gets its turn. Else it runs `work` and tells `held_` how long the thread was held.

##### `Host::work(room)`
The job of one step of a room. Wrapped in a CPU meter scope `usage::cpu::Scope(game_id)`, and in `try/catch`: any exception ends the room as "error: <what>".

1. First run: builds the `RoomWorld` from `world_shapes` (and adds its moving objects to sync as server objects), the `History` (with the rate), the `LoopMachine` from the bytecode. If the machine has an error: logs it, finishes the room with "error: ...", returns. Otherwise sets `quiet = !has("tick")`, sets memory, starts the meter, logs "opened", and runs the "start" step with `kStartBudget`.
2. Under the mutex: `take_inbox`; walk `connected`: a player whose channel expired, or who answered pings before but is silent for `kSilentFor` (10 s) ("lost"), gets removed with `gone`; lost players are collected in `silent` and their sessions dropped. Takes up to `kEventsInStep` (256) events from the queue. If someone is connected, resets `empty_since`.
3. Runs the events one by one (only if the code has that hook), each with `kEventBudget`, but stops after `kEventsTime` (20 ms) (the first one always runs). Events that did not fit go back to the front of the queue in order, and into its counts. This stops a flood from holding a pool thread.
4. If any join or leave ran and the room is local, updates `rooms.players` in the database. A database that fails here only gets a line in stderr, the next player that comes or goes writes the count again.
5. Decides if it must close, in this order: `closing` set (reason as set), lifetime reached ("lifetime"), empty too long ("empty"), server updating and the deadline passed or the room has been empty for the update's `empty_close` ("update"). If so: runs "stop" (budget `kStartBudget`) if the code has it, `finish`, returns.
6. Pings the players if `kPingEvery` has passed.
7. `history->begin(now)` starts a frame. If the code has "tick": computes the seconds since the last tick and runs it with a budget of half a tick period, at most `kMaxTickBudget` (50 ms). Without a tick, a room whose handlers wait for the home of the game (`LoopMachine::waiting`) gets a step "wait", so they go on when their answer is there.
8. `sync_step()` and `cheat()` for each report; `tell_unknown()`; `sync_state()`.
9. Recomputes `quiet`: a room without tick but with synced objects steps often (not quiet), else quiet.
10. `busy = false` at the end (also after `finish`).
All of it runs in the name of the game and its account (`core::crashes::Running`): the world of the room and its synced objects too, not only the code. A room of a game whose code rests on this server ends at its start, before its world is made, and says why in the log.

#### Anonymous namespace, part 1 (end)

##### `compiled(database, template_id, version)`
Returns the compiled Luau bytecode of one version of a template (null on failure) through `plugins::compiled` under the key `room <template> <version>`; `room_template_versions.source` is only read when the cache of the server doesn't have it. The key includes the version, so republishing never serves old code. Null means: no such version or it does not compile.

##### `socket_target(socket_game)`
Splits `room:<room>:<player>` into (room, player); nothing if the prefix or the second colon is missing.

##### `server_in(database, region)`
The node name that opens rooms in a region now: this server if `region` is this server's region and it is not updating; otherwise `network::pick(database, region)` (a healthy member of the region).

##### `place(database, regions, region)`
Chooses where the room runs: returns (node, region) or an error code. Tries the wanted region. If that has no server, it checks whether the region is only "updating" (it has healthy servers but none open); if not, error `region_unavailable` (players wait like before). If updating, it tries the other regions the game picked (never one it did not pick); if none works, `region_updating`.

#### Public functions of `ansekai::rooms` (control)

##### `regions_of(database, game_id)`
Returns the regions where a game opens rooms: the list the game picked (`games.room_regions`) cut to what the owner's plan allows (`plan.max_room_regions`), unless the account has "extra regions" for this game (then all). A plan that went down keeps the first regions. If the list is empty, the region of this server. Returns empty if the game does not exist. Callers: `open`, matching, routes. Note: `*find_plan(...)` is dereferenced without a check (a user with an unknown plan name would crash; unclear if that can happen).

##### `extra_regions(database, game_id)`
True when the owner's `rules_of(...).extra_regions` contains this game (a Solo game that opens rooms in every region and pays from the balance). Used by `open` for the room limit, and by routes.

##### `struct Placed`, `class Place`, `take_place(database, game_id, max_rooms)` (private)
`take_place` gives the id of a new room when the game has a place for it, an empty text when it has none. The home of a game opens all of its rooms, so this process counts them: a lock in the database would last as long as the plugin that opens the room runs. One of 64 mutexes, picked by the game, lets one open of a game count at a time. It counts the open rows of `rooms` plus the places given whose row this connection doesn't see yet (`Placed`: the id and until when, `kPlaceHeld` at most), because a plugin commits its row only at the end of its run. Then it remembers the new id, which PostgreSQL makes. A `Place` gives the place back when it goes: with the opening, so a run that is undone frees its places at once. Caller: `open`.

##### `struct Opening`, `struct Batch`, `t_batch`, `opening_here(room_id, game_id)` (private)
An `Opening` is a room on its way: its ids and template name, its `Place`, an `OnItsWay` (its id is in `starting` while that lives: from before the record of the room until its start is over, it was closed again, or the run that opened it is undone), then either the `Room` that starts here or the `node` with the `spec` it gets and the `patience` for its answer. `closed` says that the code which opened it closed it again. A `Batch` holds the openings of one run of code whose transaction isn't saved yet, and when that run ends (`give_up`). `t_batch` is the one of this thread, a weak pointer: the functions queued in `HeldChanges` hold the batch, so a run that is undone takes its rooms along. `opening_here` finds one of them, `add_player` and `close` ask it first.

##### `close_record(database, id, reason, result)` (private)
Closes the record of a room that didn't start. A room whose server told of it meanwhile (a beat after its creation) runs after all, only the answer to its start got lost: its record stays and the function gives false.

##### `start_opening(opening)`, `start_saved(opening, possible)` (private)
`start_opening` starts the room here (`host().start`, `region_updating` when the server stops) or sends the spec to `/api/network/rooms/start`, and returns the error text of the other server or `region_unavailable`. It tells `homes::asked` and `network::set_quiet` whether an answer came, and doesn't ask a server that is quiet. A start with a world that arrived and got no answer in its minute is told only for its game. `start_saved` does it for a room whose code has its id already: one that doesn't start has its record closed at once and a line in the logs of the game. If the room started there after all, its next beat hears that it is closed.

##### `starters()`, `start_batch(batch)`, `wait_for_batch(batch)`, `wait_for_start(room_id, until)` (private)
`start_batch` runs after the commit. A room the code closed again doesn't start, one of this server starts at once, and each of the others goes to `starters()`, a pool of `kStarters` (24) threads with 6 at once for one server (`kStartersOfNode`) and 3 of these for one game (`kStartersOfGame`). Starts with a world go to a pool of their own (`kWorldStarters` 12, 3 for one server, 1 for one game): they may take a minute. `wait_for_batch` runs after everything else of the commit: who hears the id of a room from the run finds the room running. It waits for all rooms of the batch together, `kStartWait` (2 s) at most and not longer than the run may take. A server it waited for in vain is in `slow_until` for `kSlowFor` (10 s), the runs of that game after it don't wait for it. Only a start that ran for most of that time says so, a room behind many others of its run doesn't. `wait_for_start` waits for one room, `wait_for_room` longer while it stands in line (`kLineWait`, 6 s). `starting` holds for each room since when its start runs, and the close somebody asked for meanwhile; `start_is_over` takes it out and carries that out for a room of this server.

##### `is_on_its_way(room_id, game_id)`, `wait_for_room(room_id, in_line)`, `class Seat` (private)
Is a room worth waiting for, for `join` and `add_player`: a player of a match sees the record of the room before the room runs. Not for an id that isn't on its way, for a room this very run opened (`opening_here`), and for one whose record isn't saved yet: a run that heard of it may hold rows the other run needs. `wait_for_room` waits `kStartWait` (2 s) from when the start runs, and `in_line` while it stands in line: `kLineWait` (6 s) for a join, no more than a start for code. Everybody who joins waits `kShortWait` (200 ms), a longer wait takes a `Seat`: there are `kSeats` (4), half of the threads of the requests, and `kSeatsOfGame` (2) for one game. Without one `join` gives `busy`, and the route answers 503 with `Retry-After: 2`.

##### `ask_to_close(node, game_id, room_id, reason)` (private)
Tells a server now that a room of it is to end, on a pool (`kClosers` 4, 2 for one server, 1 for one game there). Nobody waits for it. A server that didn't answer the last close or add of this game (`Unanswered`) isn't asked: the request is in the record and the next beat carries it.

##### `class Unanswered` (private)
Servers that didn't answer a close or an add of a game, and until when the game leaves them alone (`kLeaveAlone`, 10 s), by server and game. It is apart from `homes::may_ask`: what one game hears nothing of doesn't make the server count as silent for the others.

##### `open(database, game_id, template_name, options)`
Opens a room and returns its id or an error code (string). Steps:

1. Read the template by name, with the owner's plan and what a game jam adds to it ([`jams::lifted`](../backend-jams/part-1.md#liftedplan-extra)), the connection settings, the world hash of the live version, `kick_suspicion`, `interest_radius` and `sync_objects`. Errors: `template_not_found`, `template_not_published` (no live version).
2. Region: `options.region` or the first of `regions_of`; if not among them: `region_not_allowed`.
3. Open-room limit: `plan.max_rooms`, times the number of regions for a game with extra regions. Counts rows `open` in `rooms` for the game. Error `too_many_rooms`. Asked here so that nothing slow starts for a room that has no place, and again in step 9.
4. Lifetime: `options.lifetime_seconds` or the template's; must be 10..`kMaxLifetimeSeconds` (24 h), else `invalid_lifetime`.
5. The ids in `options.players` go through `db::id` first, the room knows its players by them. Every one must exist in the game's `players`: else `player_not_found`.
6. `place(...)`; errors pass through. A server elsewhere that didn't answer the last start (`network::is_quiet`) gives `region_unavailable` at once.
7. If this server runs it: compile through `compiled` (null gives `template_not_published`); load the world with `worlds::shared(game, hash)` (failure gives `world_unavailable`, also when the worlds of the open rooms of the game take 256 MB on this server; the reason is in the log).
8. Rate = min(template rate, `plan.max_room_tick_rate`).
9. `take_place(...)` counts again and gives the id (none: `too_many_rooms`), so many opens at once can't go over the plan. In one transaction: INSERT the room row with that id and `closes_at = now() + lifetime`, and the invited players into `room_players`, so the players of a match find their room at the same moment.
10. Look up the plugin access of the game (`players::find_access_by_id(..., "plugins")`); none closes the record again and gives `template_not_found`.
11. Fill an `Opening`. Another node: read the source and put a spec JSON together (id, game, account, template, source, region, tickRate, maxPlayers, emptyClose, lifetime, data, players, `budgetMs` (`plan.room_budget_ms`), connection, `syncObjects`, and optionally world hash, kickSuspicion, interestRadius), with a timeout of 10 s (60 s with a world, because the other server fetches and builds it). The bytecode never travels; the other server compiles the source itself. Local: build the `Room` and fill it (including `sync.set_interest`, `sync.set_prefabs` and `budget_ms` of the plan).
12. Code of the game opens it inside of its transaction (`transaction_depth` and `realtime::holding`): the room goes into the `Batch` of the run and the id goes back now. After the commit `start_batch` starts all rooms of the batch (through `realtime::after_commit`), and `wait_for_batch` waits a moment for the ones elsewhere (through `realtime::after_told`). Until then nobody but this connection sees its record: the node of the room would find no world and no data, its first beat would close it, and a run that is undone would leave a room behind. The room finds what the run wrote.
13. Anybody else: `start_opening` now; on failure the record closes with "the server of the region refused it" (or "the server stopped") and the error goes back.

Side effects: database writes; maybe a network call. Callers: `routes.cpp` (panel and client), `matching.cpp`, Luau `rooms.create` in `vm.cpp`.

##### `start_remote(spec, home)`
The other side of `open`, run on the server that gets the room. Limits first: `server_full` if this home already has `kMaxRemoteRoomsOfHome` rooms here or all homes have `kMaxRemoteRooms`. Then compiles the source through `plugins::compiled` (key `source <SHA-256 of the source>`), error `template_not_published` if it does not compile. Builds the `Room` with every field read defensively from the JSON (rate clamped 1..128, players 1..1000, lifetime 10..24 h, `budgetMs` 100..`kMostBudget` and `kRemoteBudget` when the home doesn't say it, defaults for the connection). Sets `remote_room = true` and `home`. `kickSuspicion` is accepted only between 0 and 1 (exclusive), `interestRadius` between 1 and 10000, `syncObjects` goes through `read_prefabs`. Validates: id and game must be UUIDs and the room id must not already exist here, else `invalid_request`. The world hash must be 64 hex characters (else `invalid_request`); the world is fetched from the home by `network::fetch_world` only if not already cached (failure gives `world_unavailable`). It builds a small `access` (game, module "plugins", connection fields) because every data call goes to the home. Adds `emptyClose` and the allowed players, then `host().start`. Caller: `network.cpp` handler of `/api/network/rooms/start`. Note: the id and the game id are checked only after other work (compile, etc.); the check of an existing room is not atomic with `start`, so two simultaneous starts with one id are possible in theory.
`account` in the spec is whose game it is, for the record of deaths (`core::crashes`) only; a home of before this doesn't send it, then a death blames the game alone. Both are read first: a source of a game that rests here isn't compiled, the home hears `template_not_published`.

##### `shapes_for(game_id, account, hash, fetch)` (private)
`worlds::shared` in the name of the game, for `open` and `start_remote`. A game whose code rests on this server gets no level built, the room answers `world_unavailable`.

##### `close_here(room_id, reason)`
If the room runs here, calls `close(room->game_id, room_id, reason)`. Called by the network handlers when a home asks.

##### `homed_by(room_id, home)`
True if the room runs here, is remote and its home is that name. The network handlers use it so only the home of a room may let players in or close it.

##### `collect_beats(busy)`
For every unfinished remote room whose home isn't in `busy`: does the memory count and `tell_waits`, and builds an entry with the id, player count, the usage counters (read and zeroed with `exchange(0)`), logs and cheats (moved out under the room mutex). Entries go to `beats[home]["rooms"]`. Then moves the `ends` of the same homes into `beats[home]["ended"]`. Returns the map home name to beat JSON. Caller: `network.cpp` (the beat sender).

##### `return_beat(home, beat)`
When a beat could not be delivered: adds the usage numbers back to the rooms still open here, and puts the "ended" entries back in `ends`. The logs of a lost beat are dropped on purpose (they "are a help and can go").

##### `add_player(database, game_id, room_id, player_id)`
A room the same code opened in its transaction (`opening_here`) takes the player before it starts, false when the code closed it again. Otherwise it lets a player into an open room's list. A start that is on its way is waited for (`is_on_its_way`). If the room does not run here, it looks up `rooms.node`; if open there, asks that node (`/api/network/rooms/add`) and on success records the player in `room_players` (upsert). If it runs here: wrong game or finished gives false; for a local room the row is upserted; then under the mutex the player is added to `allowed` only if `allowed` is not empty (a room open to everyone stays open). Returns true/false. Callers: Luau (`vm.cpp`) and the network handler.

##### `close(game_id, room_id, reason, result)`
Asks a room to end. One the same code opened in its transaction (`opening_here`) closes its record at once and never starts. Not here: it sets `rooms.close_request` for a room of this game that is open and on another node, calls that node's `/api/network/rooms/close` (a failed call is ignored; the next beat carries the request), returns false if no such row. Here: wrong game gives false; else under the mutex sets `closing` with the reason and result (once; a second call returns true without changing). The actual end happens in the room's next `work`. Callers: routes, `close_here`, `stop_game`, Luau.

##### `open_rooms(game_id)`
Lists the open rooms of a game from the database, with live player counts for rooms here and the last recorded count for others. Returns `Summary` items. Used by `stop_game` and Luau `rooms.list`.

##### `take_bytes()`
Reads and zeroes every room's byte counters; returns totals plus per game (local rooms only; remote rooms tell their home through the beat). Caller: `metrics.cpp`.

##### `counts_here()`
`host().counts()`: rooms and players by game on this server (remote rooms included, by game id). Caller: `metrics.cpp`.

##### `stop_game(game_id)`
Closes every open room of a game with reason "the game is stopped". Caller: `loops::stop_game`.

##### `forget_lost(database)`
At startup: marks as closed the records of rooms that were open on this node when it stopped (reason "the server stopped"). Runs before the first port opens, so a room that opens now is never one of them. Caller: `main.cpp`.

##### `running()`
Number of rooms in memory here. Used for the "updating" state.

##### `stop_all(at_most)`
For shutdown: calls `Host::stop`, so no room starts anymore (`open` and `start_remote` give `region_updating`, a player who waits for a match stays in line), sets `closing` with reason "the server stopped" on every room there is, then sleeps in 20 ms steps until all rooms are gone or `at_most` passes, and prints how many ended. The rooms end on their own threads (running "stop" with the usual budget).

##### `join(game_id, room_id, player_id)`
Gives a player a socket ticket. A start that is on its way is waited for (`is_on_its_way`). Not here: looks at the database; if the room is on another node asks it (`/api/network/rooms/join`) and returns that node's ticket, the node's address and its WebTransport info (if that call fails it returns the other node's `error` text, or `room_unavailable` when there is none); if the row says it is on this node but it is not in memory: `room_not_found`. Here: checks game, finished, closing (`room_not_found`), `allowed` (`not_invited`) size (`room_full`, a player already connected may reconnect) and a kick in the last `kKickedFor` (`kicked`; one that is longer ago is forgotten, the player may come back). The ticket comes from `give_ticket` and the WebTransport info from `webtransport::info()`. Note: the check is not a reservation; two players can pass at the same time and hello counts again.

##### `describe(game_id, room_id)`
JSON text for a client: id, template, region, tick rate, players, max players, `closesIn` seconds, `url` (empty for this server, else the address of the node), `connection` settings (with defaults when the template row is gone). Empty when the room is not open.

##### `socket_accept(request, socket_game)`
Called for the upgrade of a WebSocket (and by the WebTransport server for the CONNECT). Takes the `ticket` query value; invalid gives 401 `invalid_ticket`; room missing or finished gives 404. Success sets `socket_game` to `room:<room>:<player>` and returns `status = 0` (meaning "accept"). The ticket is used up.

#### Anonymous namespace, part 2 (message handling)

##### `text_field(body, name)`
The string value of a field, or an empty string if missing or not a string (the comment says `json::value` would throw on another type and that would end the server).

##### `guarded(socket_game, size, run)`
Template that runs a message handler inside `try/catch` so a throwing message loses only its own answer. After it, counts bytes (the incoming `size` and the reply size) on the room. Returns the reply.

##### `read_move(reader, move)`
Reads the binary body of a move: varints object, epoch, seq; f64 time; then 10 f32 (position 3, rotation 4, velocity 3). Returns false for short data, ids above 32 bits, non-finite numbers, or any component with magnitude above 100000. (There is a stray comment above it about "what a player says to its room"; it belongs to `answer`.)

##### `take_move(socket_game, move)`
The slow path for a move (when it came through the pool): finds the room, under the mutex checks the player is connected and not kicked, stamps `came`, and gives it to `sync.move`.

##### `answer(socket_game, channel, type, data, binary, datagrams)`
The main handler of what a player says. Returns `{status, body}` JSON. Steps: room not found or finished: 404 `room_not_found`. Under the mutex: kicked: 403 `kicked`. Then by `type`:

- `hello`: 409 `room_full` when the room filled since the ticket was given (a player already connected may reconnect). Else puts the channel in `connected`, calls `greet`, resets the seat (format, `acked = 0`, fresh viewer, `viewer.reliable = !datagrams`), forgets the old pong time, queues a "join" with `tell` only if this is a new player (not a reconnect), marks the player in `sync_greet` so it gets every object, and returns 200 with the room id and the list of connected players.
- Before hello, anything else gives 409 `say_hello_first`.
- `ack`: raises `acked` from `data.seq` (unsigned). 200.
- `pong`: `take_pong(player, data.time, now)`. 200.
- `message`: data must exist, be `data::storable` and not bigger than `data::kMaxValueSize`; else 400 `invalid_message`. When `takes_message` says no: 429 `room_busy`. Else `add_message` and 202.
- `leave`: `gone(player)`; 200. When the player is in the room with another connection by now, a leave that was held up changes nothing. (It does not add to `kicked`.)
- `sync.spawn`: only for binary seats (400 `sync_needs_binary`); calls `sync.spawn(player, data, now)`; returns the object id or the error text from sync.
- `sync.list`: every object visible to this player (`sync.everything(player)`), for a client that saw an unknown object in a snapshot (a UDP event may be lost, a call is retried).
- `sync.despawn`: needs an integer `object` >= 0 (clamped to 32 bits); 200 if `sync.despawn` accepted it else 404 `object_not_found`.
- anything else: 404 `unknown_type`.

##### `binary_answer(socket_game, channel, message, datagrams)`
Decodes a binary packet. First byte is the kind. `kCall`: varint id, type text, JSON data; runs `answer` and writes `kReply` (id, status varint, body JSON). Others get no reply: `kInput` runs `answer(..., "message")`; `kMove` runs `read_move` + `take_move`; `kAck` and `kPong` run `answer` with built data. Bad or short packets return an empty string.

#### Public socket functions

##### `socket_message(socket_game, channel, message, binary)`
Pool path for WebSocket messages. Binary goes to `binary_answer`. Text: parses JSON; `id` (any), `type` (string), `data`; replies `{"id": id, "reply": {status, body}}`. A non-object body gives type "" and so 404 `unknown_type`. Wrapped in `guarded`. Caller: `main.cpp` (when the socket game starts with `room:`).

##### `socket_accept_quick(request, socket_game)`
Network-thread version of the upgrade: nothing (so the normal path runs) when there is no `ticket` query value; otherwise the same as `socket_accept`. In `main.cpp` the generic player accept is used when the ticket is empty, so this one is about speed.

##### `socket_quick(socket_game, message, binary)`
Network-thread fast path (no thread pool) for inputs, acks, pongs and moves. Return values: nothing (`nullopt`) means "this needs the pool" (a hello, a call, a leave, any other type, a player that did not greet or was kicked, a bad packet); an empty string means "handled, no answer"; a text means "send this reply". It builds a `Note`: binary reads the kind (input, move, ack, pong; stamps `came` for moves and pongs); text accepts only types message, ack, pong, and a text message must have `data`. For a message it checks the JSON is valid, `storable` and within `kMaxValueSize` (400 `invalid_message` if not). Then finds the room (404 `room_not_found`), and under `inbox_mutex`: refuses if the player is not in `greeted` (back to the pool), refuses with 429 `room_busy` when `kNotesOfPlayer` notes or `kInboxOfPlayer` bytes of this player wait or the inbox has `kMaxNotes`, else pushes the note and counts it in `inbox_of`. Counts received bytes. A text note with an id gets an immediate reply (202 for a message, 200 for others). The room takes the note at its next step.

##### `socket_refusal(message, binary)`
When the server has no room to queue a message, answers `busy` (status 503) to a call that has an id (binary: a `kCall` packet gets a `kReply` with 503; text: any object with an `id`). Everything else gets an empty string.

##### `session_message(socket_game, channel, message)`
WebTransport path: always binary, with `datagrams = true` (so `viewer.reliable = false`). Wrapped in `guarded`. Caller: `run_call` in `webtransport/server.cpp`, on its thread pool; what `socket_quick` takes goes there first, on the loop thread.

##### `link_message(socket_game, channel, message)`
TCP/UDP path. A first byte of 0x80 or more means the binary format; otherwise JSON shaped like a module call: `{"method": <type>, "params": {"data": ...}}` (the method is the type), and the reply is the `{status, body}` JSON. Wrapped in `guarded`.

##### `link_turn(message)`
How a message of a link stands in line (`link::Turn`), by its first byte: a move, an ack and a pong pass everything, an input follows the calls before it that are here, everything else is ordered. In JSON an `ack` or a `pong` near the start of the text follows, and an input looks like a call and waits like one; a wrong guess only changes how long the message waits.

##### `link_quick(socket_game, message)`
`socket_quick` for a move, an ack or a pong of a link, nothing for any other. An input takes longer to read and stays in line with the calls, so it goes over the pool. It runs on the one thread of the link server, so it catches what `socket_quick` throws, logs it and answers with an empty text.

##### `link_refusal(message)`
Busy (503) for a message of a link over TCP that finds no room: `socket_refusal` for the binary format, `{status, body}` in JSON. Modules use it too.

##### `game_of_socket(socket_game)`
Takes the room out of `room:<room>:<player>` (`socket_target`) and returns the `game_id` of that room; an id that is no socket of a room comes back as it is, and a room that is gone gives its own id. The calls of all players of a room stand in line as the game of the room with it. Callers: `Sockets::counts_for` of the HTTP server (`main.cpp`) and the room sessions of `webtransport/server.cpp`.

##### `socket_closed(socket_game)`
True when the socket must close: the room is gone or finished, or the player is kicked and hasn't come back (`out`, under `inbox_mutex`: the network threads ask this for every socket and don't wait for a step). (For a malformed `socket_game` it also returns true.) Caller: `main.cpp` and the WebTransport server, which poll it.

##### `meter_memory()`
Does `meter_room` for every room. Called by the ticker in `main.cpp`.

##### `flush_logs(database)`
Runs `run_drops`, then writes the waiting room logs with `logs::write(database, "room", lines)` and the waiting cheat reports with `logs::write(database, "cheat", ...)`. Called by the ticker (and once at shutdown in `main.cpp`).

##### `open_link(config, request)`
`POST /api/rooms/link`: a ticket for a TCP or UDP client. Needs TLS unless `config.insecure_link` (403 `tls_required`, checked before the ticket is used so a client may retry). Reads `ticket` from the JSON body, takes it (401 `invalid_ticket` if bad or if no session table), room missing 404, room whose mode is websocket or webtransport 409 `room_wants_websocket`. Then copies the room's `access` with the room's connection settings and calls `players::link_session(...)` with `socket_key`, which does the key exchange and makes the session.

##### `watch_sessions(table)`
Stores the session table pointer. Called when routes are added (`routes.cpp`).

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kThreads` | 8 | Pool threads for rooms (own threads, apart from the API) |
| `kThreadsOfGame` | 4 | Of them, the most one game has at once |
| `kQueue` | 4096 | Pool queue size; one game may use a quarter, the games of one home half |
| `kMaxRemoteRooms` | 10000 | Rooms this server runs for other homes, all together |
| `kMaxRemoteRoomsOfHome` | 5000 | Same, for one home |
| `kMaxEvents` / `kMaxMessageBytes` | 1024 / 8 MiB | Messages waiting in a room; above this they are dropped / refused with `room_busy` |
| `kLeastMessages` | 16 | Messages of one player at least, else its share of `kMaxEvents` |
| `kNotesOfPlayer` / `kInboxOfPlayer` | 512 / 512 KiB | Notes of one player in the inbox of the quick path, the bytes of its inputs; above this `room_busy` |
| `kMaxNotes` | 65536 | Notes of all players in it |
| `kKickedFor` | 3 s | Before a kicked player may join again |
| `kEventsInStep` | 256 | Events taken before one tick |
| `kEventsTime` | 20 ms | Event running stops after this time per step |
| `kMaxStrikes` | 5 | Crashes in a row, or late steps of its world, before the room ends |
| `kMaxTickBudget` | 50000 us | Upper bound of a tick budget (budget = half a tick period, at most this) |
| `kEventBudget` | 20000 us | Budget of a join / leave / message step |
| `kStartBudget` | 100000 us | Budget of the start and stop steps |
| `kQuietCheck` | 250 ms | Longest wait of a room without tick |
| `kTicketLife` | 60 s | Life of a socket ticket (one use) |
| `kMaxWaitingLogs` / `kMaxWaitingLogsOfGame` | 10000 / 1000 | Waiting log lines (and cheat lines) per list, of all games and of one |
| `kLogsInSecond` | 20 | Log lines per room per second |
| `kOwnThreadRate` | 128 | A room with this rate or higher may get its own thread |
| `max_own_` | max(2, hardware threads) | Most own threads |
| `kSpin` | 300 us | Spin-wait at the end of an own-thread wait |
| `kPingEvery` | 1 s | Room sends pings this often |
| `kSyncFullEvery` | 1 s | Full snapshot of every synced object |
| `kPingsKept` | 4 | Sent pings remembered for matching pongs |
| `kSilentFor` | 10 s | A player that answered pings then stayed silent this long loses its seat |
| `kMaxPing` | 5.0 s | A pong later than this is ignored |
| `kPingSmoothing` | 0.2 | Weight of a new ping sample |
| `room_budget_ms` (plan) | 500 / 2000 / 4000 ms | Time of the shared threads the rooms of a game have in a second on a server |
| `kRemoteBudget` | 2000 ms | The same for a remote room whose home doesn't say it |
| `kMostBudget` | 4000 ms | The most a home can ask for, all threads of a game |
| `kQuietTurn` | 1 s | Without a turn this long a room has twice the line |
| `kTellSlowEvery` | 1 min | How often the log says that a game takes more |
| drop delay | 1 s | A TCP/UDP session is removed one second after the room tells its player goodbye |
| `kTickRates` (header) | 1,2,4,8,16,32,64,128 | Allowed tick rates (the plan lowers the maximum) |
| `kMaxPlayers` (header) | 1000 | Most players of a room |
| `kPlaceHeld` | 90 s | A new room keeps its place while its row waits for the commit of who opened it, a room elsewhere may take a minute to start |
| `kStarters` / `kStartersOfNode` / `kStartersOfGame` | 24 / 6 / 3 | Starts of rooms on other servers that code opened, at once, of them on one server, and of these for one game |
| `kWorldStarters` / `kWorldStartersOfNode` | 12 / 3 | The same for rooms with a world, one for each game on a server |
| `kStartWait` | 2 s | A run that opened rooms elsewhere waits this long for all of them, and so does who joins one that starts |
| `kSlowFor` | 10 s | The runs of a game after one that waited in vain don't wait for that server |
| `kMaxLifetimeSeconds` (header) | 86400 | Longest room life; the shortest is 10 s |
| `kDefaultLifetimeSeconds` (header) | 3600 | Default life of a remote room if the spec has none |
| `kSocketPrefix` (header) | `room:` | Prefix of the socket game of a room |
| move number limit | 1e5 | Largest absolute value of a move component |
| 429 / 503 / 409 / 403 | | `room_busy` / `busy` / `say_hello_first` or `room_wants_websocket` / `kicked` or `tls_required` |

## Things that bite

- **Locks.** `Room::mutex` guards most of the state. `inbox_mutex` guards only `inbox`, `inbox_of`, `greeted` and `out`. `rooms_mutex_`, `tickets_mutex_` and `mutex_` of the host are never held together or with a lock of a room. Sending to a channel is done after releasing the room lock (collect first, send later); keep it so. `take_inbox` and `take_pong` need the caller to hold `mutex` (no check). `greet` takes `inbox_mutex` while the caller may hold `mutex`: always take them in that order (mutex then inbox_mutex), never the reverse.
- **`busy` means one job at a time.** `work` assumes only one thread touches the "job-only" members (`machine`, `world`, `history`, `replica`). Do not touch them from other threads. `quiet` is atomic only because the scheduler reads it.
- **Member order in `Room`.** `world` is declared before `machine` so the machine (which uses the world) is destroyed first.
- **Late ticks are dropped.** There is no catch-up in `schedule` or `run_own`. A slow room loses ticks, and so do the other rooms of its game when they together take more than `budget_ms`.
- **A step is one transaction.** Data changes of Luau only become visible (and realtime changes only go out) at the commit after the step.
- **Kicked players.** `answer` returns 403 `kicked` until `join` gives the player a new ticket, `kKickedFor` after the kick at the soonest. `kicked` (under the mutex) and `out` (under `inbox_mutex`) say the same thing to different threads: change both.
- **Close is two steps.** `close`, `room_close`, a crash or `stop_all` only set `closing`; the room really ends in its next `work`. A room that never runs again (for example the pool refuses jobs) never ends.
- **Tickets live in memory of one server.** Join on a remote node gives a ticket from that node; the ticket is useless on another.
- **Remote rooms never send data to the home directly.** Usage, logs and ends travel in beats. If `return_beat` is not called after a failed send, usage and ends are lost.
- **The `open` ordering.** The `rooms` row is inserted before the access lookup and before the remote call; each failure after that needs its own cleanup (the remote failure has one; the access failure has none).
- **Rooms take their place in this process.** `take_place` counts for the whole game only because the home opens all of its rooms. A new road that opens rooms must go through `open`.
- **Binary vs text.** Sync only works for players who said hello in binary. `room_send` in binary form parses the text as JSON.
- **JSON safety.** Always use `text_field` or `is_string()` checks for player-supplied JSON; `json::value` and `get<std::string>` on a wrong type throw. The handlers are also wrapped in `guarded`.
- **Quick path rules.** `socket_quick` must stay cheap (it runs on the network thread) and must return `nullopt` for anything that needs a lock-heavy decision, so the pool answers (hello, kicked players, calls).
- **Stray comments.** The comment above `take_inbox` about pongs and the one above `read_move` about hello/message/leave are leftovers of moved code.

## How to change it

1. **Add a new thing a player can say (a new `type` of `answer`).** Add an `if (type == "...")` branch in `answer` (after the `connected` check, under the room mutex, return `status(code, body)`). It is automatically available over WebSocket text, TCP/UDP text (as the `method`) and binary calls (`kCall`). If it must be fast and needs no answer, also add a kind in `binary_answer` and in `socket_quick` (add a new `Note` type, handle it in `take_inbox`). Add the packet kind to the `replica` constants (see part for `plugins/replica`).
2. **Add a new room setting from the template (like `kick_suspicion`).** Add the column to the `SELECT` in `open` and the field in `Room`; set it in the local branch of `open`; add it to the `spec` JSON; read it (with type and range checks) in `start_remote`. Also edit the template routes in `routes.cpp` (another part) and write a migration.
3. **Add a new thing the home must learn from a remote room.** Add an atomic counter to `Room` (`beat_...`), count it in `Host::step` (or where it happens), add it to `use_of`, which `collect_beats`, `Host::finish` (`tell_use`) and `return_beat` (`keep_use`) go through, then add its name to `fresh_use` and read it in `network.cpp` on the home side.
4. **Change a limit.** Edit the `constexpr` at the top; `kTickRates`, `kMaxPlayers` and the lifetime limits are in `rooms.hpp`. Keep `kMaxTickBudget`, `kEventBudget` in line with `kEventsTime` (20 ms of events must not starve the tick).
5. **Add a new reason to close a room.** Add a branch in the "decide if the room must close" block of `Host::work` (set `reason`; the result is "null" by default). `finish` writes it to the record and sends it to players as `room.closed`.
