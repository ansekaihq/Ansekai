# backend-http — module index

Reading help for `Ansekai/backend/src/http` and `Ansekai/backend/include/ansekai/http`. Turkish version: [../../tr/backend-http/README.md](../../tr/backend-http/README.md). The design of the module is in [ARCHITECTURE.md](../../../backend/src/http/ARCHITECTURE.md).

## What this module is

**Ansekai** is a game backend: one C++ server program that game clients (Godot, Unity, web, native) talk to, plus a web panel for game makers. `backend-http` is the door of that program. It is a small HTTP/1.1 server written from scratch. It speaks plain HTTP, HTTP over TLS, and WebSocket.

It runs on **Tsunagi**, the project's own io_uring network engine (io_uring is a Linux way to do network and disk work with few system calls). It does not use any HTTP library.

Project words you will meet:

- **main**: the central server process. A **node** is another server of the fleet that runs games.
- **game**, **room**, **plugin**, **loop**: a game owns rooms (live sessions), plugins and loops (server code written in Luau, a small scripting language).
- **Kumi**: the visual scripting that compiles to Luau. **Kura**: the object store used for files.
- **worker**: a network thread with its own Tsunagi event loop. It must never wait.
- **thread pool**: `core::ThreadPool`, the threads that do slow work (database, password hashing).
- **handler**: a function `Response(const Request &)` that answers one route.

The module has six small pieces and one big one:

- `request`: bytes in, `Request` object out (a hand written parser with size limits).
- `response`: the `Response` object, its head text, and helpers for common answers.
- `router`: maps "method + path" to a handler, with a gate (first check) and a forward hook.
- `stream`: the `Exchange` interface for bodies and answers too big for memory.
- `websocket`: reads and writes WebSocket frames (RFC 6455).
- `server`: the engine. It accepts connections, keeps one `Connection` per client, decides where each request runs, and sends answers.

## Where it sits

```
 browser panel / Caddy (proxy) / game SDKs / other nodes
              |   plain HTTP port, TLS port, WebSocket
              v
        +-------------+   Router::handle    +-------------------------+
        | backend-http| ------------------> | handlers of the modules |
        +-------------+  (gate, forward)    | auth, games, storage,   |
         |      |   |                       | network, worlds, mcp ...|
         |      |   +-- Sockets functions --+-------------------------+
         |      |        (set by main.cpp)
         |      +-- core::ThreadPool (slow work)
         +-- tsunagi (io_uring), tls::Session, realtime::hub, metrics
```

Who calls it: `src/main.cpp` builds the `Server`, adds routes, and calls `run()`. Every feature module (`auth`, `games`, `players`, `plugins`, `storage`, `network`, `worlds`, `oauth`, `mcp`, `site` and others) includes `request.hpp`/`response.hpp`/`router.hpp` and registers routes with `server.router().add(...)`. `site/alerts.cpp` calls `take_counts`. `webtransport/server.cpp` and `link/server.cpp` also include the HTTP types.

What it calls: Tsunagi (loop, TCP streams, timers), `core::ThreadPool`, the `tls` module (a `tls::Context` and one `tls::Session` per TLS connection), `realtime::hub()` (WebSocket channels), `metrics::request`, OpenSSL (SHA1, base64, constant-time compare), `db::DatabaseError` (caught in the router), and `nlohmann::json` (file-socket answers).

## Files

