# backend-webtransport — part 1: the WebTransport / QUIC server

## What this part is

Ansekai is a game backend. A game has rooms (a room = a running match that players join), and players talk to a room over some transport. This module adds one more transport: **WebTransport**. WebTransport is HTTP/3 running on QUIC, and QUIC runs on UDP. A browser can use it, so a browser game can get the same "reliable stream + lossy datagram" mix that a native game gets with TCP and UDP.

The module is two files: the public header `server.hpp` and the implementation `server.cpp`. It uses three libraries: **ngtcp2** (the QUIC protocol), **nghttp3** (HTTP/3 on top of QUIC) and **OpenSSL** (TLS 1.3). The UDP socket and the event loop come from **Tsunagi** (the io_uring network engine of the project). The server runs on one thread with one Tsunagi loop. Work that needs the database goes to a thread pool of its own and comes back to the loop with `loop->post`.

The same server class does three jobs, chosen by options and by the ALPN name the client offers during the TLS handshake:

1. **Room sessions** (path `/api/rooms/webtransport`): a player in a browser joins a room with a ticket. State, pings and synced objects go as datagrams (they may be lost); everything else goes on one bidirectional stream.
2. **Module sessions** (path `/api/webtransport`): the same thing the WebSocket `/api/socket` does for game modules. The client sends calls, the server runs them on the pool one at a time, and answers on the stream. Changes of the Realtime Database also arrive there as text. A session of this kind may also carry file uploads/downloads on streams of their own.
3. **Member calls** (ALPN `ansekai-peer/2`): other servers of the same fleet ("members", nodes) call this server over plain QUIC. One call = one whole stream that starts with the name and the signature of its member, the answer comes back on the same stream. This is used with `rooms = false` and a router in `peers`.

Words used below: **main** and **node** are server roles of the fleet. A **session** here is one WebTransport session (one CONNECT request). A **channel** is the realtime hub object that pushes messages to a client. A **datagram** is an unreliable QUIC message. A **CID** is a QUIC connection id.

## How it works from start to finish

```
Startup (main.cpp or network/peers.cpp)
  Server(Options)  -> loads/makes TLS cert, sets ALPN callback, makes pool(8 threads, 4096 queue, half of them for one game), places by address, random secrets
  Server::run()    -> makes Loop + UDP socket, publishes info(), starts 2 s check timer, loop->run()

UDP packet arrives
  take_datagram
    version negotiation?  -> answer with versions v1, v2
    known CID?            -> same address as before? read_packet(connection), else ignore
    else                  -> accept_connection (maybe send_retry first, then a place of its address)
                               -> make ngtcp2 + SSL objects -> read_packet

read_packet -> ngtcp2_conn_read_pkt -> callbacks:
  quic_recv_stream_data
     ALPN "ansekai-peer/2" ? take_peer_data (hello of the member first, whole stream = one call, answer on pool)
     else                   open_h3, take_stream_data:
          first bytes of a stream decide:
             0x41 (bidi) / 0x54 (uni) + session id -> WebTransport stream -> take_webtransport_data
                  zero byte first + files option   -> take_file_data / open_file / pump_file
                  else varint-framed room packets  -> take_room_packet
             anything else -> HTTP/3 (nghttp3): headers -> h3_end_headers
                  CONNECT webtransport to kPath       -> rooms::socket_accept -> Session
                  CONNECT webtransport to kModulePath -> accept_modules (pool) -> Session
  quic_recv_datagram -> take_room_packet (datagram form of a packet)
  quic_acked, quic_stream_close, ... housekeeping

flush(connection)  <- called after almost everything
  1. HTTP/3 data from nghttp3 (SETTINGS of ours replace the ones of nghttp3)
  2. own streams (Outgoing buffers of sessions, files, peer answers)
  3. datagrams
  (after 1024 rounds the rest waits for the next turn of the loop)
  -> ngtcp2_conn_writev_* -> send_packet -> UDP
  -> arm_timer
```

Packets for the player come back by `deliver(connection, session, packet)`: a small state/ping/sync packet becomes a datagram, anything else is framed (varint length + bytes) and appended to the data stream.

Every time something comes from another thread (a hub push, a pool result) it does `state.loop->post(...)` and then looks the connection/session up again **by id** (`by_id`, `sessions`), because the connection may be gone.

## Files

### `Ansekai/backend/include/ansekai/webtransport/server.hpp` — the public face: options, Server class, info()

The header includes only what it needs (`http/stream.hpp` for `Exchange`, `StreamContext`, `Response`) and forward-declares `http::Router`. It declares namespace `ansekai::webtransport`.

#### `kPath`
`"/api/rooms/webtransport"`. The CONNECT path for room sessions. Used by `h3_end_headers` in server.cpp. Clients learn it from the room join answer.

#### `kModulePath`
`"/api/webtransport"`. The CONNECT path for module sessions, the twin of the WebSocket `/api/socket`. Used by `h3_end_headers` and by `accept_modules` (it builds a fake `Request` with this path).

