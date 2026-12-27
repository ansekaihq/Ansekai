# ARCHITECTURE of `rooms`

Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md). Reading guide: [guide/en/backend-rooms/README.md](../../../guide/en/backend-rooms/README.md), with [part 1](../../../guide/en/backend-rooms/part-1.md), [part 2](../../../guide/en/backend-rooms/part-2.md), [part 3](../../../guide/en/backend-rooms/part-3.md) and [part 4](../../../guide/en/backend-rooms/part-4.md).

Files: `src/rooms/{matching,network,remote_data,rooms,routes,sync,watch}.cpp` and `include/ansekai/rooms/{matching,network,remote_data,rooms,sync,watch}.hpp`. Namespace `ansekai::rooms`, with sub namespaces `matching`, `network`, `remote_data`, `watch`.

Words: **Ansekai** is the game backend. **Tsunagi** is the io_uring network engine under the HTTP server. **Kura** is the object store (not used directly here). A **room** is one live match, made from a **template** (Luau code, tick rate, limits). **Kumi** is the visual/Luau scripting layer. A **plugin** is game-owner Luau code, a **loop** is plugin code on a timer. **main** is the central server, a **node** any other server, both are **members**. The **home** of a game is the member that owns its database data. A **region** is where a room runs. A **world** is a level file used for physics checks. **Sync** is object sync with anti-cheat. A **link** is a TCP/UDP session of a game client. A **Self packet** is not used in this module.

## 1. The parts and how they talk

```
                    HTTP / sockets (main.cpp hooks)
                              |
        +---------------------+----------------------+
        |                                            |
   routes.cpp                                  rooms.cpp  (Room, Host, tickets, socket_*)
   panel_* (owner)  --open/close/describe-->     |  |  \
   client_call (player) --join/match-->          |  |   \--- sync.cpp (class Sync, inside each Room)
        |                                        |  |
        v                                        |  +-- plugins (Luau VM, RoomLink, replica, physics)
   matching.cpp <--- enter/leave/waiting         |
        |  run (250 ms, from network::run)       |
        +----------> rooms::open ----------------+
                                                 |
                      network.cpp  <-------------+   (place a room, beats, world pieces)
                      call / caller / pick / handlers
                          |        ^
        signed HTTP/peer  |        |  /api/network/...  from other members
                          v        |
                  remote_data.cpp  (room server side: copies, leases, batches)
                  watch.cpp        (home side: push of changes)
```

- `rooms.cpp` is the centre. Everyone else is a helper or an edge.
- `routes.cpp` never runs a room. It validates, reads and writes the database and calls `rooms::open`, `join`, `close`, `describe` and `matching::*`.
- `matching.cpp` knows only players and lines. It calls `rooms::open` without its lock, on threads of its own.
- `network.cpp` owns the thread loop `network::run` (matching, lost-room check), the beat thread beside it and all member-to-member handlers.
- `remote_data.cpp` is used only by a room server for a remote room. `watch.cpp` is used only by the home.
- `sync.cpp` has no knowledge of the rest. `rooms.cpp` drives it.

## 2. Main data flows

Open a room and play:

```
route / Luau / matching -> rooms::open(database, game, template, options)
   read template + plan, check region, limits
   place(): this member, or network::pick(region)
   take_place(): count the open rooms again, give the id
   INSERT INTO rooms (the record, in the home database)
   remote?  network::call(member, /api/network/rooms/start, spec) -> start_remote -> Host::start
   local?   build Room -> Host::start
player: rooms::join -> ticket (60 s, one use, in memory of the room's server)
   WebSocket ?ticket= -> socket_accept     (WebTransport: same, at CONNECT)
   TCP/UDP: POST /api/rooms/link -> open_link
   "hello" -> answer(): connected, "join" event queued
Host timer -> pool job work_in_turn (time left for the game?) or own thread for fast rooms -> work(room)
   inbox -> events -> join/message/leave steps -> tick -> sync step -> state delta to players
```

Remote room and its beat:

```
room server: step counts beat_* and beat_logs
every 1 s:   beat thread -> collect_beats -> each home on a thread of its own: send_beat -> POST /api/network/rooms/beat
home:        home_beat: UPDATE rooms (beat_at, players), meters usage (clamped), logs, ended rooms
             answer {"close":[...]} -> room server close_here
every 5 s:   home closes node rooms with no beat for 30 s ("lost"), 90 s for one that never sent a beat; only after it listened 30 s itself
call fails:  return_beat puts the numbers back; every beat also says what the room used in all ("total"), so a home that had the lost one counts it once
```

