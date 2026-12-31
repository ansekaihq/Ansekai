# backend-http — architecture

Turkish version: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md). Reading help, function by function: [../../../guide/en/backend-http/README.md](../../../guide/en/backend-http/README.md) and [part-1.md](../../../guide/en/backend-http/part-1.md).

**Ansekai** is a game backend written in C++. **Tsunagi** is its io_uring network engine. This module is the HTTP/1.1 and WebSocket server on top of Tsunagi. Words: **main** = the central server, **node** = another server of the fleet, **room** = a live game session, **plugin** and **loop** = Luau server code of a game, **worker** = a network thread with its own event loop, **pool** = `core::ThreadPool`.

## 1. The parts and how they talk

```
 src/main.cpp
    | builds Server(ServerOptions), router().add(...), set_gate, set_guard, set_forward,
    | set_sockets, set_frontend_secret, run()
    v
 +--------------------------- server.cpp (the engine) ---------------------------+
 |  Worker 1..N (jthread, own Loop)                                              |
 |    connections: id -> Connection                                              |
 |    on_recv -> [tls::Session] -> pending -> serve()                            |
 |                                  |                                            |
 |        request.cpp  <------------+  parse_head / parse_request                |
 |        router.cpp   <------------+  find / handle (gate, guard, handler)      |
 |        response.cpp <------------+  response_head, error_response ...         |
 |        stream.cpp   <------------+  Exchange (open_stream, pump, pull)        |
 |        websocket.cpp <-----------+  read_frame / make_frame / accept key      |
 +--------------------------------------------------------------------------------+
        |  slow work                          |  WebSocket events
        v                                     v
   core::ThreadPool (blocking_)        Sockets functions (from main.cpp)
        |  loop.post(...)                     realtime::hub() channel
        +----> back to the worker loop
```

- `request`, `response`, `range`, `websocket` are pure: bytes in, values out, no threads, no state. `range` reads a `Range` header for whoever sends parts of a body.
- `router` holds the route list, the gate function, the guard function and the forward function. It has no connection knowledge.
- `stream` is only an interface (`Exchange`, `StreamContext`, `Returning`, `StreamOpen`). `file_stream` implements it for a file of this machine: packages of releases and locked copies. Feature modules implement it (`storage/routes.cpp`, `network/releases.cpp`, `worlds/routes.cpp`).
- `server` owns everything stateful: the sockets, the timers, the pool, TLS and the connection records.

## 2. Main data flows

### 2.1 An ordinary request

```
accept: places_.take(address) -> none: the socket closes as it came; else watch_line, Connection
client bytes
  -> on_recv (check closing, update heard, TLS feed, size check against kMaxPending)
  -> connection.pending
  -> serve(worker, id)
       parse_head -> need more? wait
       route is Stream?        -> open_stream (see 2.2)
       parse_request           -> TooLarge 431 / Unsupported 501 / Invalid 400, then close
       upgrade headers?        -> 2.3 / 2.4
       route is Blocking?      -> run_blocking:
                                    busy = true, copy bytes, pool.submit(lane)
                                    pool: re-parse, Router::handle, metrics, counters
                                    loop.post -> busy = false, respond, serve again
       otherwise (Inline)      -> Router::handle here, metrics, respond
  -> respond: head + body (through TLS if any), finish_connection if not keep-alive
```

`Router::handle` order: gate, find route, guard, forward (both for blocking routes only), handler. The guard may answer in place of the handler, or hand back a function that hears what the handler answered; that one can't change the answer. It may use the database, so a route that runs `Inline` never asks it. Errors, of the gate too: `Busy` of a handler gives 503 `busy`; `AnswerLost` gives 504 `connection_lost`; `db::DatabaseError` with `passes()` gives 503 `database_unavailable`; any other `std::exception` gives 500 `internal_error`; no route gives 404 or 405. The answer to a `HEAD` leaves without its body.

### 2.2 A streaming upload or download