#### `struct Options`
Everything the server needs to start.
- `address`, `port`: the UDP address and port to bind. `port` defaults to 0.
- `certificate`, `key`: PEM files of TLS (the same ones HTTPS uses). If `certificate` is empty the server makes its own self-signed certificate for this run (members do not check it).
- `rooms` (default `true`): serve players (room and module sessions, ALPN `h3`). `false` means the server only takes member calls.
- `peers` (default null): a `http::Router`. When set, ALPN `ansekai-peer/2` is accepted and member calls go to it.
- `address_limit` (default 256): connections one address has at once.
- `member` (default null): asks whether a call is of the member it names: `name`, `signature` and `secret`, the secret only the two ends of this connection share. It returns the key that made the signature, empty for anybody else; without it no member call is taken. `network::peers::serve_quic` gives one that checks the signature with the key gossip knows of that member.
- `member_keys` (default null): the key every member has now, by its name. A connection of a member that isn't in it, or proved itself with another key, closes within two seconds.
- `files`: an optional `std::function` that opens a file transfer. It takes the head (text the client sent first), the peer ip, a `secure` flag, a `StreamContext` (loop + pool) and an out parameter `body_size`. It returns either an `Exchange` (the open transfer) or an error `Response`. It runs on the thread pool. In main.cpp it is `ansekai::storage::open_tunnel`.
Created by: `main.cpp` (rooms server, with `files`) and `network::peers::serve_quic` (`rooms=false`, `peers=&router`, `member`).

#### `class Server`
- `explicit Server(Options)`: throws `std::runtime_error` if the certificate cannot be loaded or ngtcp2 cannot use OpenSSL. (The header also says "port can't be bound", but the bind actually happens in `run()`, see Things that bite.)
- `~Server()`: frees everything (see below).
- Copy is deleted.
- `void run()`: serves on the current thread until `stop()`. Blocks.
- `void stop()`: callable from any thread; only sets a flag, the loop notices within 2 seconds.
- `struct State`: public name but defined only in server.cpp (pimpl). `state_` is a `unique_ptr<State>`.

#### `nlohmann::json info()`
What a client needs to reach this server: `{"port": ..., "certificateHash": ...}`, or JSON null while the server is not running. Callers: `rooms.cpp` (adds it to the join answer) and `players/routes.cpp` (route `GET /api/link/webtransport`).

### `Ansekai/backend/src/webtransport/server.cpp` — the whole server

One file, in this order: constants, anonymous helpers, the data structures in `ansekai::webtransport`, a big anonymous namespace of callbacks and logic, then the public `Server` members and `info()`.

#### Constants at the top of the file
See the table "Settings, constants and limits" below for all values. The only ones that need a word here: `kFakeControlStream` is a stream id that can never exist; nghttp3 writes its own SETTINGS to the control stream it thinks it has, and we steer that to this fake id and throw the bytes away, because our own SETTINGS (with WebTransport values) are written by hand on a real control stream. `kSettings` is that list of (id, value) pairs, including values from old drafts so older browsers work. Its limits of data and streams count over the whole life of a session, so they are as big as they can be; the limits that hold are those of QUIC.

#### `info_mutex`, `running_info` (anonymous namespace)
A mutex and a JSON value. `run()` writes `running_info`, `info()` reads it, the destructor resets it to null. One process-wide value: only one rooms server is expected to publish it.

#### `now_ns()`
Steady clock in nanoseconds as `ngtcp2_tstamp`. Used for every ngtcp2 call that needs time.

#### `put_varint(out, value)`
Appends a QUIC variable-length integer (1, 2, 4 or 8 bytes, the top two bits say the size). Example: 5 becomes one byte `0x05`; 300 becomes `0x41 0x2c`. Used to frame packets, datagrams and the SETTINGS.

#### `take_varint(data, position, value)`
Reads a varint at `position`. Returns false if the bytes are not all there yet (and changes nothing), otherwise sets `value`, moves `position` and returns true. This is how partial stream data is handled: if false, wait for more bytes.

#### `cid_key(data, size)`
Turns CID bytes into a `std::string` to use as a map key (`by_cid`).

#### `struct Outgoing`
Bytes this server writes on one QUIC stream. Important rule from the comment: QUIC keeps pointers to bytes it sent and may resend from them, so bytes must never move. They live in `std::deque<std::string> chunks`; only the last chunk may grow, and only if QUIC has not touched it.
Fields: `at` and `inside` (the chunk the next bytes come from, and where in it), `base` (stream offset of the first byte of the first chunk), `size` (bytes in chunks), `written` (bytes handed to QUIC, counted from base), `blocked` (flow control said stop), `fin`, `fin_written`.
- `append(bytes)`: adds bytes; grows the last chunk if `written <= size - last.size()` (QUIC has not seen the last chunk), else adds a new chunk. Empty input is ignored.
- `unsent()`: `size - written`.
- `waiting()`: true if there are unwritten bytes or a FIN not yet written.
- `next()`: a view of the next bytes for QUIC, from one chunk only. It starts at `at`/`inside`, so many chunks that wait for their ack cost nothing.
- `wrote(count)`: records that QUIC accepted `count` bytes and moves `at` and `inside` on; sets `fin_written` when all is written and `fin` is set.
- `acked(offset, length)`: the other side acked up to `offset+length`; whole chunks that are fully acked (and fully written) are freed and `base/size/written` shrink.

#### `struct Session` (namespace `ansekai::webtransport`)
One WebTransport session = one CONNECT stream. Fields: `id` (server-wide, used from other threads), `connect_stream`, `data_stream` (the first bidi stream the player opens; reliable things go there; -1 until then), `socket_game` (for a module session: the game id; for a room session: the key from `rooms::socket_accept`), `counts_for` (the game whose share of the threads its calls take, for a room session `rooms::game_of_socket`), `channel` (realtime hub channel), `waiting` + `waiting_bytes` (framed packets queued before the player opened its data stream), `module` (true = module session), `ip`, `busy` (a call is running on the pool), `calls` + `call_bytes` (queued calls, of the modules or of the room).