Remote data (a Luau call in a remote room):

```
ansekai.data.get(...) -> Room::call_home -> remote_data::call
   held data / fresh copy ? answer now
   write: answer now, queue it in game.waiting, merge sets
   read or data without lease: in line for the next trip, no thread waits for it (10 s at most)
trip -> network::call(home, /api/network/rooms/batch) with its number and the number of each write
home_batch: one trip of a member and game after the other, late ones do nothing; changes, writes, calls, leases, renew, reads
background (20 ms): each game on a pool: trip(refresh); every 10 s renew leases; idle ones go home after their last writes
home -> member: /changed (copies), /data/take, /data/apply
```

Watch (home push):

```
data/realtime/cache change -> watch::changed / data_changed (after commit) / cache_changed
   tell(): append to member.waiting where a topic matches
watch::run every 20 ms: each member on a thread of its own: network::call(member, /api/network/rooms/changed)
member read -> home_batch -> watch::want (topic renewed 30 s)
```

Sync (inside the room lock):

```
sync.spawn / sync.move -> object.waiting
Sync::spawn: the template says the shape and the speed of the prefab; near another place of the player the way counts like a move
Sync::step: check each move -> accept, or blame + epoch++ + correction (owner_events, reports)
            world physics, give / take_back of server objects
Sync::view per player -> spawned, despawned, snapshot packets;  Sync::sent clears changed flags
```

## 3. State and where it lives

| State | Where | Lost on restart? |
|---|---|---|
| Running rooms, `Room` objects, inbox, events, sync objects | memory of the room's server (`Host`) | yes, `forget_lost` closes the records at the next start |
| Room record, template, versions, logs, `beat_at`, `ended_heard` | database (home): `rooms`, `room_templates`, `room_template_versions`, logs | no |
| Tickets (60 s, one use), `drops` | memory | yes |
| Matching lines (`lines`, `waiting_players`) | memory of the home | yes, players ask again |
| Copies, held player data, waiting writes (`games` map in `remote_data.cpp`) | memory of the room server | yes, waiting writes are lost (`flush_all` tries for 30 seconds at shutdown) |
| Watch topics and waiting changes | memory of the home | yes, members find changes at the next read |
| Compiled Luau code (`plugins::compiled`, one cache with plugins and loops), time on the threads of each game (`Host::held_`) | memory | yes |
| World file | fetched by hash from the home in 8 MiB pieces; stored by the `worlds` code (unclear: exact place is outside this module) | no |

Tables are made by migrations in `backend/migrations`: `037_rooms.sql`, `038_room_logs.sql`, `039_room_connections.sql`, `040_room_network.sql`, `041_room_invites.sql`, `051_room_webtransport.sql`, `121_extra_regions.sql`, `146_room_ended_heard.sql`, `150_worlds.sql`, `151_room_worlds.sql`, `152_kick_suspicion.sql`, `156_cheat_logs.sql`, `157_interest_radius.sql`, `171_sync_objects.sql`. The others with "room" in the name mostly insert documentation pages. Never edit an old migration: write the next number.

## 4. Threads and locks

Threads:

- Three `std::jthread`s started in `main.cpp`: `network::run` (every 250 ms), `remote_data::run` (every 20 ms), `watch::run` (every 20 ms). Each gives its calls to a pool, so a member that is slow or gone holds up only its own games: beats 16 threads, one call at a time for each home; regular trips 16 threads, 3 for one home, and a game whose last trip took 2 s or got no answer makes them on 16 other threads, again 3 for one home, until one is quick again; changes for copies 8 threads, one for each member, whose games take turns.
- The `Host`: one timer thread (`timer_`) decides which room is due; a `ThreadPool` of `kThreads` = 8 runs room steps (queue `kQueue` 4096, one lane per game may use a quarter and 4 threads, the games of one home half of the queue); the rooms of a game have `budget_ms` of thread time in a second, one without a turn for a second goes in front and one that ends always gets its turn; a room with rate 128 may get an own thread (`max_own_` = max(2, hardware threads)).
- `remote_data`: a call of a room that waits for the home is an entry in a list with a function for its answer, not a thread. Only the thread of code that can't wait on its own waits, ten seconds at most, and wakes the next round for it.
- HTTP handlers of members and panel are `RouteMode::Blocking` (a worker thread, because they use `thread_connection()`).
- The quick path `socket_quick` and `socket_accept_quick` run on the network thread and must stay cheap. The messages that go to a thread pool count for the game of the room (`game_of_socket`).

