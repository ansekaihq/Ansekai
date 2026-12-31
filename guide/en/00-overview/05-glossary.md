# 5. Glossary

Every term of the project, in plain words. Groups first, then an alphabetical list at the end for quick searching. Each entry says where to look in the real code or docs.

## Group A: the big words

| Term | Plain meaning |
| --- | --- |
| **Backend** | The part of a game that runs on a computer far away (a server), not on the player's phone. Accounts, saves and multiplayer live there |
| **Server** | A computer that answers other computers, or the program running on it. Here, the program is `ansekai` |
| **Client** | The thing that asks the server for something. Here, almost always a game on a phone or a computer, using an SDK |
| **SDK** | "Software development kit": a library that a game puts inside itself so it can talk to Ansekai without writing network code. Native, Web, Godot, Unity |
| **API** | The list of questions you may ask a program and the shape of its answers. `/api/players/login` is one |
| **Ansekai** | The game backend of this project (server + panel + SDKs) |
| **Tsunagi** | The engine under the server: it moves bytes over the network and the disk using Linux io_uring |
| **Kura** | The object store under files and the disk cache (a tiny S3) |
| **Kumi** | The visual scripting of the panel: draw blocks and lines, and it makes Luau code (`frontend/src/lib/kumi`; `backend/src/kumi` only validates the graph) |
| **Luau** | A small, fast dialect of the language Lua, made safe to run inside a sandbox. Game code that runs on the server is written in it |
| **Sasayaki** | A small AI model that completes Luau code. Separate project, Python scripts |
| **Inkpop** | The example draw-and-guess game made with Godot on Ansekai |
| **Docs** | The documentation website; pages are written in the Docs tab of the admin side |
| **Panel** | The web page where a developer manages games. Also called the dashboard |
| **Site** | The public website (landing page, legal pages). Same Next.js app as the panel |
| **Setup** | The wizard that opens on first start, on the machine itself, and asks the language, whether this server is a Main or a Node, and the setup code `install.sh` printed |

## Group B: people and keys

| Term | Plain meaning |
| --- | --- |
| **Admin** | Whoever runs this Ansekai installation. Has the hidden admin side |
| **Open admin side** | Eight hours in which one session may use the admin side, after it gave the password, a code of the authenticator app and a code by mail |
| **Critical action** | A change of the admin that asks for all three again, like taking a server out. The code in the mail opens this one request. The list is `kTable` in `backend/src/site/critical.cpp` |
| **Developer / owner / account** | A game maker with an account on the panel. Owns games |
| **Player** | A user of one game. Not the same as a developer account |
| **Guest** | A player who signs in without email or Google. Can later **upgrade** to a real account and keep the same id |
| **Game key** | The key from the SDK page of the panel. Sent in the `X-Ansekai-Key` header. It only names the game. It is not a secret |
| **Token** | A secret string given to a player (or an account) after sign-in, sent as `Authorization: Bearer ...`. The server stores only its SHA-256 hash |
| **Session** | The signed-in state of a player or of a link. The client holds the token, the server holds the rest |
| **Deploy key** | A key made on the Settings page of a game for the CLI. Reaches only the code of that game, with scopes (read, write, publish, delete). Looks like `ansekai_dk_...` |
| **Join code** | What lets one new server into a network (like `ansekai-join:<id>:<secret>:<key of the main>:<address of the main>`). The admin makes it on the Network page, it works once and for an hour |
| **Network key** | The secret every member of a network holds (like `ansekai-net:<id>:<secret>`). It is shown to get a release, it lets nobody join |
| **Release key / root key** | Keys that sign releases for a network. The root key stays on the maker's computer and signs the list of release keys that servers trust (`deploy/README.md`) |
| **Hold** | An admin can **suspend** (read-only panel) or **ban** (no sign-in) an account for 1, 7 or 30 days or for good. All its games stop everywhere (`docs/cluster.md`) |

## Group C: servers and the network

