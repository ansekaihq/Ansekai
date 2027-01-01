# backend-network — part 3: quic_client.cpp, releases.cpp, copies.cpp, life.cpp, rollouts.cpp, updating.cpp

## What this part is

Ansekai is a game backend. One Ansekai install is a **server**. Servers join into a **network**. The **main** is the one server that owns the network and signs releases. A **node** is any other server in the network. A **member** is any server of the network (main or node). A **home** is the member where a game lives, and a **room** is one live game session. **Tsunagi** is the io_uring network engine Ansekai is built on. A **release** is a signed, numbered build of Ansekai (a `.tar.gz` package plus a signed manifest). **Gossip** is the small "I am alive, I run this version" message members keep sending each other.

This part has four files. They answer one question: "how does a new Ansekai release get from the main to every node without killing running games?"

- `quic_client.cpp` is a small QUIC client. Members use it to send calls to each other over UDP (see `peers.cpp` in part 2, which owns the connections).
- `releases.cpp` is the set of HTTP routes where a member gives out its current signed release (manifest, keys, package) and where the main asks a node to take a release.
- `rollouts.cpp` runs only on the main. It is a background loop that walks through the nodes one by one (one canary first, then waves) and asks each to take the newest release.
- `updating.cpp` is the "I am about to update" state of one server. It talks to `release.sh` / `ansekai-release` (the outside install scripts) through small files, and tells the room code to stop opening new rooms and to close old ones at a deadline.

The headers are in `backend/include/ansekai/network/` (`quic_client.hpp`, `releases.hpp`, `rollouts.hpp`, `updating.hpp`).

## How it works from start to finish

```
admin / install.sh --release on main
   |  writes latest.json (+ .sig) into releases_path
   v
rollouts::run (main only, every rollout_check_seconds)
   step(): latest() newer than rollouts table?  -> open_rollout()  (rollouts + rollout_members rows)
           for every open member: removed? done (gossip shows release for a while)? follow()?
           first the canary: ask() it
           later waves: ask() up to `wave` nodes at once
   ask() --POST /api/network/release/take (ticket "-","-")--> node: releases.cpp take()
                                                          writes update_path/take.json
                                                          the systemd unit runs `ansekai-release take` as root
                                                          it fetches GET /api/network/release and /release/package
                                                            (from releases.cpp, any member with the network key)
                                                          verifies signatures against its own root key, installs
   node: updating::refresh (every tick) reads update_path/request.json
        -> active: no new rooms, empty rooms close, rooms close at the deadline
        -> writes status.json (rooms left)
   follow() --GET /api/network/release/take--> take_state() (state of take-state.json)
   node restarts on the new release -> gossip says "1.x · release N" -> main marks it done
```

Step by step:

1. The main signs a release. `install.sh --release` points `latest.json` in the releases folder at it.
2. `rollouts::run` wakes every `rollout_check_seconds` and calls `step`. If `latest.json` has a higher `sequence` than any row in `rollouts`, `open_rollout` creates a rollout. Nodes are ordered by how many games they are home to (fewest first), so the first one is the canary.
3. The canary is asked alone. When gossip shows it runs the release (the software text contains `· release N` with N at least the sequence), it is `done`.
4. After the canary ran for `canary_minutes`, the main asks up to `wave` nodes at once.
5. A node is asked by a call with a special ticket (user `-`, game `-`). Only a node accepts it (`from_main`). The node writes `take.json`. An outside program (the systemd unit) does the real install, as root. The server itself never installs anything.
6. While the node prepares, `updating::refresh` reads `request.json` (written by the outside script) and the node enters "updating" mode.
7. If a node fails, the rollout goes to `failed` and stops until the admin retries or skips that node. A newer release replaces the whole rollout.

## Files

### `backend/include/ansekai/network/sockets.hpp` and `backend/src/network/sockets.cpp` — sockets that end in time

Blocking work on a socket between members. Every function has a time it ends at, whatever the other side or a name server does. Used by `peers.cpp`, `quic_client.cpp`, `gossip.cpp` and `network.cpp`; tested in `tests/members_test.cpp`.

#### Constants

- `kStalled` = 5 s: the other side took no byte for this long, a write gives up.
- `kProbeAfter`, `kProbeEvery`, `kProbes` = 15 s, 5 s, 3: keepalive of a quiet connection.
- `kUnacknowledged` = 10,000 ms: how long sent bytes wait for a word of the other side (`TCP_USER_TIMEOUT`).
- `kMaxLookups` = 256: threads that wait for a name server at once.

#### `struct Address`, `Found`

`Address` is a socket address with its size. `Found` is what a lookup gives: a list of them, empty when the name has no address, nothing at all when the name server didn't answer.

#### `lookup(host, port, type, family)`

Gives a future of `Found`. An IP needs no name server and is there at once. A name is looked up with `getaddrinfo` on a thread of its own that touches nothing but its promise, so the caller waits as long as it wants and leaves.

#### `connect(host, port, until)`

Looks the host up and tries its addresses one after the other with a non-blocking connect; each has its share of the time that is left, so an address that swallows everything leaves the next ones a chance. Sets `TCP_NODELAY` and `watch`. The descriptor, or -1.

#### `watch(fd)`