Locks (outer to inner):

- `Room::mutex` then `Room::inbox_mutex` (never the reverse). Sending to channels happens after the room lock is released.
- `remote_data`: `games_mutex`, then `Game::mutex`; `Game::trip` (one trip at a time) is taken before `Game::mutex` and neither the network call nor the answer of a room's call (`tell`) ever runs under `Game::mutex`.
- `network.cpp`: `Trips::turn` lets one trip of a member for a game run at a time on the home, a trip waits 3 s for it. `Trips::mutex` holds the number of the newest trip, every named trip tells it as it comes, and one that was overtaken stops before its next run of writes and before it lends the data of the next player. A trip with only changes doesn't take the turn: the home may hold what the trip before waits for while it takes the data of a player back.
- `take_place` has 64 mutexes, one per game by hash, held for one count in the database, and `placed_mutex` for the places given in the last 90 s. No lock in the database: a plugin that opens a room holds up no other open of the game.
- `matching` has one mutex; it is held neither during a database query nor during `rooms::open`, which runs on a pool of 16 threads, 2 for one game and one for each of its regions.
- `watch` has one global mutex; `tell` loops all members under it, the network calls happen after release.
- `Host` has `mutex_` (the clock of the rooms), `rooms_mutex_` (shared, to look a room up), `tickets_mutex_`, `log_mutex_` (logs and cheats of the panel), `ends_mutex` (ended remote rooms), `drops_mutex` (sessions to remove). (unclear: the order between `Host::mutex_` and `Room::mutex`; the code takes them in separate blocks.)
- `Sync` has no lock. It is touched only under the room lock by the room's job.
- A room has `busy`: only one job at a time runs it, so the job-only members (`machine`, `world`, `history`, `replica`) need no lock.
- curl handles are thread-local.

## 5. How it fails and recovers