```
serve: parse_head says Stream route
  open_stream: busy = true, body_left = Content-Length
     pool: re-parse head, gate, guard, route.open(request, body_size, StreamContext)
     loop.post:
        refused (Response) -> send it; small body: drain it; huge body: close
        accepted (Exchange) -> limit_writes, on_drain = pull_answer
  pump_stream: pending -> exchange->write(piece <= kStreamPiece) ... until body_left == 0
  exchange->finish(answer) -> send_answer
        no length: normal respond
        length:    send head, then pull_answer: exchange->read(piece) -> send, next_tick
  pace(): reading pauses above kStreamPause, resumes below kStreamResume
```

### 2.3 A WebSocket (`GET /api/socket`)

```
serve: wants_socket -> open_socket
   accept_quick on the loop (only version 13)  -- or --  pool: sockets.accept
   finish_socket: refusal -> HTTP answer + close
                  yes -> realtime::hub().channel(game_id, callback), send 101 + Sec-WebSocket-Accept
serve_socket: read_frame loop
   Close -> close_socket   Ping -> Pong   Pong -> ignore (it counts as heard)
   data frames -> message (<= kMaxSocketMessage)
   whole message: sockets.quick on the loop, else run_socket_message on the pool
   pool full -> sockets.refuse (connection stays)
server -> client: hub callback -> loop.post -> send_socket -> make_frame
idle timer: nothing heard for a third of socket_quiet -> Ping; for socket_quiet -> close
```

### 2.4 A file socket (`GET /api/socket/file`)

First message is a text head (JSON), then binary frames carry the body. The answer is one text message with `status`, a few headers and the JSON `body`. A download then sends binary frames and ends with a Close. Functions: `open_file`, `serve_file_socket`, `pump_file`, `pull_file`, `file_answer`.

## 3. State and where it lives

| State | Where | Lifetime |
|---|---|---|
| `Router` routes, gate, guard, forward | memory in the `Server` | filled before `run()`, only read afterwards |
| `Sockets` functions | memory in the `Server` | set before `run()` |
| `frontend_secret` | file-level string in `server.cpp` | set once before `run()` |
| `places_` (`core::Places`) | memory in the `Server`, shared by the workers | a place as long as its connection |
| `Worker::connections` (id to `Connection`) | memory, one map per worker | until the connection is dropped |
| `Connection::pending`, WebSocket `message`, `file_in` | memory | per connection, bounded (see section 7) |
| `Exchange` objects | memory (`shared_ptr`) | one stream |
| `counted_requests`, `counted_failed`, `counted_slow` | file-level atomics | until read by `take_counts` |
| TLS certificate and key | files named in `ServerOptions`, loaded by `tls::Context` in the `Server` constructor | process |

The module itself writes no database and no file. It reads the certificate files once. All persistent data belongs to the handlers it calls.

## 4. Threads and locks

- `Server::run` starts one `std::jthread` per worker. Count: `options.workers`, or if 0, `hardware_concurrency()/2` clamped to 1..16 (the header comment says "one per physical core"; the code uses half of the hardware threads).
- Each worker has its own `tsunagi::Loop` and its own listeners on the same ports (`PortMode::Shared`), so the kernel spreads accepts over workers. A connection never moves between workers.
- The pool (`blocking_`, default 8 threads, queue 1024, 64 waiting jobs per lane, a quarter of the queue and half of the threads per group) runs `Blocking` routes, stream opens, WebSocket accepts and messages, and file-socket opens.
- There are no mutexes in this module. Safety comes from the rule: a connection is touched only by its worker thread. The pool captures copies (`shared_ptr<std::string>` of the request bytes) and returns through `loop.post`. Only atomics are shared: the three counters, and `Worker::jobs`, which every job of `server.cpp` and of the exchanges (`StreamContext::jobs`) raises and lowers through `Returning`. A worker that ends waits until it is zero, so a job never comes back to a worker that is gone.
- Shared resources used from several threads are guarded elsewhere: the route table is read-only after start, `realtime::hub()` and the pool have their own locking (in their modules).
- Lanes: `lane_of` gives `game:<id>|<address>` in the group `game:<id>` when the key was checked lately (`sockets.game_of`) or the WebSocket is open (one of a room counts for the game of the room, `sockets.counts_for`), else `visitor:<address>` as lane and group. A flood waits behind itself, and one group never has more than half of the threads.

