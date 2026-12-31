# 2. The big picture

Sources: [README.md](../../../README.md), [docs/cluster.md](../../../docs/cluster.md), [backend/ARCHITECTURE.md](../../../backend/ARCHITECTURE.md), [deploy/README.md](../../../deploy/README.md), the READMEs of Tsunagi, Kura, Docs, Sasayaki and Inkpop.

## A city, to start with

Keep this picture in your head for the rest of the guide.

| In the city | In Ansekai |
| --- | --- |
| The roads and the delivery trucks | **Tsunagi**: moves bytes over the network and the disk |
| A warehouse with shelves | **Kura**: stores files as "objects" on a disk |
| A city hall that knows everyone and issues papers | The **main server** (it also holds the website and the panel) |
| Branch offices in other cities | **Node servers**, each in a region |
| The branch where your shop is registered for life | The **home** of a game |
| Branch offices phoning each other every second to ask "are you alive?" | **Gossip** |
| The shop manager's office (a web page) | The **panel** |
| A phone app that lets customers call the shop | An **SDK** inside the game |
| A printed manual | **Docs** |

Now the real thing.

## Picture 1: every part and how they connect

```
  GAME MAKER (developer)                                 PLAYER
  uses a browser                                         uses a game made with Godot / Unity / web / C++
        |                                                  |
        v                                                  v
 +--------------+                                +----------------------+
 | The panel    |                                | An SDK inside the    |
 | (Next.js,    |                                | game: native, web,   |
 |  frontend/)  |                                | Godot, Unity         |
 +------+-------+                                +----------+-----------+
        | /api/* (forwarded)                                | HTTPS, WebSocket, WebTransport, TCP, UDP
        v                                                   v
 +--------------------------------------------------------------------------+
 |  THE ANSEKAI SERVER   (one C++ program named "ansekai", backend/)        |
 |                                                                          |
 |   http, tls, webtransport, link   <- ways to receive data                |
 |   players, auth, data, realtime, storage, cache, content   <- features   |
 |   plugins, loops, rooms, worlds, kumi   <- running developer code (Luau) |
 |   billing, usage, limits, site, mail, mcp, oauth   <- running the service|
 |   game_mail   <- mails of games, from own accounts or addresses of ours  |
 |   network   <- talking to other Ansekai servers                          |
 +--------+-----------------+----------------------+------------------------+
          | built on        | built on             | stores in
          v                 v                      v
   +-------------+   +--------------+     +--------------------+   +-----------+
   | Tsunagi     |   | Kura         |     | PostgreSQL         |   | ScyllaDB  |
   | network and |   | object store |     | accounts, players, |   | usage and |
   | file engine |   | (files, disk |     | saves, rooms rows  |   | logs of a |
   | (io_uring)  |   |  cache)      |     | (the "database")   |   | network   |
   +-------------+   +--------------+     +--------------------+   +-----------+

 Separate from the server:  Docs site (Docs/)  Sasayaki (AI model, Python)  Inkpop (an example game)
```

Notes on the picture, each checked in the code:

- The panel never talks to the game's data directly. From `frontend/ARCHITECTURE.md`: the C++ backend is "the only thing the panel calls". The browser talks to Next.js, and `/api/*` is forwarded to the backend (README, "Run").
- The server is one program. `backend/CMakeLists.txt` builds a library `ansekai_core` (all of `src/*.cpp` except `main.cpp`) and the executable `ansekai` (`src/main.cpp`). `main.cpp` "only wires": it starts the modules and the threads (`backend/ARCHITECTURE.md`).
- ScyllaDB is optional. In a network without it the servers share what accounts use over the main, and logs stay on the home of the game.

## Why five ways to send data?

A game client can reach the server in five ways. Each exists for a reason, taken from `docs/rooms.md`, `native/PROTOCOL.md` and the module guides:

| Way | In one line | Why it exists |
| --- | --- | --- |
| **HTTP** | Ask a question, get an answer, done | Simple, works everywhere. Used for most calls |
| **WebSocket** | A phone line that stays open, either side can talk | Lets the server push news (a change in the Realtime Database, a room message) |
| **WebTransport** | Like WebSocket but on QUIC (a newer, UDP based transport), can also send "lossy" datagrams | Fast for browsers. The server gives it HTTP/3 (`backend/src/webtransport`) |
| **TCP** (called a "link", the **Self** protocol) | Plain reliable stream with the server's own sealed packets | For native games that want low delay |
| **UDP** (the Self protocol too) | Packets with no promise of delivery, but very fast | For fast games where an old position is worthless |