- **Server restart**: memory is gone. `forget_lost` closes the records of rooms that were open, before the first port opens again. From the moment the server stops no room starts (`region_updating`). Players reconnect and ask again.
- **Room code crashes**: a strike; after `kMaxStrikes` = 5 in a row the room ends.
- **The world of the room takes too long to move**: a step ends after 200 ms, five late ones in a row end the room.
- **A step waits too long for the database, or finds it or the home of the game away**: the step is lost and logged, no strike (`TickResult::waited_for_data`). `leave` and `stop` come once and have 5 s.
- **Slow room**: ticks are dropped, no catch-up. Event running stops after `kEventsTime` = 20 ms per step. Fairness between games: one lane per game in the pool.
- **Close is two steps**: `close` only sets `closing`; the next `work` ends the room.
- **Remote server dies**: no beat for 30 s, the home closes the room ("the server of the room stopped answering").
- **Home dies and comes back**: the rooms go on, their writes and changes wait in `remote_data`. The home looks for lost rooms only after it listened for 30 seconds, also after its database was away, so the rooms stay open and what they did arrives.
- **Beat call fails**: `return_beat` puts usage and ended rooms back; the next beat sends them. Not called, they are lost. The home may have had the lost one: it keeps what each room used in all (`rooms.told_use`, no field of it ever goes down) and counts what is above that (`fresh_use`). That total only counts when the last beat wrote it (`told_at` equals `beat_at`): a main that went back to 1.19.0 in between counted beats without it. A beat of an older server has no `total`, its numbers count as they are. A server that stops sends what is left once more after the last writes.
- **Home down**: remote data `waiting` writes grow to `kMaxWaiting` = 10000 or 32 MB of memory for a game, then new writes error. Calls don't wait along: they fail with the trip, or after 10 s. After calls without an answer the home rests for a moment and nobody waits for it meanwhile: a trip that never arrived says it for everybody, one that did and got no answer only counts once for its game until the home answers somebody (`tell_home`). A game with three of those in a row rests for itself, 10 s at most: the first answer of the home to anybody ends that, a beat too. A trip that isn't answered or gets 503 keeps its writes; one that is refused keeps them too, carries half as much next time when it was too long for its home (431 or 413, a main that went back to 1.18 takes less), pauses a second, and gives them up after a minute with a log line and an alert. `flush_all` at shutdown goes on for 30 seconds.
- **The home needed the data of a player itself**: the answer of the next trip names the lease in `gone`, the copy here is dropped at once.
- **Failed push** (`watch`): ignored; the next read of the copy finds the change.
- **Matching**: `region_unavailable`, `region_updating`, `too_many_rooms` put players back in the line; another error drops them. After 2 minutes (`kGiveUp`) a player leaves the line.
- **Batch**: a run of 64 writes that does not commit is repeated one by one, so one bad call does not take the others. A write is done when it is saved, what is wrong for good is told in the logs once, also when its trip comes again (`Trips::untold`). Something in the way of a write that may pass (`DatabaseError::passes`: a row somebody holds, a slow database, a deadlock) ends the writes of the trip there, and the answer says up to which one they are done (`written`): that one and the ones behind it come again. The rest of the trip goes on: calls and leases that have nothing to do with the writes that are left have their answer, the others stand in line again at their server (`follows`: the same player or module, and what `rooms` does follows all of them, a new room may read anything its code wrote). A write that comes again only looks for half a second whether its row is free, and every third time it waits as long as at first (`kPatientTry`): a row that many want goes to who stands in line for it. After 30 seconds (`kStuckFor`) it is given up, after 7 when a call waits for it or for one behind it (`kCallWaitsFor`), and at once when nothing holds it and it is only slow itself, like the delete of a huge branch. Changes of lent data wait the same way for a player somebody holds, then none of the writes of the trip is done (`written` is 0) and the rest goes on. Without a database the answer is 503 and all of it comes again. Calls never stop a trip: they hear what went wrong. Calls of the cache have runs of their own and none is made again: what the cache did stays when a run is undone.
- **Mails of a room elsewhere**: `ansekai.mail.send` is a call to the home like any other. It has a run of its own, so the lines about a mail that didn't go out come back in `logs` to the room that asked. A home of an older version knows no mails, the code hears `mail_off` then. One of 1.21.0 knows no languages of mails, a call with `language` hears `no_language` (`remote_data::call`).
- **An answer gets lost**: a call that may have arrived goes over HTTP only when it does nothing the second time (`repeatable`), a trip then with the number after its own (`second_way`): with the same one the home would take it for a late one. Trips count in steps of two for that. The number of the last write that is done is saved with the writes, in a table that only the trips of that server for that game touch (`room_writes`), so the same ones count once also when the home started again in between. A trip comes again with the same numbers for its writes, the home writes each once; its calls hear an error.
- **A server of 1.18 beside a home of now**: it drops the writes of a trip with any answer but a good one. When the home has no room for its trip (503), it hears nothing, and sends the same writes again after its own time (`gives_up_writes`, `Response::unheard`). It sends all of them again, so its writes never wait for a held row: a server that doesn't say that it takes a part (`trip.parts`) has such a write told in the logs and the others go on, like in 1.18 and 1.19.
- **Somebody comes for a room before it runs**: players see the record the moment it is saved, the room starts a little later. Its id is in `starting` from before the record until the start is over, whatever way that ends (`OnItsWay` in the `Opening`), and `join` and `add_player` wait for that (`is_on_its_way`, `wait_for_room`), 2 s at most, a join up to 6 more while the room stands in line behind others of its game. A join that needs longer than 200 ms takes one of 4 places (`Seat`, 2 for one game): it holds a thread of the requests. Without a place it hears 503 `busy` with `Retry-After: 2`, and the SDKs ask again three times. `close` waits for nothing: the end of the start closes a room of this server (`Start::close`), one elsewhere hears the request with its first beat. The call that closes a running room elsewhere goes out on a pool after the run that wants it is saved (`ask_to_close`). Nobody waits for it, and a server that doesn't answer isn't asked for each room: the next beat carries the request. A guess of an id waits for nothing, and neither does the run that opened the room or one that heard of it before its record was saved.
- **Code opens a room in its transaction**: the rooms of the run start together after the commit (`start_batch`), those elsewhere on pools of their own (`starters`), and never when the work is undone. The run waits 2 s at most for all of them. One that doesn't start has its record closed at once, which is told in the logs of the game; a server that gave no answer gets no other start for 10 s. A server gets six starts at once, three of them for one game, so half are left when one opens many. Starts with a world have a pool of their own, three on a server and one for each game. A start with a world that arrived and isn't done after a minute says nothing about the server: only its game leaves it alone and is placed on another one of the region.
- **A room without a tick on another server**: it steps while its handlers wait for the home (`LoopMachine::waiting`).