## 5. How it fails and recovers

| Situation | What happens |
|---|---|
| Malformed request, or a control character inside a line of its head | 400 `bad_request`, connection closed |
| Too big | 431 `bad_request`, closed |
| Chunked body | 501 `bad_request`, closed |
| An address has all of its places, or the process no descriptor to spare | the new socket closes at once |
| Pool queue, lane or group full | 503 `busy` with `Retry-After: 1` (`busy_response`), connection closed for new requests; for WebSocket messages `sockets.refuse` answers and the connection stays |
| No room for a request whose client takes 503 for the end of what it sent (`Router::set_unheard`) | no answer: the connection stays open without a thread until the client gives up, 30 s at most |
| Handler throws `Busy` | 503 `busy` |
| Handler throws `AnswerLost`: another server had the write and didn't answer | 504 `connection_lost`, the SDKs don't send it again |
| Database unavailable, a statement took too long, or another failure that may pass | 503 `database_unavailable` |
| Other exception | log `METHOD PATH failed: what` to stderr, 500 `internal_error` |
| More than `kHeldHigh` waits for the clients of a worker (`make_room`) | the ones that hold the most are dropped until `kHeldLow` is left |
| Write memory full (`send_raw`) | connection dropped, log at most once per second |
| Peer does not read (`!writable()`) | connection dropped |
| TLS error | connection dropped |
| Slow or idle peer | `idle` timer closes it (`kRequestTime`, `kIdleTime`, `kDrainTime`, `kUploadQuiet`, `kReadQuiet`, `kCloseTime`) |
| WebSocket that answers no ping | the `idle` timer closes it after `socket_quiet` |
| Client that reads slowly | gets all of its answer: what it takes counts for `kCloseTime` and for the ping |
| Client that lost its network | TCP keep-alive and `TCP_USER_TIMEOUT` (`watch_line`) |
| Refused upload body | read to the bin up to `kMaxDiscard`, so proxies do not break; then close |
| Exchange gives an empty or too large piece | connection erased |
| Game deleted | `sockets.closed` is checked every `kSocketSweep`; its WebSockets close |
| Bad certificate files | `Server` constructor throws (a startup failure) |
| `std::exception` in a worker | logged, that worker ends after its jobs came back |

There is no restart logic inside the module. If the process hangs, the external watchdog in `core` (asking `/api/health`) lets systemd restart it. A non-`std::exception` throw from a handler is not caught by `Router::handle`.

## 6. Security boundaries

What it trusts: nothing from the network by default. The one exception is `X-Ansekai-Client`, believed only when `from_frontend` is true: peer address is local (`127.*`, `::1`, `::ffff:127.*`), the secret is set, and `X-Ansekai-Frontend` equals it by constant-time compare (`CRYPTO_memcmp`). Address alone is not enough because a local proxy forwards its visitors' headers.

What it checks:
- size limits before reading bodies (`kMaxRequestSize`, `kMaxLargeRequestSize` only for POST on `kLargeRequestPaths`);
- request line shape, header shape, no control character but a tab in either, `Content-Length` with `std::from_chars` and at most `kMaxBodySize` (2^48), no `Transfer-Encoding`;
- WebSocket: reserved bits, client masking, known opcodes, control frame size 125 and no fragmenting, message and frame size `kMaxSocketMessage`, no message inside a message, version 13;
- stream bodies never exceed `body_left`;
- connections of one address (`address_limit`, an IPv6 /64 is one address) and of all together (half of `core::descriptors_for_connections`);
- extra headers of an answer: a control character becomes a space.

What it does not check (the callers must): `X-Ansekai-Key` (only used to find the lane, and only when it was checked before), user text in `error_response` codes, UTF-8 of decoded query values, who owns a route (the gate and handlers do that: `site::gate`, auth in the feature modules).

## 7. Performance limits