Keepalive and `TCP_USER_TIMEOUT`: a side that went away without a word is noticed.

#### `write_all(fd, data, until)`

Writes everything. False when the time is over, when the other side took nothing for `kStalled` or when the connection broke; some bytes may be on their way then, and nothing can follow them.

#### `read_all(fd, data, size, until)`

Reads exactly this many bytes. Without a time it waits as long as the connection lives, `shutdown` wakes it.

#### `addresses`, `left`, `wait_for` (anonymous namespace)

`getaddrinfo` as a `Found`, the milliseconds until a time for `poll`, and a `poll` for one event that goes on after a signal.

### `backend/src/network/quic_client.cpp` — a QUIC client on its own thread, one stream per call

A QUIC connection is an encrypted connection over UDP that can carry many independent "streams" at once. This file uses the `ngtcp2` library with OpenSSL for TLS. Each `Client` object owns one connection to one member and one worker thread. The thread does everything with the connection (sockets, timers, packets). Other threads only drop calls in a mailbox (`outbox`) and wake the thread through an eventfd. Each call gets its own stream, so a slow call does not hold back the others. When the other side goes quiet for 30 seconds or the handshake fails, the client marks itself dead, and the caller makes a new one for the next call.

The ALPN name (the protocol label inside TLS) is `ansekai-peer/2`, declared as `kAlpn` in the header. The server side in `webtransport/server.cpp` compares the offered ALPN to `kAlpn` to know this is a peer and not a browser/h3 client.

#### Constants (file top)

- `kCidSize = 18`: length of the QUIC connection ids the client makes.
- `kMaxPacket = 1452`: largest UDP payload the client sends, also the size of the send buffer.
- `kMaxAnswer = 32 MiB`: an answer bigger than this is dropped (the call returns nothing).
- `kWindow = 16 MiB`: flow-control window per stream (and 4 times that for the whole connection).
- `kIdleTimeout = 30 s`: QUIC idle timeout.

#### `now_ns()` (anonymous namespace)

Returns a steady-clock time in nanoseconds as `ngtcp2_tstamp`. ngtcp2 needs time given by the caller. Used everywhere in the file.

#### `random_bytes(data, size)`

Fills memory with `RAND_bytes` from OpenSSL. Used for connection ids, reset tokens and the `rand` callback.

#### `client_context(verify)`

Returns a shared TLS context (`SSL_CTX`). There are two, made once with `std::call_once`: `checking` (checks the server certificate against the system trust store) and `trusting` (no verification, for a developer machine that has no real certificate). Both require TLS 1.3 at least. Also calls `ngtcp2_crypto_ossl_init()` once. The contexts are never freed (they live for the process).

#### `struct Call` (in `ansekai::network::quic`)

One request waiting for its answer. Fields: `promise` (shared, of the answer or a `peers::Missed`, the caller waits on it), `request` (bytes to send), `written` (how many bytes were already given to the stream), `blocked` (the stream window is full, wait until the other side grows it), `over` (it has its answer or gets none), `answer` (bytes collected so far). The request stays where it is until the stream closes: ngtcp2 sends a lost packet again from these bytes, so a call that is over must not leave `streams` earlier.

#### `struct Client::State`

All the data of one connection: `host`, `port`, `verify`, an atomic `alive` flag, `full` (the other side allows no more streams now), the UDP socket `fd`, the eventfd `wake`, the worker `thread`, a `mutex` and the `outbox` deque (the only things other threads may touch, under the mutex) with `outbox_bytes`, the sum of its requests, `make_hello` (the function that signs) and `hello` (what it made for this connection), `streams` (map of stream id to `Call`, only the worker touches it), the ngtcp2 connection `conn`, the OpenSSL `ssl`, the crypto glue `crypto`, `ref` (the object ngtcp2 uses to find the connection from the SSL object), the local and remote addresses, and `ready` (set when the handshake is complete).

The destructor frees the ngtcp2 connection, the SSL object (clearing its app data first), the crypto context and closes both file descriptors. The `State` is held by a `shared_ptr`, and the worker thread holds one too, so it outlives the `Client` if needed.

#### `get_conn(ref)`

Callback for ngtcp2_crypto: given the `ref`, returns the connection (`State::conn`). Needed because the TLS layer only knows the SSL object.

#### `settle(call, answer)`

Gives a call its answer, or why it has none, once: whatever comes on its stream after that changes nothing.

#### `on_stream_data(...)`

ngtcp2 callback when bytes of an answer arrive. It first gives flow-control credit back (`ngtcp2_conn_extend_max_stream_offset` and `ngtcp2_conn_extend_max_offset`) so the sender can continue. If the stream belongs to a call that isn't over, it appends the bytes. If the answer would grow over `kMaxAnswer`, the call ends `Unanswered`, its bytes go and the stream is shut down (`ngtcp2_conn_shutdown_stream`). If the FIN flag is set (end of stream), the caller gets the whole answer. The call itself stays in `streams` until `on_stream_close`. Returns 0 always.

#### `on_stream_close(...)`

Callback when a stream closes: both ends are done and every byte was acknowledged, or it was reset. Only here the call leaves `streams` and its request is freed. One that is still waiting (closed without FIN) ends `Unanswered`.