#### `struct Stream`
A QUIC stream as seen here. `Kind`: `Unknown` (type not yet decided), `Http` (belongs to nghttp3), `WebTransport`, `Ignored` (our own control stream), `Peer` (a member call). Fields: `head` (bytes until kind is known), `in` (incomplete room packet, or head+bytes of a file, or the request of a member call), `session` (CONNECT stream id this stream belongs to), `credited` (bytes of a file in `in` whose room was given back to flow control already), `said_hello` (the hello at the start of a member call was read), `out` (an `Outgoing`). File fields: `file`, `file_head` (head came, rest are bytes), `feeding` (a call to the exchange has not answered yet), `answering` (head of the answer sent, download bytes follow), `skip` (exchange wants no more bytes; throw them away), `body_left`, `answer_left`, `exchange` (the shared `http::Exchange`).

#### `struct Connection`
One QUIC connection. Holds the ngtcp2 `conn`, nghttp3 `h3`, OpenSSL `ssl`, the `crypto` context and `ref` (links ngtcp2 back to us through `get_conn`), the client `address`/`peer_ip`, local/remote `sockaddr`, its `cids`, `streams` (map by id), `sessions` (map by CONNECT stream), `opening` (module sessions being checked on the pool; they count toward the session limit), `done` (CONNECT streams whose client ended them), `requests/protocols/methods` (pieces of a CONNECT while its headers arrive), `control_stream`, `datagrams` (each with its quarter-stream-id varint in front), `timer`, `closing`, `peer` (-1 unknown, 0 browser, 1 member), `id`, `error`, `handshaking`, `peer_buffered` (bytes of member calls that wait for their end), `peer_running` (bytes of calls that run or wait for a thread), `peer_owed` (connection window that goes back once they are answered), `member` and `member_key` (which member it is and the key it proved that with, empty until then), `opened` (when it came, a stranger has `kHelloTime` from then), `place` (its place among the connections of the address) and `reading` (inside ngtcp2, which takes no write there).

#### `struct Server::State`
What the server owns: `options`, the `loop` (optional because io_uring belongs to the thread that creates it, i.e. the thread of `run()`), `socket`, `tls` (SSL_CTX), `reset_secret` and `retry_secret` (random 32 bytes), `handshaking` count and `handshakes_of` (per address), `by_cid`, `connections` (owner of every Connection), `sessions` (by session id, to connection + connect stream), `next_session`, `local` address, `stopped` (atomic), `pool` (ThreadPool, because calls use the database), `places` (connections by address and in total), `by_id` and `next_connection`.

#### `random_bytes(data, size)`
Wraps `RAND_bytes`. Used for CIDs, secrets, rand callbacks.

#### `send_packet(state, to, packet)`
Allocates a loop buffer, copies the packet, `send_to` the address. Silently does nothing if allocation fails.

#### `control_bytes()`
Builds the bytes of our HTTP/3 control stream: stream type 0, a SETTINGS frame with every pair in `kSettings`. Written once in `open_h3`.

#### `deliver(connection, session, packet)`
Sends a packet to the player. If its first byte is `replica::kState`, `kPing` or `kSync` and it is at most `kMaxDatagram` bytes, it becomes a datagram (quarter-stream-id varint + packet), queued in `connection.datagrams`; above `kMaxDatagrams` queued, the oldest is dropped. Otherwise it is framed (varint length + bytes): if the data stream is not open yet it waits in `session.waiting` (more than `kMaxStreamBuffer` waiting closes the connection); else it is appended to the data stream's `out` (more than `kMaxStreamBuffer` unsent, or more than `kMaxUnacked` with the bytes that went out and weren't acked, closes the connection). Closing is done by setting `connection.closing`; the next `flush` closes. Callers: `take_room_packet`, `accept_modules` push handler, `run_call`, `h3_end_headers` push handler.

#### `end_session(connection, connect_stream)`
Erases the session from the server's `sessions` map and from the connection. No-op if unknown. Called by `h3_stream_close`.

#### `passes(packet)`
True for a move, an ack and a pong of a room (`replica::kMove`, `kAck`, `kPong`): they may go in front of calls that wait. An input stays behind the call before it.

#### `take_room_packet(connection, session, packet)`
One whole packet from the player (from a stream or a datagram). For a room session, `rooms::socket_quick` puts an input, a move, an ack or a pong into the inbox of the room right here, when nothing of the session waits or the packet `passes`; a non-empty answer is delivered. Everything else, calls of the modules and of a room, is queued (more than 256 calls or `kMaxCallBytes` close the connection) and `run_call` starts if not `busy`. The loop thread serves every connection, so it never waits for a room that is in the middle of its step.

#### `session_of(connection, connect_stream)`
Finds a session or returns null.

#### `file_stream(state, connection_id, stream_id, connection**)`
Finds a file stream by ids (the connection may be gone when an async answer arrives). Returns null if the connection is gone, the stream is gone or it is not a file stream. Sets `*connection` on success. Used in every callback that returns from the pool.

#### `lane_of(ip, game)`
Where a job of the pool stands in line: `game:<game>|<address>` in the group `game:<game>`, or `visitor:<address>` as lane and group while no game is known. The address goes through `limits::source_of`.

#### `file_answer(connection, stream_id, response)`
Sends the answer of a file exchange. Writes a JSON head `{status, headers, body, length?}` framed with a varint; only headers `ETag` and `Content-Range` and the content type are copied. If `response.length` is above 0 the download bytes follow (`answer_left`, `answering = true`, `pump_file`); otherwise the exchange is released and the stream gets FIN. Always calls `flush`.