- Parser cost: `parse_head` scans for the end of the head. `serve` caches `head_scanned` and `request_size` so slow clients do not cost quadratic CPU.
- `Router::find` is a linear scan, and `serve` may call it twice per request. Cost grows with the number of routes.
- `Request::header` is a linear search.
- Per connection memory: `kMaxPending` (2 x 640 KB) normal, `kMaxStreamPending` (16 MB) for streams and file sockets.
- Streams move in pieces of at most `kStreamPiece` (1 MB), with pause/resume at 2 MB / 512 KB. Of a download at most 1 MB waits for its client before the next piece, and the downloads of a worker share 8 MB of that (`limit_writes`).
- One worker blocks all its connections if an `Inline` handler waits.
- A game or address flood is limited by its lane and its group (waiting jobs and threads), the rest of the pool stays for the others.
- Write buffers come from a shared pool of the loop; `make_room` keeps it from running out, and a write that still finds none drops the connection.
- `kEntries` = 256 loop entries per worker.

## 8. How it is tested

- `backend/tests/http_test.cpp`: `parses_a_whole_request`, `reads_the_body`, `waits_for_more_bytes`, `refuses_bad_requests`, `refuses_big_requests`, `reads_connection_close`, `router_finds_handlers_and_errors`, `router_asks_its_guard`, `writes_the_head`. Built by `ansekai_add_test(http_test ...)` in `backend/tests/CMakeLists.txt`.
- Fuzzers: `backend/tests/fuzz/http_request_fuzz.cpp` (`parse_request` and helpers) and `backend/tests/fuzz/websocket_fuzz.cpp` (the `read_frame` loop).
- End to end (real server): `test_http_stress` in `backend/tests/e2e/stress.py` (many clients on kept connections), `backend/tests/e2e/fuzz.py` (hostile HTTP and WebSocket bytes), and files that use WebSockets, streams and files such as `realtime.py`, `storage.py`, `rooms.py`, `network.py`, `sync.py`. In `security.py`: `test_protocol_limits` (one address gets exactly its places), `test_slow_readers` (many clients that read nothing while others are answered), `test_slow_downloads` (a slow reader gets all of a file, one that takes nothing is let go) and `test_quiet_sockets` (pings, and a silent WebSocket closes).
- `backend/tests/realtime_test.cpp` includes HTTP headers (unclear: how much of this module it exercises).
- Not covered by a unit test (unclear): TLS paths, the idle timers, and `serve` itself; these only run in e2e.

## 9. How to add or change

1. **Add a normal route.** In the feature module's `routes.cpp`: `server.router().add("POST", "/api/...", handler, RouteMode::Blocking)`. Use `Blocking` for database or hashing, `Inline` only for memory work. Return `error_response(status, "code")`. Nothing changes in `src/http`.
2. **Allow a bigger body.** Add the prefix to `kLargeRequestPaths` in `request.hpp` and raise the array size. Keep the handler's own smaller check. Remember `kMaxPending` in `server.cpp` derives from `kMaxLargeRequestSize`.
3. **Add a streaming route.** Derive from `Exchange` (`write` for a body, `finish`, `read` if the answer has a `length`) and register with `router.add_stream`. `open` runs on the pool; return a `Response` to refuse. Use `StreamContext` for slow work, let the job hold `Returning(context.jobs)` and return with `loop.post`.
4. **Add a status text.** New `case` in `status_text` (`response.cpp`). Statuses not listed print "Unknown".
5. **Change a limit or timeout.** Constants at the top of `server.cpp`, defaults in `ServerOptions`. Note `main.cpp` passes only address, port, TLS settings, `address_limit` and `socket_quiet`, so pool size, queue and workers use the defaults (unclear: whether config is meant to supply them later).
6. **Change what WebSockets do.** Fill the `Sockets` functions in `main.cpp`. Edit `serve_socket` only to change framing rules.
7. **Add an async path.** Copy the request bytes first, send work to the pool, return with `loop.post`, let the job capture a `Returning`, and check `worker.connections.contains(id)` before touching the connection.
8. **After any change** run `http_test` and the fuzzers, and the e2e stress step.