#### `on_extend_max_stream_data(...)`

Callback when the other side raises the window of a stream. It clears `blocked` of that call so `flush` writes again.

#### `on_handshake_completed(...)`

Sets `ready = true`. Only after this does `run` open streams for waiting calls.

#### `on_rand(...)`, `on_new_cid(...)`

`on_rand` gives ngtcp2 random bytes. `on_new_cid` makes a new random connection id and a random stateless-reset token when ngtcp2 asks for one.

#### `connect_socket(state)`

Looks the host up with `sockets::lookup` and waits for it in steps of `kLookupStep` (50 ms), `kLookupTimeout` (5 s) at most: a client that is let go meanwhile ends at once, and who lets it go waits for this thread. For each address it makes a non-blocking, close-on-exec UDP socket and `connect()`s it (for UDP this only fixes the remote address). The first address that works wins; it is kept in `state.remote`. Then `getsockname` fills `state.local`. Returns false if the lookup, socket creation or connect fails for all addresses.

#### `path_of(state)`

Builds the `ngtcp2_path` (local and remote address) for ngtcp2 calls.

#### `start(state)`

Prepares the whole client connection. It connects the socket, fills the callbacks table (mostly ready-made `ngtcp2_crypto_*` callbacks plus the ones above), makes random connection ids, sets settings (the 1452 payload limit) and transport parameters (stream windows 16 MiB, connection window 64 MiB, **zero** streams the peer may open towards us, idle timeout 30 s), then creates the client connection with QUIC version 1. Then it creates the SSL object, links it with ngtcp2 crypto, sets the ALPN (length byte plus `kAlpn`), and sets TLS identity checks: if the host is an IP literal, it is not sent as a server name and (when `verify`) the certificate is checked against the IP; if it is a name, SNI is sent and the certificate is checked against the host name. Finally it configures the client session and attaches the native TLS handle to the connection. Returns false on any failure. Edge case: on failure after `ngtcp2_conn_client_new`, the half-built state is freed later by the `State` destructor.

#### `flush(state)`

Writes everything that waits: handshake packets first, then request bytes. It loops up to 4096 rounds. In each round it picks the first stream that still has unwritten bytes and is not blocked, calls `ngtcp2_conn_writev_stream` (with the FIN flag so the stream ends after the request), and counts accepted bytes. `NGTCP2_ERR_WRITE_MORE` means "pack more into this packet", so it continues. `STREAM_DATA_BLOCKED` or `STREAM_SHUT_WR` marks the call blocked and continues. Another error returns false (the connection is broken). A write of 0 means nothing more to send now, return true. Otherwise the packet is sent with `send(..., MSG_NOSIGNAL)` (the result of `send` is ignored; UDP loss is handled by QUIC). When the rounds run out, a last `ngtcp2_conn_writev_stream` without a stream sends the packet that may be half full: ngtcp2 goes on writing into it until it leaves, and nothing else may be asked of the connection before that.

#### `say_hello(state)`

After the handshake, before the first call: exports the secret of this TLS connection (`SSL_export_keying_material` with `kSecretLabel`, `kSecretSize` bytes) and gives it to `make_hello`. The result is kept in `state.hello`. False when the secret can't be exported or this server can't sign; the connection ends then.

#### `fail_all(state)`

Sets `alive = false` and ends every waiting call: the ones on streams first as `Unanswered` (worker-only data), then the ones in the `outbox` as `Unsent` under the mutex, and sets `outbox_bytes` to 0. This is how every waiting caller learns the connection died.

#### `run(shared)`

The worker thread body. It calls `start` and the first `flush`; if either fails it calls `fail_all` and ends. Then the loop, while `alive`:

1. If `ready`, `say_hello` once; then under the mutex move calls from `outbox` to `streams`, each on a new bidirectional stream (`ngtcp2_conn_open_bidi_stream`) with `hello` in front of its request. If the peer does not allow more streams yet, stop and try again next round. Then `full` says whether any stream is left.
2. `flush`. If it fails, leave the loop.
3. Compute the wait time from `ngtcp2_conn_get_expiry` (at most 1000 ms) and `poll` the UDP socket and the wake eventfd.
4. If woken, drain the eventfd counter.
5. Read all waiting UDP datagrams with `recv` and give each to `ngtcp2_conn_read_pkt`. An error there ends the connection.
6. If the timer expired, call `ngtcp2_conn_handle_expiry`; an error ends the connection.

At the end it always calls `fail_all`. The destructor of `Client` sets `alive = false` and writes to the eventfd, which wakes the `poll`.

#### `Client::Client(host, port, verify, hello)`

Makes the state, keeps `hello` for the start of the calls, makes the eventfd (non-blocking, close-on-exec) and starts the worker thread, which holds its own `shared_ptr` of the state. Called from `peers.cpp` `quic_link`. The connection starts at once in the background; the constructor does not wait for the handshake. (Unclear: the return of `eventfd` is not checked; if it fails, `wake` is -1.)

#### `Client::~Client()`

Marks the client dead, wakes the thread and joins it. This blocks until the thread leaves its loop, which is quick because of the wake.

#### `Client::alive() const`