#### `pump_file(connection, stream_id)`
The state machine of one file stream. Does nothing without an exchange or while `feeding`. In order:
1. Answering a download: if nothing left, FIN. If more than `kFileAhead` bytes wait unacked, stop (flow control: the next piece waits for acks). Otherwise `exchange->read` the next piece; an empty or too large piece resets the stream (`ngtcp2_conn_shutdown_stream`, error internal); a good piece is appended and `pump_file` runs again.
2. Uploading: if bytes wait in `in`, give them to `exchange->write`; when it answers, flow-control room is returned with `ngtcp2_conn_extend_max_stream_offset` (so a fast uploader waits for the disk), without the `credited` bytes that came with the head, whose room went back when they came. If the exchange says `more == false`, the rest is thrown away (`skip`).
3. If body bytes are still expected (`body_left > 0` and not skipping), return and wait.
4. Else `exchange->finish` and send its answer with `file_answer`.

#### `open_file(connection, stream_id, stream, head)`
The head named a file. Submits to the pool (in the lane of the player's address, in the group of the session's game): call `options.files(head, ip, true, {loop, pool}, size)` inside try/catch (an exception logs and gives a 500 `internal_error`). The result comes back through `loop->post`. If it failed, `skip` is set, waiting bytes are given back to flow control and the error is the answer. If bytes that already came exceed the declared size, the connection is closed. Otherwise the exchange is stored, `body_left = size - in.size()`, `pump_file`, `flush`. If the pool refuses the job, the stream is skipped and a `busy_response()` is answered on the next loop turn (not immediately, because this is inside an ngtcp2 read callback and writing the same connection there is not allowed).

#### `take_file_data(connection, stream_id, stream, data)`
Bytes of a file stream. Marks `file`. If skipping, ignore. Before the head is complete: collect in `in`, more than `kMaxFileHead + 16` closes the connection; the first byte is the zero marker, then a varint length, then the head; when complete, note the bytes after it in `credited` and call `open_file`. After the head: if the exchange exists and more bytes come than `body_left`, close; otherwise subtract, append to `in`, `pump_file`.

#### `take_webtransport_data(connection, stream_id, stream, data)`
Bytes of a WebTransport stream. Finds the session (ignores if gone). Decides if it is a file stream: already `file`, or it is a module session with a `files` option, not the data stream, empty `in`, a client-opened bidi stream (`stream_id & 3 == 0`) and the first byte is 0 (no real packet starts with zero). Then: the first client bidi stream becomes `data_stream` and the `waiting` packets are moved onto it. Then append to `in` (more than `2 * kMaxRoomPacket` closes), and loop: read a varint size; if the packet is not whole, wait; if size > `kMaxRoomPacket` close; else `take_room_packet`. Consumed bytes are erased at the end.

#### `take_stream_data(connection, stream_id, data, size, fin)`
Entry for non-peer stream data. If the stream kind is Unknown, collect the head and read the first varint (the stream type): bidi with 0x41, or uni with 0x54 means WebTransport (then a second varint = session id; the rest of the bytes go to `take_webtransport_data`); incomplete varints just give the bytes back to flow control and wait; anything else becomes HTTP/3 and the whole head is given to `nghttp3_conn_read_stream2`. For Http streams, data goes to nghttp3 and consumed bytes are given back to flow control. For WebTransport streams flow control is returned at once, except for upload file bytes (returned only when the disk took them, see `pump_file`). Returns 0 or `NGTCP2_ERR_CALLBACK_FAILURE`.

#### HTTP/3 callbacks (`h3_acked`, `h3_deferred_consume`, `h3_recv_data`, `h3_recv_header`, `h3_until_done`)
- `h3_acked`: nothing to do, returns 0.
- `h3_deferred_consume`: nghttp3 consumed bytes later; gives them back to QUIC flow control.
- `h3_recv_data`: capsules on the CONNECT stream (like the session close). Ignored but flow control is given back.
- `h3_recv_header`: stores `:path`, `:protocol` and `:method` of the stream in `requests`, `protocols`, `methods`.
- `h3_until_done`: the data reader of a CONNECT answer. It says WOULDBLOCK, so the stream stays open for the whole session, and ends the body once the client ended its side (`Connection::done`).

#### `h3_end_stream(...)`
The client ended its side of a stream. For the CONNECT of a session that is how a player closes the session and keeps the connection: the session ends now (its channel goes, so the player leaves the room), the streams that belonged to it are reset with `kSessionGone`, and the CONNECT ends from this side too, so another one may open.

#### `respond(connection, stream_id, status, session)`
Submits an HTTP/3 response with `:status` and the header `sec-webtransport-http3-draft: draft02`. With `session = true` it also attaches the never-ending reader (a session accepted); with false it ends (an error). Returns the nghttp3 result.

#### `accept_modules(connection, stream_id, query)`
Starts a module session. Increments `connection.opening`, then on the pool builds a fake GET `Request` (path `kModulePath`, the query, secure, peer ip) and calls `players::socket_accept` (it checks the game key and needs the database); an exception is logged and counts as 503. Back on the loop: if the connection is gone, stop; decrement `opening`; if the player closed the stream meanwhile, stop; if refused, answer 401, 403, 503 or 400 by status, and 400 when the player ended the CONNECT meanwhile; else create the Session (`module = true`), register it in `state.sessions`, create a hub channel whose callback posts text pushes (Realtime Database changes) back to the loop and `deliver`s them, then `respond` 200 with a session and `flush`. If the pool refuses the job, undo `opening` and answer 503. Returns 0 or `NGHTTP3_ERR_CALLBACK_FAILURE`.