For TCP and UDP the server hands the client a secret key over a safe HTTPS call first, then both sides encrypt every packet with it (`backend/src/link/ARCHITECTURE.md`, `native/PROTOCOL.md`). A browser cannot open raw TCP or UDP, so the web SDK falls back to the browser modes.

## Picture 2: inside the one server process

When you run `./backend/build/ansekai`, one process starts. It has many threads (workers that run at the same time). From `backend/ARCHITECTURE.md`:

```
 main thread: runs the HTTP server (Tsunagi loops inside)
 threads:  watchdog     (tells systemd "I am alive")
           link         (TCP/UDP game packets)
           webtransport (QUIC, if it could start)
           peers_tcp, peers_quic  (calls from other servers)
           gossip       (tells other servers "I am alive")
           billing, mail, game mail, alerts, metrics, status, telegram ...
           rooms, remote_data, watch   (rooms and their data copies)
           files, cache (delete what nothing needs anymore, shrink the Kura stores)
           ticker       (every 5 seconds: save counters)
           signal       (waits for SIGTERM, then stops everything nicely)
 each of them uses its own database connection when it needs one
```

The start order and the stop order are in `backend/ARCHITECTURE.md`. In short: read settings, connect to PostgreSQL and run migrations (scripts that create or change the tables), open Kura stores, start the network parts, then block in `server.run()`. On stop (SIGTERM), rooms get 20 seconds to close, counters and the mails on their way are written down, and the process exits.

## Main, node and home: a network of servers

One server can run everything. When one machine is not enough, servers join into a **network**. From `docs/cluster.md`:

- **Every game lives on exactly one server**, its **home**. Its players, saves, files, plugins and loops are only there. This is on purpose: copying a live game to many servers would be slow and never quite in sync.
- **The main** is the first server. It holds the website, the panel, the accounts and "the list of games". It also holds games like any node.
- **A node** is any other server. It runs games only. Every page of the site answers 404 on a node.
- Both are called **members** of the network.

```
                        +---------------------------+
   developer's browser->|  MAIN  (example.com)      |  site, panel, admin,
                        |  PostgreSQL: accounts,    |  accounts, plans,
                        |  games list, network keys |  "game -> home" list
                        +---+----------+-----------+
          signed calls over |          | gossip over UDP (port 4004)
          HTTPS/QUIC        |          |  "n1 is alive", "n2 holds games X, Y"
                 +----------+--+    +--+-------------+
                 | NODE n1     |    | NODE n2        |   ... any number
                 | region      |    | region         |
                 | Europe      |    | Asia           |
                 | home of     |    | home of        |
                 | games A, B  |    | game C         |
                 +-------------+    +----------------+
        player of game A  ---->  talks to n1 (found with GET /api/network/home)
```

Important rules (from `docs/cluster.md`):

1. **Nobody votes.** Every fact has one owner who announces it. A server says "I hold games X and Y". Nobody else speaks for it.
2. **A game never moves.** Its region and home are for life.
3. **The panel always opens on the main.** When it needs data of a game on a node, the main forwards the request with a short **service ticket** ("user U on game G of member M, until time T").
4. **Only the main admits new members.** A new node shows a **join code** the admin made for it, good once and for an hour; the main signs a **certificate** for it. The code also carries the key of the main, so the node knows whom to trust.
5. **If a node dies, nothing moves.** The panel shows "This node has a problem, we are working on it" for its games. They return when the node returns.
6. **If the main dies**, a **standby main** can take over after the other members act as witnesses (more than half must be unable to reach the main for 30 seconds). It then points the domain's DNS record to itself. (This is the plan in `docs/cluster.md`; read that file for how much of it is built.)

### Gossip

Every second, each server pings one random member over UDP. If there is no answer, it asks a few others to try, so one bad network link does not mark a server dead. News ("n4 joined", "n2 is gone", "n1 holds games X, Y, Z") travels inside these small packets. Packets are signed twice (a key shared by the network, and the key of the member that sent it). This design is called SWIM, and it is the same idea used by Consul and Cassandra (`docs/cluster.md`).

## Where data lives

From `docs/cluster.md`, "Where data lives":

