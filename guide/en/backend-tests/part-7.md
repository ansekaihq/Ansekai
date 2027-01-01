# backend-tests — part 7: sync, usage, website, wire, worlds (end-to-end) and the fuzzers

## What this part is

This part has two groups of test files, both under `Ansekai/backend/tests/`.

The first group is the **end-to-end tests** written in Python (`e2e/sync.py`, `e2e/usage.py`, `e2e/website.py`, `e2e/wire.py`, `e2e/worlds.py`). "End-to-end" means the test starts a real Ansekai server (Ansekai = the game backend; the server is called "main" when it is the control server with the panel and the database, and "node" when it only runs games), then talks to it over HTTP and sockets like a real developer or player would. Nothing is mocked. The test checks answers, database rows and mails. `wire.py` is not a test file: it is a small helper library that writes and reads the binary message format of rooms (a "room" is one running match of a game; the room has server code called a "template" written in Luau, a small scripting language). `worlds.py` has both helpers (making the file of a "world", the saved physics scene of a game level) and tests.

The second group is the **fuzzers** (`fuzz/`). A fuzzer is a program that feeds random bytes into one function again and again, with memory-error detectors (sanitizers) switched on, to find crashes. They use libFuzzer (part of clang). `FUZZ_CHECK` (in `check.hpp`) turns a broken promise of a parser into a crash so the fuzzer notices it. `fuzz/seeds/luau/*.luau` are starter inputs for the Luau fuzzer: one tiny hostile script each.

Words used below: **Tsunagi** = the io_uring network engine under Ansekai. **Kura** = the object store (files). **Kumi** = the visual/Luau scripting. **plugin** = server code of a game run in a fresh sandbox. **loop** = a game script that runs every tick. **world** = a physics scene exported from Unity/Godot (file magic `AWLD`). **sync** = the opt-in feature where players move objects and the server checks the moves (AnsekaiSync). **home** = the one node that hosts a game.

## How it works from start to finish

The e2e runner is `e2e/__main__.py`. It builds a list of `Step` entries and runs them in order. Steps of this part, in the order the runner uses them:

```
test_setup (website)  -> gives "admin" = (cookie, hidden admin path)
...
test_usage, test_costs (usage)           (early, on their own)
test_site / test_docs / test_pre_registration / test_status / test_numbers
                                         (need "admin", run later)
test_worlds, test_room_worlds            (worlds)
test_sync, test_world_objects, test_interest, test_sync_cheats, test_sync_places, test_sync_beside, test_sync_calls, test_web_sync   (sync)
```

Each test makes fresh accounts with `new_account`, gives a plan with `give_plan`, creates a game with `create_game`, and calls the server with `call(method, path, body, cookie=..., extra={headers})`. These helpers (`call`, `check`, `new_account`, `sql`, `sql_count`, `main_sql`, `code_mails`, `mail_to`, ...) come from `harness.py` / `clients.py`, which are other parts of this module. `check(condition, message)` fails the run with the message.

Flow of a sync test:

```
panel: create template + upload world -> save template with worldId -> publish -> open room
player: POST /api/rooms/join -> ticket -> Socket(ticket) -> Player.call("hello")
Player.call("sync.spawn") -> server replies with object number
Player.move(...) -> binary 0x85 packet -> server checks -> snapshots (0x95) go to others
                                        -> or sync.correction event goes back + "cheat" report
```

Fuzzers run separately, only when clang and `ANSEKAI_FUZZ` are on (see `fuzz/CMakeLists.txt`), and are named on the e2e runner as `fuzz` too (the runner runs them only when named).

## Files

### `Ansekai/backend/tests/e2e/sync.py` — tests of synced objects (moves, cheating, server-owned objects, interest, SDK)

Imports `worlds` (for world files), `Socket` from `clients`, and the wire helpers. Everything here needs a plan with live rooms (`give_plan(owner, "live")`).

#### `rules(speed, prefab, center, **shape)`
What a template says about a prefab, for `syncObjects`: a capsule on its feet when nothing else is said.

#### `class Player`
A fake game client that speaks the binary room format like the native SDK. It wraps a `Socket(None, ticket=ticket)` opened with a room ticket. It keeps `calls` (request counter), `events` (list of `(name, data)`), `snapshots` (list of `{object: (position, rotation, velocity)}`), `fulls` (the object count of every full snapshot) and `seq` (move counter). Used only by the tests of this file.

#### `Player.__init__(self, ticket)`
Opens the socket and sets the empty lists.

#### `Player.send(self, payload)`
Sends one binary frame, opcode 2 (binary), with the payload. Side effect: network write.

#### `Player.take(self, payload)`
Decodes one server packet by its first byte. `0x92` = an event: reads a name and a value and appends to `events`. `0x95` = a snapshot: byte 9 says "full" (1) or delta; a full one starts with a total object count (saved in `fulls`); then a count, then for each object a number and 10 little-endian floats (position 3, rotation 4, velocity 3 = 40 bytes). It checks that the whole payload was consumed ("a snapshot is whole"). Other packet kinds are ignored.

#### `Player.call(self, kind, data=None)`
Sends a request packet `0x81` with a call number, a kind and a value, then reads frames until the reply `0x91` with the same call number arrives. Returns `(status, reply)`. Frames of other kinds on the way are passed to `take`, so events are not lost. Edge: a non-binary frame is skipped; if the reply never comes, the socket timeout (5 s) raises.