#### `run_call(state, session_id)`
Runs the next queued call of a session, one at a time (like the WebSocket). Looks up the session; if none or the queue is empty, clears `busy`. Otherwise sets `busy`, pops the call, reduces `call_bytes` and submits to the pool, in the lane of the player's address and the group of the game the session counts for (`counts_for`): `players::socket_message(game, ip, channel, call, "webtransport")` for a module session, `rooms::session_message(game, channel, call)` for one of a room. A call that throws is logged and loses only its answer. The answer is posted back, delivered when it isn't empty, flushed, and `run_call` is called again for the next one. If the pool refuses, the call is dropped (client sees a timeout) and the next one starts.

#### `h3_end_headers(...)`
Called when the headers of a request are complete. Takes the saved path/protocol/method, splits the query. Refuses with 404 unless it is `CONNECT` with protocol `webtransport` to `kPath` or `kModulePath`, the session count (`sessions + opening`) is below `kMaxSessions`, and `options.rooms` is true. Module path goes to `accept_modules`. Room path: builds a fake `Request` and calls `rooms::socket_accept` (the join ticket, same as the WebSocket); refusal answers 401 or 404; success creates the Session, registers it, creates a channel (only binary pushes are used; they are posted to the loop and delivered) and responds 200 with a session. Note the room path checks the ticket directly on the loop thread (no pool).

#### `h3_stream_close(...)`
A stream closed in nghttp3: erase the partial header maps and its place in `done` (a reset stream would leave them for good) and call `end_session` (a CONNECT stream closing ends the session).

#### `h3_rand(dest, size)`
Random callback for nghttp3.

#### `open_h3(connection)`
Starts HTTP/3 on the first stream. Sets callbacks and settings (no QPACK table, no blocked streams, connect protocol and h3 datagram on), creates the nghttp3 server connection, opens three uni streams (control, QPACK encoder, QPACK decoder), marks the control stream `Ignored` and writes `control_bytes()` there, sets max client streams, binds the fake control stream and the QPACK streams. Returns false if anything fails (the caller then fails the callback).

#### `get_conn(ref)`
The `ngtcp2_crypto_conn_ref` hook: returns the `ngtcp2_conn` of our `Connection`.

#### `take_hello(connection, stream)`
The start of every member call: a byte with the size of the name, the name, and a signature of `network::quic::kSignatureSize` bytes. Returns 0 while it isn't all there, 1 when it was read (its bytes leave `in`), below 0 for one that is no member. The first hello of a connection is checked: `SSL_export_keying_material` with the label `network::quic::kSecretLabel` gives the secret that only the two ends of this TLS connection share, and `options.member` checks the signature over it. So a hello copied from another connection is worth nothing. After that `connection.member` and `member_key` are known and the hello of the next calls is only taken off. A connection without a hello for `kHelloTime` is closed by the timer of `run`.

#### `answered(connection, held)`
A member call was answered: its bytes leave `peer_running`, and once that is at most `kMaxPeerRunning` the connection window in `peer_owed` goes back to the member.

#### `take_peer_data(connection, stream_id, data, size, fin)`
Member calls. If buffered bytes would pass `kMaxPeerBuffer`, or `kMaxStrangerBuffer` (64 KB) while the connection hasn't proved which member it is, it fails the callback (closes the connection). Marks the stream `Peer`, appends bytes, returns the window of the stream; the window of the connection goes back too, or into `peer_owed` while more than `kMaxPeerRunning` of its calls run. Reads the hello (`take_hello`); a bad one, or a call that ends before its hello, fails the callback. When FIN comes, the bytes go from `peer_buffered` to `peer_running`, then on the pool, in the lane `member:<name>`, `network::peers::answer_request(*options.peers, request, ip)` runs. The answer is posted back: `answered`, then append on the stream with FIN if the member didn't give the call up, and flush. If the pool refuses, the answer is `peers::busy_answer(...)` with FIN (flushed later by the normal flow). When either of them gives no answer, the stream stays open without one until the member gives the call up.

#### QUIC callbacks (`quic_recv_stream_data` ... `quic_handshake_completed`)
- `quic_recv_stream_data`: first time, reads the negotiated ALPN; `network::quic::kAlpn` (`ansekai-peer/2`) means member (`peer = 1`), else browser (0). Members go to `take_peer_data`; browsers go through `open_h3` then `take_stream_data`.
- `quic_acked`: for non-HTTP streams call `out.acked` and, if a download is answering, post a `pump_file` (the next piece may now go); for HTTP streams tell nghttp3 the ack offset.
- `quic_stream_close`: first lets the client open another stream (`ngtcp2_conn_extend_max_streams_bidi` or `_uni`) when it was one of its own, `kMaxStreams` counts streams at once and not over the life of the connection. A WebTransport stream closing only clears `data_stream` if it was that one and erases the stream (it does not end the session, the CONNECT stream does). A Peer stream gives back its buffered bytes. Other streams are erased and nghttp3 is told (`STREAM_NOT_FOUND` is fine).
- `quic_stream_reset`: the client gave a stream up. Ends the side of this server too (`ngtcp2_conn_shutdown_stream_write`), a stream that stays half open would count among the ones at once for good, and tells nghttp3 to stop reading it.
- `quic_extend_max_stream_data`: the peer gave more window; clears `blocked` on our own stream and unblocks it in nghttp3.
- `quic_extend_max_remote_bidi`: passes the new bidi stream limit to nghttp3. It only ever grows, `open_h3` starts it at `kMaxStreams`.
- `quic_recv_datagram`: reads the quarter-stream-id varint, finds the session (`quarter * 4` is the CONNECT stream) and calls `take_room_packet` with the rest. Bad or unknown input is ignored.
- `quic_rand`: random callback.
- `quic_new_cid`: makes a new random CID with a stateless reset token (from `reset_secret`), registers it in `by_cid` and the connection's `cids`.
- `quic_remove_cid`: removes the CID from both.
- `end_handshake(connection)`: if still handshaking, clears the flag and decreases the server-wide and per-address handshake counters (erases the address entry at 0). Safe to call twice.
- `quic_handshake_completed`: calls `end_handshake`.

