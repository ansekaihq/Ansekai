# backend-tests — part 4: network, OAuth/MCP, operations and player tests

## What this part is

These four Python files are end-to-end (e2e) tests of the Ansekai backend. Ansekai is the game backend server (accounts, games, players, rooms, plugins). "e2e" means the test does not call functions inside the server. It starts a real server (and real extra servers) and talks to it over HTTP, WebSocket, UDP and TCP, like a real game client or a real admin would. All the files live in `Ansekai/backend/tests/e2e/`.

Words you need:

- **main**: the first server of a network. It owns the admin panel, the website and the main database.
- **node**: another server that joins the network of the main. A node only runs games and rooms. It has no panel and no site.
- **member**: any server in the network (the main or a node).
- **home**: the member that stores a game's data (players, saves, files). A game picks a region when created and its home is a server of that region.
- **region**: a named place ("Default", "Europe"). The main is in "Default", the test node is in "Europe".
- **gossip**: small signed UDP packets that members send each other to say "I am alive". The test talks to it on `GOSSIP_PORT`.
- **peer port**: the TCP port (node port plus 6) where members call each other.
- **room**: a short match run by a template of Luau code on a server. **plugin**: Luau code that runs on the home, in one database transaction. **loop**: the per-tick code of a room (its "ticks" are billed).
- **Luau**: the small scripting language the game code is written in.
- **OAuth / MCP**: OAuth 2.1 lets a program (for example an AI assistant) act for an account with limited rights. MCP is the protocol AI assistants use to call tools; the server exposes it at `/mcp`.
- **Self packet, Kumi, Kura, Tsunagi**: not used in these files.

The files are:

1. `network.py`: the biggest. It tests how a main and nodes join, talk, get updates, get attacked by forged packets, and how games, quotas and holds behave across servers.
2. `oauth.py`: tests OAuth for programs and the MCP server.
3. `operations.py`: tests the admin "Operations" page (store versions, AWS costs, servers), with a fake outside world.
4. `players.py`: tests player tokens, guests, Google sign in, guest cleanup, the player list, panel actions on players and Player Data (the key-value saves of a player).

## How it works from start to finish

`__main__.py` (not part of this chunk) builds a list of `Step(...)` entries. Each step runs one `test_*` function in order. The functions are plain functions that call `check(condition, "what it proves")` from `harness.py`. `check` prints `FAILED in <test>: <name>` and exits the whole process with status 1 on the first failure. So a test function is a list of claims, and the first false one stops the run.

Order in `__main__.py` (as read): `players.test_tokens`, `test_player_goes_while_it_writes`, `test_guests`, `test_google_players`, `test_guest_cleanup`, `test_player_list`, `test_player_actions`, `test_player_data`, then `oauth.test_oauth`, `oauth.test_oauth_ends`, `oauth.test_mcp`, later `oauth.test_docs_mcp` (after `website.test_docs`, it needs the admin), then the network group `network.test_network` (which runs most of the other network tests itself), `network.test_scylla_login`, `network.test_releases`, `network.test_rollouts`, then the alerts tests, then `operations.test_operations`. The ones that need the admin cookie are declared with `needs="admin"`.

```
__main__.py
  |-- operations.start_fake()       fake GitHub/npm/stores/AWS on port 4145
  |-- server environment includes operations.environment()
  |
  |-- Step test_network(admin, path)
  |      |-- starts real nodes (start_node), joins them, kills them
  |      |-- test_homes -> test_room_network -> test_databases -> test_peer_transports
  |      |   -> test_peer_strangers -> test_quotas -> test_delete_games
  |      |   -> test_holds -> test_updates -> test_member_keys
  |      |   -> test_gossip_attacks   (called from inside)
  |-- Step test_releases, test_copies, test_files_in_copies, test_rollouts, test_two_of_one_server
  |-- Step test_operations
```

Helpers that these files take from other files (through `from harness import *`, `from clients import *`, `from wire import *`):

- `call(method, path, body, cookie, content_type, extra, base)` returns `(status, headers, text)`. `extra` adds headers. `base` picks the server (default the main, `BASE`).
- `new_account(email)` makes an account and returns its session cookie. `give_plan(cookie, plan)` sets a plan (returns the HTTP status). `create_game(cookie, name)` returns `(status, headers, text)`. `game_detail(cookie, id)` returns the game's JSON.
- `main_sql`, `node_sql`, `sql(database, text)`: run SQL with `psql` on the main or node database and return the text. `cql`, `scylla_rows`: the same for ScyllaDB (the replicated database for usage).
- `start_node(index, ...)`, `stop_node(process)`, `start_node_again(process, index)`: run a real node process.
- `Socket`, `UdpLink`, `open_link`: clients for WebSocket and UDP.

## Files

### `Ansekai/backend/tests/e2e/members.py` — a member that is broken or in wrong hands

#### `raw_public(private)`, `wait_for(condition, what, seconds=15)`
The public half of a key as hex; and a loop that asks until something is true or fails the test.

#### `class Member`
A server of the network that the test plays. It joins the main with a code, under `http://127.0.0.1:<PORT + offset>` (50, a test whose member was taken out for good leaves the next one another), and has its own key and certificate. `answer(path)` is what it answers over HTTP: status, headers and body, or `None` for bytes that never end. Three threads run: an HTTP server, gossip (a ping every second, an ack for each ping, every message kept in `packets`) and the peer port, which answers the hello of a real member and then reads nothing, or with `hangs_up` takes the first call and goes away. `say` sends one packet of gossip, `itself` is the state a packet starts with, `hello` opens a connection to the peer port of the main like a real member does.

#### `test_broken_member(admin, path)`
In this order: a game opens on the member; an answer goes on as data with `nosniff` and `sandbox` and without its cookie; pages, scripts and a redirect give 502 `node_failed`; the bytes of a file come as an attachment; an endless answer is cut off below 64 MB and gives `node_down`; fourteen big calls to a member that stopped reading all end in time, a request from another address isn't held up and no call arrives twice; fields of wrong types in gossip leave the main answering; the certificate of the main leaves its packets once the member has it, and the news of another server comes with its certificate in packets of 1,400 bytes at most; the main asks for a name it doesn't know; it goes on above a higher number about itself and writes that down, one that is made up is ignored; the seventeenth connection of the member is refused; and once the admin takes it out the panel, the ticket, the players and the jobs of the main leave it alone and its connections close.

#### `test_member_trips(admin, path)`
The member runs a room of a game of the main, and the test sends its trips to `/api/network/rooms/batch` with `member_call`. First the member hangs up on calls: opening a room gives `region_unavailable` and nothing about a start came over HTTP. Then numbered trips with `data.increment` as writes, so a write that is done twice shows: the same write with the next trip counts once, trips 3 and 4 after trip 4 get 503 and do nothing, the name `second` starts from one and a trip of `first` after it is late, a trip without a number runs. A session of `psql` holds the row of the game while two trips come; both run in order and the newer value stays. A trip with only a lease makes a call from before it late. Changes from before a start of the member, still on their way, don't go over the ones it makes under its new lease. At the end leases: one token 15,000 times in `keep` comes back once and quickly, three changes with a bad key or a value that is too long don't stop the fourth, and `release` takes the row away.

#### `test_older_member(admin, path)`
The member speaks format 2 and signs its trips like 1.18 does, over plain HTTP. Two trips while a session of `psql` holds the row of the game are both written. While the database is away a trip hears nothing at all, neither an answer nor the end of the connection, and a beat hears 503; the same trip is written once the database is back. A trip that is too long for HTTP hears nothing either, one of a server of now is refused at once.

#### `test_silent_region(admin, path)`
The member takes the start of a room and answers after 25 seconds. A plugin opens six rooms there: the call comes back in under 3.5 s, the next run doesn't wait, the member is asked three times at most, and every record is closed with a line in the logs. After that `rooms.create` gives `region_unavailable` at once.

#### `test_failing_writes(admin, path)`
A session of `psql` holds a player longer than a write waits: the answer says how far the writes got (`written`), the one before it is saved, and with a later trip every one is written once; one that is wrong for good is told once. One that is always too slow is given up at its second try. The same with the database away and with one that ends its connections during twenty trips.