| Term | Plain meaning |
| --- | --- |
| **Main** | The first server of a network. Holds the site, the panel, accounts, plans, and the list of games. Can also hold games |
| **Node** | Any other server of a network. Runs games only. Every page answers 404 |
| **Member** | A main or a node |
| **Network** | Servers that joined together. A single server is a main with no other members |
| **Region** | A named place of a server, like Europe. A new game picks a region |
| **Home** | The member where a game lives, for life. Everything of the game is there |
| **Standby main** | A second server that follows the main and can take its place |
| **Gossip** | Each server pings one random member each second over UDP and spreads news in the same small packets. Port 4004 by default. Based on SWIM (`docs/cluster.md`) |
| **Certificate (of a member)** | A paper the main signs for a node: name, role, region, time and its public key. Other members check it |
| **Service ticket** | A short signed paper the main sends to a node: "user U, game G, member M, until time T". Lets the panel act on games of a node |
| **Witness** | A member that only says what it sees when a standby decides if the main is gone |
| **Epoch** | A counter that only goes up. For the main: "active main, epoch 5". For Sync objects: a new epoch with a new authority |
| **Pending game** | A game the main wrote for another server and has not yet been taken. Tried again every 10 seconds, dropped after 2 minutes (`docs/cluster.md`) |
| **Release** | A signed package (the server, libraries, panel, docs) that a main builds once and nodes install |
| **Caddy** | A web server put in front of Ansekai by `install.sh`; it gets certificates from Let's Encrypt |
| **systemd** | The Linux system that starts and restarts services. The backend has `WatchdogSec=60`: it is restarted if it hangs for a minute |

## Group D: ways to talk

| Term | Plain meaning |
| --- | --- |
| **HTTP / HTTPS** | Ask and answer. HTTPS is HTTP inside TLS |
| **TLS** | The encryption of HTTPS (padlock in the browser) |
| **WebSocket** | An open line where either side can speak, started from HTTP |
| **QUIC / HTTP/3** | A newer transport on UDP |
| **WebTransport** | A way for browsers to use QUIC: a reliable stream plus lossy datagrams. Server side: `backend/src/webtransport` |
| **TCP** | Reliable stream: bytes arrive in order or the connection breaks |
| **UDP** | Packets with no promise. Fast. Gossip and fast game links use it |
| **Datagram** | One UDP packet, or one unreliable QUIC message |
| **Link** | The direct encrypted TCP or UDP connection of a game client. The module is `backend/src/link` |
| **Self protocol / Self packet** | The packet format of a link: `[version][session id][counter][sealed(kind, message id, JSON) + 16 byte tag]` (`PROTOCOL.md`) |
| **Sealing / AEAD** | Encrypt a message and add a tag that proves nobody changed it. Ciphers listed in `PROTOCOL.md`: ChaCha20-Poly1305, AES-GCM, ARIA-GCM, AES-GCM-SIV |
| **Nonce / counter** | A number that must not repeat; each side counts its own packets so a copied packet is refused |
| **ML-KEM** | A key exchange that quantum computers should not break (levels 512, 768, 1024). Mixed with TLS so both must break |
| **HKDF** | A way to make a final key from secrets. The link key is `HKDF-SHA256(secret, salt = TLS key, "ansekai link key")` |
| **Wire format** | The compact binary format that rooms can use instead of JSON |
| **JSON** | Text format for data: `{"key":"level","value":3}` |
| **Push** | A message the server starts on its own, like "this value changed" |
| **Lane** | A named line (header `X-Ansekai-Lane`) that keeps calls of one game in order and limited. In the thread pools of the ports a lane is one address of a game, and all lanes of a game share a part of the threads |
| **421** | HTTP status "wrong server". Comes with the address of the home |
| **Callback** | A function you hand over to be called when a job finishes. Tsunagi's API is callback based |
| **io_uring** | A Linux feature: put many jobs in a shared queue for the kernel, read finished jobs from another. Few system calls |
| **SQE / CQE** | One request in the submission queue / one answer in the completion queue of io_uring |
| **Loop (Tsunagi)** | One thread with one io_uring ring. Do not mix with a Luau loop |

## Group E: game features (modules)

A **module** is one feature of a game that can be switched on or off, with a **mode** (`http`, `tcp`, `udp`, `websocket`, `webtransport`) for how it may be reached. The modules: `auth`, `data`, `realtime`, `storage`, `cache`, `plugins`, `rooms` (`players/ARCHITECTURE.md`), and `content` (`games/ARCHITECTURE.md`).