## 6. Security boundaries

- **Members trust each other only through signatures.** `network::caller` checks: a member name, a gossip key, a time within 60 s, the name is not ours, then the Ed25519 signature if the member has a registered key (no fallback to the shared HMAC), else known member + readable old protocol + HMAC compared in constant time. A wrong caller gets 404 `not_found`.
- **A home trusts a room server only so far.** Beat numbers are clamped by time since the last beat times a limit, ten seconds for late beats are there once for the life of a room, a room counts once in a beat, logs are capped at 1000 lines of 2000 characters, cheat text must be a JSON object. `home_beat` updates only rooms that are open and on that member. `home_batch` accepts only members with an open room of the game (or closed in the last 10 minutes), modules in `kModules`, reads in `kReadCalls`. Changes of player data need a good key and a value the game could keep.
- **A room server trusts a home only for its own rooms.** Joining, adding, closing and the `close` list of a beat go through `homed_by`. An answer that is no JSON object counts as a refusal.
- **Panel routes** answer 404 `game_not_found` for games the user does not own, never 403. Emails in cheat reports are shown only to a person (no `Authorization` header, on a node a ticket of a person).
- **Client routes** need a valid game key and a signed-in player (`session_player`). Rooms with TLS requirements answer 403 `tls_required`.
- **Player input is not trusted**: JSON is read with `text_field` or type checks; moves are checked by `Sync::check` (time, speed, teleport, wall, inside, float); numbers have caps (`kMaxData` 1024, `kMaxCoordinate` 100000...). The shape and the speed of a synced object come from the template (`sync_objects`), never from a client. Once it names a prefab players can't make another; of a template that names none only the speed is checked. A kicked player may join again after 3 seconds.
- **Template code** is compiled and dry-run in a `Draft` room before it goes live (`put_live`). Luau runs in the plugin sandbox with time budgets (`kEventBudget`, `kStartBudget`, `kMaxTickBudget`), and `plugins::step_limits` ends a statement of the database that waits too long.
- **Tickets** are one-use, 60 s, in memory of the server that made them.

## 7. Performance limits

| Limit | Value |
|---|---|
| Tick rates | 1, 2, 4, 8, 16, 32, 64, 128 (plan may lower the top) |
| Players per room | 1000 (`kMaxPlayers`) |
| Room life | 10 s to 86400 s, default 3600 |
| Thread time of the rooms of a game on a server | 500, 2000 or 4000 ms a second by the plan, work and waits together |
| Remote rooms on one server | 10000, per home 5000 |
| Messages waiting in a room | 1024 and 8 MiB, a player has its share of them; inbox 512 notes of a player and 65536 in all; 256 events per tick; 20 ms of events per step |
| Log lines | 20 per room per second, 1000 waiting of a game and 10000 of all |
| Synced objects | 8 per player, 256 per room, 16 made at once and then 2 a second, 64 prefabs of a template, 8 moves per object per step, snapshot 1000 bytes |
| Remote data of a game | 4096 copies and 32 MB, 10000 waiting writes and 4096 calls and 32 MB, 512 calls and 400 KB per trip, 128 MB of held players |
| Remote data of a server | 512 MB of copies and waiting writes, 512 MB of held players; above it each game keeps 1 MB |
| A call that waits for the home | 10 s |
| Matching | wait up to 120 s in a line; 5000 players in a line and 10000 in a game; the template sets `match_size` and `match_wait` (0 to 600 s) |
| Watch | 4096 waiting changes per member per game, push every 20 ms |
| World piece | 8 MiB per call, 20 s per piece |
| Beat | every second; lost after 30 s, after 90 s when none ever came |

Hot spots: the room lock during a step and `Host` list scans (unclear: not measured in the code).

## 8. How it is tested