| File | What it holds | Where to read |
|---|---|---|
| `include/ansekai/http/request.hpp` | `kMaxRequestSize`, `kMaxBodySize`, `kMaxLargeRequestSize`, `kLargeRequestPaths`, `ParseStatus`, `Request`, `ParseResult`, `parse_request`, `parse_head` | [part 1](part-1.md#backendincludeansekaihttprequesthpp--request-type-size-limits-parse-functions) |
| `src/http/request.cpp` | the parser and its private helpers, `Request::header/keep_alive/cookie/query_value`, `size_limit` | [part 1](part-1.md#backendsrchttprequestcpp--the-parser) |
| `include/ansekai/http/response.hpp` | `Response`, `error_response`, `redirect_response`, `busy_response`, `Busy`, `status_text`, `response_head` | [part 1](part-1.md#backendincludeansekaihttpresponsehpp--response-type) |
| `src/http/response.cpp` | the definitions of the above | [part 1](part-1.md#backendsrchttpresponsecpp--implementations) |
| `include/ansekai/http/collect.hpp`, `src/http/collect.cpp` | `Collected`, `collect`: the answer of another server with a limit | [part 1](part-1.md#backendincludeansekaihttpcollecthpp-and-backendsrchttpcollectcpp--the-answer-of-another-server) |
| `include/ansekai/http/range.hpp`, `src/http/range.cpp` | `Range`, `parse_range`: the part of a body a `Range` header asks for | [part 1](part-1.md#backendincludeansekaihttprangehpp-and-backendsrchttprangecpp-a-part-of-a-body) |
| `include/ansekai/http/router.hpp` | `Handler`, `RouteMode`, `Route`, `Router` | [part 1](part-1.md#backendincludeansekaihttprouterhpp--routes) |
| `src/http/router.cpp` | `Router::add`, `add_stream`, `find`, `handle`, `set_gate`, `set_forward`, `gate` | [part 1](part-1.md#backendsrchttproutercpp--router-code) |
| `include/ansekai/http/stream.hpp` | `Exchange`, `StreamContext`, `Returning`, `StreamOpen` | [part 1](part-1.md#backendincludeansekaihttpstreamhpp--streaming-interface) |
| `src/http/stream.cpp` | default `Exchange::write` and `Exchange::read` | [part 1](part-1.md#backendsrchttpstreamcpp--default-behavior) |
| `include/ansekai/http/file_stream.hpp`, `src/http/file_stream.cpp` | `stream_file`: a file of this machine as an answer | [part 1](part-1.md#backendincludeansekaihttpfile_streamhpp-and-backendsrchttpfile_streamcpp-a-file-as-an-answer) |
| `include/ansekai/http/websocket.hpp` | `kMaxSocketMessage`, `Opcode`, `FrameStatus`, `Frame`, `socket_accept_key`, `read_frame`, `make_frame` | [part 1](part-1.md#backendincludeansekaihttpwebsockethpp--websocket-frames) |
| `src/http/websocket.cpp` | frame constants, `byte_at`, `known_opcode`, and the three functions | [part 1](part-1.md#backendsrchttpwebsocketcpp--websocket-code) |
| `include/ansekai/http/server.hpp` | `ServerOptions`, `Sockets`, `peer_address`, `Counts`, `take_counts`, `set_frontend_secret`, `from_frontend`, `visitor`, `Server` | [part 1](part-1.md#backendincludeansekaihttpserverhpp--the-server) |
| `src/http/server.cpp` | the engine: `Connection`, `Worker`, send/respond, streams, WebSockets, file sockets, `serve`, `Server::run`, `Server::work` | [part 1](part-1.md#backendsrchttpservercpp--the-engine) |

All files are described in one document, [part-1.md](part-1.md). It also has a settings table ([constants and limits](part-1.md#settings-constants-and-limits)), a list of [pitfalls](part-1.md#things-that-bite) and [how to change it](part-1.md#how-to-change-it).

Tests: `backend/tests/http_test.cpp` (parser, size limits, router, response head), the fuzzers `backend/tests/fuzz/http_request_fuzz.cpp` and `backend/tests/fuzz/websocket_fuzz.cpp`, and the end-to-end tests (`test_http_stress` in `backend/tests/e2e/stress.py`, `backend/tests/e2e/fuzz.py`, plus the realtime and storage e2e files that use WebSockets and streams).

## Key concepts

- **Everything runs on the worker loop thread.** The pool only computes, then comes back with `loop.post(...)`.
- **`RouteMode`**: `Inline` (network thread, never waits), `Blocking` (pool), `Stream` (opened on the pool, bytes move on the network thread).
- **Views, not copies.** `Request` holds `string_view`s into the input bytes. Copy the bytes before going async.
- **Connection id.** Ids are never reused, so a late pool answer cannot hit a new client.
- **`busy`.** While a request of a connection runs, later pipelined requests wait. This keeps answer order.
- **Gate and forward.** The gate can refuse at once. The forward hook sends blocking requests of games that live on another server to that server.
- **Frontend trust.** `X-Ansekai-Client` is believed only if the peer is local and `X-Ansekai-Frontend` equals the secret (`from_frontend`).
- **Back pressure.** Uploads pause reading above a limit; a client that does not read answers is dropped, and when all clients of a worker together hold too much, the ones that hold the most go (`make_room`).
- **Places.** One address has `address_limit` connections at once, a connection that finds no place closes as it came.
- **Lanes and groups.** `lane_of` puts each address in a line of its own and all lines of a game in one group, which gets half of the pool's threads at most.
- **Silence.** The `idle` timer asks a quiet WebSocket with a ping and closes clients that neither send nor read in time.
- **Limits.** 16 KB for normal requests, 640 KB for listed POST paths, 16 KB per WebSocket message; no chunked bodies, no control characters in a head.

## Reading order for a newcomer

1. This file, then the first two sections of [part 1](part-1.md#what-this-part-is) ("What this part is" and "How it works from start to finish").
2. `request`, `response`, `router` in part 1: the small, pure pieces.
3. `websocket` and `stream`: the two formats the engine needs.
4. The settings table and "Things that bite".
5. `server.cpp` in part 1, in this order: `Connection`, `Worker`, `send_raw`, `respond`, `run_blocking`, `serve`, then streams, then WebSockets, then `Server::work`.
6. [ARCHITECTURE.md](../../../backend/src/http/ARCHITECTURE.md) for diagrams, threads, failures and recipes.
7. Read `backend/tests/http_test.cpp`, it is short and shows how the pieces are used.
