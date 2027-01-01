# backend-network: module index

Reading help for `Ansekai/backend/src/network` and `Ansekai/backend/include/ansekai/network`. Turkish version: [../../tr/backend-network/README.md](../../tr/backend-network/README.md). The design of the module is in [ARCHITECTURE.md](../../../backend/src/network/ARCHITECTURE.md).

## What this module is

**Ansekai** is a game backend: one C++ server program that game clients talk to, plus a web panel for game makers. It is built on **Tsunagi**, the io_uring network engine of this project (a C++ library that gives an event loop, UDP/TCP sockets and timers).

One Ansekai install is a **server**. Several servers can be joined into a **network**. In a network there is exactly one **main** (the server that has the admin panel, the master database and the private key that signs things) and any number of **nodes** (extra servers, usually in other countries). Both are **members**. Every member has a **name** (a domain like `eu-1.example.com`) and a **region** (a label like `Europe`). Every game lives on one member for life: its **home**. A **room** is one live game session.

`backend-network` is the code that makes several servers behave as one product. It does seven jobs:

1. **Gossip** (`gossip.cpp`): every member sends small UDP pings to the others and learns who is alive, what version they run and whether they are updating (SWIM style: ping, ask helpers, suspect, dead).
2. **Homes** (`homes.cpp`): choose which member a new game lives on, sign short-lived **tickets** (signed strings that let the main's panel act on a node), forward panel requests to the home of a game, redirect game clients that came to the wrong server (HTTP 421), and run the background jobs of the main (retry pending games, push account changes to nodes, stop deleted games).
3. **Membership** (`network.cpp`): how a new server joins a network, how the main signs a **certificate** (a signed member card) for each member, how the shared keys are made new, how a member is removed, which databases every server reaches, the login of ScyllaDB, and the admin routes of the network page.
4. **Peers** (`peers.cpp`, `quic_client.cpp`): the fast road between members. One long-lived TCP (sealed) or QUIC connection per member instead of a new HTTPS request per call. When it fails, the caller falls back to plain HTTP.
5. **Format number** (`protocol.cpp`): the version of the server-to-server messages, so servers on different builds can talk during an update.
6. **Releases** (`releases.cpp`): every member gives out its newest signed release (manifest, keys, package) and a node accepts an order "take this release" from the main.
7. **Locked copies** (`copies.cpp`): every server gives members the copies of itself that `ansekai-backup` locked and signed, and nothing else.
8. **One life at a time** (`life.cpp`): a server that was brought back on another machine is found by the old one, which stops.
7. **Rollouts and updating** (`rollouts.cpp`, `updating.cpp`): the main walks through the nodes one canary first, then waves, and asks each to take the newest release. A server about to update stops opening new rooms and closes old ones at a deadline.

## Where it sits

```
 main.cpp ----- configure / load / add_routes / threads -----> network
 site (every HTTP request) -- read_ticket, request_game, misdirected --> homes
 games routes (create/delete game) -- place, open_remote, stop_remote --> homes
 users / billing routes -- push_user --------------------------> homes
 rooms (rooms/network.cpp) -- peers::call, known_member, gossip::health --> network
 site admin pages -- gossip::health, call_stats, peers::counts --> network
 rooms, gossip, network -- updating::state ---------------------> updating

 network ---> http (router, Response), db (Database), auth (signatures, HMAC),
              core (Config, ThreadPool), site (settings), loops/players/cache
              (stop games on a node), webtransport (QUIC server side), tsunagi
 network ---> other members: UDP gossip, HTTPS, TCP peers, QUIC peers
 network ---> outside programs: files in update_path (request.json, take.json),
              members_path (firewall list), releases_path (signed releases)
```

Words you will meet: a **plugin** is a Luau script a developer uploads; a **link** is a game client's direct encrypted connection; a **Self packet** is the sealed packet format of a link; **Kura** is the object store (not used here); a **world** is an uploaded physics scene and **sync** is object synchronisation (neither is used here).

## Files

| File | What it holds | Where to read |
|---|---|---|
| `include/ansekai/network/gossip.hpp` | `Health`, `run`, `admit`, `forget`, `drop`, `health` | [part 1](part-1.md#backendincludeansekainetworkgossiphpp--public-face-of-gossip) |
| `include/ansekai/network/homes.hpp` | `Placement`, `Ticket`, `Answer`, `CallStats`, tickets, forward, place, remote game calls | [part 1](part-1.md#backendincludeansekainetworkhomeshpp--public-face-of-homes) |
| `include/ansekai/network/network.hpp` | setup, certificates, addresses (declarations) | [part 1](part-1.md#backendincludeansekainetworknetworkhpp--setup-certificates-addresses-implementation-networkcpp-another-part), [part 2](part-2.md#backendincludeansekainetworknetworkhpp--the-public-face-of-networkcpp) |
| `include/ansekai/network/peers.hpp` | `Transport`, `Answer`, `Counts`, `call`, `serve_tcp`, `serve_quic` | [part 1](part-1.md#backendincludeansekainetworkpeershpp--member-to-member-calls-without-plain-http-implementation-peerscpp-another-part), [part 2](part-2.md#backendincludeansekainetworkpeershpp--the-public-face-of-peerscpp) |
| `include/ansekai/network/protocol.hpp` | format numbers | [part 1](part-1.md#backendincludeansekainetworkprotocolhpp--format-numbers-implementation-protocolcpp-another-part) |
| `include/ansekai/network/quic_client.hpp` | `quic::Client`, `kAlpn`, the constants of the signed start of a call | [part 1](part-1.md#backendincludeansekainetworkquic_clienthpp--quic-client-to-a-member-implementation-quic_clientcpp-another-part) |
| `include/ansekai/network/releases.hpp` | release routes | [part 1](part-1.md#backendincludeansekainetworkreleaseshpp--release-routes-implementation-releasescpp) |
| `include/ansekai/network/copies.hpp`, `src/network/copies.cpp` | routes that give out the locked copies of this server | [part 3](part-3.md#backendsrcnetworkcopiescpp--the-routes-that-give-out-the-locked-copies) |
| `include/ansekai/network/life.hpp`, `src/network/life.cpp` | is this machine still the server, asked at its own name | [part 3](part-3.md#backendsrcnetworklifecpp--is-this-machine-still-the-server) |
| `include/ansekai/network/rollouts.hpp` | rollout loop and admin routes | [part 1](part-1.md#backendincludeansekainetworkrolloutshpp--taking-releases-to-nodes-implementation-rolloutscpp) |
| `include/ansekai/network/updating.hpp` | `State`, updating functions | [part 1](part-1.md#backendincludeansekainetworkupdatinghpp--this-server-is-updating-state-implementation-updatingcpp) |
| `src/network/gossip.cpp` | the UDP failure detector, membership news, certificates in news, replay guard | [part 1](part-1.md#backendsrcnetworkgossipcpp--the-gossip-loop-swim-like-member-watcher-over-udp) |
| `src/network/homes.cpp` | tickets, placement, forward, 421, circuit breaker, node routes, 10 s job loop | [part 1](part-1.md#backendsrcnetworkhomescpp--where-games-live-and-how-the-main-talks-to-members) |
| `src/network/protocol.cpp` | `sending`, `of`, `software`, `read_release` | [part 2](part-2.md#backendincludeansekainetworkprotocolhpp-and-backendsrcnetworkprotocolcpp--the-format-number-of-server-to-server-messages) |
| `src/network/network.cpp` | join codes, join, certificates, new keys, member removal, databases, ScyllaDB login, transport choice, admin routes | [part 2](part-2.md#backendsrcnetworknetworkcpp--membership-certificates-keys-and-admin-routes) |
| `src/network/peers.cpp` | TCP link and server, QUIC link, frame sealing, `call` with fallback | [part 2](part-2.md#backendsrcnetworkpeerscpp--the-fast-road-between-members) |
| `include/ansekai/network/sockets.hpp`, `src/network/sockets.cpp` | lookups, connecting, reading and writing that end in time | [part 3](part-3.md#backendincludeansekainetworksocketshpp-and-backendsrcnetworksocketscpp--sockets-that-end-in-time) |
| `src/network/quic_client.cpp` | QUIC client on its own thread, one stream per call | [part 3](part-3.md#backendsrcnetworkquic_clientcpp--a-quic-client-on-its-own-thread-one-stream-per-call) |
| `src/network/releases.cpp` | routes that give out the signed release; node-side `take` | [part 3](part-3.md#backendsrcnetworkreleasescpp--the-routes-that-give-out-the-signed-release-and-let-the-main-order-a-take) |
| `src/network/rollouts.cpp` | the main's rollout loop (canary, waves) and its admin routes | [part 3](part-3.md#backendsrcnetworkrolloutscpp--the-mains-loop-that-takes-a-release-to-the-nodes) |
| `src/network/updating.cpp` | the "about to update" state, `request.json` and `status.json` | [part 3](part-3.md#backendsrcnetworkupdatingcpp--the-this-server-is-about-to-update-state) |

Each part also ends with "Settings, constants and limits", "Things that bite" and "How to change it".

## Key concepts

- **Join code**: text `ansekai-join:<id>:<secret>:<key of the main>:<address of the main>`. The admin makes one for a new server on the Network page. It works once and for an hour, may be for one address only, and the main keeps only the hash of its secret. The key in it is what the new server trusts.
- **Network key**: text `ansekai-net:<id>:<secret>`. Every member holds it and shows it when it asks for a release. It lets nobody join.
- **Gossip key**: a shared secret that authenticates gossip packets (HMAC) and seeds the TCP peer keys. It changes with the network key when a member is taken out and when the admin makes new shared keys.
- **Certificate**: a card the main signs for each member (name, role, region, and the member's public key). Gossip carries it so a member can verify strangers without the database.
- **Member key**: each member's own Ed25519 key pair. It signs gossip packets, the TCP hello, the calls to other members, the question for the keys and what this server tells of the use of accounts.
- **Incarnation**: a counter only a member raises about itself; the higher number is the newer news. At start it is the current time in ms.
- **Ticket**: a signed, short-lived string. `t2` is a panel ticket (a user acts on one game of one member). `t3` is a member ticket of the main for one purpose. The special pair user `-`, game `-` means "a system call from the main".
- **Home**: the member where a game lives. It is chosen once by `homes::place`.
- **Transport**: how members call each other: `http`, `tcp` or `quic`. The main chooses it for the network.
- **Format number**: the version of server-to-server messages. Today this build reads 2 and 3. In 3 a call names its receiver and is good once, and a member signs its rows about use.
- **Release, rollout, canary, wave**: a signed build; the main's plan to take it to every node; the first node taken alone; the groups that follow.
- **Updating**: the state a server enters when `release.sh` writes `request.json`.

## Reading order for a newcomer

1. This file and [ARCHITECTURE.md](../../../backend/src/network/ARCHITECTURE.md), sections 1 and 2.
2. [Part 2](part-2.md), "How it works": how a server joins a network, and the format number.
3. [Part 1](part-1.md), "How it works": gossip, then homes (tickets, placement, forward).
4. [Part 2](part-2.md), `peers.cpp`: the fast road and its fallback.
5. [Part 3](part-3.md): releases, rollouts, updating, and the QUIC client.
6. The "Things that bite" and "How to change it" sections of each part before you edit anything.
7. Tests: [backend-tests part 4](../backend-tests/part-4.md#ansekaibackendtestse2enetworkpy--members-gossip-rooms-across-servers-quotas-holds-releases-rollouts) (`network.py`).