- `backend/tests/rooms_test.cpp` (CMake target `rooms_test`): `values_round_trip`, `reliable_players_get_only_changes`, `unreliable_players_resend_until_acked`, `removals_have_a_size`, `a_removal_reaches_a_player_before_its_ack`, `history_looks_back`. It tests the wire format, `replica` and `history` of the plugins module that rooms use, not rooms classes directly.
- `backend/tests/e2e/rooms.py`: `test_rooms` (templates, join, tickets, matching, regions, links), `test_room_fairness`, `test_limit_races` (open rooms and templates when many requests come at once), `test_join_at_once` (players join the moment they see their match), `test_fps_example`, `test_cubes_example`, `test_webtransport`.
- `backend/tests/e2e/sync.py`: `test_sync`, `test_world_objects`, `test_interest`, `test_sync_cheats`, `test_sync_places`, `test_sync_beside`, `test_sync_calls`, `test_web_sync`.
- `backend/tests/e2e/worlds.py`: `test_worlds`, `test_room_worlds`.
- `backend/tests/e2e/network.py`: `test_room_network` (remote rooms), `test_holds` (held data), `test_member_keys`, `test_gossip_attacks`, `test_peer_strangers`.
- `backend/tests/e2e/faults.py`: `test_silent_player` among others.
- `latency.py`: games whose rooms run on other servers. `test_home_away`: the home stays away for longer than a lease lives, its room plays on, stays open and everything it counted arrives. `test_node_comes_back`: a node that is back at once goes on counting its changes, and one player is one player in whatever letters its id is written.
- `latency.py`, too: `test_remote_open` (rooms that code opens in its transaction), `test_remote_flood` (a room that writes all the time beside others, and a home that goes quiet).
- `members.py`: `test_member_trips` plays the server of a room: late and repeated trips, a lost answer, leases named a thousand times, a start of the server in between. `test_older_member` plays one of 1.18, `test_silent_region` one that never answers a start. `test_failing_writes`: a held row, a database that is away or ends its connections, each write once. `test_lost_answers`: a counting write, the use of a beat, and a server that holds many players and says nothing. `test_slow_games` and `test_slow_worlds`: trips and starts of a slow game beside the others. `test_home_starts_again`: a trip and a beat that come again after a start of the home. `test_join_while_it_starts`: a player who comes while a room starts elsewhere.
- Also touched by `load.py`, `fuzz.py`, `soak.py`, `kumi.py`, `realtime.py`, `native.py`, `billing.py` (unclear: what each checks about rooms).
- No unit tests for `matching`, `watch`, `remote_data` or `Sync` alone.

## 9. How to add / change

1. **New member route**: handler in the anonymous namespace of `network.cpp` (call `caller` first, 404 for strangers), register in `network::add_routes` (POST, `RouteMode::Blocking`), call from the other side with `network::call`.
2. **New read call copied on a room server**: add it to `kReadCalls`, add its topic in the `watch` lambda of `home_batch`, make the home call the right `watch::*_changed`, and update `is_read`, `apply` and `changed` in `remote_data.cpp`.
3. **New module for remote rooms**: add to `kModules` in `network.cpp`. What its calls write to the logs belongs to one room: give each a run of its own in `run_all`, like `mail`, or the lines of several rooms come together.
4. **New field in the beat**: producer `collect_beats`, `Host::finish` and `return_beat` (`rooms.cpp`), consumer `home_beat` with `bounded`. Keep it optional for old members.
5. **New thing a player can say**: new `type` branch in `answer` (`rooms.cpp`); for a fast one also `binary_answer` and `socket_quick`.
6. **New template setting**: migration (new number), `ANSEKAI_TEMPLATE_COLUMNS`, `template_json`, `Settings`, `read_settings`, `panel_create`, `panel_save`, the SELECT in `open`, the `spec` JSON and `start_remote`.
7. **New client method**: handler in `routes.cpp`, branch in `client_call`, one `add_client_route` line in `add_routes`, a code in `open_status` if needed.
8. **New cheat rule**: check in `Sync::check` (`Sync::check_speed` for time and speed) with a new `kind`, weight in `Sync::step`, constant in `sync.hpp`.
9. **New close reason**: a branch in the close decision of `Host::work`.
10. **Matching rule**: edit the third step of `matching::run`; a new error that may go away goes into `again` of `open_for`.
11. **Always**: add a `CHANGELOG.md` line under Unreleased, never edit an old migration.