Does it take another call: `alive` and not `full`. `peers.cpp` makes a new client when it doesn't; the calls on the old one go on until they are done. A server up to 1.18 gives a connection 64 streams for its whole life, so every 64 calls go on a new connection there.

#### `Client::call(request, timeout)`

The only way to send. Under the mutex it checks `alive` and that no more than `kMaxWaiting` (64 MiB) would wait (returns nothing otherwise), and puts a `Call` in the outbox, then writes to the eventfd and waits on the future for at most `timeout`. Returns the full answer bytes, or `std::nullopt` on timeout, dead connection, stream reset or an answer over 32 MiB. The request is sent with the end of stream, so it must be a whole request (the caller builds the bytes). Edge case: on timeout the call stays in the worker's lists until the stream ends or the connection dies; the promise is shared so nothing dangles.

### `backend/src/network/releases.cpp` — the routes that give out the signed release and let the main order a take

Every member serves its newest signed release to other members. Nothing here is trusted by the one who asks: `release.sh` checks the signatures itself against its own root key. The file also holds the node-side "take" routes that the main's rollout calls. The routes are added by `ansekai::network::releases::add_routes` (called from `main.cpp`).

Constant: `kKeyHeader = "X-Ansekai-Network-Key"` (the header that carries the network key).

#### `file_text(path)`

Reads a whole file in binary mode. Returns nothing if it cannot be opened. Used for manifest, signatures and keys.

#### `hex_of(bytes)`

Turns bytes into lowercase hex text. Used to put binary signatures into JSON.

#### `around(config)`

Whether the units, scripts and settings around this server came with the release it runs. `install.sh` writes the sequence of theirs into `release_state_path/system` when it is done with them. `whole`: that release or a newer one that went back since, or a server that isn't from a release. `unfinished`: the file is older or says `none`, an install was cut off and the next take finishes it. `files`: there is no such file, an older `ansekai-release` put only the files of the release there.

#### `signed_manifest(path)`, `most_run(path)`

`signed_manifest`: the real path of a manifest when it and its `.sig` are there. The link `latest.json` is followed once, so the text and the signature are of one release while `release.sh` turns the link. The list of release keys is read the same way. `most_run`: whether at least half of the servers gossip knows run the release of a manifest.

#### `manifest_path(request, config)`

Chooses which manifest to serve. The query value `want` says what the asker needs: `latest` for an install the main or an admin asked for, `approved` for a node that starts.

- On a main (`releases_path/latest.json` is there): `latest` gets that one. `approved` gets `release-<n>.json` of `rollouts::approved`, or nothing. A `release.sh` up to 1.18 says nothing, and when it starts it takes only the files of a release: it gets the latest one while `rollouts::asking`, the installs the main asks for are whole, and nothing otherwise.
- On a node: `release_state_path/manifest.json`, the one it installed. Not while the file `trying` is there (its health check still runs), not for an asker that says nothing, and for `approved` only when `most_run`: while the main is away a node that starts takes what the network runs, not what its canary tries.

Returns nothing if there is none, the route then answers 404.

#### `release(request, config)`

Route `GET /api/network/release`. Checks the header with `network::is_network_key` (else 403 `wrong_key`). Reads manifest, its signature, the release keys file (`config.release_keys_path`) and its signature. If any is missing: 404 `no_release`. Otherwise returns JSON `{manifest, signature (hex), keys, keysSignature (hex)}`. The manifest is sent as the exact text, because a signature covers exact bytes. Mode: Blocking (runs on a pool thread, since it reads files).

#### `package(request, context, config)`

Route `GET /api/network/release/package?name=...` (a stream route). Checks the network key (403 `wrong_key`). The name must match `ansekai-[A-Za-z0-9._-]+\.tar\.gz` and must not contain `..` (else 400 `invalid_package`), so it cannot reach any file outside the releases folder. Gets the file size under `releases_path` (404 `no_package` if missing). Returns a `Package` exchange.

#### `from_main(request)`

Is this request a call from the main? True when this server's role is `node` and the request has a valid ticket (`homes::read_ticket`) whose user and game are both `-`. `-` is the special ticket the main uses for system calls (see `rollouts.cpp`, `ask`).

#### `take(request, config)`

Route `POST /api/network/release/take`. Not from the main: 404 `not_found` (hide the route). The body must be a JSON object with integer `sequence` and `id` (else 400 `invalid_request`). It creates `update_path` if needed, writes `take.json.part` with `{sequence, id}`, and renames it to `take.json` in one step (so the reader never sees half a file). Failure: 500 `not_written`. Success: `{}`. The server does nothing else; the systemd unit that watches `take.json` starts `ansekai-release take` as root, which takes the newest release of the network. Note: `sequence` is only recorded, the tool takes the newest release, which the comment says "at most makes a node take a release that is signed already".

#### `take_state(request, config)`

Route `GET /api/network/release/take`. Only from the main (else 404). Reads `update_path/take-state.json` (what `ansekai-release take` last wrote: state, release, last line). If missing or not a JSON object, uses an empty object. It sets `system` to `around`, `runs` to the number of the release this server runs and `asked` to whether `take.json` still exists (asked but not started yet). Returns the JSON.

#### `releases::add_routes(router, config)`

