# ARCHITECTURE: webtransport (QUIC / HTTP/3 server for browsers and members)

Words first. **Ansekai** is the game backend. **Tsunagi** is the io_uring network engine it is built on (event loop, UDP socket). A **room** is a running match. A **module** is one feature of a game (`data`, `realtime`, `storage`, `rooms`...). **main** and **node** are roles of servers in the fleet; any server of the fleet is a **member**. A **channel** is the realtime hub object that pushes messages to a client. A **session** here is one WebTransport session (one HTTP/3 CONNECT request). A **datagram** is an unreliable QUIC message. A **CID** is a QUIC connection id. **ALPN** is the protocol name chosen in the TLS handshake.

WebTransport is HTTP/3 on QUIC on UDP. This module lets browsers get a reliable stream plus lossy datagrams, and lets members call each other over QUIC. Detailed per-function notes: [guide/en/backend-webtransport/part-1.md](../../../guide/en/backend-webtransport/part-1.md). Index: [guide/en/backend-webtransport/README.md](../../../guide/en/backend-webtransport/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

Files: [../../include/ansekai/webtransport/server.hpp](../../include/ansekai/webtransport/server.hpp) (public face) and [server.cpp](server.cpp) (everything else).

## 1. The parts and how they talk

```
 UDP socket (Tsunagi loop) -> take_datagram
        |
        +-- version negotiation / unknown version -> answer
        +-- known CID, same address -> read_packet(connection)
        '-- unknown CID -> accept_connection (maybe send_retry first, then a place of its address)
                               |
                        ngtcp2 + OpenSSL objects
                               |
   ngtcp2 callbacks (quic_*) --+--> quic_recv_stream_data
                               |      |-- ALPN ansekai-peer/2 -> take_peer_data (take_hello first)
                               |      '-- ALPN h3 ----------> open_h3 + take_stream_data
                               |             |-- Http stream -> nghttp3 (h3_* callbacks)
                               |             |       '-> h3_end_headers -> room session
                               |             |                           -> accept_modules -> module session
                               |             '-- WebTransport stream -> take_webtransport_data
                               |                     |-- file stream -> take_file_data / open_file / pump_file
                               |                     '-- packets -> take_room_packet
                               '--> quic_recv_datagram -> take_room_packet

 flush(connection) writes everything back: nghttp3 data, own streams (Outgoing), datagrams
        -> ngtcp2_conn_writev_* -> send_packet -> UDP; arm_timer
```

Parts:
- **Server / Server::State**: owns the loop, the UDP socket, the TLS context, secrets, the maps (`by_cid`, `connections`, `sessions`, `by_id`), the places of the connections (`core::Places`) and a thread pool.
- **Connection**: one QUIC connection with its ngtcp2, nghttp3 and SSL objects, its streams and sessions.
- **Stream**: one QUIC stream; its kind (`Unknown`, `Http`, `WebTransport`, `Ignored`, `Peer`) is decided from its first bytes.
- **Session**: one WebTransport session. Room session (ticket checked by `rooms::socket_accept`) or module session (game key checked by `players::socket_accept`).
- **Outgoing**: a never-moving byte buffer per own stream.
- **Callbacks**: `quic_*` for ngtcp2, `h3_*` for nghttp3.
- **Options::files**: a function that opens a file transfer (`storage::open_tunnel`).
- **Options::peers**: a `http::Router` that takes member calls. **Options::member** checks who sends them.

Who uses it: `main.cpp` (players), `network::peers::serve_quic` (members only), `rooms.cpp` and `players/routes.cpp` (`info()`).

## 2. Main data flows

### 2.1 A browser joins a room

```
 browser                       server (loop thread)                       rooms
   |-- QUIC handshake (h3) ------->|  take_datagram, accept_connection
   |-- CONNECT /api/rooms/webtransport?ticket... -->|  h3_end_headers
   |                             |-- rooms::socket_accept (on the loop thread) -->|
   |                             |<-- game key or refusal (401/404) --------------|
   |<-- 200 + never-ending body --|  Session created, hub channel made, respond()
   |-- first bidi stream (0x41 + session id) --> becomes data_stream
   |-- packets (state/ping/sync as datagrams, others framed on the stream)
   |                             |-- input, move, ack, pong: rooms::socket_quick, into the inbox on the loop
   |                             |-- a call of the room: queue -> run_call -> pool: rooms::session_message -> loop->post -> deliver
```

### 2.2 A module call

```
 client -> stream packet -> take_webtransport_data -> take_room_packet
    -> queue call (max 256 calls, kMaxCallBytes) -> run_call (one at a time)
    -> pool thread: players::socket_message(game, ip, channel, call, "webtransport")
    -> loop->post -> deliver(answer) -> flush -> run_call (next)
```
Pushes from the realtime hub (Realtime Database changes) come from other threads: the channel callback does `loop->post`, then `deliver`.

### 2.3 A file transfer on a stream

```
 first byte 0 on a client bidi stream -> take_file_data: collect head (varint length + head)
   -> open_file: pool runs options.files(head, ip, secure, {loop,pool}, size)
   -> exchange stored; upload bytes -> pump_file -> exchange->write (flow control returned after the disk took them)
   -> exchange->finish -> file_answer (JSON head framed by a varint)
   -> download: pump_file reads pieces, stops when kFileAhead bytes wait for acks, quic_acked posts pump_file again
```

### 2.4 A member call

```
 member --QUIC ALPN ansekai-peer/2--> take_peer_data
   -> take_hello: [size 1][name][signature 128], the first one of a connection checked by options.member over the exported TLS secret
   -> collect the whole stream until FIN
   -> pool, lane member:<name>: network::peers::answer_request(router, request, ip)
   -> loop->post: append answer + FIN on the same stream, give the window back (answered), flush
```

### 2.5 A new connection under load

`accept_connection` ignores packets at `kMaxConnections`; above `kRetryAbove` handshakes at once, or `kHandshakesPerAddress` from one address, it sends a Retry token (bound to the address and `retry_secret`, lives `kRetryTimeout`) before keeping any state. Then the connection takes one of the `address_limit` places of its address; without one the packet is ignored. A handshake that isn't through after 15 seconds (`kHandshakeTime`) ends.

## 3. State and where it lives

- **Memory only.** Everything is in `Server::State` (maps of connections, CIDs, sessions, handshake counters), in `Connection` and `Stream`. Nothing is saved by this module.
- **Process-wide**: `running_info` (JSON with `port` and `certificateHash`) guarded by `info_mutex`. Only one rooms server is expected to publish it.
- **Files**: only the TLS certificate and key (read in `Server::Server`, hash read in `certificate_hash`). No database of its own; the pool threads call modules that use the database.
- **Secrets**: `reset_secret` (stateless reset tokens) and `retry_secret` (Retry tokens), random 32 bytes per run. A restart invalidates them.
- **Self-made certificate**: when `options.certificate` is empty, `make_certificate` makes a P-256 self-signed one for this run (14 days).

## 4. Threads and locks

- **Loop thread** (the thread that calls `run()`): owns every `Connection`, `Stream` and `Session`. Io_uring belongs to this thread, so the `Loop` is created inside `run()`.
- **Pool** (8 threads, queue 4096, 256 waiting jobs per lane, 1024 and 4 threads per group): what waits for the database or for the step of a room (`accept_modules`, `run_call`, `open_file`, `take_peer_data`). Each address is a lane, a game or a member is a group (`lane_of`); a session of a room counts for the game of the room (`Session::counts_for`). Results come back with `state.loop->post` and the connection is looked up again by id (`by_id`, `state.sessions`, `file_stream`). A `Connection*` is never kept across a thread hop.
- **Hub push threads**: channel callbacks post to the loop and then call `deliver`.
- **Locks**: only `info_mutex` (for `running_info`). `stopped` is an atomic flag set by `stop()` from any thread.
- **Late free**: `drop` forgets a connection at once but frees its objects in a posted job, because a callback of the same turn may still hold the pointer.
- **No write in a read callback**: for example `open_file` posts its busy answer to the next turn, and `flush` returns at once while `connection.reading` is set.
- **Turns**: one `flush` writes at most `kMaxRounds` packets, the rest is posted behind the other connections.

## 5. How it fails and recovers

- **Limits close the connection** (`closing` set, next `flush` sends CONNECTION_CLOSE and drops): too many queued calls, a packet above `kMaxRoomPacket`, a stream buffer above `kMaxStreamBuffer` (or `kMaxUnacked` with the unacked bytes), a file head above `kMaxFileHead + 16`, more upload bytes than declared, member buffer above `kMaxPeerBuffer`, more than `kMaxStrangerBuffer` or a bad hello before the member is known.
- **Much memory in all**: every 2 s `let_heaviest_go` adds up what is kept for all connections; above `kMaxHeld` (512 MB) the ones that hold the most close until half of it is left.
- **Pool, lane or group full**: a call of a module or a room is dropped (client sees a timeout); a module session start answers 503; a file open answers busy; a member call answers `peers::busy_answer(...)`, or nothing when its member had better hear nothing.
- **Exceptions** in `options.files` are caught, logged and answered as 500 `internal_error`; one while a session opens answers 503, one in a call loses only its answer.
- **Peer closed**: `read_packet` drops the connection at once with everything that waited for it, like for fatal errors. Late packets find no connection and are left.
- **Peer gives a stream up**: the side of this server ends too and the stream is forgotten. Each stream of the client that ends lets it open another one.
- **The client ends the CONNECT of a session** (`h3_end_stream`): the session ends at once and its streams are reset, the connection stays for its other sessions.
- **Idle**: QUIC idle timeout `kIdleTimeout` (30 s); the 2 second check timer in `run()` also closes connections whose room ended or game stopped (`rooms::socket_closed`, `players::clients_stopped`).
- **Datagrams are lossy by design**: above `kMaxDatagrams` queued, the oldest is dropped.
- **Startup**: `Server::Server` throws `std::runtime_error` if the certificate cannot load or ngtcp2 cannot use OpenSSL; `main.cpp` catches it and logs `webtransport failed`. (unclear: what `UdpSocket::bind` does on a bind failure inside `run()`; it is not caught there.)
- **Restart**: all connections are lost; clients must reconnect. Nothing to recover from disk.
- **stop()** is noticed within `kCheckEvery` (2 s).

## 6. Security boundaries

- **Trusts**: nothing from the network. The TLS certificate and key files come from the operator.
- **Checks**: TLS 1.3 minimum; ALPN must be `h3` (only if `rooms`) or `ansekai-peer/2` (only if `peers` set), else fatal alert. CONNECT must be method `CONNECT`, protocol `webtransport`, path `kPath` or `kModulePath`, with `options.rooms` true and sessions below `kMaxSessions`; else 404.
- Room tickets are checked by `rooms::socket_accept`; module keys by `players::socket_accept` (401/403/400 on refusal). The module call path then goes through `players::socket_message`, which applies the gate.
- **Address proof**: Retry tokens bound to the client address. An address (an IPv6 /64 is one) has `address_limit` connections at once, and packets of a connection count only from the address it was opened from.
- **Stateless reset**: tokens derived from `reset_secret`.
- **Members**: a call starts with the name of its member and a signature over a secret exported from this TLS connection; `options.member` checks it with the key gossip knows (`network/peers.cpp`). Nobody else gets past 64 KB or stays longer than `kHelloTime` (5 s). A member that was taken out or signs with another key now loses its connections within two seconds (`options.member_keys`). The calls themselves go to `network::peers::answer_request`.
- **Certificate hash** is published only when the certificate is self-signed, EC and valid at most 14 days (what a browser accepts for pinning).
- **Framing limits**: every size read from a client is checked before use.

## 7. Performance limits

| Limit | Value |
|---|---|
| Connections at once | `kMaxConnections` 20000, `address_limit` 256 of one address |
| Sessions per connection | `kMaxSessions` 4 |
| Stream / connection window | 1 MiB / 4 MiB |
| Streams a client may have open at once | `kMaxStreams` 64 |
| Biggest player packet | 64 KiB |
| Datagram size limit for room packets | 1100 bytes (`kMaxDatagram`) |
| Queued datagrams | 256 |
| Queued calls per session | 256 calls and 4 MiB |
| Bytes on a stream, unsent / with the unacked | 1 MiB / 4 MiB |
| Member call buffer per connection | 32 MiB, 64 KiB and 5 s before the hello; above 16 MiB of running calls the window waits |
| Memory of all connections | 512 MiB, then the heaviest go until 256 MiB |
| Pool | 8 threads, queue 4096; a game or a member has 4 threads |
| Loop | 1024 entries, 1024 buffers of 2048 bytes |
| `flush` | at most 1024 rounds per call, one packet per round |

Calls of one session are serial, those of a room too; a slow call delays the ones behind it. The room ticket check runs on the loop thread, so a slow check stalls the loop.

## 8. How it is tested

There is no C++ unit test file for this module (`backend/tests/*_test.cpp` has none about it). It is tested end to end in `backend/tests/e2e`:
- `rooms.py`: `test_webtransport` (needs `aioquic`, skipped without it).
- `native.py`: rooms over WebTransport with the native SDK, inputs as datagrams, every cipher over WebTransport, the hybrid key exchange `X25519MLKEM768` and session resumption, files over a WebTransport stream.
- `storage.py`: file bytes on a stream of WebTransport and the road choice.
- `connections.py`: the module mode lists that include `webtransport`.
- `content.py`: mode loop that includes `webtransport`.
- `storage.py`: `test_file_tunnels` moves more files over one session than `kMaxStreams`, and gives streams and uploads up in the middle.
- `security.py`: `test_protocol_limits` (Retry under many handshakes, exactly 256 connections of one address, a stranger and an old member on the port of members).
- `webtransport_browser.cjs`: a real browser run (needs `ANSEKAI_E2E_CHROMIUM` and `playwright-core`).
Test runner: `backend/tests/e2e/__main__.py` (see [../../tests/ARCHITECTURE.md](../../tests/ARCHITECTURE.md)).

## 9. How to add / change

1. **New limit or setting**: add a `constexpr` at the top of `server.cpp`, use it where enforced (`take_room_packet` for calls, `deliver` for buffers). To tell the browser, add a pair to `kSettings` and change the array size.
2. **New packet kind that may be lost**: give it a kind byte in `plugins/replica.hpp`, add it to the condition in `deliver`, keep it under `kMaxDatagram`. Packets that must arrive stay off that list.
3. **New CONNECT path (new session type)**: add a `constexpr` path in `server.hpp`, add it to `h3_end_headers`, write an accept function like `accept_modules` (pool for database work, then `Session`, register in `state.sessions`, hub channel that posts to the loop, `respond` with `session = true`), teach the check timer in `Server::run` to find its ended sessions, handle it in `take_room_packet`.
4. **New ALPN**: extend `select_alpn`, change how `quic_recv_stream_data` classifies the connection (`peer` is -1/0/1 now), write a handler like `take_peer_data`.
5. **File transfers from a new place**: write a function with the signature of `Options::files` and pass it as `.files` where the `Server` is built (`main.cpp`). Framing, flow control and answers already exist in `take_file_data`, `pump_file`, `file_answer`.
6. **Rules to keep**: touch connections only on the loop thread; give back every received byte to flow control; never move bytes in `Outgoing`; free late in `drop`; add a line to `CHANGELOG.md` under Unreleased.
