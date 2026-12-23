# backend-webtransport: module index

## What this module is, in plain words

**Ansekai** is a game backend: a server that game clients talk to for accounts, data, rooms, files and so on. A **room** is one running match that players join. A **module** is one feature of a game (data, realtime, storage, plugins, rooms...). **Tsunagi** is the io_uring network engine Ansekai is built on; it gives this module its event loop and UDP socket. **main** and **node** are the roles of servers in a fleet; a server of the fleet is also called a **member**.

This module is one more way to reach the server: **WebTransport**. WebTransport is HTTP/3, HTTP/3 runs on QUIC, QUIC runs on UDP. A browser can use it. So a browser game gets what a native game gets with TCP plus UDP: a reliable stream and lossy datagrams.

The module is two files: a small public header (`server.hpp`) and one big implementation (`server.cpp`). It uses **ngtcp2** (QUIC), **nghttp3** (HTTP/3) and **OpenSSL** (TLS 1.3).

The same `Server` class does three jobs:

1. **Room sessions** (CONNECT path `/api/rooms/webtransport`): a browser player joins a room with a ticket. State, ping and sync packets travel as datagrams; the rest goes on one stream.
2. **Module sessions** (CONNECT path `/api/webtransport`): the twin of the WebSocket `/api/socket`. The client sends calls, the server runs them one at a time and answers on the stream. Realtime Database changes also arrive here. Files can move on extra streams.
3. **Member calls** (ALPN `ansekai-peer/2`): other servers of the fleet call this one over plain QUIC. One call is one whole stream with the name and the signature of its member at the start, the answer comes back on the same stream.

## Where it sits in the system

```
  browser (WebTransport)            other members (ALPN ansekai-peer/2)
          |  UDP/QUIC                         |  UDP/QUIC
          v                                   v
   +--------------------- webtransport::Server ----------------------+
   |   one Tsunagi loop thread  +  a pool of 8 threads (database)    |
   +--+----------+-----------+------------+------------+-------------+
      |          |           |            |            |
      v          v           v            v            v
 rooms::socket_  players::   players::   storage::    network::peers::
 accept /        socket_     socket_     open_tunnel  answer_request
 session_message accept      message     (files)      (member calls)
 (room sessions) (module     (module
                 sessions)   calls)
```

Who calls the module:
- `main.cpp` creates a `Server` for players (rooms on, files on) when a TLS certificate and `webtransport_port` are set.
- `network::peers::serve_quic` (in `network/peers.cpp`) creates a members-only `Server` (`rooms = false`, `peers = &router`, `member` checks the signature of a call).
- `rooms.cpp` and `players/routes.cpp` (route `GET /api/link/webtransport`) call `webtransport::info()` to tell clients the port and the certificate hash.

What the module calls: `rooms::socket_accept`, `rooms::socket_quick`, `rooms::session_message`, `rooms::socket_closed`, `players::socket_accept`, `players::socket_message`, `players::clients_stopped`, `network::peers::answer_request`, `network::peers::busy_answer`, the `files` function from the options (`storage::open_tunnel` in `main.cpp`), `auth::sha256_hex`, `limits::source_of`, `core::Places`, and the realtime hub (channels).

## Files