Registers: `GET /api/network/release` (Blocking), `POST /api/network/release/take` (Blocking), `GET /api/network/release/take` (Blocking), and the stream route `GET /api/network/release/package`. The lambdas capture `config` by reference, so `config` must live as long as the server.

### `backend/src/network/copies.cpp` — the routes that give out the locked copies

Every night `ansekai-backup` leaves a copy of this server in `config.copies_path`, locked for the key of the owner: `<number>.age`, what is said of it in `<number>.json`, and its signature. The servers that keep copies ask here every hour (`ansekai-copies`). This server can't open a copy, change one or make one, and what it says isn't believed: the one that asks checks the signature with a key it got from the owner.

- `is_number(text)`: ten digits and nothing else. A name that is only digits can't leave the folder.
- `is_pack(text)`: 64 letters of a hash in hex, the name of a pack.
- `refused(request, what, rules)`: 403 `wrong_key` without the network key, 429 with `retryAfter` for an address that asks more often than a member needs. The key is on every member, so one that was broken into is held back like that.
- `list(request, folder)`: `GET /api/network/copies`, `{"copies": [{"copy": "<text>", "signature": "<hex>"}]}`, the newest first. The text goes byte for byte, the signature is over exactly that. A label over 4 KB, one without its signature or one that is no JSON is left out. A server without copies answers with an empty list.
- `file(request, context, folder, ending)`: `GET /api/network/copies/file?number=`, the locked file, and `GET /api/network/copies/files?number=`, the list of the packs with its files of players. 400 `invalid_copy` for anything but a number.
- `pack(request, context, folder)`: `GET /api/network/copies/pack?name=`, one of those packs. Many copies name the same one, so a member takes each once.
- `give(request, context, path)`: any of them as a stream (`http::stream_file`). 404 `no_copy`, and `busy` while the address or everybody together takes as many as allowed; the place is given back when the answer is over or its connection went.

### `backend/src/network/life.cpp` — is this machine still the server

A server that was brought back out of a copy, or moved, exists on two machines once the old one gets its power back. Both have its name and its keys, and each would take the saves of players. `ansekai --after-restore` writes the second it happened into `site_settings.life` of the new one. So the later life is the server.

- `set_aside(config)`: is there a folder `restoring` or `moved` in `config.root_path`. Asked first of all in `main`, then the process ends with `kOver` (78) and the database isn't touched.
- `life_at(url, settings)`: asks one address for `GET /api/network/life`, 5 seconds and 8 KB at most, without following a redirect. The life counts only when it is signed with the key of this server itself (`signed_text`: network, name and life), else it is 0. The paper in the answer goes to `office::papers::hear`: a main that came back out of a copy has other keys than the machine before it.
- `moved_on()`: asks the name of this server, and port 4443 of it as well for a site behind Cloudflare. A later life than the own one is written to the log in one sentence. True as well when a paper closed this main.
- `over(database)`: reads the own life and asks once. `main` calls it after the network is loaded and before billing, mails and ports.
- `run(stop, every)`: asks again and again and sends this process a SIGTERM, so rooms end and what waits is written like at any stop. systemd starts it once more, and that start ends in `over`.
- `add_routes`: the answer for whoever asks, with the highest paper this server knows. None of it is secret, and the signature says nothing but the life.

### `backend/src/network/rollouts.cpp` — the main's loop that takes a release to the nodes

Runs only on a main. It keeps its state in two database tables made by migration `113_rollouts.sql`:

- `rollouts`: one row per release `sequence`: `version`, `state` (`running`, `paused`, `failed`, `done`, `replaced`), `wave` (default 5), `canary_minutes` (default 30), start and finish times.
- `rollout_members`: one row per node per rollout: `position` (the first is the canary), `state` (`waiting`, `asked`, `done`, `failed`, `skipped`), `progress` (checking, draining or installing, as the node says), `message`, `ask_id`, `asked_at`, `finished_at`.

Constants: `kMaxWave = 50`, `kMaxCanaryMinutes = 7 * 24 * 60` (one week), `kSteadyChecks = 30` (a node nobody asked is done once gossip showed it on the release at this many checks in a row, seven minutes and a half: one whose health check fails runs the release too until it goes back, and that check may take minutes). `Health` is short for the map of `gossip::health()`.

#### `struct Release`, `struct Member`

`Release` is `{sequence, version}` from `latest.json`. `Member` is one `rollout_members` row as read: `name`, `state`, `progress`, `ask_id`, `finished_at` (ms since 1970, 0 until done).

#### `now_ms()`

Wall-clock milliseconds since 1970.

#### `number(value)`

Turns an optional text (a database cell) into `int64_t` with `from_chars`. Missing or not a number gives 0.

#### `runs(health, name, sequence)`, `steady(name, sequence, on_it)`

`runs`: whether gossip hears a member (not `dead`) and it says it runs the release or a newer one (`protocol::release_of`). `steady` counts in a static map at how many checks in a row that was so, for this release, and is true from `kSteadyChecks` on.

#### `latest(config)`

Reads `releases_path/latest.json`, which `release.sh` points at a release once it answered on the main itself. It must be an object with integer `sequence` and string `version`; otherwise nothing. Returns `Release`.

#### `open_rollout(database, release)`

