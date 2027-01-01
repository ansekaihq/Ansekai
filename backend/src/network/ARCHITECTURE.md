# ARCHITECTURE: backend/src/network

This file explains how the network module of the Ansekai backend is built, how its parts talk, and how to change it. Per-function detail lives in the part files of the guide, see the [module index](../../../guide/en/backend-network/README.md). Turkish version: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

Short words first. **Ansekai** is the game backend (the server program `ansekai`). **Tsunagi** is its io_uring network engine. **Kura** is the object store (not used here). **Kumi** is the visual scripting that becomes Luau. A **server** is one Ansekai install. Servers join into a **network**. The **main** is the one server that owns the network (admin panel, master database, signing key). A **node** is any other server. Both are **members**. A **home** is the member where a game lives for life. A **room** is a live match. A **plugin** is a Luau script of a developer. A **link** is a direct encrypted connection of a game client (its packet format is the **Self packet**). A **world** is an uploaded physics scene; **sync** is object synchronisation. A **module** is a switchable feature of a game. A **loop** is either a Tsunagi event loop or a developer's timed Luau job; the text says which.

## 1. The parts and how they talk

```
                     main.cpp (starts threads, adds routes, ticks)
                         |
   +---------------------+---------------------------------------------+
   |                     |                      |                      |
 gossip.cpp           homes.cpp             network.cpp           releases.cpp
 (UDP, 1 thread)      (tickets, place,      (join, certs,         (give out signed
   |                   forward, jobs)        keys, admin routes)   release, node take)
   | health()            |  call_member           |                      |
   | admit/forget/drop   v                        | peers::set_transport |
   |                  peers.cpp  <----------------+                      |
   |                  (call: tcp | quic | http-empty)                     |
   |                     |  quic_link                                    |
   |                     v                                   rollouts.cpp (main loop)
   |                quic_client.cpp                            asks via homes::call_member
   |                                                                     |
 protocol.cpp (format number, software text)               updating.cpp (request.json / status.json)
```

- **gossip** is the only owner of "who is alive". Everyone else reads `gossip::health()`, a copy. `network.cpp` pushes membership changes in with `admit`, `forget` and `drop`.
- **homes** is the road for the main to a node: `call_member` signs nothing itself but sends a ticket made by `ticket` or `member_ticket`. They are signed with the ticket key of the main, or with the key of its paper once the main came back out of a copy and the member knows that ([office](../office/ARCHITECTURE.md)); `office::round::may_tell` keeps an account back while that main catches up. It tries `peers::call` first and falls back to libcurl HTTPS when that is safe. It has a circuit breaker per member and asks nobody who is out of the network. `may_ask` and `asked` are the same rest for the calls of rooms.
- **network** holds membership, certificates and keys in `site_settings`, `network_members`, `network_removed`, `network_forgotten` and `network_invites`. It hands the login of ScyllaDB to the nodes and asks them which databases they reach. It also chooses the transport (`peers::set_transport` through `site::load`).
- **peers** keeps links: a `TcpLink` client (one reader thread) or a `quic::Client` per member, and the TCP server (`serve_tcp`) and QUIC server (`serve_quic`, whose real server is in `webtransport/server.cpp`). A call is the same bytes as the HTTP request, so the same route code answers it (`run_request` through the router).
- **sockets** has the blocking work on sockets and name servers, every function with a time it ends at. peers, quic_client, gossip and network use it.
- **protocol** gives `sending()`: the newest format every living member can read, computed from gossip health.
- **releases / rollouts / updating** are the update chain: the main's `rollouts::run` asks a node (`/api/network/release/take`), the node's `releases::take` writes `take.json`, an outside root program installs, and `updating::refresh` shows the "about to update" state.
- **copies** gives a member the locked copies of this server: `GET /api/network/copies` (what is said of each with its signature, the newest first, eight at most) and `GET /api/network/copies/file?number=`. `ansekai-backup` makes them as root and only the key of the owner opens them. The server reads them from `copies_path` and changes nothing, there is no route that takes or deletes one. `GET /api/network/copies/files?number=` gives the list of the packs with the files of players of a copy, `GET /api/network/copies/pack?name=` one of them by its hash. Whoever has the network key may ask, 240 lists and 30 files an hour and 600 packs a day for one address, 2000 packs a day for all, and two at once. What an asker does with them is in the [deploy architecture](../../../deploy/ARCHITECTURE.md).
- **life** keeps a server from living twice. `deploy/restore.sh` gives it a later life (`site_settings.life`, the second it happened) each time it comes to another machine. `GET /api/network/life` answers with it, signed with the member key. `life::over` asks the own name of this server for it at the start, before anything is charged, sent or answered, and `life::run` once a minute (`ANSEKAI_LIFE_CHECK`): a later life under the same key means that the server is there now, and this process ends with 78, which systemd takes for the end. An answer without that signature counts for nothing. A main that came back out of a copy has new keys: the answer has its paper as well, and `office::papers::hear` closes a main that sees a higher one than its own. `life::set_aside` looks for the two folders of root that say that this machine isn't the server (`restoring`, `moved` in `ANSEKAI_ROOT_PATH`), before the database is opened.