#### `quic_callbacks()`
Builds the `ngtcp2_callbacks` table: the standard ngtcp2 crypto callbacks plus the ones above.

#### `path_of(connection)`
Builds the `ngtcp2_path` from local and remote addresses.

#### `arm_timer(connection)`
Sets the connection's timer to the ngtcp2 expiry. When it fires: `ngtcp2_conn_handle_expiry` (with `reading` set, like in `read_packet`); error means `drop`; otherwise `flush`.

#### `flush(connection)`
The writer. If `reading` do nothing: inside a callback of ngtcp2 nothing may be written, and who called ngtcp2 flushes after it. If `closing`: write a CONNECTION_CLOSE (application error "no error"), send it, `drop`. Otherwise loop up to `kMaxRounds` (1024) rounds, each producing at most one packet:
1. If nghttp3 exists and there is connection window, ask nghttp3 for stream data (`nghttp3_conn_writev_stream`); negative = drop. Data for the fake control stream is accepted and discarded.
2. If nghttp3 had nothing, pick the first own stream (not Http, not blocked, with waiting bytes) and use its `Outgoing::next()`; compute FIN.
3. If nothing for streams and datagrams exist, write the first datagram (it is popped when accepted or when it can never fit); else write stream data.
4. Handle errors: STREAM_DATA_BLOCKED / STREAM_SHUT_WR mark the stream blocked or tell nghttp3; WRITE_MORE records the accepted bytes and continues; anything else drops the connection.
5. Record accepted bytes (`wrote` or `nghttp3_conn_add_write_offset`); `written == 0` ends the loop; else `send_packet`.
When the rounds run out before that, a last `ngtcp2_conn_writev_stream` without a stream sends the packet that may be half full, because ngtcp2 goes on writing into it until it leaves, and another `flush` is posted, so the other connections have their turn between. At the end `arm_timer`. Called from almost every path.

#### `drop(connection)`
Forgets a connection. Ends handshake accounting, moves ownership out of `connections`, erases `by_id`, CIDs and all session ids, stops the timer. The actual free (nghttp3, ngtcp2, SSL, crypto context, the object) is posted to the loop, because the loop may still run a callback that holds the pointer. Dropping the channel of a session is how the player leaves the room. Safe to call twice (second call finds nothing).

#### `read_packet(connection, data)`
`ngtcp2_conn_read_pkt`, with `reading` set while it runs. DRAINING (the other side closed), `DROP_CONN` and `CRYPTO` drop the connection at once: who closed reads nothing anymore, so what waits for it goes, and its late packets find no connection. Other errors set `closing` and the liberr. Then `flush`.

#### `send_retry(state, header, from)`
Makes a Retry token bound to the client address (`retry_secret`) and sends a Retry packet. Silent on failure. Used to prove an address before the server keeps anything.

#### `accept_connection(state, data, from)`
New connection. Returns silently if the packet is not acceptable (`ngtcp2_accept`) or `kMaxConnections` is reached. A packet with a valid Retry token (within `kRetryTimeout`) is accepted as proven; an invalid token is ignored; with no token, if handshakes at once are at `kRetryAbove` or this address has `kHandshakesPerAddress`, `send_retry` and return. Then the connection takes a place of its address (`places->take`), proven or not; without one the packet is ignored. Then builds the `Connection` (id, timer, addresses), ngtcp2 settings (a handshake ends after `kHandshakeTime`) and transport params (stream windows, connection window, stream limits, idle timeout, datagram size 65535, no active migration, original dcid, retry info if proven), `ngtcp2_conn_server_new`, an SSL object, ALPN/TLS wiring; registers the two CIDs, `by_id`, handshake counters, moves it into `connections` and reads the first packet. Failures free what was made and return.

#### `take_datagram(state, data, from)`
Entry for each UDP packet. Decodes the version and CIDs. Version negotiation: answer with versions v1 and v2. Decode error: ignore. Known destination CID: `read_packet`, but only from the address the connection has; from another one the packet is ignored, a client on a new network makes a new connection. Else `accept_connection`.

#### `held_by(connection)`
The bytes the server keeps for one connection: member calls that wait or run, everything in its streams (unsent, unacked and not whole yet), packets and calls that wait in its sessions, and its datagrams.

#### `let_heaviest_go(state)`
Adds up `held_by` of all connections. Above `kMaxHeld` (512 MB) it logs one line and closes the connections that hold the most until `kHeldAfter` (half of it) is left. Each connection keeps to limits of its own, this is the one for thousands of them together. Called by the 2-second timer in `run`.