In one transaction: marks every rollout that is `running`, `paused` or `failed` as `replaced`; inserts a new rollout row (copying `wave` and `canary_minutes` from the newest earlier rollout, defaults 5 and 30); inserts one `rollout_members` row per network member with role `node`, numbered by `row_number()` ordered by the number of games they are home to (fewest first), then join time, then name. Commits and prints a line. A newer release therefore keeps the admin's wave and canary settings.

#### `set_member(database, sequence, name, state, message)`

Updates one member row. `finished_at` is set to now when the new state is `done`, `failed` or `skipped`, and cleared otherwise.

#### `ask(database, sequence, name)`

Asks one node to take the release: calls `homes::call_member(name, "POST", "/api/network/release/take", {sequence, id}, ...)` with a 60-second ticket for user `-`, game `-`. The `id` is `now_ms()`, used later to tell this ask from an old one. Outcomes: status 200 sets state `asked`, clears progress and message, stores `ask_id` and `asked_at`. Status 404 means an old build with no such route: the member becomes `failed` with message `old_build` and the whole rollout becomes `failed` (the comment says `ship.sh` must take the release to that node once). Anything else (no answer, other status) only sets message `unreachable`; the node is asked again at the next step.

#### `follow(database, sequence, member, on_it, stays)`

Calls `GET /api/network/release/take` on an `asked` node, and on any open one that stays on the release (`stays`: `kSteadyChecks` in a row). Without a usable answer it returns and waits (a node restarting to install does not answer). A node is `done` only when its units and scripts are of the release as well: its `system` is `whole`, or it says nothing of it, like a server from before. With that:

- a node that stays on the release is `done`, whoever brought it there;
- `done` with the `id` of this ask means the node passed its health check: with a `sequence` of this release or a newer one the member becomes `done`. `nothing` counts the same way, the node has the release already; an older `release.sh` gives no number there, then `on_it` decides: gossip shows it on the release, or its own answer says so (`runs`), which is newer right after a restart.