Reading: [gossip](../../../guide/en/backend-network/part-1.md#backendsrcnetworkgossipcpp--the-gossip-loop-swim-like-member-watcher-over-udp), [homes](../../../guide/en/backend-network/part-1.md#backendsrcnetworkhomescpp--where-games-live-and-how-the-main-talks-to-members), [network](../../../guide/en/backend-network/part-2.md#backendsrcnetworknetworkcpp--membership-certificates-keys-and-admin-routes), [peers](../../../guide/en/backend-network/part-2.md#backendsrcnetworkpeerscpp--the-fast-road-between-members), [quic client](../../../guide/en/backend-network/part-3.md#backendsrcnetworkquic_clientcpp--a-quic-client-on-its-own-thread-one-stream-per-call), [releases](../../../guide/en/backend-network/part-3.md#backendsrcnetworkreleasescpp--the-routes-that-give-out-the-signed-release-and-let-the-main-order-a-take), [rollouts](../../../guide/en/backend-network/part-3.md#backendsrcnetworkrolloutscpp--the-mains-loop-that-takes-a-release-to-the-nodes), [updating](../../../guide/en/backend-network/part-3.md#backendsrcnetworkupdatingcpp--the-this-server-is-about-to-update-state).

## 2. Main data flows

### 2.1 A node joins the network

```
admin: "Add a server" --POST /api/admin/network/invite--> main admin_invite: hash kept, code shown once
       for a name of the network with "again": its member key is forgotten, its secret and the shared keys go, its games stay, and it joins with the code like a new one
node: setup_node / start, parse_invite: network, secret, key of the main, address of the main
  join_main --POST /api/network/join--> main: join()
                                          code good? then name, region, format overlap, removed? taken?
                                          certify() -> certificate
                                          one transaction: use the code up + insert network_members
                                          gossip::admit, notice to the admin
  <---- certificate, gossipKey, ticket public key, memberSecret, networkSecret, scylla, members ----
  checks every field again (the ticket key is the one of the code, certified(), own key)
  store_join: site_settings (setup_done...) + network_members, in one transaction
  every minute: refresh_key --POST /api/network/key (HMAC proof + signature)--> main key_for_member
```

### 2.2 Gossip round

```
every 1 s   round(): pick() one member -> "ping" (MAC + signature)
            after 400 ms with no ack -> "req" to up to 3 helpers (they ping for us)
            still no ack -> suspect; suspect for 5 s -> dead
every 30 s  "sync": send the whole list to one random alive member
unknown     a name that came without its certificate -> "who" -> "told" with the certificate
on packet   receive(): format -> MAC -> replay -> JSON -> time skew -> signature
              -> apply() each update (newest incarnation wins) -> ack / forward / relay
news about  status or region change -> persist() on the Worker thread -> network_members
```

### 2.3 Creating a game on another member

```
panel -> games/routes.cpp (main)
   homes::place(db, region)      of those that take new games: fewest games, healthy first
   homes::hold(db, placement)    still true in the transaction that writes the row 'pending'
   homes::open_remote(...)       POST /api/network/games  (ticket "create") to the home
        201 -> games.state = 'ready', account revision recorded once the home says that it took all of the account
        fail -> stays 'pending'; homes::run -> sweep_pending retries every 10 s,
                drops it after 2 minutes (and tells the home to drop it too)
```

### 2.4 A panel request for a game that lives elsewhere

```
browser -> main  /api/game/...  (signed-in owner)
   router.set_forward -> homes::forward
        home down -> 503 node_down;  pending -> 503 game_pending
        else call_member(home, same method/path/body, 60 s ticket) -> passed_on: status and bytes, as JSON, a PNG or a file and never as a page
             an own mail account below the domain of our addresses -> 400 address_of_site, only the main knows that domain
             a change of the mail accounts of the game -> game_mail::tell_owner: a mail of the site to the owner
game client -> main with a key of a remote game -> homes::misdirected -> 421 wrong_home (+ home), 503 node_down when the home is out of the network
```

### 2.5 A call between members (peers)

```
homes::call_member
  out of the network, breaker open or 16 in flight? -> 503 at once
  peers::call(member, ...)  -- transport http: Unsent
        tcp:  TcpLink (hello signed with member keys, X25519, ChaCha20-Poly1305 frames)
        quic: quic::Client (ALPN ansekai-peer/2), one stream per call, [name][signature over the secret of the connection] in front
        connecting, writing and the answer share one time (15 s)
        the member never had all of it / 501 peer_unsupported -> Unsent;  it may have run -> Unanswered;  no answer: the member "rests" 10 s
  Unsent, or a call that may run twice -> libcurl HTTPS with X-Ansekai-Ticket and X-Ansekai-Protocol, in the time that is left
  no answer -> 503 node_down
```

### 2.6 A release reaches a node

```
main: latest.json (+ .sig) in releases_path, release.sh turns it once the release answered on the main
rollouts::step every rollout_check_seconds
   open_rollout (newer sequence) -> rollouts + rollout_members rows
   canary: ask() first node -> POST /api/network/release/take (ticket "-","-")
   node: releases::take writes take.json -> systemd unit runs `ansekai-release take` as root
         -> it fetches GET /api/network/release and /release/package (network key header)
         -> verifies signatures with its own root key, installs
   node: updating::refresh reads request.json -> no new rooms, close at deadline, writes status.json
   main: follow() reads GET /api/network/release/take; done after the health check of the node,
         or gossip shows "release N" for 30 checks, both only with the units and scripts of the release -> member done
   after canary_minutes, while a done node still runs it: ask up to `wave` waiting nodes at once; failure -> rollout 'failed'
```

## 3. State and where it lives

| State | Where | Notes |
|---|---|---|
| Network id, secret, gossip key, role, name, region, ticket keys, own certificate, member secret and key pair, `peer_transport`, login of ScyllaDB, the last incarnation of gossip | database table `site_settings` (one row), cached by `site::load` | changed inside a `Transaction`, then `site::load`; the network secret, gossip key, ticket and member private keys, member secret and the password of ScyllaDB are written locked with `site::secrets::seal` (AES-256-GCM, `site/ARCHITECTURE.md`) and `site::load` opens them |
| Members, their certificates, member secrets and keys | table `network_members` | the main writes it in `join`, the secret locked with `seal`, and opens it with `secrets::open` before it checks a proof (`/api/network/key`); `signs_keys` says that a member signs that question; nodes copy the members in `store_join` without secrets |
| Removed names | table `network_removed` | a removed name is never admitted again; the key it signed its use with is kept for the bill |
| Forgotten keys | table `network_forgotten`, in memory for `certified` | the name is free again, a certificate with the old key isn't good anywhere |
| Join codes | table `network_invites` | only the SHA-256 of the secret, the name it is for, its end, who used it |
| Home of a game, pending/ready, `home_stopped`, `purged` | table `games` | `place`, `open_remote`, `sweep_pending`, `stop_remote` |
| Account copy on a node, delivered revision | `users` (node) and `account_deliveries` (main) | `push_user`, `deliver_account`, `store_user`, `store_jam_games`, `store_mail` |
| Rollouts | tables `rollouts` and `rollout_members` (migration `113_rollouts.sql`) | main only |
| Which servers take new games | `network_members.takes_games` on the main | `join`, `create` and `admin_games` write it, only `place`, `hold`, `default_region` and `regions` read it; gossip never changes it, and a row it has to write itself takes none until the admin says so |
| Where a member answered in the last day | `network_members.addresses`, on every server its own | written by gossip (`note_answer`), read by `write_members` and at the start of gossip; it carries a mark of the gossip key |
| Live gossip view | memory: gossip `State` (loop thread) and a published copy for `health()` | rebuilt after restart from `network_members` |
| API key to home name | memory: `remote_keys` in `homes.cpp`, filled by `homes::load` | guarded by `keys_mutex` |
| Who is in the network | memory: `members` in `homes.cpp`, from `network_members` at start, with every join and removal and every 10 s | guarded by `keys_mutex`; the database has the last word before one is turned away |
| Circuit breakers and call statistics | memory: `breakers` and `asking` in `homes.cpp` | guarded by `breakers_mutex` |
| TCP/QUIC links | memory: `links()` in `peers.cpp` | rebuilt on demand |
| Updating state | memory atomics in `updating.cpp`, backed by files in `update_path` | `request.json`, `status.json` |
| Take order | files `take.json`, `take-state.json` in `update_path` | written by `releases::take` (and by the outside tool) |
| Releases | files in `releases_path` (`latest.json`, `.sig`, packages) and `release_state_path` | read only by this module |
| Locked copies of this server | files in `copies_path` (`<number>.age`, `.files`, `.json`, `.json.sig`, and `packs/`) | read only by this module, `ansekai-backup` writes them |
| Which life of this server this is | PostgreSQL `site_settings.life` (`224_life.sql`) | written by `ansekai --after-restore` and, on the way back of a move, by `deploy/scripts/restore-here.sh`, never by a server that runs |
| Firewall list | file `members_path`, one IP per line | written by `write_members` for a root program: where the names lead, and where a member answered in the last day while its name leads somewhere else |

Migrations used by this module (append-only; never edit a written one): see the [migrations guide](../../../guide/en/backend-migrations/README.md). Names seen in the parts: `024_network`, `025_gossip`, `026_regions`, `031_member_certificates`, `033_account_deliveries`, `113_rollouts`, `135_member_keys`, `173_join_codes`, `175_gossip_incarnation`, `218_new_games`.

## 4. Threads and locks

| Thread | Started by | What it does |
|---|---|---|
| gossip loop | `std::jthread` in `main.cpp` running `gossip::run` | owns gossip `State`; blocks until stopped |
| gossip `Worker` | made inside `gossip::run` | database work; posts results back to the loop |
| `homes::run` | `std::jthread` in `main.cpp` | every 10 s: sweep pending, deliver accounts, stop deleted games, purge; every 6th round `refresh_key` and `write_members` |
| `rollouts::run` | `std::jthread` in `main.cpp` | calls `step` every `rollout_check_seconds` (only on a set-up main) |
| TCP peer server | thread in `main.cpp` running `peers::serve_tcp` (only if `peer_port` is not 0) | Tsunagi loop; hello and frames; calls go to a pool of 8 threads, queue 4096, one member has 6 threads at once |
| QUIC peer server | thread running `peers::serve_quic` | `webtransport::Server` with `peers = &router` and `member`, the check of the signature |
| TCP link reader | one per `TcpLink` | reads answers, completes promises |
| QUIC client worker | one per `quic::Client` | all ngtcp2 work; other threads use `outbox` and an eventfd |
| name lookup | `sockets::lookup`, one for each name, 256 at most | `getaddrinfo` and nothing else, who asked doesn't wait longer than it wants |
| route threads | the router, for `RouteMode::Blocking` routes | all routes of this module are Blocking, so they may use the database; the release package route is a stream route reading files through the blocking pool |
| main tick | `main.cpp` | `updating::refresh(rooms::running())` |

Locks and rules:

- Gossip `State` belongs to the loop thread only. Other threads call `loop.post` or read `health()` under `shared_mutex`. Never block the loop; the database goes to the `Worker`, names to `sockets::lookup`.
- `homes.cpp`: `keys_mutex` (remote keys, members), `breakers_mutex` (breakers). Both are held for a look into a map and never over a call or a query. Each thread has its own libcurl handle (`thread_local`).
- `peers.cpp`: a `TcpLink` has two locks. `writing_`, a timed one, is over the counter and the socket write (sealing and writing stay together), `mutex_` over who waits for an answer; never write while holding `mutex_`. The mutex of `links()` is never held while a link opens or ends. The TCP server's `connections` map is touched by its loop thread only. The loop code never touches the database (`known_key` reads gossip only).
- `quic_client.cpp`: `streams` and ngtcp2 objects are worker-only; `outbox` is under the client mutex.
- `updating.cpp`: atomics for state and `file_mutex` for `request.json` between the ticker and `set_deadline`.
- Each thread that needs the database uses `db::thread_connection()`; never share a connection.

## 5. How it fails and recovers

- **A member dies**: gossip marks it suspect, then dead after `kSuspectTimeout` (5 s). Every 5th round it still pings a dead member in case it returns. A restarted member goes on above the incarnation it wrote down before, or at the current ms when that is higher, so old news does not win and neither does a clock that was ahead. A false "suspect" about us is refuted by going one above it, also at a number far above the clock when it is the one we have or carries our own signature.
- **A call fails**: `peers::call` says whether the member may have had it (`Missed`); a failed member rests 10 s (`kRestAfterFailure`) and HTTP takes its calls, which don't make the rest longer. A member of 1.18 gets HTTP where the network calls over QUIC. A change that may have arrived isn't sent again, the owner sees `node_down`. `homes::call_member` opens its breaker after 3 failures for 10 s, then after every single one until a call is answered, and allows 16 calls in flight; while open it answers 503 `node_down` without a call.
- **A member stops reading, or takes a byte now and then**: a write gives up when nothing moved for 5 s or the time of the call is over; the link ends and the next calls go over HTTP.
- **A name server doesn't answer**: calls wait 3 s at most, addresses of members stay in the firewall list, and gossip tries again.
- **A member moves, or its name leads to somebody else for a while**: it stays where it answers. When this server hears nothing from it for 30 s, its name is looked up every 20 s and every address of it, and those it answered from in the last day, get a ping beside the one in use; one that answers, signed, takes over. It is found within 90 s without a restart, also when it can only be reached after this server wrote first (`find_members`, `try_address`, `settle`).
- **The old machine of a server that was brought back starts again**: it hears of the later life at its own name, a main of the later paper, and stops, within a minute when it never stopped. While the name leads nowhere, or still to itself, it runs: `deploy/restore.sh` asks the owner before whether it is off.
- **A server takes no new games**: the others of its region get them. With none left the region is closed (409 `region_closed`), with none anywhere all are (409 `new_games_closed`). What lives there goes on.
- **The admin takes a member out**: from the commit on `call_member` sends it nothing, no ticket is made for it and nobody is sent there; its connections close within a second. Its games stay `down`.
- **A game could not be created**: it stays `pending`; the 10 s job retries it; after 2 minutes it is deleted and the home is told to drop it. `node_create` uses `ON CONFLICT DO NOTHING`, so a retry after a lost answer is safe.
- **A node missed an account change**: `account_deliveries.revision` is older than `users.account_revision`; the next job round delivers again. A node of an older version takes the account without saying that it knows the limits of game jams or of mails: when the account has any, it counts as not delivered and goes again every round, so the node hears them once it is updated.
- **A node was offline when the keys changed**: it fetches the new keys through `refresh_key` within about a minute; the old gossip key still opens packets for 2 minutes (`kOldKeyFor`).
- **A rollout fails**: a node that answers 404 (old build) or reports `failed`, `held` or `nothing` fails the rollout, and so do one that has only the files of the release (`system` in its answer) and one whose install doesn't end in 30 hours; asking stops until the admin retries or skips that node, or the node reaches the release by itself (`unblock`). A newer release replaces the rollout.
- **The server restarts while updating**: `request.json` is read again on every tick; `status.json` is deleted when the request is gone.
- **Join while the main doesn't answer, or something else answers**: `502 main_unreachable`; the code stays good as long as the main made no member with it, the server still starts and the setup page can try again.
- **Silent failures to know**: `updating::write_file` fails silently; `refresh_key` returns silently when the main is down.

## 6. Security boundaries

What it trusts:

- A join code (`ansekai-join:...`) for one join, looked up by its hash. The network key (`ansekai-net:...`), compared in constant time, only for release download. The gossip key for gossip MACs and as input of TCP peer keys.
- The **main's ticket public key** as the root of trust for certificates. A new server has it from its join code, so from the admin: nothing an answer says is trusted until it is verified against it (`join_main`, `store_join`).
- An address proves nothing: not the one DNS gives and not the one a signed packet comes from, which can be sent again from anywhere. Only an answer to a ping that went to exactly this address counts (`note_answer`), under the gossip key of now, so a server that was taken out leaves none of its addresses open.
- Names come only as real domain names (`allowed_address`), because an IP can change hands; `insecure_network` relaxes this for developer machines.

What it checks:

- Gossip: format readable, MAC (current or old key), replay memory, JSON shape, time skew of 60 s, signature with the member key (format 2), certificate for unknown members or changed role/region, a member's own build info only from itself, "down" claims need two accusers in 30 s, an "alive" relayed by someone else needs the member's own stamp. A field of another type counts as missing, and a packet that can't be read is lost and nothing else.
- Join: a code that is unused, less than an hour old and for this name, on the main only; a name that is taken or removed is refused, whatever the code. A name that only gossip brought, without a secret here, isn't taken.
- Key requests: HMAC proof with the member secret over network, name and time (60 s) and a signature with the member key over the same; a new member key must be signed by the old key; removed names are refused. The key of a forgotten member opens nothing. The question carries the paper the node knows, so an old main ends with it, and a node that knows one takes only an answer the key of the paper signed.
- Tickets: signature (of the paper this server knows, else of the ticket key), expiry, member hash, purpose; a `t2` never opens a `t3` route. Only `/api/storage/file` may take a ticket in its address, and the ticket the panel gets for it says that no person asks: it opens no mail page of a game and shows no emails of players. Game ids go through `is_uuid`. Member routes answer 404 (not 403) to hide themselves.
- Peers TCP: signed hello with time window of 60 s, X25519 key exchange, per-direction keys, counters as nonces, frames up to 32 MiB, at most 256 connections without hello, hello within 5 s, 16 connections of one member and 64 MiB of answers it doesn't read; a member that is out or has a new key loses the connections it had.
- Answers of members: 32 MiB at most on every transport. What the panel gets of a node is JSON or the bytes of a file, with `nosniff` and a policy that lets nothing run, without headers or redirects of the node.
- Peers QUIC: every call starts with the name of its member and an Ed25519 signature over the network, the name and a secret exported from this TLS connection, checked with the key gossip knows. Before that at most 64 KiB are kept, for 5 s; 32 MiB of calls per connection, 256 connections per address.
- Release package: network key header, strict name regex `ansekai-[A-Za-z0-9._-]+\.tar\.gz`, no `..`. The module never trusts the release: the installer verifies signatures with its own root key, and the server never installs anything itself.
- Admin routes: `site::admin_of`, else 404.

When a server was broken into: `admin_remove` takes it out and `admin_renew` keeps every member; both make a new gossip key and a new network secret, which reach the other nodes at once. The admin hears of every server that joins.

## 7. Performance limits

| Limit | Value |
|---|---|
| Gossip ping | 1 per second per member; packet at most 1400 bytes |
| Full list sync | every 30 s to one member |
| Replay memory | at most 200000 packets |
| Calls in flight per member | 16 (`kMaxInFlight`); 15 s for a call on all its ways, connect 3 s |
| TCP frame | at most 32 MiB, an answer above it is 507 `answer_too_large`; server pool 8 threads, queue 4096, 1024 of it and 6 threads for one member |
| QUIC answer | at most 32 MiB, above it 507 `answer_too_large`; 64 MiB of calls wait at most; flow window 16 MiB per stream; idle 30 s |
| Release package read | 256 KiB pieces, streamed |
| Rollout | `wave` 1 to 50; `canaryMinutes` 0 to 10080 |
| Pending game | retried every 10 s, dropped after 2 minutes |
| Deleted game data | purged after 60 days |

`protocol::sending()` copies the whole gossip health map on each call; do not call it in a tight loop. `write_members` looks all members up at once and waits 3 s at most; it runs in the 10 s job, not on a request path.

## 8. How it is tested

[`backend/tests/members_test.cpp`](../../tests/members_test.cpp) has the unit tests: writes, reads and connections that end in time, the limit of an answer, the rest of a member, certificates, the addresses that stay open and those a member answered from. [`backend/tests/e2e/members.py`](../../tests/e2e/members.py) plays a member itself and lets it answer, read and speak wrongly, then takes it out; `test_member_addresses` sends its packets again from another address and passes them on. [`backend/tests/e2e/new_games.py`](../../tests/e2e/new_games.py) switches servers off and on, also while a game is being made. The rest is tested end to end by [`backend/tests/e2e/network.py`](../../tests/e2e/network.py), which starts a main and nodes. Its test functions: `test_network` (join codes, join, gossip, certificates, removal), `test_databases`, `test_scylla_login`, `test_updates`, `test_peer_transports`, `test_peer_strangers`, `test_room_network`, `test_homes`, `test_quotas`, `test_member_keys`, `test_gossip_attacks` (forged packets), `test_main_moves` (the name of the main leads elsewhere and it comes back at another address), `test_delete_games`, `test_holds`, `test_releases`, `test_rollouts`. Other suites that mention the network (not checked one by one): `faults.py`, `latency.py`, `operations.py`, `alerts.py`, `connections.py`, `website.py` and `fuzz.py` (under `backend/tests/e2e`). The fuzzers in `backend/tests/fuzz` do not cover this module (they cover HTTP, WebSocket, wire, Luau, physics, world). Reading: [backend-tests part 4](../../../guide/en/backend-tests/part-4.md#ansekaibackendtestse2enetworkpy--members-gossip-rooms-across-servers-quotas-holds-releases-rollouts) and [the tests architecture](../../tests/ARCHITECTURE.md).

## 9. How to add or change

1. **A new member-to-member route (main calls a node)**: write a handler in `homes.cpp` like `node_stop`: read a ticket with `read_member_ticket(request, "purpose")`, check the role is `node`, validate ids with `is_uuid`, do the work, return `{}`. Register it in `homes::add_routes` as `RouteMode::Blocking`. On the main call it with `call_member` and a `member_ticket` of the same purpose.
2. **A new admin action**: handler in `network.cpp` that starts with `if (!site::admin_of(request)) return error_response(404, "not_found");`; register in `add_routes`. If it changes keys end with `site::load(database)` and `push_keys(database)`.
3. **A new field in what a member tells about itself (gossip)**: add it to `Health`, `Member`, `Update`, `update_json`, `parse_update`, `self_update`, `apply` and `publish`. Old members ignore unknown keys.
4. **A new transport**: add a value to `Transport`, extend `name_of`, `transport_from`, `transports_json`, grow `counters`, add a branch in `peers::call`, and update the admin list and `admin_transport` validation.
5. **Change the format number** (two-release rule): release one raises `kNewest` only; release two raises `kOldest` when the old format may stop.
6. **A new certificate field**: change `certify` and `certified` together, keep the old signed text unchanged, sign the new field with a second signature (like `keySignature`), and make `certify_members` re-sign old cards.
7. **A new rollout action**: add a branch in `admin_change`; if a new state is needed add a NEW migration (never edit `113_rollouts.sql`) and handle it in `step`.
8. **Placement rules**: edit the SQL and loop in `homes::place`, and `hold` with it when it must still be true once the game is written; keep "this server and members heard alive come first".
9. **Tuning**: gossip constants at the top of `gossip.cpp`; QUIC limits at the top of `quic_client.cpp`; breaker constants in `homes.cpp`. Keep `kAckTimeout` far below `kProbePeriod`.
10. After a change add a line to `CHANGELOG.md` under Unreleased, and run the network e2e suite (and `deploy/test/run.sh` if a deploy file changed).

Each part file also has "Things that bite" with traps per file.
