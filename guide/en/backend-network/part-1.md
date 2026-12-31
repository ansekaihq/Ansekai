# backend-network — part 1: network headers, gossip.cpp and homes.cpp

## What this part is

Ansekai is a game backend. One Ansekai install is a **server**. Servers can be joined into a **network**. In a network there is exactly one **main** (the server with the admin panel, the master database and the private key that signs things) and any number of **nodes** (extra servers, usually in other countries). Each server has a name (like `eu-1.example.com`) and a **region** (like `Europe`). Every game lives on one server for life: its **home**. A game's home is chosen when the game is created (`place`). Tsunagi is the io_uring network engine under all of this (a C++ library in this repo that gives the event loop, UDP sockets and timers). Kura is the object store, not used here.

This part covers the nine headers of `backend/include/ansekai/network/` (their .cpp files live in other parts of this guide, except `gossip.cpp` and `homes.cpp`, which are fully inside this part) plus the two big source files `backend/src/network/gossip.cpp` and `backend/src/network/homes.cpp`.

- **gossip** answers "which servers are alive?". Every server sends small UDP pings to the others (a SWIM-style protocol: ping, ask others to ping if no answer, suspect, then dead). News about members rides on the pings. Packets are authenticated with a shared key (the "key of gossip") and, in format 2, signed with each member's own key.
- **homes** answers "where does a game live and how do we talk to that server?". It places new games, signs short-lived **tickets** (signed strings that let the main's panel act on a node), forwards panel requests to the home of a game, redirects game clients that came to the wrong server (HTTP 421), and runs background jobs of the main (retry pending games, push account changes to nodes, stop deleted games).
- The other headers describe what the rest of the network module offers: `network.hpp` (setup, certificates, routes), `peers.hpp` (member-to-member calls over HTTP/TCP/QUIC), `protocol.hpp` (format numbers), `quic_client.hpp`, `releases.hpp`, `rollouts.hpp`, `updating.hpp`.

## How it works from start to finish

```
main.cpp
  homes::load(db)            remember api keys of games that live on other members
  homes::add_routes(router)  /api/regions, /api/game/ticket, /api/network/...
  router.set_forward(...)    -> homes::forward   (main only, panel requests)
  jthread homes::run(stop)   10 s job loop of the main
  jthread gossip::run(cfg)   UDP loop, one thread, blocks until stopped
  tick: updating::refresh(rooms)

site.cpp (every HTTP request)
  protocol::of(request) not readable -> 426
  node + ticket check via homes::read_ticket / request_game
  game client at main -> homes::misdirected -> 421 wrong_home

Creating a game (games/routes.cpp, on the main)
  homes::place(db, region)  -> {member, region}   row written as 'pending'
  homes::hold(db, placement) still true in the transaction that writes the row
  homes::open_remote(...)   -> POST /api/network/games on the home (ticket "create")
        ok  -> games.state='ready'
        fail-> stays 'pending', sweep_pending() in homes::run retries, drops after 2 min
```

Gossip, inside `gossip::run` (one thread, one Tsunagi loop):

```
every 1 s   round(): start() once, apply settings changes, suspect/dead timeouts,
                     find_members() looks where they are, pick() one member, send "ping";
                     after 400 ms ask 3 helpers "req"
every 30 s  send the whole list ("sync") to one random alive member
on packet   receive(): check format, MAC, replay, time, signature -> apply() each update
                     -> reply ack / forward ack / relay ping / send "synced"
other threads call admit / forget / drop / health (they post to the loop or read a copy)
Worker thread: database writes, and one thread for each DNS lookup, so the loop never blocks
```

## Files

### `backend/include/ansekai/network/gossip.hpp` — public face of gossip

Small header: one struct and four functions. Everything else is private to `gossip.cpp`.

#### `struct Health`
What this server currently knows about one member. Fields: `status` ("alive", "suspect" or "dead"); `last_seen` (milliseconds since 1970 of the last packet heard, 0 = never); `software` (the build it runs, empty until it said so); `oldest` / `newest` (the range of protocol formats it reads, 0 until it said so); `peer` (its port for member-to-member calls over TCP and QUIC, 0 until it said so); `update` (the deadline of its update in ms, 0 if it is not updating; an updating member takes no new rooms); `rooms` (rooms it still runs while it updates); `key` (its signing key from its certificate, empty for a member from before member keys). Used by `homes::place`, `homes::down`, `protocol::sending`, `peers.cpp`, `rooms/network.cpp`, `site/observe.cpp`.

#### `void run(const core::Config &config)`
Runs gossip on the current thread until the loop stops. Waits inside until this server is in a network. Called once by `main.cpp` in a jthread; exceptions are caught there and printed as "gossip failed".

#### `void admit(name, role, region, port, certificate)`
A member was admitted over HTTP (join through the main) with the certificate the main gave it. Gossip then tells the others. Called by `network.cpp` when a node joins.

#### `void forget(const std::string &name)`
Stop hearing a member the main took out. News about that name is ignored from then on. Called by `network.cpp` (remove member, and when a key list names removed members).

#### `void drop(const std::string &name)`
Drop a member the main forgot. Unlike `forget`, the name is not blocked: it may join again with a new certificate. Called by `network.cpp`.

#### `std::map<std::string, Health> health()`
A copy of the last published health of every member, this server included. Thread safe (takes a mutex). Callers: `homes.cpp`, `protocol.cpp`, `peers.cpp`, `rooms/network.cpp`, `site/observe.cpp`.

### `backend/include/ansekai/network/homes.hpp` — public face of homes

Declares the structures and functions that decide where games live and how the main talks to members.

#### `struct Placement` — `name` and `region` of the member a new game goes to; the game stays there for life.
#### `struct Ticket` — `user`, `game` and `person`. What a ticket allows: one user on one game of one member for a short time. A dash `-` in place of user or game means "the main itself" (like asking for usage numbers). `person` is true for someone in the panel. It is false for a deploy key, for the token of a program and for the ticket of the file browser, which stands in addresses of pictures: they read less (no emails of players) and don't open the mail page of a game.
#### `struct Answer` — `status`, `content_type`, `body` of a member's reply. `status` 0 means no answer.
#### `call_member(home, method, path, body, content_type, ticket)`
Call a member from the main. Returns `std::expected<Answer, http::Response>`; the error side is the response to hand to the panel (503 node_down or node_busy). A member that stopped answering is left alone for a while and only a few calls wait on it at once. Callers: `rollouts.cpp`, `network.cpp`, `site/numbers.cpp`, `metrics/metrics.cpp`, and `homes.cpp` itself.
#### `struct CallStats` and `call_stats()`
Per-member counters since start: `calls`, `failed`, `average_ms` (only calls that got an answer), `in_flight`, `left_alone` (seconds until the main tries again, 0 = now), `last_failure` (ms since 1970, 0 = none). Used by the observation page (`site/observe.cpp`).
#### `ticket(user_id, game_id, home, life, person = true)` — sign a panel ticket for a member. Only the main has the private key, otherwise it throws.
#### `read_ticket(request)` — read the ticket of a request (header `X-Ansekai-Ticket`, or the `ticket` query on the file route) and check it against the main's public key. A ticket for another member or an old one is just "no ticket" (returns empty); it does not block the request by itself.
#### `member_ticket(purpose, user_id, game_id, home, life)` — sign a ticket for one call of the main on a member (create, drop, stop, user, and others in `worlds/routes.cpp`). The panel never gets one, so a panel ticket opens none of these.
#### `read_member_ticket(request, purpose)` — the ticket for exactly this purpose, empty for any other kind.
#### `request_game(request)` — the game a panel request is about (query `id`, query `gameId`, or JSON body `gameId`). Empty if none or if two names differ.
#### `games_differ(request)` — true if the request names two different games. Both exist so a permission check for one game can never let a handler work on another.
#### `forward(request)` — on the main: send a panel request for a game of another member to its home. Empty means "it runs here". To the settings of a game (`GET /api/game`) it adds the jams the game can be for (`jams::choice_of`), only the main knows them.
#### `misdirected(request)` — on the main: a game client that came for a game that lives on another member is told its home (HTTP 421, or a redirect for file links). Never blocks otherwise.
#### `load(database)` — at start, remember the API keys of games that live on other members.
#### `place(database, region)` — pick the healthy member of a region with the fewest games among those that take new ones. An empty region means `default_region`. The error says that a region is closed (409 `region_closed`, with the open ones) or that all are (409 `new_games_closed`).
#### `hold(database, placement)` — does the member still take new games in this region, asked in the transaction that writes the game: it holds the row until that ends, so a switch waits for the game and a game never lands on a server that was switched off.
#### `default_region(database)` — the region of a game that names none: the one of the main while it is open, else the one of the server that is open and in the network the longest, empty when no server takes new games.
#### `open_remote(database, home, game_id)` — write a pending game on its home; empty return means it worked. If the home did not answer the game stays pending and the jobs of `run` retry and finally drop it.
#### `stop_remote(database, home, game_id, owner_id)` — tell the home of a deleted game to stop it; false leaves the retry to `run`.
#### `push_user(database, user_id)` — tell every member that has games of this account about its new plan or hold.
#### `deliver_account(database, user_id, home)` — give one home the account as it is now; false if the home did not take it.
#### `down(home)` — is the home dead as far as gossip knows.
#### `run(std::stop_token)` — the jobs of the main on the current thread until stop.
#### `add_routes(router)` — adds `/api/regions`, `/api/game/ticket` and the routes members call on each other.

### `backend/include/ansekai/network/network.hpp` — setup, certificates, addresses (implementation: `network.cpp`, another part)

All in namespace `ansekai::network`. Entries:
- `configure(config)`: remember where the addresses of members go.
- `write_members(database)`: write the addresses of every other member to a file so the root-run `ansekai-firewall` opens gossip and member calls to them. A server that joins later is let in within a minute; a name server that doesn't answer closes nothing. Called every 6th round of `homes::run`.
- `open_addresses(seen, found, listed, now)`: which addresses of a member stay in that file.
- `Answered`, `plain_ip`, `trim_answered`, `answered_text`, `answered_from`, `answering_elsewhere`: where a member answered a ping of this server in the last day, as `network_members.addresses` keeps it. Gossip writes it, `write_members` and the next start of gossip read it.
- `start(database, config)`: run at start after settings are loaded. A main from before networks gets one; a new server with a join code in `.env` joins without the setup page.
- `create(database, config, region, takes_games)`: make the network of a main just set up, inside the setup transaction. Empty region takes the one in `.env`; `takes_games` is the answer of the setup, whether new games open on this server.
- `url_of(name)`: address of a member; a bare name means a domain behind TLS. Used everywhere a member is called.
- `clean_region(text)`: normalize a region as people write it (like `Europe` or `Türkiye (İstanbul)`); empty means "not a valid region".
- `certify(private_key, name, role, region, key="", before=null)`: JSON text certificate from the main for a member (name, role, region, time), signed with the ticket private key; includes the member's own public key if given, and is always later than `before`, the one the member had.
- `certified(certificate, name, role, region, public_key)`: is it a certificate of the main for exactly this member. A member nobody signed is no member.
- `certificate_key(certificate)`: the member key inside a checked certificate, empty for old members.
- `member_key(name)`: the key a member signs with as far as this server knows; empty while it has none (then it still speaks the old way).
- `known_member(name)`: is the name part of the network (gossip heard it or the database kept it).
- `allowed_address(name, config)`: members use HTTPS and their own subdomain; an IP or plain HTTP is only allowed when `.env` allows it for a developer machine.
- `certify_members(database)`: on the main, sign every member whose certificate is missing or old (for example after a region rename).
- `refresh_key(database)`: on a node, ask the main for the gossip key, the members it took out or forgot and the login of ScyllaDB; the node's secret and a signature with its key prove who asks. Called by `homes::run`.
- `setup_node(body, config)`: set up a node: join with a code the admin of the main made and keep what the main says.
- `is_network_key(text)`: is it the network key (every member knows it and shows it when it asks for a release; it lets nobody join).
- `add_routes(router, config)`: routes of `/api/network` and the admin network page; the config must outlive the router.

### `backend/include/ansekai/network/peers.hpp` — member-to-member calls without plain HTTP (implementation: `peers.cpp`, another part)

One connection that stays open to each member; calls travel side by side. A call is the same request as over HTTP, with signature and ticket, so routes cannot tell the difference. If a member cannot be reached this way the caller uses HTTP for that call.
- `enum class Transport { Http, Tcp, Quic }`: Http = HTTP with kept-open connections; Tcp = one TCP connection sealed with a key from the gossip key; Quic = one QUIC connection, each call on its own stream.
- `name_of(transport)` / `transport_from(name)`: text <-> enum (second returns empty for unknown text).
- `transport()` / `set_transport(t)`: the transport of the network. The main picks it on the network page; every member learns it with the gossip key.
- `struct Answer` and `using Headers = vector<pair<string,string>>`.
- `enum class Missed { Unsent, Unanswered }`: why a call has no answer. Unsent: the member never had all of it, HTTP has to take it. Unanswered: it may have run there, only a call that may run twice goes over HTTP too.
- `call(member, method, target, headers, body, content_type, timeout = 15 s)`: send over the network's transport, an answer or a `Missed`. `target` is the path with query. Finding the member, connecting and writing are part of `timeout`. Called by `homes::call_member` and `rooms::network::call`.
- `drop(member)`: let the connections to a member go, the main took it out.
- `struct Counts { calls, fell_back, average_us }` and `counts(transport)`: stats per transport for the network page. `fell_back` = went over HTTP because the transport did not work.
- `answer_request(router, request, peer)`: run the bytes of a call and return the answer bytes, 507 `answer_too_large` for one above 32 MiB; the servers of TCP and QUIC use it for each call. `busy_answer(router, request, peer)`: the answer when the server is too busy. Both are empty for a call whose member had better hear nothing (`Router::set_unheard`).
- `serve_tcp(address, port, router)`: take TCP calls on the current thread; the router must outlive the server.
- `serve_quic(address, port, certificate, key, router)`: same over QUIC. It needs a certificate, and the member that calls proves itself with a signature of its member key at the start of each call.

### `backend/include/ansekai/network/protocol.hpp` — format numbers (implementation: `protocol.cpp`, another part)

What servers send each other (gossip packets, calls, tickets, certificates) has a format with a number. A server reads a range of formats and sends the newest one that every member reads. Changing a format takes two releases: the first reads the new and still sends the old, the second sends the new once everyone reads it; a later one stops reading the old.
- `kOldest = 2`, `kNewest = 2`. Format 2: every member signs gossip, its calls and the hello of its connections with its own key; the main signs that key into its certificate. Because `kOldest` is 2, this build does not read format 1 at all any more: `gossip.cpp` drops a format-1 packet in `receive` (`readable` is false). The code for format 1 is still there for the two-release rule but is dead while `kOldest` is 2.
- `kHeader = "X-Ansekai-Protocol"`.
- `readable(format)`: constexpr, true if oldest <= format <= newest.
- `overlaps(oldest, newest)`: constexpr, do two ranges share a format. Used in `network.cpp`.
- `sending()`: the format to send in: the minimum `newest` of every member not dead (a member that never said counts as 1), but never below `kOldest`, so today it always gives 2.
- `software()`: the build this server runs (version, plus the release number when it runs one), read again now and then.
- `read_release(state_path)`: find the release this server runs, from the folder its program lies in; call once at start.
- `release_of(software)`: the release number in what a server says of its build, -1 without one.
- `is_older(software, than)`: whether a build is of an older version than another one.
- `of(request)`: the format a call says it is in; no header means 1; unreadable header text gives 0.

### `backend/include/ansekai/network/quic_client.hpp` — QUIC client to a member (implementation: `quic_client.cpp`, another part)
- `kAlpn = "ansekai-peer/2"`: the ALPN name of the member protocol. Servers before the signed calls named it without a number; the two find no common protocol and use HTTP.
- `kSecretLabel` (`EXPORTER-ansekai-peer`), `kSecretSize` 32, `kSignatureSize` 128 (Ed25519 as hex): what the start of a call is made of. The server side in `webtransport/server.cpp` uses the same ones.
- `kMaxWaiting` = 64 MiB: bytes of calls that may wait for the connection, the next ones go over HTTP.
- `Client::Hello`: a function that makes the start of every call from the secret both ends of the connection share, empty when this server can't sign.
- `class Client`: a QUIC connection to one member, each call on its own stream so a slow one holds nothing back. It runs on its own thread and ends when the other side goes quiet; the next call makes a new one. Constructor `Client(host, port, verify, hello)`: `verify` checks the certificate like HTTPS (a developer machine has none). Not copyable. `alive()` says whether the connection still lives. `call(request_bytes, timeout)` sends the request with end-of-stream and returns the answer bytes, or nothing if they did not come in time. `struct State` is the hidden shared state (held by `shared_ptr`).

### `backend/include/ansekai/network/releases.hpp` — release routes (implementation: `releases.cpp`)
- `add_routes(router, config)`: routes that give a member the release of this server and its package, only to a member that knows the network key. The asker trusts nothing: `release.sh` checks the signatures against its own root key.

### `backend/include/ansekai/network/rollouts.hpp` — taking releases to nodes (implementation: `rollouts.cpp`)
The main takes every release it signed and runs itself to its nodes: one node first (the canary), then a few at once. A node is asked through a call, takes the newest release as root when its rooms ended, and is done when it says it passed its health check. A node that fails stops the rollout until the admin retries or skips it; a newer release replaces the rollout.
- `approved(database)`: the newest release whose canary ran it long enough, what a node takes on its own start. Used by `releases.cpp`.
- `asking(database)`: whether the newest rollout goes on and a node was asked for its release in the last minutes and isn't done. Used by `releases.cpp`.
- `run(stop, config)`: watch releases and carry them on the current thread until stop; only a main does anything. Called in a jthread by `main.cpp`.
- `add_routes(router)`: rollout routes on the admin network page.

### `backend/include/ansekai/network/updating.hpp` — "this server is updating" state (implementation: `updating.cpp`)
A server about to take a new release opens no new rooms and lets the ones it has end. `release.sh` asks with a file; the server reads it every tick and writes back how many rooms are left. Empty rooms close after a while, the rest at the deadline, then `release.sh` installs and the server starts fresh.
- `struct State { active, deadline (ms since 1970), rooms }`.
- `configure(config)`: where `release.sh` asks and how long an empty room stays. Before any thread asks for state.
- `state()`: is this server updating now.
- `empty_close()`: how long a room stays empty on an updating server before it closes (used by `rooms/rooms.cpp`).
- `refresh(rooms)`: read what `release.sh` asked and report the rooms left; the ticker in `main.cpp` calls it.
- `set_deadline(deadline)`: move the deadline sooner or now; false when not updating.

### `backend/src/network/gossip.cpp` — the gossip loop (SWIM-like member watcher over UDP)

One Tsunagi loop on one thread owns all gossip state (`State`). Other threads never touch it; they `post` closures to the loop or read the published copy under `shared_mutex`. Database work goes to a `Worker` thread and posts the result back to the loop, names go to `sockets::lookup`.

**Constants (top of file):**

#### `kProbePeriod` = 1 s — one member gets a ping per round.
#### `kAckTimeout` = 400 ms — if no ack, ask others to try.
#### `kSuspectTimeout` = 5 s — a suspect that stays silent this long is dead.
#### `kSyncPeriod` = 30 s — trade the whole list with one other member.
#### `kIndirectProbes` = 3 — helpers asked in the indirect probe.
#### `kDeadProbeEvery` = 5 — every 5th round pings a dead member in case it is back.
#### `kMaxPacket` = 1400 bytes — fits one frame of most links.
#### `kMacSize` = 16 — bytes of the HMAC kept.
#### `kSignatureSize` = 128 — Ed25519 signature as hex, in format 2.
#### `kMaxSkew` = 60000 ms — older/newer packets than this are a replay or a bad clock.
#### `kAccusationWindow` = 30 s and `kAccusers` = 2 — two different members must say a member is down within the window before others believe it.
#### `kOldKeyFor` = 2 minutes — after a new gossip key, the old key still opens packets for this long.
#### `kMaxSeen` = 200000 — replay memory size cap.
#### `kEntries` = 256, `kBufferCount` = 64, `kBufferSize` = 2048 — Tsunagi loop and buffer sizes.

**Private types and state (anonymous namespace):**

#### `enum class Status { Alive, Suspect, Dead }`.
#### `struct Member`
One remote member: role, region, gossip `port`, `status`, `incarnation` (a counter only the member itself raises; higher means newer news), the `address` it is pinged at, `named` (where its name leads, at most `kMaxNamed`), `tries` with `tried` (other addresses that were asked beside the one in use), `answered` (where it answered in the last day), `lookup` with `looked` (its name on its way, and when), `heard` (its last packet), `greet` (known from before the start, it gets the whole list once it has an address), `suspect_since`, `last_seen`, `certificate` JSON and `key` taken from it, `stamp` (its own signature that it is alive at that incarnation, passed on with news), `holds` (the certificate of this server it surely has, it answered a ping with it), `accusers` (who said it is down, and when), and what it told about itself: `software`, `oldest`, `newest`, `peer`, `update`, `rooms`.
#### `struct Try`
An address a member may be at, the number of the ping that went there, and whether it was answered.
#### `struct Update`
One fact about a member; the newest wins. Fields like `Member`, plus `certificate` (empty when the receiver is expected to know the member), `stamp`.
#### `struct Broadcast`
An update plus how many packets carried it (`sent`).
#### `struct Relay`
A ping sent on behalf of another member (the "req" case): who asked (`requester`), its name, its sequence number, when started. The answer goes back to the requester.
#### `class Worker`
A thread with a task queue (`push(task)`; the thread loop `work`). Runs the database away from the loop; names go to `sockets::lookup`, which has a thread for each. A task that throws is printed as "gossip work failed". The `std::jthread` is declared last so it stops before the queue is destroyed.
#### `struct State`
All gossip state: references to loop, socket, timer, worker; `ready` (false until the server is in a network); this server's `name`, `role`, `network` id, gossip `key`, `region`, `certificate`; `public_key` (of the main, checks certificates), `private_key` (this server's, signs packets), `signs` (certificate carries its key), cached `stamp`/`stamped`; ports `port` and `peer`; `previous_key` with `previous_until`; `removed` names; `seen` + `seen_order` (replay protection); `admitted` (members admitted over HTTP before ready); `incarnation`; `members`; `broadcasts`; `order`/`next`/`rounds` (shuffled ping order); `seq` (it begins at a random number, so the answer to the ping of another server is no answer here), current `probe` with `probed_at` (where its ping went), `acked`, `relays`; a random generator.
#### Globals `shared_mutex`, `active_loop`, `active_state`, `published`
`active_loop`/`active_state` let `admit/forget/drop` reach the running loop; `published` is the copy returned by `health()`. All guarded by `shared_mutex`.
#### Aliases at the top: `Config`, `Health`, `Address`, `UdpSocket`, `json`, `Clock` (= `std::chrono::steady_clock`, used for timers and timeouts; wall time comes from `now_ms`).
#### `now_ms()` — wall clock milliseconds since 1970.
#### `status_text(Status)` — "alive" / "suspect" / "dead".
#### `parse_status(text)` — reverse; returns empty for other text.
#### `update_json(Update)`
Turn an update into the wire JSON. Keys: `n` name, `r` role, `g` region, `p` port, `s` status, `i` incarnation, `c` certificate (if any), `k` stamp (if any), `v` (only when `newest != 0`) with `software`, `oldest`, `newest`, `peer`, and `update`/`rooms` only when updating (an old member that never knew updates reads past it).
#### `parse_update(json)`
Reverse of the above with strict checks: name non-empty string, role must be `main` or `node`, port at most 65535, status valid, incarnation an unsigned number. Stamp is kept only if exactly 128 chars. Bad input returns empty. Wrong-typed build fields become 0 or empty, the name of a build keeps 64 bytes, cut at a whole letter (`core::start_of`): half a letter is no UTF-8, and the page of the network could not be written with it.
#### `stamp_text(state, name, incarnation, port)`
The text a member signs to say "alive": `ansekai-alive`, network id, name, incarnation, port, separated by newlines. The port is inside so nobody can send others somewhere else.
#### `self_update(state, port)`
This server's own current fact. Creates and caches the stamp when the incarnation changed (needs `signs`). Includes software, formats, peer port and the update deadline/rooms from `updating::state()`.
#### `host_of(name)`
Host part of `n1.example.com`, `http://10.0.0.5:4000` or `https://[::1]:4000` (strips scheme, path, port, brackets).
#### `same(left, right)`, `is_named(member, address)`, `reachable(ip, port, v6)`
Two addresses with the same IP and port; whether the name of the member leads to an address; an IP as an address the socket of gossip can reach (an IPv4 one is mapped for a socket of IPv6, an IPv6 one is none for a socket of IPv4).
#### `mac(state, body, key)`
HMAC-SHA256 over network id + body with the given key, cut to 16 bytes. The gossip key keeps strangers out.
#### `format_for(state, target)`
Which format to speak to one member: 1 if this server has no signing key (`signs` false) or the target said it reads only 1; otherwise `min(2, kNewest)`. A member that never said gets 2. (Note: with `kOldest` = 2 a receiver drops format 1, so such a packet is not understood by a current build.)
#### `send(state, port, to, message, target, news)`
Build and send one UDP packet. It always starts with this server's own state; if the target is believed not alive, it also gets that fact about itself (so it can refute), with its own stamp when the number is far ahead (`far_ahead`): it may not remember that it ever said it. Adds `f` (from) and `ts` (time). The certificate of this server takes half a packet: it goes along unless the target surely has it (`holds_ours`) and there is news in its place. If `news` is true, fills the remaining room (up to `kMaxPacket`) with the least-sent broadcasts; one that doesn't fit waits for a packet with more room and doesn't hold back the ones behind it, and one whose certificate would fit in no packet goes without it. Broadcasts told more than about log2(members) times are removed (`limit` starts at 3 and grows by 2 per halving). Layout: 1 byte format, 16 bytes MAC, (format 2: 128 bytes hex signature), JSON body. The signature covers network id + format byte + body, so nobody can lower the format. The MAC covers format + signature + body. Sends with a callback that ignores the result. Returns whether the certificate went along. A `who` that is too long asks for fewer names, and a `told` that doesn't fit goes without the certificate of this server: who asks could open a packet of it, so it has it.
#### `holds_ours(state, target)` — does a member surely have the certificate of this server, it opens packets without it then.
#### `send_all(state, port, to, target, type)`
Send the whole member list in as many packets as needed (about 1400 bytes each, what every packet starts with included). Used for `sync`/`synced`. Stamps for alive members and for numbers that are far ahead, no certificates.
#### `send_told(state, port, to, target, names)`
The answer to `who`: for each name, eight at most, that is alive here, a packet `told` with its state, its stamp and its certificate.
#### `publish(state)`
Copy member health (and this server as always alive) into `published` under the mutex, for `health()`. At the end of every round, and at once when `apply` changes the status of a member, so a doubt that is cleared up in a moment doesn't count until the next round.
#### `persist(state, update)`
Queue a database upsert into `network_members` on the Worker. The insert is skipped if the name is in `network_removed` or the key of the certificate in `network_forgotten`. It may still wait for the transaction that takes the row away and put it back right after, so a second statement in the same transaction deletes a row like that again: a name that was forgotten stays free. Region and certificate are kept when the new value is empty; port is kept when 0. `takes_games` is never changed. A row that isn't there yet gets false: a server that joined has its row already, with what was said in its setup, so this one is there after an older copy of the database was put back, and the admin has to say yes first.
#### `write_incarnation(state)`
Queue the current incarnation for `site_settings.gossip_incarnation` on the Worker, the next start goes on from it.
#### `suspect(state, name)` (forward declared, defined later)
If the member is alive, print "no answer from" and apply a Suspect update at its current incarnation.
#### `try_address(state, name, address)`
Asks an address whether a member is there, with a ping that has a number of its own, and with the first one the address in use too. Where a name leads and where a packet came from are only hints, who answers has the key of the member. At most `kMaxTries` at once, one that was asked already isn't asked again until `settle`.
#### `settle(state, name, member)`
After `kTryTime` picks among the addresses that answered: the one the name leads to, then the one in use, and any other only when neither said a word. So a member that passes the packets of another one on doesn't become its address. Logs a move ("gossip: X answers at ...") and notes the answer.
#### `note_answer(state, name, member, from)`
Remembers in `answered` that the member answered from here, and writes it to `network_members.addresses` when it is new or `kWriteAnswered` old.
#### `look_up(state, name, member)`, `learn_address(state, name)`
Starts a lookup of a name. `learn_address` does it for a member without an address, once in `kLookAgain`. No port: mark suspect (cannot be pinged).
#### `take_lookup(state, name, found)`
The answer of the name server. A member without an address gets the first one, of the name or of `answered`. While it is silent (or the address in use isn't one of its name) the others are tried, with those it answered from in the last day. Name that leads nowhere: mark suspect (otherwise it would stay alive forever). A member known from before the start gets the whole list ("sync") now.
#### `find_members(state)`
Once a round: `settle` for each member, the lookups that are done or took longer than `kLookupTimeout`, and the next name: the one that waits the longest, one a round at most. A member that was silent for `kSilent` is looked up every `kLookAgain`, one that is heard every `kLookAtAll`. That way a member that moved is found within 90 seconds, also when its own packets don't come in before this server wrote to it.
#### `take_away(state, name)`
A member goes out of `members`. An address it had isn't the one of another member any more unless the name of that one leads there.
#### `tell(state, update)`
Queue an update for broadcasting, replacing an older one for the same name.
#### `certified(state, update)`
Check the update's certificate against the main's public key via `network::certified`.
#### `key_in(certificate)`
The member key in a certificate text.
#### `newer_certificate(current, offered)`
Should an offered certificate replace the known one? True if the known one is missing or has no `issued` time. Otherwise the offered one must have an `issued` at least as new, and a certificate with a key is never replaced by one without (an old certificate is still signed and could be used to speak as if the member had no key).
#### `set_certificate(member, certificate)` — store the certificate and its key.
#### `stamped(state, key, update)` — did the member itself sign "alive" at this incarnation and port.
#### `apply(state, update, reporter="")`
The heart of gossip: take a fact if newer than known, then pass it on. Steps in order:
1. Names in `removed` are ignored.
2. If it is about this server: if someone says it is not alive at the current incarnation or a higher one, go one above that and write it down (refute); every packet starts with this server, so everyone hears it. The others may know a higher number from when the clock here was ahead. One more than a week (`kMaxAhead`) above the clock (`far_ahead`) is made up and ignored, unless it is the one this server has now, or carries the stamp this server signed for it (and is below `kHighest`, 2^62).
3. A member nobody knows needs a valid certificate; for known members a changed role or region also needs one.
4. Work out which key signs for the member (a newer certificate in the news may carry a new one).
5. If a reporter relayed it: unknown members only come in alive; a member with a key must have a valid stamp for an alive claim; a "down" claim at an incarnation higher than the member ever used is made up and ignored.
6. Down/suspect claims from a reporter need two different accusers within 30 s (`accusers`).
7. Create or update the entry; store certificate; the member's own build info is only accepted from the member itself.
8. Newer test: alive needs a higher incarnation; suspect needs (alive and incarnation >=) or (suspect and incarnation >); dead needs not already dead and incarnation >=. Else return.
9. Update port (reset address on change), log status changes ("gossip: X is dead, it was alive"), role, status, region, incarnation; on alive clear accusers and keep stamp.
10. `tell` the news, with the certificate only while it is new; if status/region/certificate/new, `persist`; `learn_address`. A certificate that is new is written even when nothing else was.
#### `start(state)`
Runs each round until the server is ready. Reads settings; needs `setup_done`, network id, gossip key and node name, otherwise does nothing. Sets identity, keys and `signs`, then hands `remember` to the Worker. When the database doesn't answer the next round tries again (`starting`).
#### `remember(state, name)`
On the Worker. Raises `site_settings.gossip_incarnation` to the clock, or to a thousand (`kUnwritten`) above the one kept there when that is higher, and loads the members of `network_members` (with `addresses`) and `network_removed`. Back on the loop this server is ready with that incarnation, applies members admitted early, fills `members`, looks up all names at once and publishes. A member kept as `suspect` starts as alive: nobody knows since when it was in doubt, so it gets the time to answer that any other has.
#### `pick(state)`
Choose whom to ping: every 5th round, a random dead member with an address; otherwise the next in a shuffled order (members with no address are asked to learn one; dead ones skipped). Returns empty if nobody is pickable.
#### `round(state, port)`
The 1-second tick. Before ready it calls `start`. Then: if region, name or certificate changed in settings, update them, raise incarnation and write it down (the admin renamed the region; or a certificate with this server's key came, so it now signs). If the gossip key changed, keep the old one for 2 minutes, and forget where members answered: each one shows it again under the new key. Refresh the main's public key. If the last probe never got an ack (not even through helpers) mark that member suspect. Members suspect for 5 s become dead. Drop relays older than a probe period. `find_members` looks where everybody is. `pick` a target, send `ping`, and schedule after 400 ms a check that, if still unacked, forgets that the target has our certificate (it may have lost it) and sends `req` ("please ping X for me") to up to 3 random alive helpers. Ends with `publish`.
#### `sender_key(state, from, message)`
The key that must have signed the packet: the known one for the sender, or a newer one from the sender's own certificate carried in the first update (if certified and newer).
#### `receive(state, port, packet)`
Handle one UDP datagram. Rejects, in order: not ready, truncated, too short; unreadable format (`protocol::readable`, so format 1 is dropped while `kOldest` is 2); wrong MAC (current key, or the old key within 2 minutes); replay (the tag of format byte + MAC is remembered about two skew windows, capped at `kMaxSeen`); not a JSON object with `t`, `f`, `ts`; time off by more than 60 s; a packet from itself; format 1 from an unknown name; wrong signature (format 2 needs a key and a valid signature; format 1 is only taken from a member that has no key; both format-1 checks are unreachable while `kOldest` is 2). Then applies every update in `u` and `x` with the sender as reporter, records `heard` and `last_seen`, takes the place the packet came from as the address when there is none yet and asks it with `try_address` when it is another one, and acts on `t`: `ping` -> `ack`; `ack` -> mark the try it answers (same number, from the address that was asked), mark acked or forward to the relay requester; `req` -> ping the target and remember a `Relay`; `sync` -> reply `synced` with the whole list, the sender may just have started and gets our certificate again; `who` -> `send_told`. An alive member in the lists that is unknown here and came without its certificate is asked for with `who`, eight names at most. An ack of the target itself to a ping with our certificate sets `holds`.

**Public functions:**

#### `gossip::run(config)`
Creates the Tsunagi loop (`kEntries`, `kBufferCount`, `kBufferSize`), binds a UDP socket on `gossip_address:gossip_port`, makes timers, the Worker and the State (v6 if the address has a colon). Sets `peer`/`port`. Registers the receive callback (a packet that throws is logged and lost, gossip goes on; an error of the socket is logged once in `kTellErrors`, 10 s, and Tsunagi receives again), `probes.every(1 s, round)` and `syncs.every(30 s)` (a random alive member gets the whole list). Publishes `active_loop`/`active_state`, prints "gossip on udp ...", runs the loop, and clears the pointers at the end. Throws if bind fails (caught in `main.cpp`).
#### `gossip::admit(...)`
Under the mutex, posts to the loop: if ready, `apply` an Alive update at incarnation 0 and publish; if not ready yet, queue it in `admitted` so it is not lost. Does nothing if gossip is not running.
#### `gossip::forget(name)`
Posts: add to `removed`, erase from members and broadcasts, publish.
#### `gossip::drop(name)`
Posts: erase from members and broadcasts, publish; the name may come back.
#### `gossip::health()`
Return a copy of `published` under the mutex.

### `backend/src/network/homes.cpp` — where games live and how the main talks to members

#### Constants
`kTicketHeader` = `X-Ansekai-Ticket`; `kFileRoute` = `/api/storage/file` (the only route that takes a ticket in its address, because pictures and downloads cannot send headers); `kTicketPrefix` = `t2` (panel ticket held by the developer); `kProgram` = `p` (behind the time of a ticket that a program asked for), `kProgramFormat` = 3 (members of this format know that); `kMemberTicketPrefix` = `t3` (ticket of the main for one call with a purpose); `kMainTicket` = `-`; `kNodeHashSize` = 16 (a ticket names its member by the first 16 hex of the hash of its name); `kForwardTicket` = 60 s; `kPanelTicket` = 5 minutes; `kConnectTimeout` = 3 s; `kTimeout` = 15 s, for a call on every way it takes together; `kLeast` = 100 ms, with less time left a second way isn't tried; `kMaxInFlight` = 16; `kFailuresToOpen` = 3; `kOpenFor` = 10 s; `kJobPeriod` = 10 s; `kKeyRounds` = 6 (a node asks the main for the key every minute); `kPendingGiveUp` = "2 minutes"; `kPurgeAfter` = "60 days" (what a deleted game kept stays this long; its record and bills stay for good).

Ticket text formats: panel ticket = `t2.<user>.<game>.<memberhash>.<expiry seconds>.<signature>` (6 parts), with `.p` before the signature when a program asked (7 parts); member ticket = `t3.<purpose>.<user>.<game>.<memberhash>.<expiry>.<signature>` (7 parts). The signature covers everything before the last dot.

#### Private state
- `keys_mutex`, `remote_keys`: API key of a game -> name of the member that runs it. Used by `misdirected`.
- `members`: the names of `network_members`, under the same mutex; nothing until the database was asked the first time.
- `struct Breaker`: per-member circuit breaker and stats (`in_flight`, `failures`, `opened`, `open_until`, `calls`, `failed`, `milliseconds`, `last_failure`).
- `breakers_mutex`, `breakers`: the map of breakers by member name. `asking` is a second one for the calls that use `may_ask`: a slow room must not close the panel of a game, nor the other way around.
- `count_failure(breaker, started)`: a call got no answer. The third in a row lets the member rest for `kOpenFor`, after that a single one is enough; a call that started before the rest says nothing new.
- `seems_out(home)`: is this server no member as far as `members` knows, without the database. `out(home)`: the same, but the database has the last word before one is turned away, a member that joined a moment ago may not be in the list yet. This server itself is never out.

#### `wall_ms()` / `now_seconds()` — wall clock in ms / seconds since 1970.
#### `text_field(body, name)` — string field of a JSON object or empty string.
#### `node_hash(name)` — first 16 hex of SHA-256 of a member name: which member a ticket is for.
#### `split(text, separator)` — split a string_view on one char into parts (always at least one part).
#### `handle()`
A per-thread (thread_local) curl handle, reset on each use, so connections stay open and TLS is not paid on every call.
#### `call(method, url, body, content_type, ticket, timeout)`
HTTP call with libcurl: headers `X-Ansekai-Ticket` and `X-Ansekai-Protocol` (from `protocol::sending()`), optional `Content-Type`; connect timeout 3 s, in all the time that is left of the call; body sent unless GET or HEAD. The answer goes through `http::collect`, one above 32 MiB is none. Redirects aren't followed. Returns an `Answer` with status 0 if curl failed. Content type defaults to `application/json`. Used as fallback inside `call_member`.
#### `repeatable(method, path)` — may a call arrive twice: GET, HEAD and the routes between members (`/api/network/`), whose jobs send them again anyway. A change the owner makes in the panel isn't one.
#### `passed_on(answer)`
What a node answered, as the browser of the owner gets it: data and nothing else. Only `application/json`, `application/octet-stream` and `image/png` (a picture of a mail) go on, any other type, a status below 200, above 599 or a redirect becomes 502 `node_failed`. The answer carries `X-Content-Type-Options: nosniff` and `Content-Security-Policy: default-src 'none'; sandbox`, the bytes of a file also `Content-Disposition: attachment`. A picture gets `Cache-Control: private, max-age=86400, immutable`, its address names it for good. Nothing else of what the node sent goes along, no header and no cookie.
#### `node_down(home)` — 503 `{"error":"node_down","node":home}`.
#### `user_json(database, user_id)`
The account as a node keeps it, without password (nobody signs in on a node): id, email, displayName, username, `planId` (the id of `auth::find_plan`, `unlimited` while everyone is; one nobody knows goes as it is, and the node refuses the account and keeps what it had), `planLimits` (`plan_store::definition`, only for a plan that isn't one of the build), `plan` (the same for a node of an older build: it knows three plans, so every other one is `live` there, too much for a while and nothing lost), status, statusUntil, statusReason, spendRules, `lockedGames` (ids of games locked for the plan's game limit), `jamGames` (for each game in the place of a game jam what it has on top of the plan, with the second it ends) and `mail` (for mails from addresses of ours: `limit`, the mails a day the admin approved, 0 for none; `plan`, the plan it was approved on, with `planLimits` like above; `stopped`, `texts`, `all` or empty). Why the mails are stopped stays on the main. Returns null JSON if the user does not exist. The hold goes along so a node stops games of a held account by itself.
#### `plan_of(user)`, `learn_plans(database, user)`
The plan the main says, `plan` when a main of an older build says no `planId`. And the plans of an account, which are kept (`plan_store::learn`) and read into memory before anything of the account is: with a plan nobody knows here its loops would stop and its cache would go. False when a plan is missing or has numbers out of their range.
#### `store_user(database, user)`
Upsert that user in the node's `users` table. Status other than `suspended`/`banned` becomes `active`. Missing `spendRules` becomes `{}`.
#### `store_jam_games(database, user_id, user)`
Writes `games.extra_limits` from `jamGames`, a game that isn't named there has nothing on top of its plan. An account without the field changes nothing.
#### `store_mail(database, user_id, user)`
Writes `mail` into the columns `mail_day_limit`, `mail_day_plan` and `mail_stopped` of the node's `users`. Wrong types count as nothing and the limit is held between 0 and 10^9. Then `game_mail::try_again`: mails that waited for this account are asked about at once. An account without the field changes nothing.
#### `took_everything(user, answer)`
Did a node take all of the account. Its answer says `jamGames`, `mail` and `plans`, one of an older version doesn't. When the account has something there, or a plan that isn't one of the build, that counts as not delivered, and the account goes again until the node is updated.
#### `node_create(request)` (route `POST /api/network/games`)
On a node only, with a `create` member ticket. The body must hold `game` and `owner` objects whose ids match the ticket (else 400 invalid_request; not a node or no ticket gives 404). The plans of the account come first (409 `unknown_plan`, nothing is stored then). In one transaction stores the owner, inserts the game and writes what its game jam adds and what the account may send (`ON CONFLICT DO NOTHING`, so a retry after a lost answer is fine). Returns 201 `{jamGames: true, mail: true, plans: true}`.
#### `node_drop(request)` (`POST /api/network/games/drop`)
Node only, ticket `drop`, game must be a UUID. Deletes the game row of that owner: a game the main gave up on that nobody ever saw ready.
#### `node_stop(request)` (`POST /api/network/games/stop`)
Node only, ticket `stop`. Marks the game deleted, stops its loops (`loops::stop_game`), clients (`players::stop_clients`) and cache (`cache::drop_game`), and empties the passwords of its mail accounts (`game_mail::forget_logins`). What it kept is purged later by `purge_deleted`.
#### `purge_deleted(database)`
For games deleted over 60 days ago and not purged: stop loops and call `games::purge_game`, the ones deleted first come first. A round works for `kPurgeFor` at most, a big game goes over many of them. One that can't go is told on stderr and leaves the ones after it their turn. Runs on every server for its own games.
#### `node_user(request)` (`POST /api/network/users`)
Node only, ticket `user` with game `-`. The body is the account JSON; id must match the ticket. The plans of the account come first (409 `unknown_plan`, nothing is stored then and the main sends it again). Stores it, what the game jams add to its games and what it may send, applies the plan to loops (`loops::apply_plan`), then updates `locked_at` of the owner's games from `lockedGames` and stops loops of locked games. If the account is held (status not active and not expired) it stops all loops of the user. Finally `players::follow_hold` cuts connected clients. Answers `{jamGames: true, mail: true, plans: true}`, what this version takes.
#### `regions(request)` (`GET /api/regions`)
Needs a signed-in user (401 otherwise). Lists each region that has a server which takes new games (from `network_members`, rows with a region and `takes_games`) with the count of these servers, healthy count and a `probe` address (a healthy server whose URL the browser times with a ping; empty string means this server; JSON null when no server of the region is healthy). Also gives the `default` region (`default_region`) and `open`, false when no server takes new games.
#### `panel_ticket(request)` (`POST /api/game/ticket`)
For the file browser of the panel, which moves files with the home itself. User must be signed in and own the game (404 game_not_found otherwise). If the game is here, returns empty url and ticket. If the game is pending or its home is down, 503 node_down. Otherwise returns the home URL and a 5-minute ticket. That ticket stands in the addresses of pictures, so `person` is false in it: whoever has one isn't the owner in person.
#### `home_of(request)` (`GET /api/network/home`, client route)
Any member answers where a game lives, selected by the API key (header `X-Ansekai-Key` or query `key`). Returns `{home, region}`, where `home` is the URL of the home (`network::url_of`), or empty (stay where you asked) for a game with no home or one whose home is this main. A home that is out of the network gives 503 node_down. Unknown key gives 404 game_not_found. Registered with `players::add_client_route`.
#### `forget_key(key)` — remove a key from `remote_keys`.
#### `sweep_pending(database)`
For every `pending` game, tries `open_remote`. If it worked (empty result) the game is ready and the loop continues to the next. If it failed and the game is older than 2 minutes (the SQL flag `created_at < now() - 2 minutes`), the row is deleted (`WHERE state = 'pending'`), its key is forgotten, and the home is told to drop it too with a `drop` ticket (it may have written the game after all). A log line says "game X was dropped, Y never took it". Younger failed games stay pending and are retried next round.

**Public functions:**

#### `homes::call_member(...)`
Circuit breaker + transport choice. A server that is out of the network (`out`) gets nothing: 503 node_down. Counts the call. If the member is "left alone" (`open_until` in the future) returns 503 node_down; if 16 calls are in flight returns 503 node_busy; both count as failed. Otherwise increments `in_flight` and tries `peers::call` first (headers: ticket and protocol format). It falls back to libcurl `call` with the time that is left when the member never had the call (`Unsent`), or when the call is `repeatable`; a change that may have arrived isn't sent again. A guard (`InFlight`) decrements `in_flight` however the call ends, also when something throws. Status != 0: reset failures, add time, return the answer (even 4xx/5xx statuses are answers). Status 0: `count_failure`, and 503 node_down.
#### `homes::in_network(member)`
Is it a member of the network, from the list in memory: it is there before the server listens and while the database is away. `rooms/network.cpp` asks it about the trips of older servers.

#### `homes::may_ask(member)` / `homes::asked(member, answered)`
The same rest for the calls between servers that don't go through `call_member`, like the data and the signals of rooms: ask first, tell afterwards how it went.
#### `homes::ticket(...)`
Build `t2...` text, with `.p` when `person` is false, and sign with `settings->ticket_private`. A node whose newest format in gossip is below `kProgramFormat` gets the ticket it knows, without `.p`, until it is updated. Throws `runtime_error("only the main signs tickets")` if the private key is empty (on nodes).
#### `homes::member_ticket(...)` — same with `t3` and the purpose.
#### `homes::read_member_ticket(request, purpose)`
Checks: 7 parts, prefix `t3`, purpose equal, public key known, user and game each `-` or a UUID, member hash equals the hash of this server's `node_name`, expiry parsed and not past, signature valid against `ticket_public`. Returns `Ticket{user, game}` or empty.
#### `homes::read_ticket(request)`
Same for `t2` (6 parts, or 7 with `p` before the signature: then `person` is false). Only for GET/HEAD on `/api/storage/file` may the ticket come from the `ticket` query (it can end up in logs or links, so no other route accepts it).
#### `homes::request_game(request)`
Empty if `games_differ`; otherwise the first non-empty of query `id`, query `gameId`, body `gameId`.
#### `homes::games_differ(request)`
True if `id`, `gameId` or the body `gameId` name different games, or the body `gameId` is not a string.
#### `homes::forward(request)`
Main only; only paths `/api/game` or under `/api/game/` except `/api/game/ticket` and `/api/game/delete`. Needs a UUID game and a signed-in owner (else empty = handle here). If the game's home is another member: pending -> 503 game_pending; dead -> node_down. Saving an own mail account (`/api/game/mail/save`) whose address stands at or below the domain of our addresses gives 400 `address_of_site`: a node doesn't know that domain. Otherwise calls the home with the same method, path, query, body and content type and a 60 s ticket, and returns `passed_on` of the answer. After every call it asks `game_mail::tell_owner`, which writes to the owner when the mail accounts of the game were changed; no answer counts like a yes there. Registered with `router.set_forward` in `main.cpp`.
#### `homes::misdirected(request)`
Main only, skipped for `/api/network/*` and `/api/rooms/link`. Reads the API key (header, or `key` query for `/api/` paths) and looks in `remote_keys`. A home that is out of the network gives 503 node_down, nobody is sent there. A GET of `/api/storage/file` gets a redirect to the home; anything else gets 421 `wrong_home` with `home`, with client CORS headers. Called by `site/site.cpp` for game requests.
#### `homes::load(database)` — `load_members`, then fill `remote_keys` from games whose home is another node.
#### `homes::load_members(database)` — read the names of `network_members` into `members`, one load at a time so an older answer never replaces a newer one. Called at start, when a member joins or is taken out, and in every round of `run`.
#### `homes::place(database, region)`
No network yet: this server keeps the game. Otherwise the region is cleaned (400 invalid_region); members of the region that take new games are ordered by fewest games, then join time, then name. None: 409 `new_games_closed` when no server anywhere takes any, 409 `region_closed` with the open regions when the region is there, 400 unknown_region when it isn't. First pick: this server, or a member gossip saw alive with a packet heard (`last_seen > 0`). Otherwise the first "doubtful" member (suspect, or alive but never heard). Otherwise 503 region_down. A member gossip does not know at all is never chosen.
#### `homes::open_remote(database, home, game_id)`
Reads the game (404 game_not_found if the row is gone), remembers its key in `remote_keys` right away (a client cannot reach the main for it while it waits), POSTs the game and the owner JSON with a `create` ticket. On non-201 prints an error and returns the 503 (or the call error). On success sets `state='ready'` and, when the home took everything (`took_everything`), records the delivered account revision in `account_deliveries`.
#### `homes::call_stats()` — builds `CallStats` from breakers; `average_ms` = total ms / answered calls; `left_alone` rounds up (+1) while open.
#### `homes::stop_remote(...)` — POST `/api/network/games/stop` with a `stop` ticket; on status 200 sets `home_stopped = true`.
#### `homes::push_user(database, user_id)` — for each distinct remote home of the user's games that is not down, calls `deliver_account`.
#### `homes::deliver_account(...)` — reads the account revision first, POSTs `user_json` with a `user` ticket (game `-`) and on 200, when the node took everything (`took_everything`), records `GREATEST(old, revision read before the call)` in `account_deliveries`. A change during the call is picked up in the next round.
#### `homes::down(home)` — gossip status is "dead", or the server is out of the network. A member gossip doesn't know yet is not down.
#### `homes::run(stop)`
Loop every 10 s inside try/catch ("network jobs failed"). On the main with a network: `sweep_pending`; deliver accounts to homes whose `account_deliveries.revision` is older than `users.account_revision` (ready, not purged, not down); stop remote games that were deleted and not `home_stopped`. If setup is done on any server: `load_members` and `purge_deleted`. Every 6th round (about a minute, starting with the first): a node calls `network::refresh_key`; every server calls `network::write_members`. Waits with a condition variable that wakes on stop.
#### `homes::add_routes(router)`
Registers: `GET /api/regions`, `POST /api/game/ticket`, `POST /api/network/games`, `.../games/drop`, `.../games/stop`, `.../users` (all `RouteMode::Blocking`), the client route `GET /api/network/home`, and the tiny `GET /api/network/ping` (body `{}`, `Cache-Control: no-store`, with a CORS preflight) that browsers time to measure distance to a region.

#### `homes::answered_since(member, moment)`
Did a call that `asked` heard of get an answer from the member since then. A game whose trips to a home got no answer rests until that: the beats go on meanwhile, and the first one that is answered says that the home is back.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kProbePeriod` | 1 s | one ping per round |
| `kAckTimeout` | 400 ms | wait before asking helpers |
| `kSuspectTimeout` | 5 s | suspect becomes dead |
| `kSyncPeriod` | 30 s | full list trade |
| `kIndirectProbes` | 3 | helpers per failed ping |
| `kDeadProbeEvery` | 5 rounds | try a dead member |
| `kMaxPacket` | 1400 | packet size cap |
| `kMacSize` / `kSignatureSize` | 16 / 128 | MAC bytes / hex signature length |
| `kMaxSkew` | 60000 ms | allowed clock difference |
| `kAccusationWindow` / `kAccusers` | 30 s / 2 | members needed to believe "down" |
| `kOldKeyFor` | 2 min | old gossip key grace |
| `kMaxSeen` | 200000 | replay memory cap |
| `kMaxAsked` | 8 | names in one `who` and answers to it |
| `kUnwritten` / `kMaxAhead` | 1000 / 1 week | incarnations a start skips / how far above the clock one is believed |
| `kHighest` | 2^62 | no signed number above this is believed either |
| `kTellErrors` | 10 s | errors of the socket in the log at most this often |
| `kLookupTimeout` | 5 s | time for a name server |
| `kSilent` / `kLookAgain` | 30 s / 20 s | heard nothing from a member for this long / then its name is looked up this often |
| `kLookAtAll` | 10 min | how often the name of a member that is heard is looked up |
| `kTryTime` / `kMaxTries` / `kMaxNamed` | 1 s / 8 / 3 | time the addresses of a member have to answer beside each other / how many at once / of one name |
| `kWriteAnswered` | 5 min | an address that answers all the time is written down this often |
| `kEntries`, `kBufferCount`, `kBufferSize` | 256, 64, 4096 | Tsunagi loop sizing |
| `protocol::kOldest` / `kNewest` | 2 / 2 | readable formats |
| ticket prefixes | `t2`, `t3` | panel / member ticket |
| `kNodeHashSize` | 16 | hex chars naming a member in a ticket |
| `kForwardTicket` / `kPanelTicket` | 60 s / 5 min | ticket lifetimes |
| `kConnectTimeout` / `kTimeout` | 3 s / 15 s | connecting / a call on all its ways |
| `kMaxInFlight` | 16 | calls to one member at once |
| `kFailuresToOpen` / `kOpenFor` | 3 / 10 s | circuit breaker |
| `kJobPeriod` | 10 s | main job loop |
| `kKeyRounds` | 6 | every ~minute: key refresh and `write_members` |
| `kPendingGiveUp` | 2 minutes | pending game age before being dropped |
| `kPurgeAfter` / `kPurgeFor` | 60 days / 10 s | deleted game data kept, and the time a round deletes |
| `peers::call` default timeout | 15 s | member call wait |
| `quic::kAlpn` | `ansekai-peer/2` | QUIC protocol name |
| `quic::kMaxWaiting` | 64 MiB | Calls that wait for one QUIC connection |
| header `X-Ansekai-Protocol` / `X-Ansekai-Ticket` / `X-Ansekai-Key` | | format, ticket, game API key |

## Things that bite

- All gossip `State` belongs to the loop thread. Never touch it from another thread: use `loop.post` (like `admit`) or read `health()`.
- An address is a hint until somebody answers there. Don't set `member.address` from a packet or a name server, call `try_address`: a packet can be sent again from anywhere, and a name can lead to somebody else for an hour.
- Never block the gossip loop. The database goes through `Worker`, names through `sockets::lookup`, whose answer `find_members` picks up; results come back with `state.loop.post`. The Worker captures `&state`; the state must outlive it (the Worker is created before and destroyed after in `run`).
- `forget` blocks a name forever (until the database record is changed), `drop` does not. Use the right one.
- Incarnation is the rule of "newest": only the member raises its own. Restart sets it to the current time in ms, so news from before is older. Do not invent higher numbers for others.
- Format changes take two releases (see `protocol.hpp`). `format_for` and the `format < 2` checks in `receive` are left for the two-release rule; today they do nothing because `kOldest` is 2. Do not change them without raising the format plan.
- The packet MAC covers the signature and body; the signature covers the format byte. Change the layout in `send` and `receive` together.
- Replay protection keys on format byte + MAC (17 bytes). The remembered set is bounded by time and count.
- A member with a key must prove "alive" with its own stamp when others relay it; "down" claims need two different accusers.
- Tickets: a `t2` ticket never opens `t3` routes and vice versa. Always check the member hash (`node_hash`), the expiry and the signature. Only the file route may read a ticket from the query.
- Always validate game ids with `core::is_uuid` before use in tickets or queries.
- `call_member` returns an error (503) both when the member is dead and when this server is protecting itself; a 4xx/5xx answer from the member is a normal answer and is passed through.
- `remote_keys` is guarded by `keys_mutex`; `misdirected` holds the lock while building its answer. Keep that code short.
- `place` never picks a member gossip does not know. A brand new member has to be heard first or be the only doubtful one.
- `forward` skips `/api/game/ticket` and `/api/game/delete` on purpose; those are handled by the main itself.
- `open_remote` returns empty on success and a response on failure; `sweep_pending` relies on that inverted meaning.
- Migrations are append-only: new columns used here (`home_stopped`, `account_deliveries`, `network_removed`) live in migrations 031 to 033; never edit a written migration.

## How to change it

1. **Add a new member-to-member call (a route the main calls on a node).** In `homes.cpp` write a handler like `node_stop`: read a ticket with `read_member_ticket(request, "yourpurpose")`, check `settings->role == "node"`, validate ids with `is_uuid`, do the work, return `{.body = "{}"}`. Register it in `homes::add_routes` as a `RouteMode::Blocking` route under `/api/network/`. On the main, call it with `call_member(home, "POST", path, body, type, member_ticket("yourpurpose", user, game, home, kForwardTicket))`.
2. **Add a field to the account sent to nodes.** Add it to `user_json` and read it in `store_user`, or in a function of its own like `store_mail` (and the nodes' `users` table needs a new numbered migration). Bump `users.account_revision` wherever it changes so `homes::run` redelivers. When a node of an older version has to hear it after its update, let `node_create` and `node_user` answer that they took it and ask for that in `took_everything`.
3. **Tune failure detection.** Change `kProbePeriod`, `kAckTimeout`, `kSuspectTimeout`, `kIndirectProbes` at the top of `gossip.cpp`. Keep `kAckTimeout` far below `kProbePeriod`, and remember all members must agree roughly on timing.
4. **Add a field to what a member tells about itself.** Add it to `Health` (header), `Member`, `Update`, `update_json` (inside `v`), `parse_update`, `self_update`, the copy in `apply` and `publish`. Old members ignore unknown keys; keep defaults of 0. If the format becomes incompatible, follow the two-release rule in `protocol.hpp`.
5. **Change how games are placed.** Edit the SQL and the loop in `homes::place` (for example weighting by load). Keep the rule that this server and members gossip heard alive come first.