Otherwise the member becomes `failed`, and the rollout with it: for `failed` with the message of the node; for a node that ended, or stays, on the release with only its files, with a message that names `ship.sh`; for `held`, `nothing` and a `done` with an older release (the main didn't answer the node and a member behind it did) with that word; and when the node was asked 30 hours ago (`kLongestTake`) and its install doesn't end. If none of these and the state text changed, it is stored as `progress`. The node writes these fields: one of another kind counts as missing, the state is cut to 40 bytes and the message to 500 with `core::start_of`, never inside a letter.

#### `unblock(database, sequence)`

Moves a `failed` rollout back to `running` if no member of it is `failed` any more (after a retry, a skip, or a node that came up on the release by itself).

#### `members_of(database, sequence)`

Reads the members of one rollout ordered by `position` into `Member` structs.

#### `step(database, config)`

One check, called by `run`. In order:

1. If `latest.json` has a `sequence` higher than the max in `rollouts`, call `open_rollout`.
2. Take the newest rollout in state `running`, `paused` or `failed`. None: return.
3. Read gossip `health()`. For each member in state `waiting`, `asked` or `failed`: if it is no longer in `network_members` mark it `skipped` (`removed`); else if gossip showed it on this release or newer for `kSteadyChecks` checks in a row (`runs`, `steady`), or it is `asked` and not `dead` in gossip, call `follow`. Gossip alone doesn't end the wait for an asked node at once, it shows the release while the health check still runs. An exception there is logged and the next member goes on.
4. Call `unblock`.
5. Re-read the rollout state; if not `running` (paused or failed) it only watches and returns.
6. If every member is `done` or `skipped`, mark the rollout `done` and print a line.
7. Canary rule: if nobody is `done` yet, ask the first non-skipped member if it is `waiting`, and return.
8. If the first done member finished less than `canary_minutes` ago, return (wait). Return as well when none of the `done` members runs the release now: a canary that came up and died later, or went back by hand, is no reason to go on.
9. Otherwise ask `waiting` members in order until the number of `asked` members reaches `wave`.

Edge cases: a canary that is `asked` is just waited for. `wave` is at least 1 (`std::max`). If all members were `skipped` the all_of check ends the rollout as done.

#### `member_name(body)`

Reads the `name` string of a JSON body, or nothing.

#### `admin_rollout(request)`

Route `GET /api/admin/network/rollout`, also the answer format of changes. Not an admin: 404. Returns JSON with `role`, this server's `software`, and `rollout` (null when none) of the newest rollout: `sequence`, `version`, `state`, `wave`, `canaryMinutes`, `startedAt`, `finishedAt`, and `members`: for each `name`, `state`, `progress`, `message`, `askedAt`, `finishedAt`, and from gossip `software`, `status` (`unknown` if not heard) and `update` (`{deadline, rooms}` when that node is draining, else null).

#### `admin_change(request)`

Route `POST /api/admin/network/rollout`. Not an admin: 404. Needs an active (`running`, `paused`, `failed`) rollout, else 409 `no_rollout`. By `action` in the JSON body:

- `pause` / `resume`: set the state to `paused` / `running`. A `failed` rollout gives 409 `rollout_failed` (fix the node first).
- `retry`: the named node, only if `failed`, goes back to `waiting` (progress and message cleared). `skip`: the named node in `waiting`, `asked` or `failed` becomes `skipped`. A missing name or no matching row gives 404 `member_not_found`. Both then call `unblock`.
- `settings`: integer `wave` (1 to 50) and `canaryMinutes` (0 to 10080), else 400 `invalid_settings`. Applies to the current rollout.
- anything else: 400 `invalid_action`.

It then answers with `admin_rollout(request)`.

#### `rollouts::approved(database)`, `rollouts::asking(database)`

`approved`: the highest sequence that is through: a rollout in state `done` with at least one `done` node (or without any node), or a `running` one with a node that is `done` since `canary_minutes`. Nothing when there is none. `asking`: whether the newest rollout is `running` and one of its nodes was `asked` in the last five minutes (`kMayAsk`), or `ask` calls one at this moment: the node may want the release before the database knows. An old tool comes again once its rooms ended, but goes on with what it got the first time, so the five minutes are enough. `releases.cpp` asks both.

#### `rollouts::run(stop, config)`

The thread body started in `main.cpp` as a `std::jthread`. Loops until stop: if setup is done, the role is `main` and a network id exists, it calls `step` on this thread's database connection; any exception is printed ("rollout check failed") and the loop goes on. Then it sleeps `rollout_check_seconds` using `condition_variable_any::wait_for` with the stop token, so a stop wakes it at once. A node or a not-set-up server does nothing but sleep.

#### `rollouts::add_routes(router)`

Registers `GET` and `POST /api/admin/network/rollout` (Blocking mode).

### `backend/src/network/updating.cpp` — the "this server is about to update" state

When a release is going to be installed, the server must not start new games and should end the old ones. `release.sh` (outside) asks by writing `request.json` in the update folder. The server reads it every tick (from `main.cpp`: `tick_step("updating", ...)` calls `refresh(rooms::running())`) and writes `status.json` back with how many rooms are left. Room code (`rooms.cpp`, `rooms/network.cpp`) and gossip read `state()`.

File-local data: `folder` (the update path), `empty_for` (default 600 s), atomics `active`, `deadline`, `rooms_left`, and `file_mutex` (protects the request file between the ticker and an admin that moves the deadline).

#### `now_ms()`

Wall-clock milliseconds.

#### `write_file(path, value)`

Writes JSON to `path.part` and renames it onto `path`, so a reader (`release.sh`) never sees half a file. A write failure just returns silently (nothing is reported).

#### `updating::configure(config)`

Stores `update_path` and `update_empty_seconds`. Called once in `main.cpp` before any thread asks for the state. Without it `folder` is empty and `refresh` does nothing.

#### `updating::state()`

Returns `State{active, deadline, rooms}` from the atomics. `deadline` is ms since 1970; every room still open then is closed. Used by `rooms.cpp`, `rooms/network.cpp`, `gossip.cpp` and `network.cpp`.

#### `updating::empty_close()`

Returns how long an empty room stays on an updating server before closing (`empty_for`). Used in `rooms.cpp`.

#### `updating::refresh(rooms)`

Called every tick with the number of running rooms. If `folder` is empty, returns. Under the lock reads `request.json`. If it is not an object with an integer `deadline` (no request, or `release.sh` took it back after installing): if it was active, it becomes inactive and `status.json` is deleted; return. Else sets `deadline`, `rooms_left`, `active = true` and writes `status.json` with `rooms`, `deadline` and `at` (now, ms). The `at` time tells `release.sh` this server still runs; an old status belongs to a stopped server.

#### `updating::set_deadline(value)`

Moves the deadline sooner. Called by the admin routes in `network.cpp`. Returns false if not active or `request.json` is not an object. The new value is `min(value, current deadline)`: only sooner, since a later one would keep players on a server that waits for its release. It rewrites `request.json` and updates the atomic. Returns true. (Note: `value` of "now" is just a small number or the current time given by the caller.)

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kAlpn` | `ansekai-peer/2` | TLS label of the peer QUIC protocol |
| `kSecretLabel` / `kSecretSize` | `EXPORTER-ansekai-peer` / 32 | the secret of the connection a member signs |
| `kSignatureSize` | 128 | the signature at the start of a call, hex |
| `kMaxWaiting` | 64 MiB | calls that wait for the connection |
| `kCidSize` | 18 | QUIC connection id length |
| `kMaxPacket` | 1452 | max UDP payload and send buffer |
| `kMaxAnswer` | 32 MiB | biggest answer a QUIC call accepts |
| `kWindow` | 16 MiB | per-stream window (connection: 4x) |
| `kIdleTimeout` | 30 s | QUIC idle timeout |
| flush rounds | 4096 | max writes per `flush` call |
| receive buffer | 65536 bytes | one UDP read |
| poll wait | max 1000 ms | longest the worker sleeps |
| `kKeyHeader` | `X-Ansekai-Network-Key` | header with the network key for release routes |
| `kPieceBytes` (`http/file_stream.cpp`) | 256 KiB | one read of a package or a copy |
| `kListsOfAddress`, `kFilesOfAddress` | 240, 30 an hour | what one address asks of the locked copies |
| `kPacksOfAddress`, `kPacksOfAll` | 600, 2000 a day | packs with files of players for one address and for all together |
| `ANSEKAI_LIFE_CHECK` | 60 s | how often a server asks its own name for its life |
| `ANSEKAI_ROOT_PATH` | `/etc/ansekai` | where root leaves the folders `restoring` and `moved` |
| `kDownloadsOfAddress`, `kDownloads` | 2, 16 | copies that go out at once, to one address and to all |
| `ANSEKAI_COPIES_PATH` | `/var/backups/ansekai-out` | `config.copies_path` |
| `kSteadyChecks` | 30 | checks in a row gossip shows a node on the release before it counts as done |
| `kMaxWave` | 50 | most nodes asked at once |
| `kMaxCanaryMinutes` | 10080 | one week |
| default wave / canary | 5 / 30 min | column defaults of `rollouts` |
| `ANSEKAI_RELEASES_PATH` | `/opt/ansekai/releases` | `config.releases_path` |
| `ANSEKAI_RELEASE_STATE` | `/var/lib/ansekai-release` | `config.release_state_path` |
| `ANSEKAI_RELEASE_KEYS` | `/etc/ansekai/release-keys.json` | `config.release_keys_path` |
| `ANSEKAI_UPDATE_PATH` | `/var/lib/ansekai/update` | `config.update_path` |
| `ANSEKAI_UPDATE_EMPTY` | 600 (min 1) | seconds an empty room stays while updating |
| `ANSEKAI_ROLLOUT_CHECK` | 15 (min 1) | seconds between rollout checks |
| ticket for ask/follow | 60 s | lifetime of the `-`/`-` ticket |

Files in the update folder: `request.json` (deadline, written by release.sh), `status.json` (written here), `take.json` (the order to take a release), `take-state.json` (written by `ansekai-release take`). Route list: `GET /api/network/release`, `GET /api/network/release/package`, `POST` and `GET /api/network/release/take`, `GET` and `POST /api/admin/network/rollout`.

## Things that bite

- QUIC client: only the worker thread may touch `streams` and the ngtcp2 objects. Other threads go through `outbox` under the mutex and the eventfd.
- A dead client never revives. The caller must check `alive()` and make a new `Client`; `call` on a dead client returns nothing at once.
- `call` returns nothing for many reasons (timeout, reset, too big, dead). The caller cannot tell which, so it must fall back (peers.cpp falls back to HTTP).
- The client never verifies when `verify` is false. That must only be for developer machines (peers.cpp turns it on only if the member URL starts with `https://`).
- Signatures cover exact bytes: `release` sends the manifest as a string, not parsed and re-dumped JSON. Do not "prettify" it.
- The package name check (regex plus `..` check) is the only thing that stops a path escape. Keep it strict.
- The `-`/`-` ticket (`from_main`) means "system call from the main". A node must never answer `take` for any other caller; it returns 404 to hide the route.
- `take` only writes a file. The install happens outside, as root, by the systemd unit. The server must never install anything itself.
- `ask_id` must match, otherwise an old `take-state.json` of an earlier ask would be taken for the current one.
- A rollout marked `failed` stops all asking. It goes on only through `unblock` (retry, skip, or the node reaching the release by itself).
- A new release (higher sequence) replaces the running rollout, but the already-done nodes are asked again only if they are below the new sequence. `open_rollout` also marks old failed rollouts `replaced`.
- Migrations are append-only: never edit `113_rollouts.sql`; add a new number.
- `set_deadline` can only make the deadline sooner, never later.
- `refresh` deletes `status.json` when the request disappears; `release.sh` depends on both files.
- `write_file` failures are silent in `updating.cpp`.
- `rollouts::run` uses `thread_connection()`, so a database connection per thread; do not share it.

## How to change it

1. **Add a new rollout action (for example "abort")**: in `rollouts.cpp` add a branch in `admin_change` for the new `action` word, do the `UPDATE` on `rollouts` or `rollout_members`, and if needed add a state to the `CHECK` constraint with a NEW migration (never edit `113_rollouts.sql`). Then handle the new state in `step` (the `IN ('running','paused','failed')` queries). The admin UI reads the JSON from `admin_rollout`.
2. **Change how many nodes go at once or the canary time**: the defaults live in the column defaults of `113_rollouts.sql` and in the `COALESCE(..., 5)` and `COALESCE(..., 30)` of `open_rollout`; limits are `kMaxWave` and `kMaxCanaryMinutes`. Admins can change them live with `action: "settings"`.
3. **Add a new route to give out a file of a release**: in `releases.cpp` write a function that first checks `is_network_key`, validates any name strictly, then register it in `releases::add_routes` (`router.add` for small answers in Blocking mode, `add_stream` plus an `Exchange` like `Package` for big files).
4. **Add a field to what the node reports while updating**: write it in `updating::refresh` into `status.json` (and read it in `release.sh`); to show it on the network, add it to `State` in `updating.hpp` and to gossip (`gossip.cpp` reads `updating::state()`).
5. **Change QUIC limits (windows, idle time, max answer)**: edit the constants at the top of `quic_client.cpp`. Keep `kMaxPacket` at a size the network path allows, and remember the server side (`webtransport/server.cpp`) has its own limits for member calls.