#### `Player.move(self, number, epoch, position, moment, rotation=(0,0,0,1), velocity=(0,0,0))`
Sends the move packet `0x85`: object number, epoch (the "version" of the object's position; it grows each time the server corrects it, and moves with an old epoch are dropped), a sequence number, the client time `moment` as a double, and 10 floats. Does not wait for an answer.

#### `Player.listen(self, seconds)`
Reads frames for a while with a 50 ms socket timeout and gives packets to `take`. Restores the 5 s timeout at the end. Timeouts and OSError are swallowed on purpose.

#### `Player.events_named(self, name)`
Returns the data of all events with that name.

#### `Player.last_seen(self, number)`
Looks backwards through snapshots and returns the position of that object, or `None`.

#### `course()`
Builds a world file: a floor with its top at y 0, a wall across x at 5 (near face at 4.5) and a low step (0.2 m) beyond x -4. Uses `worlds.world_file`.

#### `test_sync()`
Proves the main sync path with players Alice, Bob and Carol:
- Only player authority is accepted at first (`invalid_authority` for `"server"`).
- The rules come from the template: Alice sends a tiny shape and 1000 m/s with her hero and is checked with those of the template all the same. Lists the server can't check (an unknown shape, no speed, a name twice or missing, 65 prefabs) are `invalid_sync_objects`, and the template keeps the ones it had.
- Spawning a hero tells others with `sync.spawned` including prefab and data.
- A fair walk (4.5 m/s) is neither corrected nor reported; Bob sees the position in snapshots.
- Sliding along a wall and climbing a 0.2 m step are fair.
- A move through the wall (speed ok, but the path crosses the wall) comes back as one `sync.correction` with epoch 1 at the old place; the template code receives a `cheat` report (`kind == "wall"`, suspicion between 0 and 1); Bob never sees her past the wall.
- Moves with the old epoch are dropped; the correction is sent again once (it may have been lost like a UDP push); the next epoch moves again.
- A 20 m jump is a `teleport` report with higher suspicion; the room log contains the "cheat:" lines.
- `sync.list` gives the objects of the room; full snapshots count others' objects only (Alice sees 0 of her own).
- `sync.despawn` only works for the owner (`404 object_not_found` for others); others hear `sync.despawned`; leaving removes a player's objects; full snapshots continue with 0 objects.
- `kickSuspicion` of a template must be in (0,1) (0, 1, 1.5, "high" give `invalid_kick_suspicion`); with 0.5 two jumps get Carol a `room.kicked` event and a log line.
- The panel route `/api/game/rooms/cheats` lists reports (template, room id of 36 chars, suspicion, `by`, `at`, `kicked`) with player emails; a stranger gets 404; a deploy key with `read` scope gets the reports with ids but no emails.
Side effects: creates accounts, a game, a world, a template, rooms, and sockets. Needs the room clock to equal the server's wall clock (same machine).

#### `playground()`
World file with a floor, a dynamic `ball` (sphere r 0.5, starts 3 m up) and a kinematic `door` at x 6. Uses `worlds.world_file_with_objects`.

#### `test_world_objects()`
Proves server-owned objects:
- A mesh object is refused at upload ("can't move"); two objects with one key are refused ("key a is the key of another object").
- Template code finds objects by key (`world:object("ball")`), kicks the ball (`addImpulse`), moves the door (`moveTo`), resets and puts aside the ball; a dynamic object cannot glide (`moveTo` fails under `pcall`).
- Both objects arrive as `sync.spawned` with `authority == "server"` and their keys; the ball falls and rests on the floor.
- The code reads the ball; a kick rolls it; the door opens and closes.
- A hero touching the ball gets authority (`sync.authority` event with owner and epoch); Bob hears it; the code sees the holder via `ball:owner()`.
- Carrying the ball works; throwing it through a closed door is corrected (the ball is checked with its own shape); after about one second without touch the server takes the ball back (`owner` becomes null).
- A hero walking into a closed door is stopped; when the door is open the hero walks under it.
- If the code moves a ball Alice holds, she lets go at once and her old-epoch moves are ignored.
- A ball lifted with nothing under it floats and is brought back; the code hears a `cheat` of kind `float`.
- A ball glued to the hero's side in the air is hers about two seconds (checked 1.9 to 3.2 s), and then she cannot take it again for about a second.
- Pushing the ball along the floor keeps it hers; a ball glued to her feet while she walks back is taken (a body pushes but does not pull).
Inner helpers: `panel`, `read`, `tick`, `hero_to`, `gives`, `take_ball` (see below).

Inner helpers of `test_world_objects`: `panel(path, body)` posts to `/api/game/rooms/<path>`; `read(path)` reads a realtime value (the room code writes results there with `ansekai.realtime.set`); `tick(seconds)` listens for one frame; `hero_to(x, speed)` walks the hero a frame at a time and stops at a correction (taking the new epoch); `gives()` lists authority events that gave the ball to Alice; `take_ball()` resets the ball and walks the hero to it until a touch gives her the ball, returning epoch and time.

#### `test_interest()`
Proves interest radius (`interestRadius`): a template that only sends what is near a player.
- 0.5 m is refused (`invalid_interest_radius`); 20 is kept.
- Players 25 m apart do not hear of each other, get no snapshots and see no list entry.
- When Bob walks within about 10 m both hear `sync.spawned`; when he goes back to 25 m, `sync.despawned` arrives and the list loses her.
- A player that never had an object sees none, in events and in the list, until the code of the room calls `ansekai.room.spectate` for it; then it hears of every one.
- Authority events about a ball go only to players near it: Dave far away never hears that Carol took the ball.
Inner helpers `player`, `panel`, `enter`, `tick`.

#### `test_sync_cheats()`
What a changed client can't do, in a room of 8 ticks for three players whose heroes go 6 m/s:
- Many small moves that each claim half a second go no further together than the time that went by allows, and the ones past it are corrected.
- Taking the hero away and making it again far away works a few times and is `too_soon` then; near its last place it always works. 40 heroes in a row: at least 20 are `too_many_spawns`, and Bob never hears that an object is gone he hadn't heard of.
- 2000 hellos and leaves and 3000 messages at once from Alice: Bob's message is taken and answered, and the code hears of fewer than 200 joins and leaves.
- Two tickets for the last place: the second hello is 409 `room_full`. A new ticket makes the one before invalid (401).
- Carol holds the ball and is kicked: her hero is gone, the server has the ball again, `join` says `kicked`, and three seconds later she is back.
- A prefab the template doesn't name is `unknown_prefab` three times and in the log of the room once.
- Bob's client has a clock twenty seconds ahead at first and then the right one: the walk of his hero is never corrected.
- A hero beside a hero, then the first one goes, again and again for five seconds: together no faster than walking, next to the free ones.
Inner helpers `player`, `panel`, `ticket`, `enter`.

#### `test_sync_places()`
Where a player may make an object, in rooms of 8 ticks, so that a few calls land between two steps:
- The free places are used up and the hero stands before a wall. A second hero behind it and a third beside that, or made after the first two went, all before the next step: the third stands before the wall.
- A hero at full speed throws a crate ahead of it every 0.6 seconds for six seconds: none is refused and the hero is never corrected.
- In a room whose template names no prefab any name walks on the floor, and a jump of 25 m is corrected.
Inner helpers `player`, `panel`, `open_room`, `enter`.

#### `test_sync_beside()`
A guest that comes in right beside a ball, three times in a room without an interest and three times in one with 10 m. The rooms have 8 ticks, so the hello and the hero land between two steps and the hero touches the ball in its first one: the guest hears `sync.spawned` of the ball with its key and no owner, once, and `sync.authority` with its own id after that. When the hero goes, the ball goes back to the server.
Inner helper `panel`.

#### `test_sync_calls()`
Proves the room code can read synced objects: `ansekai.room.sync.objects(player)`, `.objects()` (all), `.position(player)` (returns nil for nobody or a player with nothing), `first.prefab`, `first.owner`, `first.rotation.y` (read in radians; a quarter turn gives pi/2). Checks the empty room first, then after Alice spawns and moves 1.5 m along x. Inner helper `ask()` sends a `message` call and waits up to 2 s for a `room.message` event.

#### `test_web_sync()`
Runs the Web SDK in Node through `e2e/sdk_sync.mjs`. Skipped (prints a line) if `node` or the built `SDKs/web/dist/index.js` is missing. Creates a wall world (`worlds.arena(5)`) and a ball world, two templates, two rooms, registers two players and runs the script with base URL, key, emails and room ids; passes when exit code is 0 and stdout ends with `ok` (timeout 90 s).

### `Ansekai/backend/tests/e2e/usage.py` — usage numbers and the storage wall

Imports a long list of modules (many unused, shared header style of the e2e files) and `harness`, `clients`, `wire` with star imports.

#### `test_usage()`
Proves the accounting of what games use:
- Usage of a game needs the owner (404 for a stranger, 401 for no account).
- A new game is empty: storage all 0, account limit 50000000000 for plan `studio`, live numbers 0 with `cacheMemoryLimit` 32000000, bill (plan 49 dollars, nothing spent).
- Sizes: player data counts key plus value as saved (7 bytes for `gold`=123, 10 for 123456); an update counts the difference; increment and delete work, and a delete gives bytes back.
- Realtime values count (`config/v` = 11 total); the account adds up all games (23); deleting a player cascades and returns bytes (13); deleting a game row leaves the account total right (11).
- The plan is a wall: with `users.storage_bytes` set near the limit, a bigger write gives `403 storage_full` (data set, panel set and increment alike); a refused write changes nothing; making a value smaller, deleting, and same-size writes still work even over the wall; nothing bigger. Moving to a plan that does not fit gives 409.
- Traffic: a write counts path plus value bytes; a refused write (413) costs nothing; a read counts bytes sent; a miss and panel reads are free; a WebSocket subscribe counts what it returned, a ping is free; one write heard by three listeners counts three reads.
- The bill follows the bytes (`readDollars = readBytes / 1e9 * readDollarsPerGb`, total = read + write).

#### `test_costs()`
Proves the page Costs (`GET /api/costs`). It writes a month that is over into the tables, part of it with days, and compares every service with its price: use without a day, loops and rooms from before they were apart, runs that the plan of that month pays or not, deleted games, months the account can't pick. Then a loop and a room run for real in one game: they stand apart, the days say the same as the month and the page the same as the bill. More than 60 looks a minute get 429.

#### `test_costs_nodes(admin, path)`
Needs the admin and starts a node. The games of an account here and there stand on one page. The node answers only a ticket of the main for this purpose, and once it is stopped its region is named and the other games are still right.
- After 5.5 s the counts are in the database table `realtime_usage` and not counted twice.
Side effects: direct `psql` through the inner `sql` helper (`subprocess` with `ADMIN` and `DATABASE`), edits `users.storage_bytes`, deletes a game row. Fragile spot: the fixed sleep of 5.5 s waits for the periodic flush of counters.

### `Ansekai/backend/tests/e2e/shares.py` — use over many servers without ScyllaDB

All of them need the admin. `without_scylla` starts the main without a ScyllaDB for them when the run has one, and with it again afterwards. `counted(user, server)` is what has a price in `overage_use`, `seen` what the main saw, `counts` whether a server counts already. A run of a plugin costs twenty cents a million, so the tests write `plugin_usage` and know the dollars.

#### `class Teller`
A member the test plays (`Member` of `members.py`) that tells what the test wants. `row(...)` signs a row, also under another name or with another key, `send(...)` posts them like a member, `tells(...)` is a whole round.

#### `test_use_over_main(admin, path)`
A main and two nodes, an account with a game on each. 180 million runs stand on one bill, every server says the same dollars, and the game of each is held back for what all used together. The regions of a game reach the main, also when they changed while its server was down, and stay when the game is deleted. Nothing counts twice after a start of the main or of a node. A plan that is full in the west is full on the main, an account over it stands on the page of the admin and can still save less. The main stands still for a while, a node that starts again meanwhile still holds the account back, and what was used comes after it. Two servers leave, their month stays.

#### `test_use_that_waited(admin, path)`
Payments are off and a member runs 1.24.0: the alert comes all the same. Then six hundred dollars wait three times: from while payments were off, from the sandbox before the admin went to production, and from now. Let through, only the last one has a price.

#### `test_first_day(admin, path)`
Payments run since ever. A member says that it runs 1.24.0 and tells nothing: the alert names it, its release and the update, the rules leave it out. Then it is updated and tells fifty million runs in parts: they don't count, neither before nor after it said that this is all. Two of the three million that come later do. A second account has a hundred dollars in that first round: they wait, and let through they are as free as the rest.

#### `test_made_up_use(admin, path)`
What a member can do with its key. Every bad row leaves the database as it was. 500 dollars at once wait, time and small steps don't change that, the others don't hear of it, and the admin throws it away or lets it through: a decision about another amount than the one it saw is refused. Until when it told everything can't be a moment of long ago or of tomorrow, whole months don't fit at once behind it. What was thrown away and is taken back makes no room and hides no use: thirty dollars on the main stay over a plan of twenty, and what comes on top of the real numbers has its price. Thrown away once more the server counts on from there. Another member that joins under the same name can't use what the one before told. Forty calls at once get one answer at a time and count once. It hears of its own accounts only.

#### `test_main_out_of_a_copy(admin, path)`
In a copy from before a server was taken out that server is a member again. While the main is stopped the member is written down as taken out, like a restore does with what the other servers say. It isn't heard from the first moment on, gossip doesn't bring it back, and what it signed before can still be checked.

#### `test_back_to_before(admin, path)`
Takes the SQL of `hand_back` out of `deploy/release.sh` and runs it on the rows of a stopped main: everything stands under no name with its price, a second run changes nothing, two rows come together number by number, and the server of now goes on from it.

#### `test_new_name(admin, path)`
The rows are put back to how a release before leaves them, then the main starts, gets another name, its old one and the other one again. Fifty million runs stay fifty.

### `Ansekai/backend/tests/e2e/jams.py` — game jams

Has an itch.io of its own (`FakeItch` on `PORT + 46`) with the page of one jam. It can be down, or keep the server off its pages.

#### `test_jams(admin, path)`
The admin makes a jam and everything wrong in it is refused. Then the code as the only way in, places, closed, a new code, taking out and letting in, changed limits, the mail before the end, also of a jam of a weekend, a server that stopped between the limits and what follows them, an itch.io that is down or keeps the server off its pages, and the end. Joining gives a place for one more game: the game in it has the limits of the jam, the other one what the plan gives, and there is no third. After the end the game without room in the plan waits, and the owner picks which one stays open. Limits are read from the pages of loops and rooms and tried with real loops.

#### `test_jam_places(admin, path)`
Three jams at once with limits of their own. A game goes into a place, straight from one jam into another and back to the plan, and has the limits of where it is at once: loops above them stop. What would leave the plan with a game too many is refused with the name of the game, and nothing changes. A locked game that goes into a place opens, a deleted one leaves it free. Eight new games at once fill one place once, and two games that go back to the plan at once find one place there.

#### `test_jam_sign_up(admin, path)`
With pre-registration on: the code of a jam makes an account at once, with email and with Google, and the account is in the jam without pressing Join. Without it, with a wrong one, when the jam is full or the admin turned the email away, nothing changes. A code makes as many accounts as there are places, also when eight sign up at the same moment for three. A place somebody left is one more, a new code is none. With pre-registration off everybody gets an account, and the code gives a place with it while there is one. Who has an account already still joins by itself.

#### `test_jam_gifts(admin, path)`
Every field of a gift is checked. Then gifts for everybody, for those with a game in the jam, for one person, and at the end of the jam, also after the end moved. Somebody with a better plan and a banned account are skipped, and who was taken out gets nothing. There is one mail about each gift and none about the plan. A gift that hasn't begun is cancelled. Balance is spent like the rest, and the revenue stays what it was. The test takes back what was written down about a gift, as if the server had stopped right after it gave: nobody gets it twice. A trigger refuses the gift of one person, the others get theirs and that one a little later. 120 people need more than one page.

#### `test_jam_nodes(admin, path)`
A game made for a jam on another server has the limits there from its first moment, and its settings know the jams. A move to another jam, changing places and taking the owner out reach the server at once, with the locks. It ends the limits by itself when the main is away, and the loops above the plan stop.

### `Ansekai/backend/tests/e2e/plans.py` — plans of the admin

`new_plan` writes a plan into the database, a copy of Studio with some numbers changed, and the main starts again to read it.

#### `test_plan_store(admin, path)`
Runs `plan_store_test`, which stands beside the server in the build, on the database of the run. Skipped when it isn't built.

`own_plans` gives a test the page Plans and takes away everything the test made. `look_again` makes the server read plans and prices again after a change by SQL.

#### `test_plan_page(admin, path)`
What `GET /api/admin/plans` shows, every route closed for everybody else, and each word a new plan, its words, its limits and its price are refused with. One save takes limits, price and codes, and what isn't named stays. A critical change on an older revision, without one, and after a change by SQL gets 409 `plans_changed` and does nothing. Six changes at once on the same revision: one is done. Limits change until somebody had the plan. Stopping and deleting, with who has it.

#### `test_plan_prices(admin, path)`
A code as Paddle has it. A plan made with its codes, none when one of them is wrong. Only a code that is new is asked, one that goes isn't, also while Paddle hangs. Each reason against a code. A code never moves to another plan or interval, also not from a deleted plan. For real money the month costs what the plan says, and the price of the plan moves together with its code in one save, there and back. An environment without keys.

#### `test_plan_checkouts(admin, path)`
A checkout that stood open ends well for a day after its plan was stopped or its price replaced, and not later. The expected revenue counts what each subscription pays. One moved to a price no plan has keeps its plan, a new one on such a price gives nothing, the admin hears of both once. With no price left the webhook, a cancel and the card page go on, and payments can't be turned on or moved there.

#### `test_plan_import(admin, path)`
Starts the main with each state a server can have: no prices, went back to the env file once, has its own, took them all away, an env file with lines that can't be sold, everyone unlimited, nothing in the env file.

#### `test_plan_gate()`
A server with the second step on. The words of each critical change down to the codes, in English and Turkish. What Paddle or the server refuses is known before a code goes out. A right code does nothing when the plans changed since. One mail for each change, also when the price, a limit and the codes of both environments change in one save.

#### `test_plans(admin, path)`
The three plans as `/api/site` and `/api/admin/state` give them, then one more that is sold and one that isn't. An account can't take either by itself, neither can one with a dearer plan. The admin gives them, and every limit holds: games, loops, ticks, rooms, cloud saves, cache, own mail accounts, also when mails go out. The name stands in the mails and in `planInfo`, which has the limits too, also those of a plan nobody can buy. A request takes only what is sold. An id that is in no table counts as Solo and stops nothing. With everyone unlimited the admin still sees the plans as they are.

#### `test_plans_nodes(admin, path)`
A game on another server: the plan is there with the account, with the same numbers, and its limits hold. Another plan and everyone unlimited reach it too. With a ticket the test signs like the main it sends plans with numbers a server can't hold: 409, and the account stays as it was.

#### `test_plans_older_node(admin, path)`
Needs `E2E_OLDER_NODE`, the server of a release before the table of plans (1.24.1 or older), and leaves out a newer one. A plan it doesn't know is Live there, nothing is stopped, and the account counts as not delivered.

### `Ansekai/backend/tests/e2e/office_log.py` — the log of changes and the label of a link

The main of the whole run keeps the log, looks at itself every two seconds and compares its tables every five (`environment()`). So every test before the last one is a test of the log too.

#### `settled(database)`, `undo(*words, answer, database)`, `shell(*words)`
`settled` waits until every line has its number and every table its shadow. `undo` runs `ansekai --undo` like root would, `answer` is what is typed.

#### `test_came_from(admin, path)`
The label with a password, over Google and with pre-registration. Rubbish of every kind makes no label and no error, no cookie has it, Google can't read it, and neither the account nor anybody but the admin sees it.

#### `test_log_steps()`
Runs `office_log_test` on a database that `ansekai --migrate` made. `E2E_LOG_SECONDS` is how long its random part runs (10), `E2E_LOG_SEED` its seed. Skipped when it isn't built.

#### `test_undo(admin, path)`
A `DELETE` of three accounts and an `UPDATE` without its `WHERE`, taken back while good changes go on. Twice does nothing, no yes changes nothing.

#### `test_undo_shown(admin, path)`
An `UPDATE` of 130 accounts, and three of them did something else in the same minute: each of those is on the screen although only the first 50 rows are, and the others are counted with the column that changes. Then a plan for everybody, and somebody buys another one in those two seconds: that is the same column, and the row is on the screen too. Taken back, `plan_history` has nothing of the mistake. At last 59 pages of the docs that went together and one that went alone.

#### `test_undo_harm(admin, path)`
What must not come back, one check each: sessions and keys, an account its owner closed, a changed password, the mark of an admin, a deleted game, a charge that was never paid, a row that changed between the look and the yes, a line somebody changed. A name full of control characters doesn't reach the terminal.

#### `test_slow_log(admin, path)`
A trigger lets one step of the log sleep longer than a request may wait for the database. Every change of an account goes through meanwhile: a connection the server gives up would look like a database that is away, to every thread.

#### `test_log_server(admin, path)`
A copy of the main as its backup makes it, then a server on it that is killed four times under writes, a later release that drops a column, an older release that comes back (`E2E_OLDER_NODE`), a line of `overage_use` that can't be written, which the admins hear and `--undo` names with its time, no room on the disk, no log wanted, and a node.

#### `test_log_of_the_run()`
At the end of the run: nothing was missing at any time and no line was lost.

### `Ansekai/backend/tests/e2e/website.py` — the site: setup, admin side, docs, status, pre-registration, numbers

Several tests share a login: `test_setup` returns `(admin cookie, admin path)` and the runner hands them to the other tests ("needs admin"). The "admin path" is a hidden 16 hex character string that the admin must send in the `X-Ansekai-Admin` header; without it the admin routes answer 404 (they look like they do not exist). Headers `X-Ansekai-Client` (the visitor's IP told by the frontend) and `X-Ansekai-Frontend` (a secret proving the request came through the frontend) are faked by tests to act as a stranger from the internet.

#### `test_setup()`
Proves the first-run setup:
- A fresh server answers `/api/site` with `setup: false, local: true` locally; a remote visitor only learns `{"setup": false, "local": false, "public": false}`; even game API is 404 for strangers; a local connection without the frontend secret counts as a stranger.
- `POST /api/setup` works only from this machine (404 from remote) and only with the setup code (`SETUP_TOKEN`): `/api/site` says `setupToken: true`, a missing or wrong `token` gives 403 `wrong_setup_token`, for a node too. Then it checks username (`invalid_username`), password (`invalid_password`), email (`invalid_email`), language (400 for `de`), and that `unlimited` is a boolean.
- A good setup returns 201, makes the admin user (`isAdmin`), a 16-hex `adminPath`, and a session cookie. It works only once (404 afterwards).
- The admin's email is only kept after the mailed code comes back: `/api/account/email/code` with a wrong code gives `wrong_code`, the right one keeps it, reusing it gives `code_expired`. Until then `/api/admin/payments` refuses to move to production (`admin_email_required`).
Returns `(admin, path)`. Inner helpers `site`, `setup`, `me`, `payments`, `email_code`.

#### `test_site(admin, path)`
The biggest website test. Proves:
- Settings: the site closes (`public: False`), and later opens. Bad settings give 400 (`language="xx"`); only the admin changes them (404 for a user).
- Email change: an address owned by another account answers 202 like a free one, the owner gets an `account_exists` mail and no code; a code only works for the account that asked; a bad email is 400; no login is 401; the admin moves to `new@ansekai.test`.
- Payments: `/api/admin/payments` shows environment, trials and flags; unknown environment gives 400; moving to production mails `payments_changed`; a sandbox subscription gives no plan in production and gives it back in the sandbox; payments can be turned off (`enabled` must be boolean), the checkout `note` is text of at most 500 characters and appears in `/api/billing`; off, `/api/billing/offers` shows `{"enabled": false}`.
- Plan requests (`/api/plan-requests`, `/api/admin/plan-requests`, `/decide`): closed by default; when the admin opens `requests`, an account asks with kind, name, company (needed for a company), plan (paid only), purpose; asking again while pending changes it; the admin is mailed once (`plan_requested`); only the admin decides; approving needs months and gives the chosen plan; a decided request stays decided (409); an already-held or lower plan gives `invalid_plan`; a rejection mails the asker.
- Private site: panel and sign-in are 404 from the internet, game API still reaches players.
- Admin side is hidden unless all is right: path, session, being the admin, and not from the internet.
- Open source "unlimited": `unlimited=True` lifts every limit (plan `unlimited`, `gameLimit` None, `plans_off` on plan change, more games allowed, nobody gets unlimited as a gift). Turning it off locks games above the free plan (`lockedGames`).
- Gifts (`/api/admin/users/gift`): needs plan and months 1 to 120; a plan the account has or is above gives 409; the same plan again extends; `/api/admin/users/plan` is gone (404); `cancel-plan` ends a plan, locks games above the free plan (oldest stays), 409 for a free account.
- Locked games: changes give 423, delete still works, `/api/games/keep` lets the owner choose which game stays open (404 if it is already open).
- Sign in / sign up can be closed (`login_disabled`, `signup_disabled`); the admin can always sign in with its name.
- Landing content (`/api/admin/content`) is saved and served in `/api/site`; too big is refused (413 or 431); only the admin learns the path.
- Setup can change later (`/api/admin/setup`): region (plain name, `invalid_region`), server name (`invalid_name`), language, public, landing. The games of the server follow a new region and a new name. Everything is set back at the end.
Returns `(admin, path)`.

#### `test_docs(admin, path)`
Proves the docs system:
- The first public docs set (introduction, getting-started, ai-assistants, how-it-works, plus rooms, player-data, errors); pages for server runners (admin-side, writing-docs, installing, configuration, cluster) are drafts that only the admin lists.
- Public page read (`/api/docs/page?slug=rooms`, section "Server code"); unknown slug 404.
- Only the admin writes: stranger and missing path give 404. Slug rules (`invalid_slug` for "Bad Slug" and "a--b"), `invalid_title`, `slug_taken`.
- Create (201), new doc goes at the end of its section as a draft with body `# Title\n\n`; save with publish; saved slug is unique too; body over 125000 chars gives 413, 100000 fits; move up/down (other direction 400); delete once (second is 404).
- `docsUrl` setting: must be a web URL (bad ones and non-strings 400), at most 300 chars long, kept when left out, empty hides it.

#### `test_status(admin, path)`
Proves the status page and incidents:
- `/api/site/status` shows 90 days and `operational`. The main counts its region every minute (a second in tests); today's `checked` grows.
- A gap in the checks (the test sets `status_checked_at` to 10 s ago) becomes an incident with cause `stopped` that is over, counted as down minutes.
- The admin writes incidents (`/api/admin/incidents/save`): kinds outage/maintenance/notice (`invalid_kind`), `title_and_start`, `invalid_time`, title at most 120 chars (`too_long`); an open outage makes `operational` false; editing words; `close`; planned maintenance leaves it operational; `delete` once.
- Hidden incidents are not shown nor counted; shown again they count.
- "Unexplained" down minutes (test inserts into `status_days` for region `Moon`) are listed to the admin and can be cleared with `clear-day` (bad day 400, only admin, once).
- Heartbeat URL setting: must be a web URL (`ftp://` is 400), hidden from `/api/site`, shown to the admin, and the main calls it every minute (the test waits for `token=secret` in the fake server's list `heartbeats`).
Helper `wait_for(condition, what, seconds=6)` polls every 0.2 s and fails with the message.

#### `test_pre_registration(admin, path)`
Proves the waiting list for sign ups:
- Off by default; setting must be boolean; a left-out setting stays.
- On: sign up answers 202 with `preRegistration` pending and sets no cookie; asking again only updates; a mail `pre_registered` goes; the form is checked like normal sign up; login says `pre_registration_pending` (wrong password learns nothing, `invalid_credentials`); an existing account answers like a free address.
- Admin routes `/api/admin/pre-registrations` and `/decide` need the admin path; counts and the list work; decision must be approve or reject (400), unknown id 404.
- Approve creates the account with the password of the form and mails `pre_approved`; it moves to approved; an approved one cannot be rejected (`already_approved`). Reject mails `pre_rejected`, blocks a new ask (`pre_registration_rejected`), but the admin can change its mind.
- The admin gifts a plan (mail `plan_changed`) and holds/releases an account (mails `account_held` with the reason, `account_released`).
- Off again, sign up makes an account at once with a cookie (201).

#### `test_numbers(admin, path)`
Proves the landing numbers strip (`/api/site/numbers`): the main counts every minute (a second in tests); `games` equals the count of ready non-deleted games, `matches` is an int, `uptime` is in (0,1]; a connected client raises `online` and leaving lowers it; a room inserted into `rooms` counts as a match until older than 25 hours; the admin lists games at `/api/admin/games` only on the admin path; `/api/network/numbers` is 404 for outsiders; the test deletes its game at the end.

#### `test_hero(admin, path)`
Proves the scenes behind the headline of the landing (`/api/admin/hero`, `/api/admin/hero/upload`, `/api/site/hero`):
- Only the admin gets in: another account, no path and nobody get 404, a page of another site 403.
- What isn't a video or a picture is refused by its first bytes, whatever it calls itself, and so are files that are too large (413). None of them leaves a row in `hero_files`.
- Every field of a scene is checked: id, words, sky, focus, texts and files. No scene twice, twenty at most, one is shown, the order is `turn` or `random`.
- A visitor gets only the scenes that are shown, the admin all of them. A file opens only once a saved scene has it.
- The whole video, a part of it with `Range` (206 and 416), 304 with its etag, and headers that let a browser open it as nothing else.
- On a site that isn't open a stranger gets neither the scenes nor their files.
- A file no scene has any more goes, one that was just brought stays for the next save and goes after a day.

### `Ansekai/backend/tests/e2e/wire.py` — the binary format of rooms, and QUIC varints, as a client writes them

Not a test. A helper imported with `from wire import *` by tests (here by `sync.py` and `usage.py`, and also by `rooms.py` among others). The long import block at the top is shared boilerplate with other e2e files; only `struct` is really needed.

#### `class WireVector`
Holds three floats `(x, y, z)`. Wrapping a value in it makes `wire_value` write the vector tag instead of a map.

#### `wire_varint(number)`
Writes an unsigned varint: 7 bits per byte, low bits first, top bit means "more". Returns bytes.

#### `wire_text(text)`
Writes UTF-8 text with a varint length in front.

#### `wire_value(value)`
Writes one value with a tag byte: `0` null, `1` false, `2` true, `3` integer (zigzag varint: negative numbers become odd), `4` double (8 bytes little-endian), `5` text, `6` list (count, items), `7` map (count, then key text and value), `8` vector (three float32). Order of checks matters: `True`/`False` before `int` because bool is an int in Python. Anything not matching earlier cases is treated as a map.

#### `wire_read_varint(data, index)`
Reads a varint; returns `(number, next_index)`. No length limit (a hostile server could loop only as far as the data goes; then IndexError).

#### `wire_read_text(data, index)`
Reads a length-prefixed text; returns `(text, next_index)`.

#### `wire_read(data, index)`
Reads one tagged value, the inverse of `wire_value`; tags 0 to 2 give None/False/True, `3` decodes zigzag, `4` double, `5` text, `8` vector as `{"x","y","z"}`, `6` list and anything else map.

#### `wire_quic_varint(data, index)`
Reads the QUIC variable-length integer: the top 2 bits of the first byte give the length (1, 2, 4 or 8 bytes), the rest are big-endian value bits. Returns `(value, next_index)`.

#### `wire_quic_varint_bytes(value)`
Writes a QUIC varint, only for values under 2^30: 1 byte below 0x40, 2 bytes below 0x4000, otherwise 4 bytes with prefix `0x80000000`. Bigger values are not supported (they would be written wrong; unclear: no check exists).

### `Ansekai/backend/tests/e2e/worlds.py` — world files, uploads, versions, and rooms with worlds

#### `world_file(bodies, data=b"", source=None, magic=b"AWLD", form=1, json_size=None)`
Builds the bytes of a world file like the exporters: 4 byte magic, two little-endian uint32 (format and JSON size), the JSON `{"bodies": ..., "source": ...}`, padding to a multiple of 4, then binary `data`. Parameters `magic`, `form`, `json_size` let tests make broken files. Default source is `{"engine": "unity", "scene": "Test"}`. Used by almost every world test and by `sync.py`.

#### `world_file_with_objects(bodies, objects, data=b"")`
Like `world_file` but also writes an `objects` list (things that move, with keys, motion, mass...) and source engine "godot". Magic and format are fixed.

#### `upload_raw(cookie, game_id, file, name)`
Asks for an upload ticket at `/api/worlds/ticket`, then posts the file to `/api/worlds/upload` with engine godot. Returns `(status, json)` even for refusals (HTTPError is caught and its JSON read).

#### `floats(*values)` / `uints(*values)`
Pack numbers as little-endian float32 / uint32 bytes for the binary data block.

#### `every_shape()`
Returns `(bodies, data)`: seven bodies, one of each shape (box, sphere, capsule, cylinder, convex hull, mesh, heightfield) and the data block holding their hull points, mesh vertices and indices, and a 4x4 height grid, with the offsets computed.

#### `watch_trash()`
Puts a trigger on `storage_trash` that writes every object put there due now into a table `e2e_trashed`. The sweep of the server takes such an object a moment later, maybe before a test looks at the trash.

#### `unwatch_trash()`
Drops the trigger, its function and the table.

#### `trashed(prefix)`
How many different objects under the prefix went to the trash since `watch_trash()`, as a string.

#### `swept(prefix)`
Waits up to 30 s until no object under the prefix is left in `storage_trash`, so the sweep took it out of Kura. True when none is left.

#### `test_worlds()`
Proves the world storage and upload:
- Empty list at start; limit `worlds` is 20; only the owner sees them. Creating a world in the panel (`engine == "panel"`, not locked, version 0); names unique (`name_taken`); bad names (empty, leading space, slash, 65 chars, `<script>`) give `invalid_name`; strangers get 404.
- Upload ticket: `url` is empty on a single server, `maxSize` is 32 MB; only owner (401/404 otherwise); the ticket opens only the upload, not panel routes.
- Refusals with `invalid_world`: wrong magic, format 2, JSON longer than the file ("cut off"), NaN, non-finite data, position too far, a non-unit quaternion, radius 0, unknown shape, mesh index past vertices, parts outside the data or off alignment, heightfield with the wrong count, more than 16384 bodies, and a hull that makes no shape (message names `bodies[0] (Flat)`). A refused file leaves no bytes and no `storage_trash` row.
- Totals: 2000 heightfields, 2000 meshes or 5000 hulls that all name the same small data are refused ("more samples than", "more vertices than", "more points than"), the heightfields within 5 seconds.
- A file over 32 MB is refused from its head (`413 world_too_large`) before the body is read (a raw socket sends only headers with a big `Content-Length`).
- Wrong ticket gives `401 invalid_ticket`; engine must be unity/godot (`invalid_engine`); an export never writes over a panel world (`world_of_the_panel`).
- The panel can save its own world as next versions (`/api/game/worlds/save`, file as base64); a broken file is no version; fields missing from a shape give `invalid_world`, not a crash; objects without a shape type likewise; strangers get 404.
- Export with every shape: version 1, `locked` true, 7 bodies, 2 triangles, size equals bytes; the same bytes again give 200 `unchanged`; the panel cannot save over an export (`world_locked`); a changed scene is version 2; the versions list shows newest first with source; each version's file is byte exact; unknown version 404.
- A deploy key with write scope gets a ticket and can upload; a read-only key gets no ticket (401) but can list worlds.
- Stopped games: a locked game gets no ticket (`game_locked`), takes no world with an older ticket (423) and no file of the panel; a game of a suspended account gives `account_suspended` with `until`.
- 120 uploads in an hour: of 121 broken files with one ticket the last is 429.
- Rename (`name_taken` possible), delete (owner only), and both files of the world go to `storage_trash` due now and the sweep takes them. The sweep of the server may take them before the test looks, so `watch_trash()` puts a trigger on `storage_trash` that writes every object due now into a table `e2e_trashed`; `trashed(prefix)` counts them and `swept(prefix)` waits up to 30 s until none is left in the trash. `unwatch_trash()` drops the trigger.
Inner helpers `panel`, `ticket`, `upload`, `worlds`, `refused`, `save`, `file`.

#### `upload_world(cookie, game_id, file, name)`
Test helper: gets a ticket and uploads with engine unity; returns the JSON (raises on an HTTP error). Used by `sync.py`.

#### `arena(wall_x)`
A world file with a floor (top at y 0) and a wall across x at `wall_x`, near face half a meter before it. Used by `test_room_worlds` and `sync.test_web_sync`.

#### `test_room_worlds()`
Proves templates and worlds together:
- A template whose room code reads `ansekai.room.world` (nil without a world; with one, raycast down gives floor 0, a capsule cast to the wall gives x 4.5, a free path gives nil) and closes the room with the result. The helper `played(template)` opens a room and reads `rooms.result` from the database (up to 5 s).
- Template without a world has no `room.world`. A world of another game or a non-world is `world_not_found`; a panel world with no version cannot be published (`world_empty`); `worldId: null` removes it.
- The draft names the world and `liveVersion`; publishing keeps version 1. A new export (wall at 8) does not move rooms until the template is published again (new rooms still see 4.5, after publishing 7.5).
- A world page lists the templates that use it; deleting it while in use gives `409 world_in_use` with template names.
- After switching to another world, the first can be deleted; rolling back to a template version whose world is gone gives `world_gone`; a version without a world works.
- Purge: deleting a game and aging `deleted_at` 61 days makes the purge job set `purged_at`, remove `worlds`, `world_versions`, `cheat_logs`, its content (`content_bytes` goes to 0) and its deploy keys, while the files go to `storage_trash` (seen with `watch_trash()`) and the sweep takes them. The test waits up to 30 s for each. Then it asks PostgreSQL for every table with a `game_id`: none but those of the usage (`kept`) may still have a row of the game, and each must be named in `games.cpp`, so a new table can't be forgotten.

### `Ansekai/backend/tests/fuzz/CMakeLists.txt` — how the fuzzers are built

Only used when clang and `ANSEKAI_FUZZ` are on. Comments show the commands. Defines the CMake function `ansekai_add_fuzzer(name)`: one executable from `name.cpp`, linked with `ansekai_core`, warnings on, linked with `-fsanitize=fuzzer`. It makes `http_request_fuzz`, `websocket_fuzz`, `wire_fuzz`, `physics_fuzz`, `luau_fuzz`, `world_fuzz`, `picture_fuzz`. The comment mentions dictionaries `luau.dict` and `world.dict` and a seed folder `seeds/world`; the dictionaries and the seed folders exist next to the fuzzers (their contents are not covered here).

### `Ansekai/backend/tests/fuzz/check.hpp` — the `FUZZ_CHECK` macro

#### `FUZZ_CHECK(condition)`
If the condition is false it prints file, line and the condition text to stderr and calls `std::abort()`. Why not `assert`: it stays on in release builds. libFuzzer saves the input that caused the abort. Used in every fuzzer and in `machine.hpp`.

### `Ansekai/backend/tests/fuzz/http_request_fuzz.cpp` — fuzzes the HTTP request parser

Anonymous namespace helpers plus the entry point.

#### `inside(data, part)`
True if the view `part` is empty or lies fully inside the bytes of `data`.

#### `check_views(data, request)`
Checks with `FUZZ_CHECK` that method, path, query, body and every header name and value point inside the input (no copying, no dangling).

#### `use(request)`
Calls what the routes call, with names a client controls: `header`, `cookie`, `query_value` for several names, `header("Content-Length")`, `keep_alive`. The results are ignored; the point is that ASan sees no bad read.

#### `LLVMFuzzerTestOneInput(bytes, size)`
Copies the input into a `std::string` of exactly its size (so a read past the end is caught). Runs `ansekai::http::parse_request`; checks `consumed <= size`; on `ParseStatus::Done` checks `consumed > 0`, views, and `use`. Then runs `parse_head` (the head only, with a body size, as streaming routes read it) with the same checks. If both are Done, the head must agree with the whole request (method, path, query, header count, and `head.consumed + body.size == whole.consumed`). Returns 0.

### `Ansekai/backend/tests/fuzz/luau_fuzz.cpp` — fuzzes the Luau sandbox with any code

#### `LLVMFuzzerTestOneInput(data, size)`
Ignores inputs over 4096 bytes. Treats the bytes as Luau code and runs it through `fuzz::run_loop` twice-in-one: once at the top level and once inside `ansekai.tick(function(ctx, seconds) ... end)`, for 3 ticks of 1/60 s. Promise: the code must not crash the server, escape the sandbox, or exceed time and memory limits. Uses `-dict=tests/fuzz/luau.dict` and the seeds.

### `Ansekai/backend/tests/fuzz/machine.hpp` — shared loop runner of the code fuzzers

#### `fuzz::run_loop(source, ticks, seconds)`
Runs source code like a game loop machine. Steps:
1. On first use, `ansekai::db::configure` points the database to a non-existing socket with a 1 s timeout, so `ansekai.data` calls fail at once like a refusing database (the code sees an error). Nothing reaches a real database.
2. `ansekai::plugins::compile(source)`; a compile error returns (printed if `FUZZ_PRINT` is set).
3. Builds a `GameAccess` (all-zero game id, module `"plugins"`) and a `LoopMachine`; a load error returns.
4. Runs `ticks` ticks: phase `start` for the first, `tick` after; `seconds` per tick, rate 60, budget 50 ms.
5. After each step: `FUZZ_CHECK(machine.memory() <= 17 MiB)` (the machine limit holds whatever the code did) and `FUZZ_CHECK(!result.code.starts_with("fuzz-"))` (a promise made inside the Luau code, such as `ansekai.fail("fuzz-physics-not-finite")`, was broken). An `OutOfMemory` outcome stops the run.
Called by `luau_fuzz.cpp` and `physics_fuzz.cpp`.

### `Ansekai/backend/tests/fuzz/physics_fuzz.cpp` — fuzzes the physics API of game code

Writes a Luau program from the input bytes and runs it. Anonymous namespace helpers:

#### `class Bytes`
Reads the input byte by byte. `empty()` is true at the end; `next()` returns the next byte or 0 past the end (so generators never fail).

#### `number(bytes)`
Picks a Luau number expression: one of 19 fixed nasty values (0, -0, 1e-300, 1e300, 3.4e38, 2^53+1...), `(0/0)`, `math.huge`, `(-math.huge)`, any float from 4 bytes (NaN and infinity mapped to Luau expressions), or a small integer.

#### `vec(bytes)`
Picks a vector the way code might write it: a 2-list, a map `{x,y,z}`, a list with a string in it, a bare number, or `vector.create(...)`.

#### `motion(bytes)`, `flag(bytes)`
Pick a motion string (`static`, `dynamic`, `kinematic`, an invalid one, nil, or a number) and `true`/`false`.

#### `options(bytes)`
Builds a body option table: a mask byte selects `size, position, rotation, velocity, spin, radius, height, length`, a second byte may add `motion`, `mass`, `friction` and `restitution`, and `sensor`, `bullet`, `fixedRotation`.

#### `world(bytes)`, `body(bytes)`
Give `W[1..6]` and `B[1..16]` references (tables in the generated program for worlds and bodies).

#### `call(bytes)`
Picks one of 22 API calls: make a 3D or 2D world (`ansekai.physics.world`, `ansekai.physics2d.world`), `addBox/addSphere/addCapsule/addCircle`, `step`, `raycast`, `contacts`, `body(id)`, `bodyCount`, `setPosition/Rotation/Angle/Velocity/Spin`, `addForce/addImpulse`, `moveTo`, `remove`, a read of every getter (also using a removed body), or dropping references and calling `collectgarbage()`.

#### `LLVMFuzzerTestOneInput(data, size)`
Generates up to 64 calls, each wrapped in `try(function() ... end)` (a `pcall`, so an error is just the API's answer and the next call goes on). Every third call goes to the per-tick part, the others at the top. The program ends with `ansekai.tick(...)` that runs the per-tick calls, steps all worlds with the tick seconds, and then checks a promise: every position, velocity and spin of a valid body must be finite, otherwise `ansekai.fail("fuzz-physics-not-finite")`. (Reason in the comment: a NaN in a position would go on to every player of the room.) Setting environment variable `FUZZ_PRINT` prints the generated source. Runs `fuzz::run_loop(source, 4, 1.0/60)`.

### `Ansekai/backend/tests/fuzz/picture_fuzz.cpp` — fuzzes the pictures of mails

A developer can put any file up as a picture for a mail, so the reader of PNG has to take every byte there is.

#### `number(value)`, `chunk(name, data)`, `packed(lines)`
A number of four bytes, a chunk of a PNG with its right sum, and lines packed with zlib.

#### `file_of(input)`
Picks by the first byte what the rest is: a whole file, the chunks of one that get their sums here, or the head and the lines of a small picture of 40 points on a side at most. So the fuzzer gets past the sums and past zlib, where most random bytes end.

#### `LLVMFuzzerTestOneInput(data, size)`
Gives the file to `clean_png` and `read_png`. Promises: what `clean_png` keeps is 1200 points on a side at most. A picture `read_png` takes has exactly the points its sides say, reads back the same after `write_png`, and `cut_to` gives one with at least one point and the right number of bytes. The first bytes of the input (`kMaxQrText`) are also the text of a QR code. With a short input that is a picture too, the picture is drawn into that code as its logo, and the result reads back the same. No dictionary and no seeds: `file_of` writes good heads by itself.

### `Ansekai/backend/tests/fuzz/websocket_fuzz.cpp` — fuzzes the WebSocket frame reader

#### `LLVMFuzzerTestOneInput(bytes, size)`
Copies the input; loops calling `ansekai::http::read_frame` until it is not `FrameStatus::Done`. For each frame checks: `0 < consumed <= data.size()`; payload at most `kMaxSocketMessage`; payload smaller than consumed; control frames (Close, Ping, Pong) have at most 125 bytes and are never split (`last`). Then `make_frame(opcode, payload)` (the server's unmasked frame) must be at least payload + 2 bytes long and end with the payload. Removes the consumed prefix and goes on.

### `Ansekai/backend/tests/fuzz/wire_fuzz.cpp` — fuzzes the room binary format reader and writer

#### `has_nan(value)` / `depth_of(value)`
Helpers on a JSON value: any NaN inside (NaN never equals itself, so such a value cannot be compared after a round trip); nesting depth.

#### `LLVMFuzzerTestOneInput(bytes, size)`
Runs `wire::Reader::skip` and `wire::Reader::json` on the same bytes. Promises: if reading works then skipping works; both end at the same offset and the skipped view equals the first bytes. (Reading refuses text that is not UTF-8; skipping passes bytes on as they are, so skip may succeed when read fails.) A read value is written with `wire::Writer::json` and `dump()` runs (every read text is UTF-8, so it is valid JSON too). If the value is deeper than `wire::kMaxDepth` the test stops (a deepest value goes out one level too deep and is refused like any other). Otherwise the bytes read back must succeed, be done, and equal the value (unless NaN).

### `Ansekai/backend/tests/fuzz/world_fuzz.cpp` — fuzzes the world file reader

#### `data()`
Makes a fixed binary block for inputs that are only a JSON: 512 floats (values from -2.0 up in steps) then 512 small uint32 indices (0 to 5). It lets the parser get past its first checks.

#### `file(json, after)`
Builds a full world file: `AWLD`, format 1, JSON length, the JSON, padding to 4, and the data `after` it.

#### `file_of(input)`
Picks by the first byte what the input is: `w` means the rest is a whole file with its head, `d` means the JSON and the data with a line break between them, anything else is the JSON before the fixed `data()`. So the fuzzer also reaches the head, the offsets and shapes that share data.

#### `within_limits(world)`
Adds up the vertices, samples and points of the bodies of an accepted world and checks them and its triangles against `kMaxVertices`, `kMaxSamples`, `kMaxHullPoints` and `kMaxTriangles`.

#### `LLVMFuzzerTestOneInput(input, size)`
Calls `ansekai::worlds::parse` on `file_of(input)`. A refusal must carry a non-empty message. If accepted, the world must be `within_limits`, and `worlds::build` must either work with at most `kMaxShapeMemory` or give a non-empty message; and `worlds::write` of the world must parse again with the same number of bodies and objects. Uses `-dict=tests/fuzz/world.dict` and the seeds in `seeds/world`: `box.json`, `convex_mesh.json`, `heightfield.json` and `objects.json` for the JSON alone, `shared_data` (`d`: a JSON with its data) and `whole_file` (`w`).

### `Ansekai/backend/tests/fuzz/seeds/luau/*.luau` — starter scripts for `luau_fuzz`

Each is a one-line hostile script, a starting point for the fuzzer:
- `api.luau`: calls the API (`ansekai.log`, `data.get` with bad input, `cache.set`, `rooms.list`, `ansekai.fail`).
- `buffer.luau`: writes at the end of a 1024 byte buffer, a write that crosses the end, a 2^31 buffer.
- `coroutines.luau`: a coroutine that yields a billion times, called a million times.
- `loop.luau`: `while true do end` (tests the time budget).
- `memory.luau`: a million 1 MB strings (tests the memory limit).
- `metatables.luau`: an `__index` that calls itself forever with longer keys.
- `physics.luau`: a world with `maxBodies = 4`, add sphere, step, remove, then use the removed body.
- `recursion.luau`: endless recursion under `pcall`.
- `sandbox.luau`: tries `setfenv`, writing globals and library tables, replacing `ansekai.data`, `loadstring`.
- `strings.luau`: huge `string.format` widths, `string.rep` 2^30, `gsub` with growing replacement.
- `tables.luau`: `table.create(1e7)` and `table.sort` with an inconsistent comparator.
- `utf8.luau`: invalid code points and invalid UTF-8 bytes.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| Plan used by sync/world tests | `live` | needed for rooms with sync |
| Plan used by usage test | `studio` (49 dollars, 50000000000 byte account limit) | |
| `cacheMemoryLimit` (studio, new game) | 32000000 | live cache memory limit |
| World upload max size | 32 MB (`33 * 1024 * 1024` is refused with 413 `world_too_large`) | |
| World limit per game | 20 | `limits.worlds` |
| Bodies per world | 16384 | 16385 refused |
| Status days | 90 | days shown by `/api/site/status` |
| Doc body size | 100000 fits, 125000 refused | |
| `docsUrl` | max 300 chars (300 `a` after a host is refused) | |
| Incident title | 120 chars max | |
| Payments note | 500 chars max | |
| Gift months | 1 to 120 | 0 and 121 refused |
| Admin path | 16 hex chars | hidden path in `X-Ansekai-Admin` |
| Pre-flush wait in usage | 5.5 s sleep | counts reach the database |
| Machine memory promise (fuzz) | 17 MiB | `FUZZ_CHECK(machine.memory() <= 17*1024*1024)` |
| Fuzz tick | budget 50 ms, rate 60, ticks 3 or 4 | `run_loop` |
| `luau_fuzz` input limit | 4096 bytes | larger returns 0 |
| `physics_fuzz` calls | at most 64 | per input |
| `picture_fuzz` drawing | input under 60 bytes | a longer one makes a QR code too, but it isn't drawn |
| Wire tags | 0 null, 1 false, 2 true, 3 int, 4 double, 5 text, 6 list, 7 map, 8 vector | `wire_value` |
| Room packet kinds | `0x81` request, `0x91` reply, `0x92` event, `0x85` move, `0x95` snapshot | Player class |
| `FUZZ_PRINT` | environment variable | prints the generated or failing code |

## Things that bite

- Order of the tests matters. `test_setup` must run first (it makes the admin); `test_site`, `test_docs`, `test_status`, `test_pre_registration`, `test_numbers` receive `(admin, path)`. `test_site` ends by restoring the region, name and public settings; other tests assume them.
- `test_site` leaves the site in a given state: public and landing open, sign in and sign up closed at one point and then reopened. If you add a step in the middle, keep in mind that several settings are restated with `settings(...)` because a missing setting keeps its old value.
- Timing tests use real time: `test_usage` sleeps 5.5 s for the counter flush; `test_status` and `test_numbers` rely on the main counting "every minute" being one second in test mode; sync tests send moves in real time (`clock + frame/30`) because the server never lets a client claim more time than passed. On a slow machine they can be flaky.
- Sync tests assume the room clock equals the machine wall clock (test runs on one machine).
- Moves with an old epoch are dropped on purpose; after a correction a test must switch to the new epoch.
- `hero_to` and `take_ball` stop on a correction; do not reuse the epoch afterwards.
- `wire_quic_varint_bytes` only supports values under 2^30.
- `sql` and `main_sql` use `psql` and write straight into tables (`users.storage_bytes`, `status_days`, `rooms`, `games.deleted_at`). A failed test can leave these changed; each test builds its own accounts so it should not matter between tests.
- Fuzzers: any `FUZZ_CHECK` failure aborts, so only promise things that must always hold. In `wire_fuzz` skip may pass invalid UTF-8 where read refuses, that is why the first check is `skips || !reads`.
- `machine.hpp` points the database to a dead socket, so never rely on `ansekai.data` working in a fuzzer.
- Do not edit a seed to need a database or network.
- The Luau promise names start with `fuzz-`: `run_loop` fails on any result code with that prefix.
- `test_web_sync` silently skips without node or a built Web SDK, so a green run does not prove the SDK works.
- `world_fuzz` expects `parse` to give an error text whenever it fails; an empty error message is a finding.

## How to change it

1. **Add a new e2e test.** Write `def test_x():` in the right file (or a new file in `tests/e2e/`), use `new_account`, `give_plan`, `create_game`, `call`, `check`. Then add `Step(module, module.test_x)` in `e2e/__main__.py` in the right place (tests that need the admin use `needs="admin"` and take `(admin, path)`; remember to import a new module there).
2. **Add a new sync check.** In `e2e/sync.py` make a template with a Luau source (use `ansekai.on("cheat", ...)` and `ansekai.realtime.set` to read results with the inner `read` helper), publish it with a world from `course()` or `playground()` (or a new world function using `worlds.world_file` / `world_file_with_objects`), open a room, make `Player`s with `enter`, and use `Player.call`, `move`, `listen`, `events_named`, `last_seen`.
3. **Add a new world refusal case.** In `test_worlds` add a `refused(world_file(...), "text of the message", "why")` line. Build bad numbers with `floats` / `uints`. The message text must match a part of the server's `message`.
4. **Add a wire type.** Update `wire_value` and `wire_read` in `e2e/wire.py` together (a new tag in both), and keep it in line with the server's `ansekai::wire` reader and writer and `wire_fuzz.cpp`.
5. **Add a new fuzzer.** Create `fuzz/<name>.cpp` with `extern "C" int LLVMFuzzerTestOneInput(const uint8_t*, std::size_t)`, include `check.hpp`, use `FUZZ_CHECK` for promises, add `ansekai_add_fuzzer(<name>)` in `fuzz/CMakeLists.txt`. For Luau-like fuzzers, call `fuzz::run_loop` from `machine.hpp`. Add seeds under `fuzz/seeds/<name>/`.
6. **Add a Luau seed.** Drop a one-line `.luau` file in `fuzz/seeds/luau/` aiming at a limit (time, memory, recursion, sandbox escape).