| Place | Holds |
| --- | --- |
| **PostgreSQL on the main** | Developer accounts and sessions, plans and billing, the list of games (id, name, owner, key, region, home), site settings, network members |
| **PostgreSQL on each node (and on the main for its own games)** | Players, player sessions, Player Data, the Realtime Database, module settings, usage counters |
| **Kura on each server** | The files of Storage, and the disk part of the Cache. Default folders: `backend/storage` and `backend/cache` (README) |
| **Memory** | The memory part of the Cache, sessions of TCP and UDP links, running rooms and loops, counters not yet saved |
| **ScyllaDB (shared by every server, in a network that has one)** | Usage of every account on every server, bill months, logs of plugins and loops (30 days) |

In short: the main knows "account to games" and "game to home". The home keeps everything of the game.

## Picture 3: how a server is installed

From `deploy/README.md`. One command from your computer sets up a whole server:

```
your computer:  Ansekai/deploy/push.sh root@203.0.113.10 --domain play.example.com --email you@example.com ...
      |  copies the code over SSH, runs install.sh on the server
      v
 the server:   Caddy  (ports 80/443, gets certificates from Let's Encrypt)
                 |-- /api  --> ansekai backend   (port 4000)
                 |-- site  --> panel (Next.js)   (port 3000)
                 |-- docs  --> Docs site         (port 3001, optional)
               game clients also reach:  4443 (HTTPS + WebTransport), 4001 (TCP), 4002 (UDP)
               servers of a network reach each other:  4004/udp (gossip), 4006 (member calls)
               PostgreSQL, systemd services (ansekai-backend, ansekai-panel, ansekai-docs ...)
```

Debian 13 or Ubuntu 26.04, Linux 6.0 or newer, as the deploy README says.

## The smaller parts, one by one

### Tsunagi: the engine

Linux only, C++23. It uses **io_uring**, a Linux way of asking the operating system for many network and disk jobs in one go and hearing about the finished ones later, with very few "system calls" (the doors you knock on to ask the OS for something). One **Loop** is one thread with one io_uring ring. It does TCP, UDP, timers and file work (`Tsunagi/README.md`). The API is callbacks: you start a job and give a function to run when the kernel finishes it. Ansekai's HTTP server, WebSocket, TLS and sockets are built on top of it. Kura too.

### Kura: the object store

An S3-like store on one disk: buckets of objects, put, get with a range, head, delete, list by prefix, uploads in parts. A write is acknowledged only when it is on the disk, and a crash reopens at the last finished write. Every byte read is checked against a checksum (`Kura/README.md`). Ansekai uses it for the files of Storage and the disk part of the Cache.

### The panel and the site (frontend)

Next.js. The landing page, login, the dashboard of games (one page per feature: Auth, Data, Realtime, Plugins, Rooms, Storage, Cache, Content, Worlds, Loops, SDK, Settings, Stats), the admin side, and the setup wizard. The panel also has a visual scripting editor called **Kumi**: you draw blocks and lines, and it turns them into Luau code (`backend/src/kumi/ARCHITECTURE.md`). The server only runs the Luau.

### The SDKs

Libraries a game puts inside itself. They all speak one **protocol** written in `SDKs/native/PROTOCOL.md` ("a change to the protocol changes this page first"):

- **native**: C++20 core with a C API. Windows, macOS, Linux, Android, iOS. Includes TLS (Mbed TLS) inside.
- **web**: for browsers and Node, no dependencies.
- **godot**: a Godot GDExtension that wraps the native SDK.
- **unity**: C#, wraps the native SDK, and uses the web SDK in WebGL builds.
- **cli**: `npx ansekai push` puts the Luau of a repository on a game. It lives inside the Ansekai repository.

### Docs

A Next.js site that shows documentation pages. It has no content of its own: pages are written in the **Docs** tab on the admin side of Ansekai, stored in the backend, and the site fetches them from `/api/docs` (cached 10 seconds) (`Docs/README.md`).

### Sasayaki

A code-completion model for Luau: about 47M parameters, Llama-shaped, trained only on Lua and Luau. These are Python scripts you run one by one (`collect.py`, `tokenizer.py`, `prepare.py`, `train.py`, `evaluate.py`, `export.py`). It is not a server. A search over the Ansekai folder found no code that calls it, so today it is a separate project.

### Inkpop

A draw-and-guess game for phones made with Godot 4.7 on Ansekai. One player draws, the others guess in the chat, three rounds make a game. Its server code is Luau (`server/sketch.luau` a room, `server/lobby.luau` a plugin), pushed with the CLI. It is the example used in the next file.

## Next

[03-a-request-from-start-to-finish.md](03-a-request-from-start-to-finish.md) follows one player action through all of this.