#### `select_alpn(...)`
OpenSSL ALPN callback. Walks the client's list; picks `h3` if `options.rooms`, or `ansekai-peer/2` if `options.peers` is set. If none matches, a fatal alert: a member of an older version finds no protocol here and calls over HTTP.

#### `make_certificate(context)`
Makes a P-256 key and a self-signed certificate (CN `ansekai`, valid from 60 seconds ago for 14 days, serial 1), signs with SHA-256 and installs them into the SSL_CTX. Returns false if anything fails. Used when `options.certificate` is empty.

#### `certificate_hash(file)`
Reads the PEM certificate; returns JSON null if it cannot be read. If it is self-signed, an EC key and valid for at most 14 days (exactly what a browser accepts for pinning by hash) it returns the SHA-256 hex of the DER (`auth::sha256_hex`), else null. Used in `run()` to fill `info()`.

#### `Server::Server(Options)`
Stores options, inits ngtcp2 OpenSSL, creates the SSL_CTX, loads the certificate chain and key (or makes one), requires TLS 1.3 minimum, sets the ALPN callback (it receives a pointer to `state_->options`), creates the pool (`kThreads` 8, queue 4096, 256 waiting jobs per lane, 1024 per group and `kThreadsOfGame` 4 threads for the running jobs of one group) and the places (`address_limit`, `kMaxConnections` in total), random reset and retry secrets, and the local address. Throws `std::runtime_error` on failure.

#### `Server::~Server()`
Resets `running_info` to null; for each remaining connection frees nghttp3, ngtcp2, SSL, the crypto context; clears the map; frees the SSL_CTX. (The destructor does not call `stop`; the loop must already be finished.)

#### `Server::run()`
Creates the loop (1024 entries, 1024 buffers of 2048 bytes) and binds the UDP socket on this thread. If `rooms` is on, publishes `running_info` with port and `certificateHash`. Sets the receive callback (an error is logged once in `kTellErrors`, 10 s, and Tsunagi receives again; a truncated packet is left out, the others go to `take_datagram`). Starts a 2-second timer: if `stopped`, stop the loop; otherwise find, on the port of members, connections that didn't say which member they are within `kHelloTime` and those of a member that was taken out or signs with another key now (`Options::member_keys`), and those that have a session whose room ended / game stopped (`rooms::socket_closed` for rooms, `players::clients_stopped` for modules) and close them, then `let_heaviest_go`. Then `loop->run()`.

#### `Server::stop()`
Sets the atomic `stopped`.