| Term | Plain meaning |
| --- | --- |
| **Player Data / cloud saves** | A value store for each player. A value is at most 12 KB (`docs/cluster.md`) |
| **Realtime Database** | A tree of JSON values at paths like `config/version`. Clients can subscribe and get pushes. Has rules, revisions and a `sync` to catch up |
| **Revision** | A counter of changes of a value; clients use it to skip duplicates and to catch up |
| **Storage / Files** | Files of players and games, kept by id for life. Rows in PostgreSQL, bytes in Kura |
| **Cache** | Fast temporary values. Two tiers: memory, and disk through Kura. Gone after a restart. Keys can have a `ttl` of 30 days at most |
| **Content** | Localization (texts per language) and remote config. A **draft** is editable, a **version** is frozen and numbered, the **live version** is what players get, a **bundle** is one language of one version |
| **Mail account** | An address of the developer's own mail provider, connected to a game in its settings, tab Mail. The **main** one sends the codes. Module `backend/src/game_mail` |
| **Address from Ansekai** | A name a game takes below a domain of the server, like `yourgame@ansekai.games`. It needs no mail account, goes over the main server and Amazon SES, and each mail costs a little. In the code `ready`. The admin turns these addresses on |
| **Tester** | Somebody who said yes to the test mails of a developer. Tests from an address of Ansekai go to nobody else |
| **Mail template** | A mail put together from parts in the panel, with one design and its texts in up to 20 languages. Server code sends it by its name and in a language with `ansekai.mail.send` |
| **Code (of a player)** | Eight letters that come by mail and prove a mailbox: for a forgotten password, a proven email or another one. It works only together with the **ticket** the game client got. A game designs how its mail looks, the words are of the server |
| **Plan** | What an account has that sets its limits, such as memory, cloud saves, ticks, loops. Solo is free; a new server also starts with Studio and Live, and the admin makes others on the page Plans. The plans stand in the table `plans`. One that isn't sold any more stays with whoever has it |
| **Price code** | The `pri_...` of a price in Paddle a plan is sold for, one for a month and one for a year, in the sandbox and for real money. It belongs to its plan for good |
| **Usage** | What a game uses (CPU time, ticks, traffic, storage). Counted and priced; the servers share it over the main or over Scylla |
| **Paddle** | The payment provider named in `backend/.env.example` ("Payments through Paddle"); stays off while its key is empty |
| **Unlimited** | A switch for an owner's own server: every account gets the unlimited plan, no prices |

## Group F: server code in Luau

| Term | Plain meaning |
| --- | --- |
| **Plugin** | A Luau program uploaded by a developer. Registers **handlers**: `rpc` (a client calls it by name), `hook` (runs on an event like `player.signed_in`), `job` (runs every N seconds) |
| **RPC** | "Remote procedure call": the client calls a function that runs on the server |
| **Hook** | Code that runs when an event happens |
| **Job** | Code that runs on a timer in a plugin |
| **Loop (Luau)** | A script that stays alive between steps: `start`, `tick`, `stop`. Runs a fixed number of times per second |
| **Tick / tick rate** | One step of a loop or a room. The tick rate is steps per second: 1, 2, 4, 8, 16, 32, 64 or 128 for rooms (Solo up to 8, Studio 32, Live 128) |
| **Room** | One live match. Players join, the server runs its Luau handlers `join`, `leave`, `message` and the functions `start`, `tick`, `stop` |
| **Room template** | The saved recipe of a room: Luau code, tick rate, max players, lifetime, matching settings, connection modes, a world |
| **Matching** | A waiting line in memory that groups players into new rooms |
| **Remote room** | A room that runs on a member that is not the home of its game. It keeps **copies** of data and borrows player data under a **lease** |
| **Lease** | A loan of one player's data to a node, so a remote room does not have to ask the home on every read |
| **Ticket (room)** | A paper valid 60 seconds and once, given by `rooms.join`, that opens the socket to one room |
| **Sandbox** | A closed box for code: it can only use what `ansekai.*` allows, and has limits on time and memory |
| **Bytecode** | Compiled Luau, kept in a cache by plugin id and version |
| **Transaction** | A group of database changes that all happen or none does. A plugin run is one transaction: commit when it finishes well, rollback if not |
| **Publish / version / live version / rollback** | Saving a draft does nothing. Publishing makes a numbered version live. Rollback puts an old version back. New rooms take the live version; open rooms finish with the code they started with |
| **Replica** | A shared state table in a room (`ansekai.room.state`) that players receive as small changes |
| **History** | A short ring of recent hit shapes in a room for lag compensation (`ansekai.history`) |
| **Jolt / Box2D** | Physics libraries: Jolt for 3D (`ansekai.physics`), Box2D for 2D (`ansekai.physics2d`) |

## Group G: worlds, sync and cheating