#### `test_calls_beside(admin, path)`
While a write of a trip meets a held row, calls that have nothing to do with it have their answer at once, one about the same player comes back as null. The write comes again for twelve seconds without being given up, until a call waits for it. A server that takes no parts, with names for its trips and without, has all others of its writes done once. The same with changes of a player the member holds. A write that was stuck leaves no mark for one minutes later.

#### `test_writes_in_parts(admin, path)`
The other side: the member is the home of a game and says that two of five writes are done. The room's server brings the others again, and with them the call that waits for them; every write comes through once and in order.

#### `test_busy_row(admin, path)`
Three sessions want the numbers of a game after each other all the time, each for 0.6 seconds. For 42 seconds a room counts one up every half a second: every one is there in the end and none is given up.

#### `test_silent_server(admin, path)`
The member takes calls to close a room or add a player and says nothing. A run that closes seven rooms is over in 1.5 seconds with the requests in the records, the member is asked a few times only, and a run that adds six players ends within 11 seconds.

#### `test_close_and_write(admin, path)`
Code ends a room on another server and writes in the same run while that room writes: neither waits for the other.

#### `test_many_starts(admin, path)`
Code opens forty rooms on a server 150 ms away: a player of the last one gets in within 5 seconds, and the next run still waits for its room. Of twelve players of a room far back in line two wait and the others hear `busy` at once. A game with twelve rooms on their way is deleted at once, each of them has its request in the record.

#### `test_lost_answers(admin, path)`
The member holds players and doesn't answer: an increment of a client ends with `connection_lost` and isn't counted at home, a set is. A second member that wants eight of these players has its answer in under 8 s. A beat that comes three times with the same total is counted once, one without a total counts as it is.

#### `test_slow_games(admin, path)`
The member is the home of five games with rooms on the main and answers the trips of four of them after 11 seconds. The fifth one goes on: no two of its trips are more than 2 s apart.

#### `test_slow_worlds(admin, path)`
The member needs longer than a minute for rooms with a world. A room of another game starts there meanwhile and after the main gave up on the big one, only the game with the world gets `region_unavailable`.

#### `test_home_starts_again(admin, path)`
The main takes a trip and a beat and starts again. The same ones come once more with one write on top: every write and the use of the room count once.

#### `test_join_while_it_starts(admin, path)`
The member needs 1.2 seconds to start a room. A player who joins meanwhile is sent there after the start and gets a ticket. Ten guesses of an id while another room starts are answered at once.

#### `test_home_takes_less(admin, path)`
The member is the home of a game and refuses every trip above 60,000 bytes with 431. It is busy at first while a room here writes 150 big values and 450 tiny ones: all of it arrives in shorter trips after a few refusals.

#### `test_member_quic(admin, path)`
Speaks QUIC to the peer port with `aioquic`. aioquic has no call for a secret of the connection, so the test keeps the exporter secret when the handshake derives its keys and makes the signature of the hello from it. A call to `/api/site` is answered, again after five seconds, then the admin takes the member out and the connection closes within eight seconds.

#### `test_far_clock(admin, path)`
Restarts the main with a number of gossip a month ahead in its database. The member says that the main is suspect at exactly that number, and the main goes one above it. Then the database forgets the number: the claim alone and a higher number with the wrong signature change nothing, the claim with the signature the main made itself brings it above that number again.

#### `test_forgotten_member(admin, path)`
A session of `psql` holds the row of the member. The admin forgets the member, which waits for the row, then the member goes quiet, so the main writes its new state and waits behind that. Nobody who waits there holds the settings of the server. When the session ends the row has to be gone and stay gone, and a fresh server joins under the same name.

#### `test_member_addresses(admin, path)`
Somebody at another address of the machine (`Elsewhere`, `127.0.0.66`) sends fresh packets of a member again. The main asks him a few times who he is and goes on to ask the member where it is. Then he answers with the key of the member, like one that passes packets on: the member answers where it is too and stays there. Only when the real one falls silent he becomes its address, his address stands in the file for the firewall within a minute and the member is alive again. Another member gets a note with his address, made under the key of gossip of now. The admin takes the first one out, the key changes, and the address leaves the file although the note is still there.

### `Ansekai/backend/tests/e2e/new_games.py` — which servers take new games

#### `test_new_games(admin, path)`
Plays three servers with `Member`, the first one answered no in its setup. A region without an open server isn't offered and answers 409 `region_closed` with the open ones. Only the admin switches, with a server of the network and a yes or no, and no news of the network turns the switch. A row the network brings back by itself has the switch off. The games of a closed server go on. With the main closed a call without a region goes to the open one, with all closed every way to make a game answers 409 `new_games_closed`: the panel, a jam (its place stays free), a program and an assistant over MCP. At the end the races: `psql` holds the row of an account while its game is made and the admin switches the picked server off meanwhile, so the game goes to another one or nowhere; and the switch waits for a game that is being written.

### `Ansekai/backend/tests/e2e/office.py` — a main that comes back out of a copy

`RootKey` is the computer of the owner: a root key without a password and the real `deploy/paper.sh`. `Network` starts a main and nodes on the databases of the nodes, sets them up and has helpers for accounts, games and subscriptions. `copy_of` and `put_back` are `pg_dump` and `pg_restore`, `restoring` writes the folder a restore leaves on the new machine, `command` runs the program with an option like `--after-restore`. `start_on` starts a server on a database that is there already: on the ports it had it is the same machine, on others a second one with files of its own.