#### `ansekai::webtransport::info()`
Locks `info_mutex` and returns `running_info`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kCidSize` | 18 | Length of CIDs this server makes |
| `kMaxPacket` | 1452 | Bytes of one UDP packet written |
| `kMaxDatagram` | 1100 | Room packet above this goes on the stream, not as a datagram |
| `kMaxStreamBuffer` | 1 MiB | Unsent bytes on a stream (or waiting before the stream opens); more drops the player |
| `kMaxUnacked` | 4 MiB | Bytes on a stream with those that went out and weren't acked; more drops the player |
| `kMaxCallBytes` | 4 MiB | Queued calls per session |
| (inline) call count | 256 | Queued calls per session (in `take_room_packet`) |
| `kMaxRoomPacket` | 64 KiB | Biggest packet from a player |
| `kMaxFileHead` | 16 KiB | Biggest head of a file stream (+16 bytes allowed for the framing) |
| `kFileAhead` | 512 KiB | Download bytes waiting for acks before the next piece waits |
| `kMaxSessions` | 4 | Sessions per connection (also advertised in SETTINGS) |
| `kStreamWindow` | 1 MiB | Initial flow window per stream |
| `kConnectionWindow` | 4 MiB | Initial flow window per connection |
| `kMaxStreams` | 64 | Streams a client may have open at once, bidi and uni; one that ends makes room for another |
| `kIdleTimeout` | 30 s | QUIC idle timeout |
| `kHandshakeTime` | 15 s | Longest handshake, packets that lead nowhere don't keep it alive |
| `kMaxConnections` | 20000 | Connections at once; new ones are ignored |
| `kRetryAbove` | 64 | Handshakes at once above which a Retry is required |
| `kHandshakesPerAddress` | 16 | Handshakes of one address before it must prove it |
| `kRetryTimeout` | 10 s | Life of a Retry token |
| `kMaxDatagrams` | 256 | Datagrams waiting for a packet; oldest dropped first |
| `kMaxPeerBuffer` | 32 MiB | Bytes of member calls waiting per connection |
| `kMaxPeerRunning` | 16 MiB | Bytes of running member calls above which the connection window waits |
| `kMaxStrangerBuffer` | 64 KiB | The same before the connection said which member it is |
| `kHelloTime` | 5 s | How long it has to say so |
| `kMaxHeld` / `kHeldAfter` | 512 MiB / 256 MiB | Bytes kept for all connections: above the first the heaviest go, down to the second |
| `kMaxRounds` | 1024 | Rounds of one `flush` before the others have their turn |
| `Options.address_limit` | 256 | Connections of one address at once, an IPv6 /64 is one address |
| `kCheckEvery` | 2 s | How often ended sessions are closed and `stop` is noticed |
| `kTellErrors` | 10 s | Errors of the socket in the log at most this often |
| `kFakeControlStream` | 2^60 + 3 | Stream id where nghttp3's own SETTINGS are thrown away |
| `kStreamTypeControl` | 0x00 | HTTP/3 control stream type |
| `kStreamTypeWebTransport` | 0x54 | Uni stream carrying WebTransport |
| `kWebTransportBidi` | 0x41 | Bidi stream carrying WebTransport |
| `kFrameSettings` | 0x04 | HTTP/3 SETTINGS frame type |
| `kSettings` | 11 pairs | QPACK 0/0, ENABLE_CONNECT_PROTOCOL, H3_DATAGRAM (two ids), ENABLE_WEBTRANSPORT, max sessions (two ids), initial max data, max uni streams, max bidi streams |
| `kPath` | `/api/rooms/webtransport` | Room CONNECT path |
| `kModulePath` | `/api/webtransport` | Module CONNECT path |
| `kThreads` / `kThreadsOfGame` | 8 / 4 | Pool threads, and how many of them one game or one member has at once |
| Pool queue | 4096, 256 per lane, 1024 per group | In `Server::Server` |
| Loop | 1024 entries, 1024 buffers x 2048 B | In `Server::run` |
| Self-made cert | P-256, 14 days | `make_certificate` |
| `max_datagram_frame_size` | 65535 | Transport parameter |
| WebTransport draft header | `draft02` | In `respond` |

## Things that bite

- **One thread owns everything.** Connections, streams and sessions are touched only on the loop thread. From the pool or from a hub push, always `state.loop->post` and look the connection up again by id (`by_id`, `state.sessions`, `file_stream`). Never keep a `Connection*` across a thread hop.
- **Freed late on purpose.** `drop` frees the objects in a posted job, because a callback of the same turn may still hold the pointer. Do not free earlier.
- **Never write inside a read callback.** `open_file` posts the busy answer to the next turn for this reason. While ngtcp2 runs, `connection.reading` is set and `flush` returns at once; `read_packet` and the timer flush after it.
- **Outgoing bytes must never move.** QUIC keeps pointers. Only append to the last chunk if QUIC has not written it; chunk freeing waits for a full ack.
- **Flow control is manual.** Every byte received must be given back (`ngtcp2_conn_extend_max_stream_offset` and `ngtcp2_conn_extend_max_offset`) in all paths, or the connection stalls. Uploads give their stream window back only after the disk took the bytes, and a member its connection window only after its calls were answered when too many run (that is the backpressure). Bytes whose room went back once are counted in `credited`, giving them back twice would open the window too far.
- **Fake control stream.** nghttp3 writes SETTINGS it cannot make WebTransport-ready; they are discarded and `control_bytes()` is written by hand. If you add a setting, add it to `kSettings`.
- **A session needs the CONNECT stream open.** The `h3_never` reader keeps it open. Closing that stream ends the session; closing a data stream does not.
- **Limits close the connection.** Too many queued calls, a too large packet, a stream that is not read, a head that is too big: all set `closing` and the player is gone.
- **Ordering of checks in `h3_end_headers`.** If `options.rooms` is false every CONNECT gets 404 (a members-only server never serves sessions).
- **Room tickets are checked on the loop thread** (`rooms::socket_accept`), while module keys and the calls of a room go to the pool. If the room check gets slow, the loop stalls.
- **Datagrams are lossy by design.** Only state, ping and sync packets use them; if you add a packet kind that must arrive, do not add it to the list in `deliver`.
- **Datagram limit and size.** A datagram above `kMaxDatagram` goes on the stream, otherwise it may not fit one packet.
- **Retry protects the server.** Above 64 handshakes or 16 from one address, clients must prove their address. A bad token is dropped silently.
- **The certificate hash is published only for a pinnable certificate** (self-signed, EC, 14 days max). Otherwise `certificateHash` is null and browsers need a normal trusted certificate.
- **Bind errors.** The header says the constructor throws when the port cannot be bound, but the bind happens in `run()` (unclear: what `UdpSocket::bind` does on failure; it is not caught in `run`).
- **`info()` is global.** One process-wide value; the members-only server (`rooms = false`) does not publish it.
- **`stop()` is slow-ish.** It is noticed by the 2-second timer.
- **The call queue is per session and serial**, for modules and rooms. A slow call delays the ones behind it, only moves, acks and pongs of a room pass; a full pool drops the call.

## How to change it

1. **Add a new setting or limit.** Add a `constexpr` at the top of `server.cpp`, use it where the limit is enforced (for example `take_room_packet` for calls, `deliver` for buffers). If it must be told to the browser, add a pair to `kSettings` (the array size `11` in its type must be changed too).
2. **Add a new kind of packet that may be lost (datagram).** Give the packet a kind byte in `plugins/replica.hpp`, then add it to the condition in `deliver`. Keep it below `kMaxDatagram`.
3. **Add a new CONNECT path (a new session type).** Add a `constexpr` path in `server.hpp`, add it to the check in `h3_end_headers`, write an accept function like `accept_modules` (pool for database work, then create `Session`, register it in `state.sessions`, make a hub channel that posts to the loop, `respond` with `session = true`), and teach `Server::run`'s check timer to find ended sessions. Handle the new session in `take_room_packet`.
4. **Add a new ALPN (another kind of client).** Extend `select_alpn`, decide in `quic_recv_stream_data` how the connection is classified (`peer` is -1/0/1 now, so you need a new value or a flag), and write a handler like `take_peer_data`.
5. **Serve file transfers from a new place.** Make a function with the signature of `Options::files` (head, peer, secure, `StreamContext`, `body_size`) that returns an `Exchange` or an error `Response`, and pass it as `.files` where the `Server` is created (`main.cpp`). The framing, flow control and answer logic is already in `take_file_data`, `pump_file` and `file_answer`.