| Term | Plain meaning |
| --- | --- |
| **World** | The still collision of a level (floor, walls, props) in one `AWLD` file, used by a room's Jolt world to check moves. From Unity or Godot it is **locked**; made in the panel it can be edited |
| **Sync / AnsekaiSync** | The opt-in feature that makes an object the same in every client of a room. It is a component in Unity and Godot |
| **Authority** | Who moves a synced object: **Player** (the client moves it, the server checks and takes back what cannot be) or **Server** (the server moves it with real physics) |
| **CastShape / raycast** | Jolt "casts" the shape of an object from the accepted place to the new one against the world. A hit is a failed check |
| **Suspicion** | A number that grows with failed checks (a teleport 0.5, a wall 0.35 ...), fades with time (half in 20 s) and is shown from 0 to 1. The room code can hear it in the `cheat` event |
| **Interest** | What each player is sent: only the objects that matter to them (part 3 of `docs/worlds.md`) |

## Group H: data and storage

| Term | Plain meaning |
| --- | --- |
| **PostgreSQL** | The main database (tables, rows, SQL) |
| **Migration** | A numbered SQL file that changes the tables. Rule: never add to a migration once it was written, add the next number |
| **ScyllaDB** | A database that speaks the Cassandra protocol, replicated. Can keep usage and logs for a network |
| **CQL** | The query language of Scylla |
| **Object store / bucket / object** | Kura's model: a bucket holds objects named by keys |
| **ETag** | The SHA-256 of a whole object in Kura |
| **CRC32C** | A quick checksum of each chunk on disk |
| **Segment / snapshot** | Kura writes objects into segments, logs each change, and turns the log into a snapshot after some bytes |
| **Compaction** | Kura rewrites segments that are mostly garbage |
| **Deleted game** | Stops at once, its data stays 60 days and then every server deletes it for its own games. The record of the game and its monthly usage stay for good (`docs/cluster.md`) |

## Group I: building and testing

| Term | Plain meaning |
| --- | --- |
| **CMake / Ninja** | The tools that turn C++ source into programs. CMake writes the recipe, Ninja runs it |
| **Static library / executable** | `ansekai_core` is a library of all the server code, `ansekai` the program that uses it |
| **Unit test** | Tests one small function, no server, no network |
| **E2E (end to end) test** | Starts the real server and plays real clients. `backend/tests/e2e` in Python |
| **Fuzzing** | Feeding a program random garbage to find crashes. Seven fuzzers: http request, luau, physics, picture, websocket, wire, world |
| **Sanitizer (ASan, UBSan, TSan, LSan)** | Tools built into the compiler that catch memory bugs, undefined behavior, data races and leaks while tests run |
| **CI** | The robot on GitHub that builds and tests on every push |
| **Soak** | A very long run to find slow leaks |

## Alphabetical quick index

Address from Ansekai (E) | Admin (B) | AEAD (D) | Ansekai (A) | API (A) | ASan (I) | Authority (G) | Backend (A) | Box2D (F) | Bucket (H) | Bytecode (F) | Cache (E) | Caddy (C) | Callback (D) | Certificate (C) | CI (I) | Client (A) | CMake (I) | Code by mail (E) | Content (E) | CQE (D) | CQL (H) | Critical action (B) | Datagram (D) | Deleted game (H) | Deploy key (B) | Developer (B) | Docs (A) | E2E (I) | Epoch (C) | ETag (H) | Fuzzing (I) | Game key (B) | Gossip (C) | Guest (B) | Hold (B) | Home (C) | Hook (F) | HKDF (D) | HTTP (D) | Inkpop (A) | Interest (G) | io_uring (D) | Job (F) | Join code (B) | Jolt (F) | JSON (D) | Kumi (A) | Kura (A) | Lane (D) | Lease (F) | Link (D) | Loop (D and F) | Luau (A) | Mail account (E) | Mail template (E) | Main (C) | Matching (F) | Member (C) | Migration (H) | ML-KEM (D) | Module (E) | Network (C) | Network key (B) | Node (C) | Open admin side (B) | Panel (A) | Paddle (E) | Plan (E) | Price code (E) | Player (B) | Player Data (E) | Plugin (F) | PostgreSQL (H) | Push (D) | QUIC (D) | Realtime Database (E) | Region (C) | Release (C) | Replica (F) | Revision (E) | Room (F) | Room template (F) | RPC (F) | Sandbox (F) | Scylla (H) | SDK (A) | Self packet (D) | Server (A) | Service ticket (C) | Session (B) | Setup (A) | Standby main (C) | Storage (E) | Suspicion (G) | Sync (G) | Template (F) | Tester (E) | Tick (F) | Ticket (F) | TLS (D) | Token (B) | Transaction (F) | Tsunagi (A) | UDP (D) | Usage (E) | Wire (D) | World (G) | WebSocket (D) | WebTransport (D)