#### `test_office_papers`, `test_office_restore`, `test_office_own_name`, `test_office_cut_off`, `test_office_alone`, `test_office_late_server`, `test_office_node`, `test_office_late_events`, `test_office_signed_out`, `test_office_slow_node`
What each proves stands in [ARCHITECTURE](../../../backend/tests/ARCHITECTURE.md#e2eofficepy). They stop the servers of the network with a signal (`SIGSTOP` is a line that is cut: a connection opens and nothing answers) and count what the Paddle of the tests was asked to charge (`charged`). `ANSEKAI_OFFICE_CHECK` is a second in the tests, so what takes minutes elsewhere takes seconds here.

### `Ansekai/backend/tests/e2e/network.py` — members, gossip, rooms across servers, quotas, holds, releases, rollouts

This file has 15 test functions and 5 small helpers. It imports a lot (crypto, sockets, subprocess) because it forges packets. Its imports end with `import worlds` (used once, in `test_room_network`, to upload a world file) and the three star-imports. All of these tests need the whole test setup (a main, ScyllaDB in a docker container, a second and third Postgres database for nodes, `NODE_DATABASES`). Other names used and defined in `harness.py`: `MAIN_NAME` (the main's address as other members know it), `GOSSIP_PORT` (4105), `PEER_PORT` (4107), `BASE`, `DATABASE`, `ADMIN` (psql admin arguments), `server_environment`, `SCYLLA_KEYSPACE`, `SCYLLA_CONTAINER`, `PANEL`.

#### `test_network(admin, path)`

The big story test. `admin` is the admin cookie, `path` is the hidden admin path (sent in the header `X-Ansekai-Admin`). It is called once from `__main__.py`. It has inner helpers `network`, `join`, `admin_call`, `setup`, `late_pending`, `statuses`, `wait_until`, `ask_key`, `shared`, `remote_down`, `region_outage`, `n9_status`. Each claim, in order:

- The setup made a network: the page gives its id (12 hex), no open codes and no key; the main is the first member (role main, status alive); the network page is admin-only (wrong admin path gives 404).
- A join code (`join_code`) has the shape `ansekai-join:<id>:<64 hex>:<ticket key of the main>:<name of the main>`; the database has only its SHA-256; only the admin makes one.
- Joining (`POST /api/network/join`): a wrong code, something that isn't one, the network key and a code of another network give 403 `wrong_join_code`; names that are no address of a server (`-o.example.com`, a path, a user before the host) give 400 `invalid_name`; the main's own name gives 409. A code for one name lets no other in, one that was taken back (`uninvite`) or is over an hour old opens nothing. A node that supports only formats 5 to 6 gets 426 `protocol_unsupported`. An `X-Ansekai-Protocol: 9` header gets 426. The network page shows software "1.25.0", format 3 and protocol `[2, 3]` for the main (note: the version number is written in the test, so a version bump breaks it).
- A node started with `ANSEKAI_INSECURE_NETWORK=false` refuses a main over plain HTTP and a name that is an IP (`insecure_name`).
- A normal node: `/api/setup` from an outside client address gives 404 (setup is local only); text that is no code gives `invalid_code`; a main that doesn't answer gives `main_unreachable`; `<b>` as region gives `invalid_region`; a wrong code gives `wrong_join_code`; a code with another key of the main gives `main_unreachable`, whatever the server at that address answers; a good setup gives 201 with the member list; a second setup gives 404.
- A node has no site: `/api/site` says `role: node`; `/api/games` and `/api/auth/login` give 404; the player login route exists (401 for a bad key).
- The main knows the node. Changing the main's name gives 409 `name_locked`.
- Calls `test_homes`, then inserts a room row on the node and waits until the main's `/api/site/numbers` "matches" equals main count plus node count. `/api/network/numbers` on a node gives 404 for outsiders.
- Calls `test_room_network`, `test_databases`, `test_peer_transports`, `test_peer_strangers`, `test_quotas`, `test_delete_games`, `test_holds` (returns the possibly restarted node), `test_updates`.
- Stops the node, creates a game while its home is down (status 202, `pending`, `game_pending` on its page), restarts the node and waits until the main opens the game.
- A code that was used opens nothing anymore. A second node joins from `.env` values (`ANSEKAI_NETWORK_KEY` with a join code, `ANSEKAI_NODE_NAME`, `ANSEKAI_REGION`). A node admits nobody (`not_the_main`), and a good code under a taken name gives 409 `name_taken`.
- Gossip carries the second node to the main (`statuses`). `test_member_keys` runs. Stopping the second node makes it `dead` within 25 seconds while the first stays `alive`. A forged UDP "alive" for the dead node with a higher incarnation, signed by another member, is ignored. After restart it is alive again (a higher incarnation wins). `test_gossip_attacks` runs.
- Admin removal: `POST /api/admin/network/remove` returns `{"removed": name, "games": 0}`; the gossip key changes and is handed to the others at once; the network secret turns too and the others have the new one; a removed name cannot join again and gets no code (`name_removed`); `ask_key` (`POST /api/network/key`, HMAC proof of the node secret and a signature with its key) says `removed` for the removed node, works for the first node and lists the forgotten members, gives `wrong_proof` for a bad secret or for the secret without a signature, and a secret alone gives 403 when it tries to set a new member key. Gossip goes on with the new key.
- New shared keys (`POST /api/admin/network/renew`): the gossip key and the network secret change on the main and on its node at once. A code that failed before still admits "n9.example.com"; the name stays with its server after that (`name_taken`).
- The home node stops: the panel sees `down`, an incident with cause `region_down` opens on `/api/site/status` and `operational` becomes false, the game page gives 503 `node_down`, games of other servers still work.
- In `finally`: stops the node, drops the node databases. Afterwards: n9 (which only joined by a call and never ran) must become suspect or dead, and a new game must still be created on a server that answers and open.

Side effects: starts and kills processes, writes to databases, sends forged UDP. Risk: many timing waits (up to 70 s in `test_homes`), so it is slow.
Before the node starts again a record of deaths is written beside its files: the main shows what rests there, and the admin lifts it through the main only.

#### `test_main_moves()`
A main and two nodes of their own, under names of `harness.Names`: a file in the place of `/etc/hosts` that only these servers read (`unshare`, or the real file when the tests run as root in a container). The name of one node leads where nobody listens, so it can only be reached after it wrote first. The name of the main is led to another address of the machine where the test listens and sends every packet on to the others: nobody takes it for the main, and the places members answered from stay in the file for the firewall. The main comes back at a third address without a note of where the others were, and everybody has it again within 90 seconds, without a restart. Then it moves once more without a break.

#### `test_updates(admin, path, node, node_url)`

Proves the "update drain" works. A node that is asked to take a new release opens no new rooms, lets running rooms end, and installs when they are gone. The request comes as a file `<node files>/update/request.json` (written by `ask(deadline)`, simulating `release.sh`); the node answers with `status.json` holding a `rooms` count. Steps:

- Make an owner, plan `live`, game, email/password method, a player, a room template `upd` whose `ansekai.stop` handler adds 1 to the `upd/stopped` realtime value, publish it, select regions Europe then Default.
- Open two rooms in Europe (`empty` and `busy`); a player joins `busy` through a WebSocket ticket; `hello` shows the player is in.
- Before the request, `member()["update"]` is None and moving the deadline gives 409.
- After `ask`, the main learns through gossip (`update` is set), status.json says 2 rooms, the region list for players hides Europe, and a new Europe room goes to Default on the main. With only Europe picked, opening gives 503 `region_updating`.
- The empty room closes with reason `update`, its `stop` handler ran and its data reached the home; the busy room goes on.
- The admin sets the deadline to now (`POST /api/admin/network/update`); the player gets a `room.closed` event with reason `update`; status.json shows 0 rooms.
- Removing request.json makes the node take rooms again (new Europe room runs on the node) and status.json disappears.
- Stopping the node ends its rooms with reason "the server stopped", the home hears it at once, and `stop` ran before the server went. Restarts the node and returns it.

Returns the new node process (the caller must keep using it).

#### `test_peer_transports(admin, path, node_url, remote_game)`

Proves members can call each other over TCP, QUIC or HTTP and the routes do not care. Reads `/api/admin/network` (default `transport` is `tcp`, node `peerPort` is node port plus 6), `pick("pigeon")` gives `invalid_transport`. For each of tcp, quic, http: sets it with `POST /api/admin/network/transport`, reads the game 3 times from the main (which forwards to the node) and checks the per-transport `calls` counter grew by at least 3 and `fellBack` did not grow. Ends back on TCP.

#### `test_peer_strangers(admin, node_url, remote_game)`

Proves the peer port is safe against strangers. Opens 300 plain TCP connections without a hello; no more than 256 may stay open (`held <= 256`); a connection that sends HTTP garbage is closed at once; members still reach each other; all silent connections are closed after a few seconds. Helper `closed(connection)` returns True when a non-blocking recv returns empty or an OS error. Cleans all sockets in `finally`.

#### `test_room_network(node_url)`

The longest test: a game of the main runs rooms on a node of another region. Helpers: `player`, `panel`, `client`, `listing`, `read`, `wait_for`, `say` (send one WebSocket message and wait for its reply, buffering events), `event` (wait for a named event), `outside`, `steps`, `graphs`, `flag`, `held_again_after`. The template `far` (Luau) counts ticks in realtime data, increments player data `steps`, answers messages, uses the cache. Claims:

- Regions: only Default is picked at first; opening or matching in Europe gives `region_not_allowed`; picking two regions works; a Solo plan picking two gives 403 `too_many_regions`; the SDK region list is `Default` and `Europe` (with the node as its "probe" address to ping).
- A Europe room runs on the node, the record stays on the main, the code reads and writes the game's data through the main, the panel sees `node`. The join returns the node url and a ticket that only the node accepts (the main gives 401, the node gives 101 WebSocket).
- Member-call checks (`member_call` signed with `member_private`): a member that is not the home mints no ticket (404) and cannot close a room; the home (main) can. A member asks the main for the home of a game (`/api/network/rooms/home`). A member that only claims to be home cannot start a room (`/api/network/rooms/start` gives 404). A member can use `/api/network/rooms/batch` only for games it currently runs a room of (a room closed an hour ago gives 404).
- Data: the node holds the player's data ("lease" in table `data_leases`) and sends changes later; a home read still sees them. Errors come back from the home (`badKeyFailed`). Tick writes arrive in order and keep coming. A panel write on the home reaches the node's copy by itself. Steps count on, a write on the home (steps 100000) goes to the node and counting continues; an old `version` gives 409. A plugin `buy` reads and writes in one transaction and the data comes home and goes back to the lease. A Cache key changed on the home reaches the node's copy; the test prints the delay and demands the middle delay under 0.5 s. The lease wait gets longer each time the home takes data back (second wait more than 1 s longer than the first).
- Cloud save space: with `users.storage_bytes` set close to the limit (500000000000 - 8000), an 11000-byte write on the node is refused with `storage_full`, a 100-byte write passes; the value is restored in `finally`.
- Graphs: the main's `/api/game/metrics` counts the node room, players, ticks and bytes sent and received. Players and logs reach the home.
- Closing: panel close goes to the node and the player hears `room.closed` with reason `panel`. Matching in a region opens a room there; a player can create a room there and others list it; a plugin using `ansekai.rooms.create` can open a room in Europe. All rooms are closed at the end.
- World files: uploads a world (`worlds.upload_world`, `worlds.arena(5)`), the panel can download it through the main (starts with magic bytes `AWLD`), a member without a room of that world gets 404 from `/api/network/worlds/piece`, and a room on the node with that world runs a `castShape` and stores `{"wall": 4.5}` as its result.

#### `test_homes(admin, node_url)`

Returns `{"local": id, "remote": id}`. Gives the admin plan `live`. Claims: the main writes `ANSEKAI_MEMBERS_FILE` once a minute (first line starts with `#`, then `127.0.0.1`), used by the root firewall tool; `/api/regions` lists Default and Europe with server counts and a `probe`; `/api/regions` needs a session; `/api/network/ping` on the node has CORS and `Cache-Control: no-store`. A game with unknown region gives `unknown_region`; no region stays Default; a Europe game is created on the node. The main forwards panel reads and changes to the home. Another account cannot see it (404). Players register on the home; the main answers 421 `wrong_home` with the home url; `/api/network/home` tells the SDK the home (empty for a main game, 404 for unknown key); a file link redirects to the home. A panel ticket (`/api/game/ticket`, begins `t2.`) lets the panel talk to the home directly, only for that one game, only in a header (the address form is allowed only for file bytes), a forged one fails, uploads with the ticket work. A panel ticket must not call member routes (`/api/network/games`, `/drop`, `/stop`, `/users` give 404) and must not change the owner's plan.

#### `test_quotas(admin, node_url, homes)`

Proves the cloud-save quota counts across servers. Each server writes its own signed row in the ScyllaDB table `signed_usage` (and an unsigned one in `account_usage`). Checks: node and main write their rows; `/api/game/usage` `storage.accountUsed` equals both sums; rows of servers the network never had count for nothing; nor does the row of a server that was taken out (its key is in `network_removed`, `http://elsewhere.test`); as a member it counts and pushes the account near the plan limit (500 GB) and a write over it gives 403 `storage_full` while the rest can be used. With ScyllaDB paused (`docker pause`) for 17 seconds a server only uses an even part (a third) of what is left; after unpause the whole plan counts again. Finally a player upload writes a row in `monthly_usage` for the bill, and `POST /api/network/usage` on the node gives 404 (only the main of a network without ScyllaDB takes it, see `shares.py`). The cheat reports of a game on a node show the emails of its players to the owner in the panel and not to a deploy key.

#### `fresh_key()`

Returns a new Ed25519 public key as 64 hex characters. Every join must name a member key; tests call this to make one. Used by `join` and several checks.

#### `member_private(database)`

Reads `member_private` from `site_settings` of the given database. A test that has it plays a member that was broken into. Returns hex text.

#### `signed_by(private, data)`

Signs bytes with an Ed25519 private key (hex) and returns the signature as hex bytes. Used for gossip packets and signed member calls.

#### `gossip_packet(message, packet_format=1, signer=None)`

Builds a UDP gossip packet like a member does: 1 format byte, then a 16 byte truncated HMAC-SHA256 (keyed by the main's `gossip_key`, over network id, format byte, signature and body), then the signature (only when a `signer` is given, format 2), then the JSON body with a `ts` millisecond timestamp. Format 1 is only the shared gossip key. Format 2 adds the member's own signature (128 hex characters).

#### `member_call(base, path, body, member, signer=None, receiver=None, nonce=None)`

Makes a signed server-to-server HTTP call. Headers: `X-Ansekai-Member` (name), `X-Ansekai-Member-Time`, `X-Ansekai-Member-Sign` (HMAC with gossip key over `member\ntime\npath\nbody`), and with a `signer` also `X-Ansekai-Member-Signature` (Ed25519), `X-Ansekai-Receiver`, `X-Ansekai-Nonce` and `X-Ansekai-Addressed` (Ed25519 over `call`, the receiver, the nonce and the rest). The receiver is the server at `base` and the nonce random unless they are given; an empty receiver leaves the three out, like a build from before them. Returns `(status, answer_text)`.

#### `test_scylla_login(admin, path)`

Proves the login of ScyllaDB against a cluster that asks for one (PasswordAuthenticator). It runs only with `E2E_SCYLLA_LOGIN=user:password`, with the port and the container of that cluster in `E2E_SCYLLA_PORT` and `E2E_SCYLLA_CONTAINER`, else it prints that it was skipped. Without a login the main isn't connected; a wrong password is told in `scyllaProblem`; the right one connects without a restart. A wrong one typed after that leaves the connection as it is and `scyllaProblem` says that it isn't taken; the right one clears it.

#### `test_databases(admin, path, node_url)`

Proves the network page says which databases every server reaches: only the admin sees it, and only the main may ask a node. Both servers show PostgreSQL and ScyllaDB as connected (ScyllaDB null without `WITH_SCYLLA`). A login typed there (`/api/admin/network/scylla`) reaches the node, the page shows its user and that a password is set but never the password, both go on with it, and an empty user takes it away.

#### `test_member_keys(admin, path, network, node_url, second_url)`

Proves each member has its own signing key and a broken-into member cannot speak for another. Claims: every member's `signs` is true; a ping in format 2 from the first node's key claiming to be the second is not answered; format 1 for another name is not answered; the node's own ping is answered. Member calls: signed own call (`/api/network/rooms/beat`) gives 200; gossip key alone gives 404; signed for another member gives 404. A call whose receiver is another member, one with a nonce that came before and one without a receiver give 404 too. The second node raises at most 20 open problems (`/api/network/alert`, then 429), and their titles start with `<node> says: `. A `beat` cannot bill more than the time since the last beat allows (huge numbers keep the loops estimate under 1 dollar), cannot bill below zero, and the end of a room counts only once. A room closed a day ago bills only to its close time and keeps its first result. Names without a key (the main, an unknown member, the node itself) get 404 on `/api/network/alert`, `/api/network/rooms/batch` and beat. The raw peer-port hello (`AKP1` magic, name, time, nonce, MAC) with only the gossip key opens for nobody.

#### `test_gossip_attacks(network, node_url)`

Proves gossip cannot be forged even with the shared key. Made-up members (`http://evil.test`, a forged certificate with a fake signature) are ignored; one member cannot call another dead (stays `alive`); two invented names are not two accusers (node stays `alive` over 2 seconds of polling); a ping from an unknown name in format 1 gets no answer; a good ping in format 2 gets exactly one signed ack (helper `acks(seq)` reads packets); the same packet again (replay) is ignored; format 9 is ignored.

#### `test_delete_games(admin, node_url)`

Proves deleting a game. Helpers `create` (makes a game and turns email/password on), `wait_until`, `delete`. Claims: the name must be typed again (`name_mismatch`); deleting a far game and a main game works and returns `purgeAt` later than `deletedAt` (60 days); clients of deleted games get 403 `game_stopped` on both servers; the panel no longer shows them (404 and not in the list); a second delete gives 404; the name becomes free. After setting `deleted_at` to 61 days ago the home and the main purge it (`purged_at`), players are gone but the game record stays for bills.

#### `test_holds(admin, path, node, node_url)`

Proves admin holds (suspend, ban) on accounts. Returns the node (it may restart). Claims: the admin list `/api/admin/users` counts accounts/games/held; search works; non-admins get 404; the admin cannot hold itself (`cannot_hold_admin`). A connected game client socket is cut within seconds when its owner is suspended (`closed_soon`); player login gives `game_stopped`; the panel still opens but a change gives 403 `account_suspended`; `/api/auth/me` shows the hold. Lifting restarts games. A ban signs the account out, sign in gives 403 `account_banned`. A hold whose `status_until` passed counts as none on both databases. While the home is down, cancelling the plan and suspending are remembered by the main and delivered after restart (the node plan becomes `solo`). `/api/admin/observe` shows software "1.25.0", Scylla connected with `lastShared`, every member with call counts, and purged games and accounts.

#### `test_releases(admin, path)`

Proves the release download routes for nodes. `/api/network/release` needs the network key in `X-Ansekai-Network-Key` (403 without or with wrong, 404 when no release). The test writes `latest.json`, `latest.json.sig`, release keys and their `.sig` into `ANSEKAI_RELEASES_PATH` and `ANSEKAI_RELEASE_KEYS`; the route returns them byte for byte (signatures as hex). `/api/network/release/package?name=` streams a 900 KB plus 17 bytes file whole, needs the key, refuses names that could reach other files (`../`, encoded slash, `.sig`) with 400, and gives 404 for a missing package. `release.sh` checks signatures itself, the server does not.

#### `test_copies(admin, path)`
First `keeps_a_copy` runs the real program of `deploy/scripts/copies.py` against this server, with its folders in a folder of the test: it opens the key of the network in the database, takes the newest copy whole, and leaves one that somebody else signed. Then the test plays `ansekai-backup` and puts five locked copies into `ANSEKAI_COPIES_PATH`, beside a label without its signature, one that is too long, one that is no JSON and files with other names. Without the network key nothing comes, not for the admin either. The list has the five, the newest first, byte for byte with their signatures. A copy of more than one piece comes whole. Names with `..`, with an ending, with a null byte or that are no number get 400, `DELETE` changes nothing, and an address that takes copy after copy gets 429 with `retryAfter` while it can still ask for the list.

### `Ansekai/backend/tests/e2e/way_back.py` — what a server needs to come back on another machine

`copies_program(files)` loads `deploy/scripts/copies.py` with its folders in a folder of the test and small packs. `only_objects` starts `ansekai --objects`, `store_of` reads a whole store through it, `unpacked` is what `ansekai-copies unpack` writes.

#### `test_files_in_copies(admin, path)`
A player uploads small files, an empty one and one bigger than two packs. The routes for root answer 404 to everybody without the token of now: the admin, half a token, TLS, another bucket, a path. Then `ansekai-copies pack` against the real server: every file is in the index, no pack has anything readable or a size that tells something, a night without anything new changes nothing, a deleted file loses its key, what moves out of a pack gets another key, packs go with the last copy that names them, a pack the disk changed is made again, and a server that is away or a limit are told while the copy goes on. `keeps_the_packs` is another server that takes them over the real routes: a changed pack gets no name, a missing one rings after a day and not before, a limit pushes nothing out and lets in what fits, a list longer than that limit isn't read, and lists with a path, a wrong size or no end aren't taken. `rewrites` is an account that deletes its files and uploads others every night: the third night it waits, by its name, and the file of somebody else gets in. At last every file goes through `ansekai --put-objects` into an empty store, once cut in the middle and once more, and is read back. An index with a wrong hash loses that one file, lines that are none or name one part many times end it, and nobody writes into the store of a server that runs.

#### `test_two_of_one_server(admin, path)`
A node and a second process on a copy of its database, with the same name and keys. While nobody is at the name, or somebody with every wrong answer there is, the second one runs. Once the first has a later life the second stops by itself, its next start ends with 78, and with a still later life it runs again. With `restoring` or `moved` in the folder of root nothing starts and the database stays empty.

#### `test_rollouts(admin, path)`

Proves the automatic rollout of a signed release across nodes. Helpers `rollout`, `change`, `wait_for`, `sign(sequence)` (writes a fake `release-<n>.json` with its signature and turns `latest.json` to it), `given(want)` (the release the main gives a node), `start_on(sequence)` (the node starts on a release), `member`, `answer` (writes `take-state.json` as if the root update unit answered). Flow: only admin sees the rollout; a fresh node under an existing member's name cannot join (409); `remove` with `forget` is refused while the member has live games (`member_has_games`); after deleting them it works and the keys turn; a fresh node joins. `sign(10)` starts a rollout `running` with every node; older test nodes are skipped (`skip` action; unknown name 404; `settings` with wave 0 gives 400; unknown action 400). The canary is asked through `take.json`; states from an older ask id are ignored; a node gossip shows on the release while it says `installing` isn't done; `failed` stops the rollout (`resume` gives `rollout_failed`, `retry` restarts); once the node says `done` the member and the rollout are. All along `given` shows that a node that starts (`approved`) gets a release only after its canary, and that a stopped or paused one is only for a node that is asked, a `release.sh` that says nothing included. A node that has the next release without being asked says so without a restart and is done after a while. A newer release replaces a paused one (`replaced`) and keeps its settings (wave 3, canaryMinutes 0). It ends by pausing. The node is stopped in `finally`.

## Settings, constants and limits

| name | value | meaning |
|---|---|---|
| `GOSSIP_PORT` (harness) | 4105 | UDP port of the main for gossip |
| `PEER_PORT` (harness) | 4107 | TCP peer port of the main; a node's peer port is its port plus 6 |
| network protocol | formats 2 to 3 | what the tests give as `protocol` in joins |
| join code shape | `ansekai-join:` 12 hex `:` 64 hex `:` 64 hex `:` address | checked part by part |
| stranger limit | 256 | at most this many connections without a hello |
| delete purge | 60 days | purge after deletion |
| cloud saves, live plan | 500 GB | quota used in `test_quotas` and `test_room_network` |
| Player Data value limit | 12288 bytes | in `test_quotas` the comment says 12 KB |
| `ANSEKAI_INSECURE_NETWORK` | false | makes a node refuse a main over plain HTTP |
| `ANSEKAI_MEMBERS_FILE` | env | file of other members' addresses |
| `ANSEKAI_RELEASES_PATH`, `ANSEKAI_RELEASE_KEYS` | env | release files |
| `ANSEKAI_RELEASE_STATE` | env | where a node keeps what it installed |

## Things that bite

- The test checks the literal version "1.25.0" (`test_network`, `test_holds`). A version bump fails these until the test is changed.
- Order matters: `test_network` calls the other tests itself and passes the node back and forth; `test_holds` and `test_updates` return a node that may be a new process. Always use the returned node.
- A comment in `__main__.py` says the metrics step must run before the network tests, because they leave members that new games could go to.
- Many waits depend on gossip speed; a slow machine needs larger time limits.
- `test_member_keys` and `test_gossip_attacks` read the private keys straight from the databases; they only work against the test servers.
- `test_quotas` pauses the ScyllaDB docker container; the `finally` must unpause it or later tests hang.
- `test_room_network` changes `users.storage_bytes`; it restores it in `finally`.
- Test emails are fixed strings; running a test twice against the same database fails (accounts exist).

## How to change it

- To add a test of a new member route: write a function in `network.py`, build the call with `member_call(base, path, body, member, signer)`, and use `member_private(NODE_DATABASES[0])` as the signer. Call it from `test_network` at the right point (where members are alive).
- To add a gossip attack: use `gossip_packet(message, packet_format, signer)` and send it with a UDP socket to `("127.0.0.1", GOSSIP_PORT)` inside `test_gossip_attacks`.
- To add a new step to the run: add `Step(network, network.test_x, needs="admin")` in `__main__.py` after `test_rollouts`.
- To update the version check after a release: change the "1.25.0" strings in `test_network` and `test_holds`.

### `Ansekai/backend/tests/e2e/oauth.py` — OAuth 2.1 and the MCP server

OAuth is the standard that lets a program act for an account with limited rights, without the password. The server is both authorization server and resource. A client registers (`/oauth/register`), sends the user to `/oauth/authorize` (the server then redirects the user to the consent page `/connect?request=...` of the site), the user approves with their session (`/api/oauth/approve`), and the program swaps a code for tokens at `/oauth/token` (access token `ansekai_at_...`, refresh token `ansekai_rt_...`). PKCE (code challenge S256) is required. Scopes are strings such as `games:read`, `code:read`, `code:write`, `logs:read`, `metrics:read`, `games:write`, `data:read`, `data:write`, `code:publish`. MCP is a JSON-RPC protocol at `POST /mcp` where an assistant calls tools like `list_games`. Constants and imports: `REDIRECT = "http://127.0.0.1:9999/callback"` (the test redirect address), `PUBLIC` and `PANEL` come from `harness.py`.

#### `REDIRECT`

The way back a test client registers: `http://127.0.0.1:9999/callback`. A loopback http address is allowed.

#### `form(path, fields, extra=None)`

Posts a form (`application/x-www-form-urlencoded`, like RFC 6749 says) with the panel headers, using the harness `opener`. Returns `(status, parsed JSON or {})`. It also handles HTTP errors (reads the body of the error). Used for `/oauth/token` and `/oauth/revoke`.

#### `challenge_of(verifier)`

Computes the PKCE challenge: base64url (no padding) of SHA-256 of the verifier.

#### `register(redirects=None, **fields)`

Posts to `/oauth/register` with client name "Test assistant" and the redirect list (default `[REDIRECT]`). Extra fields like `logo_uri` and `token_endpoint_auth_method` are added. Returns `(status, JSON)`.

#### `authorize(client, scopes, verifier, state="a state", redirect=REDIRECT, **extra)`

Calls `GET /oauth/authorize` with response type `code`, PKCE S256 challenge, `scope` joined by spaces and `resource` equal to `PUBLIC + "/mcp"`. `extra` can override any query field. Returns `(status, Location header)`. Does not follow redirects.

#### `location_values(location)`

Parses a URL's query string into a dict.

#### `consent(owner, client, scopes, games="all", verifier=None)`

The whole happy path: authorize, check redirect to `PUBLIC/connect?request=`, POST `/api/oauth/approve` with the owner's cookie, check the returned redirect has `state`, `iss` (issuer equals `PUBLIC`) and `code`, then swap the code at `/oauth/token`. Returns `(tokens, code, verifier)`. `games` is `"all"` or a list of game ids. Used by many tests.

#### `with_token(token, method, path, body=None)`

Calls a route with `Authorization: Bearer <token>`. Returns `(status, text)`.

#### `test_oauth()`

Claims, in order:

- Metadata: `/.well-known/oauth-authorization-server` has `issuer`, `token_endpoint`, `code_challenge_methods_supported == ["S256"]`; `/.well-known/oauth-protected-resource/mcp` names resource `PUBLIC/mcp`.
- Registration refuses `javascript:`, plain http to a real host, a fragment, an empty list, hidden hosts (`user@host`, which would otherwise look like a good host) and addresses with a space, a brace, a quote, a backslash or a line break. An app scheme (`cursor://...`) is allowed. A logo must be https. A public client gets an id `ansekai_client_...` and no secret.
- Errors before a safe way back go to `/connect?error=...` (unknown_client, unknown_redirect, invalid_request for PKCE `plain`, invalid_scope, invalid_target for another resource).
- A registered address with a comma is one address: it comes back whole, a piece of it is no way back (`unknown_redirect`), and the whole one is where `deny` sends the browser.
- Stored addresses are checked again: one that is no address, written into `oauth_clients` or a waiting `oauth_requests` row with SQL, gives `unknown_redirect` or 404 for `approve` and `deny`.
- Consent page: needs a session (401); shows client name, scopes, and the games; approve refuses a scope not asked (400) and another person's game (400); deny redirects with `access_denied` and the request is then gone (404).
- With a token: lists the games, reads one, with `code:write` creates a plugin, but publish needs `code:publish` (401 or 404); delete game never works for a token; `/api/auth/me` and `/api/oauth/apps` are not for tokens; others' games stay closed; a made-up token gives 401.
- A code works once; using it again gives 400 `invalid_grant` and ends the tokens it gave. A wrong PKCE verifier gives 400.
- Refresh: gives a new pair and ends the old access token; an old refresh token used again ends the whole line; a refresh token belongs to its own client.
- A grant of one game reaches only that game and never lists others.
- Revoke: revoking the refresh token ends its access token. The account page `/api/oauth/apps` lists the program with scopes (games is `None` for all games). Another account cannot revoke it (404); the owner can and every token ends.
- A confidential client (`client_secret_post`) gets a secret `ansekai_cs_...` once; without it the token call gives 401; with it in HTTP Basic it gives 200.

#### `mcp(token, method, params=None, id=1)`

Posts a JSON-RPC 2.0 message to `/mcp` (with Bearer token if given). With `id=None` it sends a notification. Returns `(status, headers, parsed JSON or None)`.

#### `tool(token, name, arguments)`

Calls MCP `tools/call`, asserts HTTP 200 and a `result`, and returns `(isError, first text)`.

#### `test_oauth_ends()`

Claims: a code nobody traded yet gives nothing after a new password. A refresh is held on its last statement (another connection locks the row of the client) while a reset, a revoke or taking the program back runs: the pair it makes is dead in each case. A refresh token whose record is gone ends its line when it comes back, a made up one ends nothing, and one from before tokens named their family is found out after nine days.

#### `test_mcp()`

Claims: without a token `/mcp` gives 401 and `WWW-Authenticate` points to the resource metadata; a dead token gives `error="invalid_token"`; `GET /mcp` gives 405. After consent: `initialize` returns protocol "2025-06-18" and server name "ansekai"; an unknown version gets "2025-11-25" (the newest); notification gives 202; `ping` gives `{}`. `tools/list` follows the scopes (`list_games`, `read_code`, `save_code`, `test_code`, `read_logs`, `search_docs` present; `publish_code` and `read_data` absent). A tool outside scopes gives JSON-RPC error -32602. Flow: `list_games`, `create_code` (plugin), `test_code` (runs once, returns `tested`), `save_code`, `read_code`, `read_logs`, `search_docs` (finds `ai-assistants` page), `read_doc`, `call_api` outside scope gives "Not allowed", `call_api` never leaves `/api/game`, a missing argument says "Missing". Empty body gives 400; unknown method gives -32601. `list_api_routes` shows which routes `call_api` may reach. `search_docs` finds pages with any of a few words, and lists all pages when nothing matches. With `games:write`: `set_sign_in_methods` turns guests on; `create_code` for a room with `settings` (tickRate, playersOpen); `save_code` changes only the settings it names. Content tools with `data:read/data:write`: `save_content`, `read_content`, `publish_content` (live version 1; a game client gets the texts at `/api/content?language=tr`; unknown version is an error). A grant of one game shows only that game in `list_games` and no logs for others.
The `id` of a message comes back only when it is a text, a number or null; a list, an object or `true` gives 400. A message with 200,000 open brackets gives 400 too, here and on the routes of the panel that take big bodies (plugins, loops, templates, rooms, content), and the server is still there after it.

#### `test_docs_mcp(admin, path)`

`/mcp/docs`, the docs for everybody. `docs`, `ask`, `search` and `read` send a message, call a tool, and give the results of `search_docs` and the page of `read_doc`; `settings` saves the settings of the site, the test puts back what it found.

Claims: `initialize` works from any address without a token, with instructions of its own and without the version of the server; a notification gives 202, `GET` and `DELETE` 405, `OPTIONS` 204. `tools/list` is exactly `search_docs` and `read_doc`, with no `Authorization`, a right token, a wrong one and `Basic`; every other tool is -32602. A body of 16 KB gets in, one byte more gives 413. A list of real questions, each with the page that must be among the first three pages; at most 8 sections and 3 of one page; pieces of at most 600 bytes. "room" and "rooms" are one word, the beginning of a word is enough, "how do I" gives the list of all pages. A page written with SQL is found at once, so is a changed one, and a hidden one no more. `read_doc` with a heading, with an anchor, and with a line of a code block, which is no heading. With `docsUrl` set every result has its address. On a private site a stranger gets 404 like at `GET /api/docs`, this machine doesn't. The 61st call of a minute from one address, or from two addresses of one IPv6 line, gives 429 with `Retry-After`.

## Settings, constants and limits

| name | value | meaning |
|---|---|---|
| `REDIRECT` | `http://127.0.0.1:9999/callback` | test redirect address |
| access token prefix | `ansekai_at_` | seen in the tests |
| refresh token prefix | `ansekai_rt_` | |
| client id prefix | `ansekai_client_` | |
| client secret prefix | `ansekai_cs_` | |
| PKCE method | S256 only | `plain` is refused |
| MCP protocol versions | 2025-06-18 and the newest 2025-11-25 | unknown asks get the newest |
| JSON-RPC errors | -32602, -32601 | invalid params, unknown method |

## Things that bite

- `consent` uses the fixed state "a state" and checks it; changing the state in `authorize` without changing it there fails.
- Some checks accept 401 or 404 (`in (401, 404)`): the server may hide a route behind either.
- The plugin id is read in two shapes (`plugin.id` or `id`), so the answer shape is not fixed (unclear which is final).
- Accounts and games use fixed emails/names; a re-run on the same database fails.

## How to change it

- To test a new scope: add it in a `consent(owner, client, [..scopes..])` call, then check `tools/list` names in `test_mcp` and one allowed and one forbidden route.
- To test a new MCP tool: call `tool(token, "name", {...})` inside `test_mcp` after a consent with the needed scopes.
- To test another OAuth error: use `authorize(...)` with an override in `**extra` and check the `Location` ending.

### `Ansekai/backend/tests/e2e/operations.py` — the admin Operations page with a fake outside world

The Operations page of the admin side shows two things: where the SDKs are published (npm, Godot Asset Library, Godot Asset Store, Unity) compared to the latest GitHub release, and the servers the admin pays for with AWS costs. The real server would call GitHub, npm, the stores and AWS Cost Explorer. The test starts a small HTTP server on `OPERATIONS_PORT` that pretends to be all of them, and gives the real server `ANSEKAI_OPERATIONS_URL` pointing at it.

#### `OPERATIONS_PORT`

`PORT + 45`, 4145 in slot 0. Port of the fake.

#### `KEY_ID`

`AKIATESTOPERATIONS`. The fake AWS access key id. The fake checks the request is signed with it (header `Authorization: AWS4-HMAC-SHA256 Credential=<KEY_ID>/...`).

#### `fake`

A dict of what the fake tells, tests change it: `godot` "v1.1.0" and `web` "v1.0.0" (GitHub latest tags), `npm` "1.0.0", `assetlib` "1.0.3" (old Asset Library version), `store` list of versions, and `costs`, a list that records every cost request body.

#### `class FakeOutside(http.server.BaseHTTPRequestHandler)`

The fake server. `log_message` is silenced. `answer(status, body)` sends JSON. `do_GET` serves fixed paths: GitHub latest release of `ansekaihq/Ansekai-Godot` and `ansekaihq/Ansekai-Web`, npm `/@ansekai%2Fweb`, Asset Library `/asset-library/api/asset/1234`, store `/api/v1/releases/ansekai/ansekai-godot/`; other paths give 404. `do_POST` plays AWS Cost Explorer: it records the body, requires the signature and the `X-Amz-Target` `AWSInsightsIndexService.GetCostAndUsage`, else 403; otherwise it returns today with two region groups (eu-central-1 "1.25", us-east-1 "0.75" in USD).

#### `start_fake()`

Starts the fake in a daemon thread (`ThreadingHTTPServer` on 127.0.0.1) and returns the server. Called from `__main__.py` before the real server starts.

#### `environment()`

Returns the env values for the real server: `ANSEKAI_OPERATIONS_URL` (the fake), `ANSEKAI_OPERATIONS_EVERY` "2" (loop every 2 seconds), `ANSEKAI_STORE_GRACE` "0" (no grace before "behind" alerts), fake AWS key id and secret. Used in `__main__.py` in the server environment.

#### `test_operations(admin, path)`

Claims: the page is admin only (404 without the admin path). The AWS costs came once at start (`configured`, no `problem`); the request had no filter and grouped by REGION; this month total 2.0 with both regions. Adding a listing validates: wrong url gives `invalid_url`, bad repo gives `invalid_github`, unknown kind gives `invalid_url`. Four listings are added (npm, godot_assetlib, godot_store, unity with a typed version); the repo url is stored as `owner/repo`; Unity keeps the typed version "1.1.0". `POST /check`: npm up to date; the Asset Library is behind (1.0.3 vs 1.1.0, `behindSince` set); the Asset Store uses the highest release; Unity is not behind; `behind == 1`; a manual check does not ask AWS again within the hour. Setting a Discord webhook (to `alerts.ALERTS_PORT`) makes admins hear "Godot is behind on the Godot Asset Library" (`alerts.waited`). When `fake["assetlib"]` is raised the loop sees it caught up and sends a "Resolved" message. A new GitHub release (`v1.2.0`) puts Unity behind until the admin types the new version. Servers: validation errors (`invalid_cost`, `invalid_currency`, `invalid_date` for 2026-02-31), an EC2 server shows `awsMonth` 1.25 from its region, a manual server shows cost 12.5 and renew date; deleting a server and a listing works; deleting a listing twice gives 404.

## Settings, constants and limits

| name | value | meaning |
|---|---|---|
| `OPERATIONS_PORT` | 4145 | port of the fake outside world |
| `KEY_ID` | `AKIATESTOPERATIONS` | fake AWS key |
| `ANSEKAI_OPERATIONS_EVERY` | 2 | seconds between store checks in tests |
| `ANSEKAI_STORE_GRACE` | 0 | no wait before a behind alert |
| AWS cost call | `GetCostAndUsage`, group by REGION | what the server must send |

## Things that bite

- `fake["costs"]` records every cost call; the test counts them (`asked`) to prove no second call within the hour. Do not make other tests call the page in between.
- `fake` is shared global state; tests change `assetlib` and `godot` and never reset them.
- The test depends on `alerts.py` (`ALERTS_PORT`, `waited`, `received`), which must be running (`alerts.start_receiver()` in `__main__.py`).
- Order: `test_operations` must run after the alert receiver is up.

## How to change it

- To fake a new outside service: add its path to the dict in `FakeOutside.do_GET`, add its value to `fake`, and point the server at it through `environment()`.
- To test a new store kind: add an item to `added` and a check in the `/check` section.
- To test a new server field: extend the `post("/servers", ...)` calls and check the returned `servers` list.

### `Ansekai/backend/tests/e2e/players.py` — tokens, guests, Google, guest cleanup, player list and actions, Player Data

A "player" is an end user of a developer's game. Players sign in with the game's API key (header `X-Ansekai-Key`) and get a session token. This file tests the player-facing routes `/api/players/*` and `/api/data/*`, and the panel routes `/api/game/players`, `/api/game/player/*`, `/api/game/data*`. Its import block repeats most of `network.py` (many names are unused leftovers; unclear which are still needed). It uses `Ed25519PublicKey`, `struct`, `hashlib`, `subprocess`, `datetime`, `threading`, `base64`, `urllib`, and the harness names plus `UdpLink`, `open_link`, `Socket`, `google_id_token`, `google_key`, `google_key_fetches`, `b64url_encode`.

#### `b64url(text)`

Decodes base64url text that has no padding (adds `=` as needed). Used to read JWT and PASETO parts.

#### `test_tokens()`

Proves the three token types and the life setting. Settings start `opaque`, `days` 30, public key length 64 hex, and the panel detail never contains "secret" or "private". `set_tokens(type, days)` posts `/api/game/tokens`: others' game 404, unknown type 400, days negative / over 3650 / not a number all 400. An opaque token has no dots and lives 29-30 days. For `jwt_hs256`, `jwt_eddsa` and `paseto_v4_public`: a verify helper checks the header and signature (Ed25519 with the game's public key; PASETO v4 public builds the pre-auth encoding `PAE`), claims have `sub` = player id, `aud` = game id, `iss` = "ansekai"; the token works only in its game; a forged token gives 401 `not_signed_in`; logout ends it; expired (set in the database with `expire`) gives `token_expired`. Old tokens survive a setting change. An unknown token is `not_signed_in`, not expired. With `days` 0 tokens never end (`expiresAt` is None and no `exp` claim) but logout and the panel's `reset-sessions` still end them; endless sessions count as active in the player list.

#### `test_guests()`

Proves guest accounts. Guests are off by default (403 `method_disabled`); the panel sees `authMethods` with `emailPassword`, `guest`, `guestDays`, `google`, `googleClients`. A guest gets a player with no email and a token; every call is a new player; guests can save data. `upgrade` turns a guest into an email account (needs email and password methods, valid email and password, the guest's token); the id and saves stay; an email is unique in a game (409 `email_taken`); upgrading an account again gives `not_a_guest`. The panel lists guests without email and cannot reset a guest password (404). A guest also works over a WebSocket (`auth.guest`, status 201). Turning guests off stops new ones but keeps old ones. Rate limit: repeated `register` calls on an existing email end in 429 `rate_limited` with `retryAfter` before 100 tries; `upgrade` counts the same; login still works.

#### `test_google_players()`

Proves Google sign in. The test makes its own fake Google ID tokens with `google_id_token(claims, kid, signer, alg)` and keys from `google_key`; the server fetches Google keys from a fake (`google_key_fetches` counts fetches). Claims: off by default; with no client ids no token is taken; `google-clients` validates ids (shape `...apps.googleusercontent.com`, no quote tricks, max 10; duplicates saved once). A valid token creates a player (email lowercased, not a guest); the `sub` finds the same player later even with another email. A token signs in once: the same one again at once is fine, one that was used three minutes ago (`google_tokens_used.used_at` moved with SQL) is refused. Refused tokens (each 401 `invalid_google_token`): wrong audience, old, wrong issuer, unverified email, no email, wrong key, unknown key id, `alg` HS256, changed payload, not a JWT. An unknown key does not trigger another key fetch within a minute. A player who registered an email first gets the Google account: the early session closes and the password stops working (nobody proved that email at registration). Another Google account with the same email gives 409 `email_taken`. A Google player has no password. A guest can add Google (`upgrade` with `idToken`), keeps its id; another player's Google account gives 409 `google_taken`. The panel marks Google players. Over WebSocket `auth.google` works. Turning Google off gives 403.

#### `test_guest_cleanup()`

Proves the idle-guest sweep. Helpers `new_guest`, `players_left`, `age(player_id, days)` (rewrites `created_at`, `last_seen_at`, `last_sign_in_at` in the database), `idle(days)` (`GET /api/game/idle-guests`), `cleanup(days)` (`POST /api/game/guest-cleanup`). Claims: calling the API marks a guest seen; only unseen guests count (an email account never does); `days` must be 30 to 3650 (400 otherwise); other accounts get 404; with cleanup off nothing is removed; turning it on sets `guestDays`. A locked game keeps its guests and their days count from the lock (`guests_from`); once the lock is far behind, the idle guest and its player data go, others stay. `cleanup(0)` turns it off and nothing goes. The sweep runs at every five-second tick (the test sleeps 6 seconds).
At the end a second game whose rows refuse to be deleted (a trigger of the test): its three guests stay, the 140 of the other game go in steps meanwhile, and the three go too once they can.

#### `test_player_list()`

Proves `GET /api/game/players`. Needs a session (401), own game only (404), bad id 404, `page=0` and `page=abc` give 400, search over 254 characters gives 400. First an empty list with `perPage` 25 and stats. Registers 28 players: page one has 25, newest first; page 2 has 3; page 3 is empty. Stats are per game and not changed by search. A row has exactly `activeSessions`, `createdAt`, `email`, `google`, `guest`, `id`, `lastSignInAt`, `verified`. Register counts as a sign in. Search treats `_` and `%` as normal letters, and SQL injection text is only a search. Session counts follow login, logout and expiry (expired sessions are not counted, the player is no longer "signed in"). Lists stay in their game.

#### `test_player_actions()`

Proves the panel actions `delete`, `reset-sessions`, `reset-password` under `/api/game/player/`. For each: no session 401, other account 404, through another game 404, bad player id 404, plain-text content type 400 (blocks other sites). Refused actions change nothing. `reset-sessions` closes all sessions but the password still works. `reset-password` needs 8 to 128 characters (short and 129 give 400), closes sessions, old password stops working, new one works. `delete` removes the player and its sessions, a second delete gives 404, the list is empty, and the email is free again.

#### `test_player_data()`

Proves Player Data (`/api/data/get|set|increment|list|delete`), the per-player key-value saves. Helpers `player(name, game_key)` and `data(path, body, who)`. Claims: needs a token (401); key names are checked (`bad key!` 400); missing key 404; plain text content type 400. First write has `version` 1 and `access` "private". Any JSON value works (string, number, bool, null, array). A write needs a value; a zero character in a string or a key is refused; depth over about 40 is refused; value size over 12288 bytes gives 413. Versions: a right version writes; an old one gives 409 `version_conflict`; version 0 creates only; negative 400. `increment` creates and adds, "by" must be a number, only numbers increment (`not_a_number`); 20 parallel increments all land (no race). Other players: private stays hidden and out of lists, no writing for others (403), bad player id 400. Rules (`/api/game/data/rules`) set default access and per-key access (`private`, `public`, `server`): validation 400/404; public keys are readable by others but never writable; a `server` key is readable by its player but set/increment/delete give 403 `read_only_key`; the panel is not bound by the rules (panel `data/set`, list, delete). Two games do not meet; tokens stay in their game. Delete with an old version gives 409; deleting twice gives 404. A player may have 100 keys: the 101st new key gives 403 `too_many_keys`, but an existing key can still change. Closing the data module (`sdkAccess` false via `/api/game/module`) gives 403 `sdk_disabled` for clients, auth stays open, panel still writes. A per-IP limit on the data module (one request per window) gives 429 on the second call while auth has its own limit. Switching data to UDP: HTTP responses carry `X-Ansekai-Protocol: udp` for data only; the same calls work over `UdpLink` (`data.increment`, `data.get`, a wrong token gives 401).
A sum that no number can hold gives `not_a_number` and the number from before stays; a value like that from before comes back as null, it can be deleted and doesn't close the list of the player.

#### `test_player_goes_while_it_writes()`
Four threads each make eight guests that write their data without a pause while the panel deletes them. Every answer is 200, 401 or 404, at the end no player is left and the bytes of the game are back at zero.

## Settings, constants and limits

| name | value | meaning |
|---|---|---|
| default token type / life | opaque, 30 days | start of `test_tokens` |
| token life range | 0 (never) to 3650 days | 3651 and negatives are 400 |
| token types | `opaque`, `jwt_hs256`, `jwt_eddsa`, `paseto_v4_public` | |
| guest cleanup days | 30 to 3650 (0 turns off) | |
| cleanup sweep tick | 5 seconds | sleeps of 6 in the test |
| player list page size | 25 | `perPage` |
| search limit | 254 characters ok, 255 refused | |
| password length | 8 to 128 | on reset |
| Google client ids | at most 10 per game | |
| Player Data value | 12288 bytes max | 413 over |
| Player Data keys | 100 per player | 101st new key is 403 |
| access levels | `private`, `public`, `server` | |

## Things that bite

- Test emails are fixed; re-running without a fresh database breaks registration.
- `expire` and `age` edit the database directly (`psql` or `main_sql`), so they only work on the test server.
- `test_guest_cleanup` and `test_guests` use sleeps and loops that depend on the 5-second sweep.
- A session that never ends does not "sign in again", so the guest sweep relies on `last_seen_at`, which is updated by any call.
- `test_guests` registers 100 times to hit the rate limit; it leaves that IP limited for a while, so later tests in the same minute may be affected (unclear: the test does not show a reset).
- The 12288 byte limit is also depended on by `test_quotas` in `network.py`.

## How to change it

- To add a new token type: add it to the tuple in `test_tokens`, write a `verify_x` helper that checks header, signature and claims, and add the type to the `set_tokens` loops.
- To add a new sign in method: copy the shape of `test_google_players` (turn the method on with `/api/game/auth-method`, check off by default, bad inputs, upgrade for a guest, WebSocket form).
- To add a Player Data rule: extend `rules(default, keys)` usage in `test_player_data` and check read and write for the owner, another player and the panel.
- To add a panel action on players: add the route name to the tuple in `test_player_actions` so it gets the standard 401/404/400 checks, then a happy path.