| File | What it holds | Detailed notes |
|---|---|---|
| `backend/include/ansekai/webtransport/server.hpp` | Public face: `kPath`, `kModulePath`, `Options`, `Server`, `info()` | [part-1.md, header](part-1.md#kpath), [Options](part-1.md#struct-options), [Server](part-1.md#class-server), [info](part-1.md#nlohmannjson-info) |
| `backend/src/webtransport/server.cpp` | The whole server: constants, helpers, data structures, QUIC and HTTP/3 callbacks, file streams, member calls, the writer `flush`, connection setup | [part-1.md](part-1.md#how-it-works-from-start-to-finish) and the entries below |
| `backend/src/webtransport/ARCHITECTURE.md` | How the module is built, flows, threads, failures, tests, recipes | [../../../backend/src/webtransport/ARCHITECTURE.md](../../../backend/src/webtransport/ARCHITECTURE.md) |

Entries inside `server.cpp` (all in [part-1.md](part-1.md)):

| Symbols | What they hold | Anchor |
|---|---|---|
| Constants, `kSettings`, `kFakeControlStream` | Limits and HTTP/3 numbers | [constants](part-1.md#constants-at-the-top-of-the-file), [table](part-1.md#settings-constants-and-limits) |
| `put_varint`, `take_varint`, `cid_key`, `random_bytes`, `now_ns` | Small helpers | [put_varint](part-1.md#put_varintout-value), [take_varint](part-1.md#take_varintdata-position-value) |
| `Outgoing`, `Session`, `Stream`, `Connection`, `Server::State` | Data structures | [Outgoing](part-1.md#struct-outgoing), [Session](part-1.md#struct-session-namespace-ansekaiwebtransport), [Stream](part-1.md#struct-stream), [Connection](part-1.md#struct-connection), [State](part-1.md#struct-serverstate) |
| `deliver`, `take_room_packet`, `end_session`, `session_of` | Packets to and from a player, sessions | [deliver](part-1.md#deliverconnection-session-packet), [take_room_packet](part-1.md#take_room_packetconnection-session-packet) |
| `file_stream`, `file_answer`, `pump_file`, `open_file`, `take_file_data` | File transfers on streams | [pump_file](part-1.md#pump_fileconnection-stream_id), [open_file](part-1.md#open_fileconnection-stream_id-stream-head) |
| `take_webtransport_data`, `take_stream_data` | Stream bytes: what kind of stream, framing | [take_stream_data](part-1.md#take_stream_dataconnection-stream_id-data-size-fin) |
| `h3_*`, `respond`, `open_h3`, `accept_modules`, `run_call` | HTTP/3 and the two session types | [h3_end_headers](part-1.md#h3_end_headers), [accept_modules](part-1.md#accept_modulesconnection-stream_id-query), [run_call](part-1.md#run_callstate-session_id) |
| `take_hello`, `answered`, `take_peer_data` | Member calls | [take_hello](part-1.md#take_helloconnection-stream), [take_peer_data](part-1.md#take_peer_dataconnection-stream_id-data-size-fin) |
| `lane_of`, `held_by`, `let_heaviest_go` | Shares of the pool and of the memory | [lane_of](part-1.md#lane_ofip-game), [let_heaviest_go](part-1.md#let_heaviest_gostate) |
| `quic_*` callbacks, `quic_callbacks`, `get_conn` | ngtcp2 callbacks | [QUIC callbacks](part-1.md#quic-callbacks-quic_recv_stream_data--quic_handshake_completed), [quic_callbacks](part-1.md#quic_callbacks) |
| `path_of`, `arm_timer`, `flush`, `drop`, `read_packet` | The writer and the life of a connection | [flush](part-1.md#flushconnection), [drop](part-1.md#dropconnection), [read_packet](part-1.md#read_packetconnection-data) |
| `send_retry`, `accept_connection`, `take_datagram`, `select_alpn` | New connections and ALPN | [accept_connection](part-1.md#accept_connectionstate-data-from), [take_datagram](part-1.md#take_datagramstate-data-from), [select_alpn](part-1.md#select_alpn) |
| `make_certificate`, `certificate_hash` | Self-signed certificate and its hash | [make_certificate](part-1.md#make_certificatecontext), [certificate_hash](part-1.md#certificate_hashfile) |
| `Server::Server`, `~Server`, `run`, `stop`, `info` | Public members | [Server::Server](part-1.md#serverserveroptions), [run](part-1.md#serverrun), [stop](part-1.md#serverstop) |
| Pitfalls and recipes | What bites, how to change | [Things that bite](part-1.md#things-that-bite), [How to change it](part-1.md#how-to-change-it) |

## Key concepts

- **Session**: one WebTransport session is one HTTP/3 CONNECT request. It lives while that stream stays open. A connection may hold up to `kMaxSessions` (4).
- **Datagram**: an unreliable QUIC message. Only state, ping and sync packets use it.
- **Data stream**: the first bidirectional stream the player opens inside a session; reliable packets go there, framed with a varint length.
- **CID**: QUIC connection id. The server keeps a map from CID to connection.
- **ALPN**: the protocol name negotiated in TLS: `h3` for browsers, `ansekai-peer/2` for members.
- **Retry**: a stateless check that a client really owns its address, required when many handshakes run at once.
- **Hello of a member**: name and signature at the start of a call, over a secret only the two ends of the connection share. Before it the connection keeps at most 64 KB, and it closes after 5 s without one.
- **Shares**: an address has 256 connections, a game or a member half of the pool's threads, and when all connections together hold more than 512 MB the heaviest go.
- **Outgoing**: a buffer whose bytes never move, because QUIC keeps pointers to bytes it sent.
- **One thread owns everything**: the loop thread. Other threads use `loop->post` and look things up again by id.
- **Flow control by hand**: every received byte must be given back to QUIC or the connection stalls.
- **Certificate hash**: for a short-lived self-signed certificate a browser can pin by hash; `info()` publishes it.

## Reading order for a newcomer

1. This README, then "What this part is" and "How it works from start to finish" in [part-1.md](part-1.md#how-it-works-from-start-to-finish).
2. [../../../backend/src/webtransport/ARCHITECTURE.md](../../../backend/src/webtransport/ARCHITECTURE.md) for flows, threads and failure handling.
3. The header entries: [Options](part-1.md#struct-options), [Server](part-1.md#class-server).
4. The data structures: [Outgoing](part-1.md#struct-outgoing), [Session](part-1.md#struct-session-namespace-ansekaiwebtransport), [Stream](part-1.md#struct-stream), [Connection](part-1.md#struct-connection).
5. The entry path of a packet: [take_datagram](part-1.md#take_datagramstate-data-from), [accept_connection](part-1.md#accept_connectionstate-data-from), [read_packet](part-1.md#read_packetconnection-data), [take_stream_data](part-1.md#take_stream_dataconnection-stream_id-data-size-fin).
6. Sessions: [h3_end_headers](part-1.md#h3_end_headers), [accept_modules](part-1.md#accept_modulesconnection-stream_id-query), [take_room_packet](part-1.md#take_room_packetconnection-session-packet), [deliver](part-1.md#deliverconnection-session-packet).
7. The writer: [flush](part-1.md#flushconnection), [drop](part-1.md#dropconnection).
8. Files and member calls: [pump_file](part-1.md#pump_fileconnection-stream_id), [take_peer_data](part-1.md#take_peer_dataconnection-stream_id-data-size-fin).
9. [Things that bite](part-1.md#things-that-bite) before changing anything, then [How to change it](part-1.md#how-to-change-it).

Turkish version: [../../tr/backend-webtransport/README.md](../../tr/backend-webtransport/README.md).
