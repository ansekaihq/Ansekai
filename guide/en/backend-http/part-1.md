# backend-http — part 1: the HTTP and WebSocket server (request, response, router, server, stream, websocket)

## What this part is

Ansekai is a game backend. The "main" is the central server process, a "node" is another server of the fleet that runs games, and a "game" has "rooms", "plugins" and "loops" (server code in Luau, a small scripting language). This part is the door of all of that: a small HTTP/1.1 server written from scratch. It speaks plain HTTP, HTTP over TLS, and WebSocket. It runs on **Tsunagi**, the project's own io_uring network engine (io_uring is a Linux way to do network and disk work without many system calls). The code lives in `backend/include/ansekai/http` (headers) and `backend/src/http` (sources), namespace `ansekai::http`.

The part has six small pieces and one big one. `request` reads the bytes of a request into a `Request` object. `response` builds a `Response` and the text of its head. `router` maps "method + path" to a handler function. `stream` defines the `Exchange` interface for bodies or answers that are too big for memory (file upload and download). `websocket` reads and writes WebSocket frames (RFC 6455). `server` is the engine: it accepts connections, keeps one `Connection` record per client, decides where each request runs (network thread or thread pool), and sends answers.

Two kinds of threads matter. A **worker** is a network thread with its own Tsunagi event loop; it must never wait (no database, no password hashing). The **thread pool** (`core::ThreadPool`, called `blocking_` in `Server`) runs slow work. A handler says where it wants to run with `RouteMode`: `Inline` (network thread), `Blocking` (pool), or `Stream` (opened on the pool, then moved in pieces on the network thread). The pool sends the answer back to the network thread with `loop.post(...)`.

## How it works from start to finish

```
main.cpp builds Server(ServerOptions), fills server.router() with routes,
        calls set_gate / set_forward / set_sockets / set_frontend_secret, then run()

run(): starts N worker threads (jthread), each runs work()
work(): own Loop, own listener (plain port, + TLS port if certificate set,
        PortMode::Shared so all workers listen on the same port), two timers

client bytes -> on_recv -> (TLS feed) -> connection.pending
   -> serve(worker,id)
        parse_head -> Stream route?  -> open_stream  -> pump_stream / pull_answer
        parse_request (size limits)
        GET /api/socket/file + Upgrade -> file socket mode -> serve_file_socket
        GET /api/socket + Upgrade      -> open_socket -> finish_socket -> serve_socket
        Blocking route -> run_blocking -> pool: router.handle -> loop.post -> respond
        Inline route   -> router.handle right here -> respond
```

Step by step for an ordinary request:

1. The listener accepts a socket and takes a place for its address (`core::Places`); without one the socket closes as it came. `Connection` is stored in `worker.connections` under a new `id` (ids are never reused, so a late answer from the pool cannot reach a new client). If the port is the TLS one, a `tls::Session` is attached.
2. Bytes arrive in `on_recv`. With TLS they pass through `tls->feed`, which also produces handshake bytes that are sent back. The bytes are appended to `connection.pending`. If too many bytes pile up, the connection is dropped.
3. `serve` looks at `pending`. It parses the head (`parse_head`) and then the whole request (`parse_request`). If the request is not whole yet it waits for more bytes.
4. The router finds the route. `Inline` handlers run now. `Blocking` ones go to the pool in a "lane" (see `lane_of`). While a blocking request runs, `connection.busy` is true and later pipelined requests wait, so answers keep the order of requests.
5. `Router::handle` first asks the gate (a function that can refuse the request at once), then for blocking routes asks the forward function (main sends requests of games that live on other servers there), then runs the handler. Exceptions become 503/500 answers.
6. `respond` writes the head and body (through TLS if needed). If the client did not want keep-alive, the connection shuts down after the write (`finish_connection`).

Bad requests answer 431 (too large), 501 (unsupported, for example chunked bodies) or 400 and close.

## Files

### `backend/include/ansekai/http/request.hpp` — request type, size limits, parse functions

The header of the request side. Everything in a `Request` is a `string_view` into the bytes that were parsed, so those bytes must stay alive as long as the `Request` is used.

#### `kMaxRequestSize`
Constant, 16 KB. The biggest request (head + body) accepted on normal routes, and also the biggest head on any route. Bigger gives `ParseStatus::TooLarge`. Used in `request.cpp` (`parse_head`, `size_limit`).

#### `kMaxLargeRequestSize`
Constant, 640 KB. The limit for POSTs to the paths in `kLargeRequestPaths`. The comment says 64 KB of code and 512 KB of Kumi graph (Kumi is the visual scripting that compiles to Luau) fit. Also used by `server.cpp` to compute `kMaxPending`.

#### `kLargeRequestPaths`
`std::array<std::string_view, 14>` of path prefixes that may carry big bodies: `/api/game/plugins`, `/api/game/loops`, `/api/game/rooms`, `/api/game/mail` (templates and their pictures), `/api/game/content`, `/api/admin/content`, `/api/admin/docs`, `/api/account/avatar` (its route itself takes at most 256 KB), `/mcp`, `/api/network/rooms`, `/api/network/data` and `/api/network/mail` (the calls between servers, when they go over HTTP; the last one is a mail with its pictures on its way to the main), `/api/network/usage` (what the accounts of a server use), `/api/admin/jams/logo` (at most 400 KB). A prefix match is used, so `/api/game/plugins/anything` also gets the big limit. Only POST requests count.

#### `kMaxBodySize`
2^48 bytes. No body is this big, also none of a streaming route. A `Content-Length` above it is refused before anybody calculates with it, so a sum of sizes never runs over.

#### `enum class ParseStatus`
Result of parsing: `Done` (a whole request is ready), `Incomplete` (needs more bytes), `Invalid` (not HTTP), `TooLarge` (above the limit), `Unsupported` (valid HTTP this server does not speak, like `Transfer-Encoding: chunked`).

#### `struct Request`
Fields: `method`, `path` (without the query), `query`, `body`, `headers` (vector of name/value pairs, in order), `secure` (came through TLS; the server sets it after parsing), `peer` (address of the client; set by the server after parsing, already passed through `visitor`). Methods:
- `header(name)` returns a header value, name compare is case-insensitive, empty view if missing.
- `keep_alive()` true unless `Connection: close`. (It does not look at the HTTP version; HTTP/1.0 is treated like 1.1.)
- `cookie(name)` returns one value from the `Cookie` header.
- `query_value(name)` returns a decoded query value as `std::string`.

#### `struct ParseResult`
`status` and `consumed`: how many bytes of the input belong to this request (0 unless Done).

#### `parse_request`
Reads the first request in a byte view. Returns `ParseResult`.

#### `parse_head`
Reads only the request line and headers; `body_size` gets the `Content-Length`. For streaming routes, whose body has no size limit. `consumed` is the head length.

### `backend/src/http/request.cpp` — the parser

Plain hand parser, no library. Private helpers sit in an anonymous namespace.

#### `kLineEnd`, `kHeaderEnd`
`"\r\n"` and `"\r\n\r\n"`. The end of a line and the end of the head.

#### `equals_ignore_case` (private)
Compares two views ignoring ASCII case with `std::tolower`. Used by `header` and `keep_alive`.

#### `trim` (private)
Cuts spaces and tabs from both ends of a view. Used for header values and cookie pairs.

#### `hex_value` (private)
One hex digit to 0-15, or -1 when it is not a hex digit.

#### `percent_decode` (private)
Decodes `%41` style escapes and turns `+` into a space. Bad escapes stay as they are. Example: `a%20b+c` becomes `a b c`. Edge case: an escape is only decoded when two characters follow the `%` (the check is `index + 2 < text.size()`), so a lone `%` or `%4` at the very end stays as text, and a `%` followed by a non-hex digit also stays. Decoded bytes are not checked to be valid UTF-8.

#### `plain_line` (private)
True when a line has no control character but a tab. A bare CR or LF, a NUL or any other one inside a line makes the request `Invalid` (400): two programs that read the same bytes must see the same lines.

#### `parse_request_line` (private)
Reads `GET /path?query HTTP/1.1`. Uses the first and last space. Fails if there are fewer than two spaces, the line isn't a `plain_line`, the method is empty, the target does not start with `/`, or the version does not start with `HTTP/1.`. Splits the target at the first `?` into `path` and `query`. Side effect: fills `method`, `path`, `query` of the request.

#### `parse_headers` (private)
Splits lines at `\r\n`, each at the first `:`. A line with no colon, an empty name or a control character (`plain_line`) makes the parse fail. Values are trimmed. Header names are not validated further.

#### `Request::header`, `Request::keep_alive`
See above. Linear search through the vector; fine for few headers.

#### `Request::cookie`
Walks `Cookie: a=1; b=2`, trims each pair, compares the name exactly (case-sensitive), returns the raw value (no decoding).

#### `Request::query_value`
Walks `a=1&b=2`, exact name compare, returns the percent-decoded value. A key without `=` is never found. Returns empty string when missing (so "missing" and "empty" look the same).

#### `size_limit` (private)
Looks at the first bytes of the data: if it starts with `POST ` and the path starts with one prefix of `kLargeRequestPaths`, returns `kMaxLargeRequestSize`, else `kMaxRequestSize`. Note it looks at the raw data after `POST `, which starts with the path.

#### `parse_head` (definition)
1. Looks for `\r\n\r\n`. If missing: `TooLarge` if more than 16 KB has arrived, else `Incomplete`.
2. If the head itself is above 16 KB: `TooLarge`.
3. Resets `request`, parses the request line and headers (`Invalid` on failure).
4. Any `Transfer-Encoding` header gives `Unsupported`.
5. `Content-Length` is parsed with `std::from_chars`; garbage or trailing characters give `Invalid`, a number above `kMaxBodySize` gives `TooLarge`.
Note the comment: the server parses the head again for each piece of a slow body, so this must stay cheap.

#### `parse_request` (definition)
Calls `parse_head`, then checks `body_size` against the limit (minus the head size, using `std::min` to avoid underflow), then checks the whole body has arrived (`Incomplete` otherwise), then sets `request.body` and returns `consumed = head + body`. Called by `serve`, `run_blocking`, `open_socket`.

### `backend/include/ansekai/http/response.hpp` — response type

#### `struct Response`
`status` (default 200), `content_type` (default `application/json`), `body`, `headers` (extra name/value pairs), `length` (optional; only a streaming route sets it, and then the body comes in pieces after the head and `Content-Length` uses this number), `unheard` (the client had better hear nothing than this answer: the server sends nothing and leaves the connection open).

#### `error_response`
Makes a JSON `{"error":"<code>"}` with the status. `code` is for programs and has no spaces. The code is placed in the string with no escaping, so never pass text with quotes.

#### `redirect_response`
Status 302 with a `Location` header (empty body, default content type). Used by the Google login routes in `auth/routes.cpp`, by `oauth/oauth.cpp` (the consent page redirects) and by `network/homes.cpp` (sending a request to the home server of a game).

#### `busy_response`
503 `busy` with `Retry-After: 1`. Meaning: the server has no room now, the request did not run, the client may send it again.

#### `struct Busy`
An exception (`std::runtime_error`). Thrown by work that finds no room, for example `auth/crypto.cpp` when no slot is free for a password hash, and `data/leases.cpp` when the data of players is in use for long. `Router::handle` catches it and answers `busy_response`.

#### `status_text`
Reason phrase of a status. Known: 200, 201, 302, 400, 401, 404, 405, 409, 431, 500, 501, 503. Anything else gives `"Unknown"` (so 403, 429 etc. would be sent as "Unknown", which clients accept but looks odd).

#### `response_head`
Builds `HTTP/1.1 <status> <text>`, `Content-Length` (`length` if set, else body size), `Connection: keep-alive|close`, `Content-Type`, then the extra headers, then an empty line. A control character in the type of the body or in the name or value of an extra header becomes a space, so a value that came from a request (like an address to go on to) or from another server can't start another header.

### `backend/src/http/response.cpp` — implementations

Holds the definitions of `status_text`, `error_response`, `redirect_response`, `busy_response`, `response_head`, as described above. `busy_response` has a comment: a launch where hundreds of players start at once waits one second instead of seeing an error.

### `backend/include/ansekai/http/collect.hpp` and `backend/src/http/collect.cpp` — the answer of another server

`Collected` holds the body of an answer that curl reads and its `limit`, 32 MiB. `collect` is the write callback for `CURLOPT_WRITEFUNCTION` with a `Collected` as `CURLOPT_WRITEDATA`: it appends the bytes, and past the limit it takes none, which ends the transfer (`curl_easy_perform` fails). The calls between members use it (`network/homes.cpp`, `network/network.cpp`, `rooms/network.cpp`). Tested in `tests/members_test.cpp`.

### `backend/include/ansekai/http/range.hpp` and `backend/src/http/range.cpp`: a part of a body

`struct Range` has `offset` and `length`, the part of a body that a `Range` header asked for. `parse_range(header, size, invalid)` reads the header for a body of `size` bytes. It takes one range only: `bytes=0-99`, `bytes=100-` or the last bytes with `bytes=-10`. An empty result with `invalid` false means the whole body, also for a header this server doesn't understand or one with several ranges. `invalid` is true when nothing of the body lies in the range, the caller answers 416 then. Callers: the downloads of Storage (`storage/routes.cpp`) and the videos of the landing (`site/hero.cpp`).

### `backend/include/ansekai/http/router.hpp` — routes

#### `using Handler`
`std::function<Response(const Request &)>`.

#### `enum class RouteMode`
- `Inline`: runs on the network thread, must never wait for anything.
- `Blocking`: runs on the thread pool; can use the database or hash a password.
- `Stream`: opens on the pool, then body and answer move in pieces on the network thread.

#### `struct Route`
`method`, `path`, `handler`, `mode`, `open` (a `StreamOpen`, only for stream routes).

#### `class Router`
Routes are added before the server starts and only read after it (no locking, so never add a route while serving). Matching is exact on method and path: no wildcards, no path parameters. Methods:
- `add(method, path, handler, mode = Inline)`
- `add_stream(method, path, open)`
- `find(request)` returns `const Route *` or null
- `handle(request)` runs the whole pipeline and always returns a `Response`; the one to a `HEAD` request has no body
- `set_gate(fn)`, `gate(request)`: first check; an engaged optional is the answer. It must not block (it also runs on the network thread for inline routes).
- `routes()`: every route that was added, the start of the server compares those of the admin side with a table.
- `set_guard(fn)`, `guard(request)`: looks at a request before the handler of a blocking or streaming route, on the thread pool, of a streaming one it sees only the head. `Guarded::stop` is an answer in place of the handler, `Guarded::answered` hears what the handler answered. `main.cpp` sets `site::critical::guard`.
- `set_unheard(fn)`, `unheard(request)`: requests whose client takes "no room now" for the end of what it sent. `handle` marks a 503 to one of them as `unheard`. `rooms/network.cpp` sets it for the trips of servers of 1.18.
- `set_forward(fn)`: for blocking routes only; if it returns a response, the handler is skipped. `main.cpp` sets it so requests of games that live on another server are sent there.

### `backend/src/http/router.cpp` — router code

#### `Router::add`
Pushes a route with the given mode.

#### `Router::add_stream`
Pushes a route with `RouteMode::Stream`, an empty handler, and the `open` function. Stream routes in the code: `POST /api/storage/upload` and `GET /api/storage/file` (in `storage/routes.cpp`), `GET /api/network/release/package` (in `network/releases.cpp`) and `POST /api/worlds/upload` (in `worlds/routes.cpp`).

#### `Router::find`
Linear scan, first match wins. Cost grows with the number of routes (one scan per request, and in `serve` it may run twice).

#### `Router::handle`
Calls the private `answer`, which does the work, and takes the body out of the answer to a `HEAD`: only the head may go out for this method, a proxy would take the bytes of a body for the start of the next answer. Order in `answer`: gate; find route; then the private `run`: (if blocking) guard, (if blocking and forward is set) forward, handler, and what the guard wanted to hear. A guard that throws lets nothing through; what it does after the answer can't change it any more. A gate that throws is caught too: 503 `database_unavailable` for a failure of the database that may pass (`passes()`), else a line "failed at the gate" and 500 `internal_error`. Exceptions of the rest: `Busy` becomes 503 busy; `AnswerLost` becomes 504 `connection_lost`; `db::DatabaseError` with `passes()` becomes 503 `database_unavailable`, logged too unless the database is away; other `DatabaseError` and any `std::exception` log `METHOD PATH failed: what` to stderr and give 500 `internal_error`. No route: if some route has the same path with another method, 405 `method_not_allowed`; else 404 `not_found`. Note: a Stream route has an empty handler, so `handle` must never be called for one; `serve` sends those to `open_stream` before (calling an empty `std::function` would throw `bad_function_call`, which becomes a 500). Also note a non-`std::exception` throw is not caught.

#### `Router::set_gate`, `Router::set_forward`, `Router::gate`
Setters and the gate query. `gate` returns `nullopt` when no gate is set.

### `backend/include/ansekai/http/stream.hpp` — streaming interface

For bodies or answers that do not fit in memory (file upload to the object store, file download).

#### `class Exchange`
One streaming request. The server calls it on the loop thread, one call at a time.
- `write(bytes, done)`: take a piece of the body; `done(false)` stops the reading and `finish()` then gives the answer. The default implementation (in `stream.cpp`) just calls `done(true)`, so a route that takes no body throws it away.
- `finish(answer)`: pure virtual. The body is over, give the answer. If the `Response` has a `length`, then `read()` provides its body.
- `read(piece)`: give the next piece of the answer; an empty piece means failure and the connection closes. Default calls `piece({})`.

#### `struct StreamContext`
References to the `tsunagi::Loop` and the `core::ThreadPool`, so an exchange can send work to the pool and come back with a post to the loop. `jobs` counts the pool jobs of the thread of that loop that didn't come back yet, null where nobody waits for them (WebTransport).

#### `class Returning`
Held by a pool job that comes back to the loop with a post: `Returning(jobs)` raises the counter when it is made or copied and lowers it when it is destroyed, whether the job ran, threw or never started. The thread of the loop waits until the counter is zero before it ends, so none of these jobs finds its loop gone. The jobs of `server.cpp` hold one (`returning_to`), and so do the ones of exchanges: the commit of an upload (`storage/routes.cpp`), the pieces of a release (`network/releases.cpp`) and the build of a world (`worlds/routes.cpp`). Without a counter it does nothing.

#### `using StreamOpen`
`std::function<std::expected<std::shared_ptr<Exchange>, Response>(const Request &, uint64_t body_size, StreamContext)>`. Runs on the pool with the head only. Returning a `Response` (the unexpected side) means "no" and none of the body is read by the route.

### `backend/src/http/stream.cpp` — default behavior

### `backend/include/ansekai/http/file_stream.hpp` and `backend/src/http/file_stream.cpp`: a file as an answer

`stream_file(context, path, content_type, held)` gives an `Exchange` that answers with a file of this machine, read in pieces of 256 KiB (`kPieceBytes`) on the thread pool while the loop sends them. Empty when there is no plain file it can open, the route says 404 then. The path is one the caller made: check a name of a request before it gets here. `held` stays until the answer is over, like a place of a limit (`core::Places`). Used by the packages of releases and by the locked copies.

#### `Exchange::write`
Default: `done(true)`. Throws the piece away.

#### `Exchange::read`
Default: `piece({})`. Signals failure; a route without a long answer never reaches it.

### `backend/include/ansekai/http/websocket.hpp` — WebSocket frames

#### `kMaxSocketMessage`
16 KB. Largest message of a client, and (see `read_frame`) also the largest single frame payload.

#### `enum class Opcode`
`Continuation=0, Text=1, Binary=2, Close=8, Ping=9, Pong=10`.

#### `enum class FrameStatus`
`Done`, `Incomplete`, `Invalid` (breaks rules or too big; the connection has to go).

#### `struct Frame`
`opcode`, `last` (FIN bit), `payload` (already unmasked), `consumed` (bytes used in the input).

#### `socket_accept_key`, `read_frame`, `make_frame`
Declared here; explained below.

### `backend/src/http/websocket.cpp` — WebSocket code

Uses OpenSSL for SHA1 and base64.

#### Constants
`kSocketGuid` (the fixed RFC 6455 GUID), `kMaskSize` 4, `kMaxControl` 125 (largest control frame payload), `kLastBit` 0x80, `kReservedBits` 0x70, `kOpcodeBits` 0x0f, `kMaskBit` 0x80, `kSizeBits` 0x7f, `kSize16` 126, `kSize64` 127.

#### `byte_at` (private)
Reads one byte as `uint8_t`.

#### `known_opcode` (private)
True for 0, 1, 2, 8, 9, 10.

#### `socket_accept_key`
Takes the client's `Sec-WebSocket-Key`, appends the GUID, SHA1, then base64 (`EVP_EncodeBlock`). Returns the text for the `Sec-WebSocket-Accept` header. Example: it is how the server proves it understood the upgrade.

#### `read_frame`
Reads one frame from the start of `data`. Needs at least 2 bytes. Rejects (Invalid): reserved bits set, client frame not masked (the comment: a client must mask every frame, or a proxy on the way could be fooled), unknown opcode. Reads the length (7 bits, or 16 bits when 126, or 64 bits when 127). Invalid also when size is above `kMaxSocketMessage`, or a control frame has size above 125 or is fragmented. Incomplete until header + 4 mask bytes + payload are all there. Then copies and unmasks the payload (XOR with `mask[i % 4]`). Edge: the size check happens before waiting for the payload, so a huge claimed length is refused early and memory is never reserved for it. Note it does not check that continuation frames make sense; the server does (`serve_socket`).

#### `make_frame`
Builds a server-to-client frame: FIN set, no mask. Length under 126 uses 1 byte, up to 65535 uses 126 + 2 bytes, else 127 + 8 bytes. Appends the payload. Used by `send_socket` and `close_socket`.

### `backend/include/ansekai/http/server.hpp` — the server

#### `struct ServerOptions`
See the settings table. `address`/`port` for plain HTTP, `tls_*` for the TLS port, `workers`, `blocking_threads`, `blocking_queue`, `socket_quiet` (a WebSocket that answers no ping this long is gone) and `address_limit` (connections one address has at once; those of this machine aren't counted, Caddy brings everyone).

#### `struct Sockets`
What serves WebSocket clients. Every function runs on the thread pool unless said otherwise:
- `accept(request, game_id)`: answers an upgrade. Status 0 with `game_id` filled means yes; anything else is the refusal sent back as HTTP.
- `message(game_id, ip, channel, message, binary)`: runs a message and returns what to send back (empty means nothing). A binary message belongs to a room; an answer starting with a byte >= 0x80 is sent back binary too.
- `closed(game_id)` (optional): should the sockets of this game close now, for example after the game was deleted. Workers check every few seconds.
- `file(head, peer, secure, context, body_size)` (optional): the file socket at `/api/socket/file`. Its first message is the head, then bytes follow like an HTTP body. `body_size` is set to the upload size; a response means no.
- `accept_quick(request, game_id)` (optional): an upgrade that needs no thread (for example a room ticket checked in memory). Runs on the network thread; empty optional sends it to the pool.
- `quick(game_id, message, binary)` (optional): a message that needs no thread (room input). Runs on the network thread and must never wait. Empty optional means send to the pool; an engaged empty string means nothing goes back.
- `refuse(game_id, message, binary)` (optional): the answer when the pool had no room: busy for a call, nothing for an input, a pong or an ack. The connection stays.
- `game_of(key)` (optional): the game of a key that was checked lately, empty for any other. It runs on the network thread and picks the lane of a request (`lane_of`). `main.cpp` gives `players::game_of_key`.
- `counts_for(game_id)` (optional): the game a socket counts for. A socket of a room has the room and its player as its `game_id`, its messages stand in line as the game of the room. `main.cpp` gives `rooms::game_of_socket`; without it a socket counts for its own `game_id`.

#### `peer_address`
Address text of the other side of a socket fd, empty if unknown.

#### `struct Counts`, `take_counts`
`requests`, `failed` (5xx), `slow` (over one second) of requests that ran on the pool since the last call. `take_counts` resets them (atomic exchange). Called by `site/alerts.cpp` for the alerts.

#### `set_frontend_secret`, `from_frontend`, `visitor`
See the code section below.

#### `class Server`
`Server(options)`, `router()`, `set_sockets(sockets)`, `run()`. Private: `work()`, `options_`, `router_`, `sockets_`, `places_` (the connections of all workers), `blocking_`, `tls_`. Router and sockets must be ready before `run()`.

### `backend/src/http/server.cpp` — the engine

The longest file. Almost all of it is private functions in an anonymous namespace that take a `Worker &` and a connection `id`. Rule to remember: **everything here runs on the worker's own loop thread**. The pool only computes, then calls `worker.loop.post(...)` to come back. After any call that may drop the connection, the code checks `worker.connections.contains(id)` before touching it again.

#### Constants
See the table below. In short: `kEntries` (loop queue size), `kMaxWorkers`, `kMaxPending`, the stream pacing constants (`kStreamPiece`, `kStreamPause`, `kStreamResume`, `kStreamHighWater`, `kStreamLeast`, `kHeldByFiles`, `kMaxStreamPending`), `kMaxDiscard`, `kSlowRequest`, socket paths, and the timeouts `kSocketSweep`, `kIdleSweep`, `kRequestTime`, `kIdleTime`, `kDrainTime`, `kUploadQuiet`, `kReadQuiet`, `kCloseTime`. `kHeldHigh`, `kHeldLow` and `kHeldLook` hold the memory of the writes (`make_room`), `kJobsOfLane` and `kSharesOfQueue` the shares of the pool.

#### `counted_requests`, `counted_failed`, `counted_slow`
Atomic counters for alerts. Only blocking requests on the pool update them. Read and reset by `take_counts`.

#### `struct Connection`
One client. Key fields:
- `stream` (the Tsunagi TCP stream), `peer` (address), `tls` (null on the plain port).
- `pending`: bytes that wait for the rest of a request.
- `closing`: last response is going out, further bytes mean nothing.
- `busy`: something runs for this connection (blocking request, upgrade check, socket message); keeps answers in order.
- `game_id`, `counts_for` (the game whose share of the threads its messages take), `message`, `binary`, `channel`: WebSocket state. `message` holds frames of a message not whole yet. `channel` (from `realtime::hub()`) is non-null only for a WebSocket; `serve` uses it to know the mode.
- `exchange`, `body_left`, `answer_left`, `feeding`, `answering`, `stream_keep_alive`: streaming state.
- `draining`: a refused body is being thrown away, then close.
- `unheard`: its request gets no answer, see `leave_unheard`.
- `file_socket`, `file_head`, `file_skip`, `file_answered`, `file_in`: file-socket state.
- time points `opened`, `heard`, `waiting_since`, `changed` (it started to drain, to close or to be a file socket), `moved` (the client last took some of what waits for it, or nothing waited), `took` (it last took some, which says it is there like anything it sends) and `pinged`, used by the idle sweep; `left` is what waited at its last look.
- `place`: the place of the connection among those of its address, it goes back with the object.
- `head_scanned`, `request_size`: caches so slow clients do not cost CPU (see `serve`).
- `spoke`: a first request came; before it, the time limit counts from opening.

#### `struct Worker`
Everything of a network thread: the `Loop`, router, pool, sockets (references), the `connections` map, `next_id`, `quiet_until` (so the "memory full" log line appears at most once per second), `sent` (bytes that went out since the last `make_room`) and `jobs`, a shared counter of the pool jobs that will come back to this worker.

#### `returning_to(worker)`
An `http::Returning` of `worker.jobs`. Every pool job this file submits captures one, they all point at their worker: a worker that ends waits for all of them.

#### `drop`
Erases a connection and logs a reason when a request was in flight and unanswered (not closing, not draining, not already answering), or when `always` is true and the one-second quiet time passed. Erasing the `Connection` closes the socket. Called everywhere a connection must go. Edge: a client only sees the close, so the log is the only place the reason shows.

#### `limit_writes`
How much of a file waits for its client before the next piece is read. The files on their way out of a worker share `kHeldByFiles` (8 MB): the limit of each is that divided by the number of connections with an exchange, between `kStreamLeast` (32 KB) and `kStreamHighWater` (1 MB), and the next piece comes once a quarter of it is left. It is set for all of them when one opens and asked between two pieces, so a file can hold one piece more. Many slow downloads at once keep less of the shared memory that way. Called by `open_stream` and `open_file`.

#### `make_room`
The writes of a worker share one memory. This adds up what waits for every client (`stream.pending_bytes()`); above `kHeldHigh` (32 MB) it drops the clients that hold the most, one after the other, until `kHeldLow` (16 MB) is left. So clients that read too slowly go before the memory is full, and not whoever happens to write next. Called by `send_raw` after every `kHeldLook` (4 MB) sent and by the idle sweep.

#### `send_raw`
Allocates a write buffer from the loop (a shared pool of write memory), copies the bytes, and queues the write. If the memory is full the connection is dropped and false is returned. It skips empty views because Tsunagi uses memcpy. After enough bytes it calls `make_room`, which may drop any connection, this one too. Returns false = this connection is gone.

#### `finish_connection`
The end of a connection whose last bytes are queued: sets `closing` and `changed`, then `shutdown`, whose callback erases the connection. The idle sweep closes it when the client takes nothing of them for `kCloseTime`; one that reads slowly gets all of its answer. Called by `respond`, `end_stream` and `close_socket`.

#### `send_bytes`
Plain: `send_raw`. With TLS: `tls->write(bytes)` then sends `tls->output()`. False when TLS fails (drop) or raw send fails.

#### `pace`
Back-pressure for uploads. If the connection is streaming (exchange, file socket, body left, or draining) and waiting bytes (`pending` + `file_in`) exceed `kStreamPause`, it pauses reading, so TCP slows the peer. When waiting falls below `kStreamResume` (or nothing streams) it resumes. Called after bytes arrive and after exchange calls.

#### `respond`
Sends a full response and closes if not keep-alive. First checks `stream.writable()`: a client that sends request after request but reads no answers would fill the shared write memory, so it is dropped. With TLS the head and body are written to the session, `close_notify` is queued when closing, and output is sent. Then for no keep-alive: `finish_connection`. Called by almost everything.

#### `lane_of`
Chooses where a job of the pool stands in line, a `core::Lane`. The address is `limits::source_of(visitor)`. When the game is known, the lane is `game:<id>|<address>` in the group `game:<id>`: each address of a game waits behind itself, and all of them share the part of the queue and of the threads that one game has. Else the lane and the group are both `visitor:<address>`.
A game is known from `connection.counts_for` of an open WebSocket (a socket of a room counts for the game of the room), or from a key that `sockets.game_of` knows, that is one that was checked here lately: a key nobody checked counts as no key, so made-up keys give no lanes. The overload for a request takes the key from `X-Ansekai-Key` or from `key` in the query and the visitor from `visitor`. Used by `run_blocking`, `open_stream`, `open_socket`, `run_socket_message` and `open_file`.

#### `run_blocking`
Marks the connection `busy`, copies the request bytes (pending changes while the job runs), and submits a job to the pool in the lane. The job re-parses the request, sets `secure` and `peer` (through `visitor`), runs `router.handle`, then updates counters and the metrics (`metrics::request`), logs "slow request" when it took over a second (saying how long it waited for a thread and how long it ran), and posts back. On the loop it clears `busy`, calls `respond`, and `serve` again if keep-alive (more pipelined requests may wait). If the client left meanwhile, nothing happens. If the pool refuses (`submit` false) the client gets `busy_response` and the connection closes, or `leave_unheard` when `router.unheard` says so.

#### `leave_unheard(worker, id)`
A request that gets no answer. Its connection stays `busy` and open without a thread: its client gives up by itself after its own time, and a proxy in between answers nothing in place of this server, as it would if the connection closed. The idle sweep closes it after `kUnheardTime` (30 s). A request to such a route that is too long for HTTP goes the same way, once its body is read.

#### `end_stream`
Finishes a streaming exchange: resets exchange state and the write limit of a file, `pace`, then closes (with TLS close_notify, `finish_connection`) or goes on to `serve` the next request.

#### `drain_body`
For a refused body: throws away up to `body_left` pending bytes; when all is read, ends with `end_stream(..., false)` (close). Reason: proxies break when a connection closes under a body they still send.

#### `pull_answer`
Sends the answer of an exchange in pieces. Does nothing unless `answering` and not `feeding`. When `answer_left` is 0, `end_stream`. If the stream is not writable, returns and waits for the `on_drain` callback. Otherwise asks `exchange->read`; an empty piece or one bigger than what is left erases the connection (the length is already in the head, so a short answer can only end with the connection). Else sends the piece and schedules the next pull with `loop.next_tick` so the stack does not grow.

#### `send_answer`
Gives the final `Response` of an exchange. No `length`: a normal `respond`, then `serve` if keep-alive. With `length`: sends the head, sets `answer_left`, `answering`, and starts `pull_answer`. Keep-alive is only kept if the body was read fully (`body_left == 0`).

#### `pump_stream`
Feeds the exchange. If body bytes remain and some are pending, takes up to `kStreamPiece` and calls `exchange->write`. In its callback: if `more` is false and body bytes are still left (`body_left > 0`) and the rest is at most `kMaxDiscard`, it calls `finish` at once, sends that answer (closing), and drains the rest of the body so the client hears the answer; if the rest is bigger (or already zero), the connection closes after the answer (`stream_keep_alive = false`, pending cleared). Otherwise it pumps again. When the body is complete it calls `exchange->finish` and then `send_answer`.

#### `open_stream`
For a Stream route. Marks busy, sets `body_left`, and submits to the pool: re-parses the head, runs the gate (a refusal becomes the unexpected side), then `route.open(...)` inside try/catch (an exception logs and gives 500). Back on the loop: if refused and the body is small enough, sends the refusal and drains the body (`draining`, `changed` set for the timer). If refused and there is no body left, responds and continues with `serve` (keep-alive is kept only when the client asked for it and the body was fully read). If refused and the body is bigger than `kMaxDiscard`, the answer is sent and the connection closes. If accepted, stores the exchange, sets write limits (`limit_writes`), registers `on_drain` to `pull_answer`, and calls `pump_stream`. If the pool is full: busy response and close. Note: the route reference is captured by the pool job; routes never change after start, so it stays valid.

#### `send_socket`
Sends one WebSocket frame. A peer that does not read (`!writable()`) is erased. Used for every server-to-client message.

#### `wants_socket`
True for `GET /api/socket` with a `Sec-WebSocket-Key` header.

#### `finish_socket`
Called when the upgrade decision is made (on the loop). Clears `busy`. A refusal (`refused.status != 0`) is sent as HTTP and closes. A yes sets the `peer` (visitor), `game_id`, `counts_for`, and subscribes a `realtime::hub().channel(game_id, ...)` whose callback posts messages to the loop and sends them as frames. Then sends the `101 Switching Protocols` reply with `Sec-WebSocket-Accept`. `later` true means frames are read on the next loop turn (the caller still has to remove the upgrade bytes from `pending`).

#### `open_socket`
Starts a WebSocket. First tries `sockets.accept_quick` on the network thread (only if the version header is `13`); if it decides, calls `finish_socket` with `later = true`. Otherwise submits to the pool, which runs `sockets.accept` (version not `13` gives 400 `bad_request`, an exception is logged and gives 503 `database_unavailable`) and posts `finish_socket`. Pool full: busy and close.

#### `run_socket_message`
Runs a full message on the pool (`sockets.message`), `busy` true meanwhile so a client's messages run one at a time. The answer is posted back; sent as binary if its first byte is >= 0x80, else text. A message that throws is logged and loses only its answer, the next one has its turn. If the pool is full, it logs once per second and uses `sockets.refuse` to send a busy/empty answer; the connection stays (earlier versions dropped hundreds of players at once).

#### `close_socket`
Sends a Close frame, then `finish_connection`.

#### `wants_file_socket`
True for `GET /api/socket/file` with a key.

#### `file_answer`
The end of a file socket exchange. Sends one text message: JSON `{"status", "headers", "body"}` (and `"length"` for downloads). Only the headers `ETag` and `Content-Range` and `Content-Type` are copied. The body is parsed as JSON; if it is not JSON it becomes null. With no long body it closes (or, if the client still sends bytes, marks `file_answered` and `file_skip` so the rest is read to the bin first). With a long body it sets `answering` and starts `serve_file_socket`.

#### `pull_file`
Like `pull_answer` but for a file socket: each piece goes in a binary frame. At the end: `close_socket`.

#### `pump_file`
Like `pump_stream` for file sockets: gives `file_in` bytes to the exchange in pieces, then `finish`. When the exchange refuses more bytes (`more` false) it sets `file_skip` and the answer says why. After a piece it continues serving frames that waited behind the paused reading.

#### `open_file`
Gets the head (text of the first message), takes the key out of its JSON for the lane, runs `sockets.file(...)` on the pool, then on the loop stores the exchange and `body_left`, sets limits and `on_drain`, and calls `serve_file_socket`. On refusal it answers with `file_answer`. Pool full: busy answer.

#### `serve_file_socket`
Reads frames. Rules: Close closes; Ping answers Pong; the first message must be one text message up to `kMaxSocketMessage` (fragments allowed) and starts `open_file`; after that only binary messages, never more than `body_left` in total (else the connection is erased). Binary bytes go in `file_in` unless skipping. At the end it erases consumed pending, `pace`s, and pumps or pulls.

#### `serve_socket`
Normal WebSocket loop. Stops while `busy`. Close/Ping/Pong handling. Data frames: a new message cannot start inside another (`first != message.empty()` means broken, erase) and the message cannot exceed `kMaxSocketMessage`. When the last frame arrives: `sockets.quick` first (on this thread); if it returns a value, the message is done (and a non-empty answer is sent); otherwise `run_socket_message` sends it to the pool.

#### `serve`
The main router of a connection's bytes. If it is a WebSocket (`channel`) it goes to `serve_socket`; a file socket goes to `serve_file_socket`. Otherwise it loops over complete requests in `pending` while not `busy`:
- Optimization 1: `request_size` remembers the size of a request whose head was read, so a slow body does not re-parse for each piece.
- Optimization 2: `head_scanned` remembers how far it searched for `\r\n\r\n`, so a head arriving byte by byte does not cost quadratic CPU.
- Stream route: `open_stream` and stop the loop.
- Parse errors: 431 for too large, 501 for unsupported, else 400 (all three carry the same JSON code `bad_request`), and close (the rest of the bytes cannot be trusted).
- File socket upgrade (if `sockets.file` is set): version must be `13`, then sends 101 and switches mode.
- WebSocket upgrade (if `sockets.accept` is set): `open_socket`.
- Blocking route: `run_blocking`.
- Else inline: `router.handle`, metrics, `respond`.
After the loop it erases handled bytes and resets the scan caches.
Notice: `done` is only advanced after a request is started; pipelined requests behind a blocking one wait for the `serve` call after the answer.

#### `frontend_secret`, `set_frontend_secret`
A file-level string. `main.cpp` calls `set_frontend_secret(config.frontend_secret)` once before the server starts (not thread safe to change later). The secret is what Caddy (the reverse proxy in front) and the panel on this machine send in the `X-Ansekai-Frontend` header (install.sh creates it). Empty trusts no one.

#### `from_frontend`
True only if the peer is local (`127.*`, `::1`, `::ffff:127.*`), the secret is set, and the header equals it with a constant-time compare (`CRYPTO_memcmp`, after checking equal length). Address alone is never enough, because a proxy on this machine passes its visitors' headers on.

#### `visitor`
Returns the `X-Ansekai-Client` header if the request is `from_frontend`, else the connection's address. So limits and address lists see each player behind the proxy, not the proxy.

#### `take_counts`, `peer_address`
As above. `peer_address` uses `getpeername` and Tsunagi's `Address::ip()`.

#### `Server::Server`
Stores options; makes `places_` from `address_limit` and half of `core::descriptors_for_connections()` (the link has the other half); builds the pool with `blocking_threads` and a `PoolLimits`: `blocking_queue` waiting jobs, `kJobsOfLane` (64) of one lane, a quarter of the queue for one group and half of the threads (at least one) for the running jobs of one group. If a certificate path is set, creates `tls::Context(cert, key)`; that may throw on bad files.

#### `Server::router`, `Server::set_sockets`
Accessor and setter.

#### `Server::run`
Counts workers: `options.workers`, or if 0, `hardware_concurrency()/2` clamped to 1..`kMaxWorkers` (16). Starts one `std::jthread` per worker running `work()`; a `std::exception` ends that worker and is logged ("worker failed"). The `jthread` vector is destroyed at the end of `run`, which joins them, so `run()` blocks until the workers end (normally never).

#### `watch_line` (private)
Sets the TCP options of a new socket: keep-alive (first ask after 60 s, then every 15 s, 4 times) and `TCP_USER_TIMEOUT` of `kReadQuiet` (120 s), so the system closes a connection whose client lost its network, also when sent bytes are never acked, and one whose client reads nothing for as long.

#### `Server::work`
Creates a `tsunagi::Loop` with `kEntries` entries and a `Worker`. A local `WaitForJobs` waits, when the worker ends for whatever reason, until `worker.jobs` is zero. Defines the `accept` lambda: takes a place for the address (`places_.take`; loopback addresses aren't counted by address, only in the total) and lets the socket close without one, calls `watch_line`, creates the `Connection` with its place, attaches TLS, registers `on_recv`. In `on_recv`: a closed or failed read drops the connection; ignores bytes when `closing`; updates `heard`; feeds TLS (and sends handshake output; failure drops); enforces the pending size (`kMaxPending`, or `kMaxStreamPending` for streaming); then dispatches by state: file socket, exchange (`pump_stream`), draining (`drain_body`), or `serve` if not busy. Then it opens the plain listener, and the TLS listener if `tls_` exists, both with `PortMode::Shared`. Two timers:
- `sweep` (every `kSocketSweep`, only if `sockets.closed` is set): closes WebSockets of games that stopped.
- `idle` (every `kIdleSweep`): calls `make_room`, then looks at every connection.
  - `moved` becomes now when nothing waits for the client or less than at the last look, `took` when something waited then and less does now. A connection that is `closing` and whose client took nothing for `kCloseTime`, or one that took nothing of what waits for `kReadQuiet`, closes.
  - A WebSocket or a file socket that neither sent nor `took` anything for `socket_quiet` closes; after a third of it without a byte it gets a ping, and every byte of the client counts as an answer. The ping stands behind the bytes that wait, so a client that takes them counts as there. A socket whose reading is paused by the server isn't closed for its silence.
  - An upload (over HTTP or on a file socket) that sent nothing for `kUploadQuiet` while the server reads closes, and so do a refused body that drains longer than `kDrainTime` and a file socket without a head after `kRequestTime`.
  - Of the rest: connections that never spoke within `kRequestTime`, connections silent for `kIdleTime`, and connections holding half a request longer than `kRequestTime`. Running requests are skipped there.
Finally `loop.run()`.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kMaxRequestSize` | 16 KB | Biggest normal request; biggest head anywhere |
| `kMaxLargeRequestSize` | 640 KB | Limit for POST to `kLargeRequestPaths` |
| `kMaxSocketMessage` | 16 KB | Biggest WebSocket message and frame |
| `kMaxControl` | 125 | Biggest control frame payload |
| `ServerOptions.address` / `port` | `127.0.0.1` / 4000 | Plain listener (behind the frontend) |
| `ServerOptions.tls_address` / `tls_port` | `127.0.0.1` / 4443 | TLS listener, only open when `tls_certificate` is set (comment: game clients reach this port from outside, so main sets a public address) |
| `ServerOptions.workers` | 0 | 0 = half of `hardware_concurrency()`, clamped to 1..16 (the comment in `server.hpp` says "one for every physical core", but `Server::run` uses half of the hardware threads) |
| `ServerOptions.blocking_threads` | 8 | Pool threads (database, hashing) |
| `ServerOptions.blocking_queue` | 1024 | Waiting blocking requests; next get 503 |
| `ServerOptions.address_limit` | 256 | Connections of one address at once (`ANSEKAI_ADDRESS_LIMIT`), those of this machine aren't counted |
| `ServerOptions.socket_quiet` | 90 s | A WebSocket silent this long closes, a ping goes out after a third (`ANSEKAI_SOCKET_QUIET`, at least 15) |
| `kJobsOfLane` | 64 | Waiting jobs of one address |
| `kSharesOfQueue` | 4 | One game has a quarter of the queue |
| Threads of one group | half of `blocking_threads` | Jobs of one game, or of one address without a game, that run at once |
| `kEntries` | 256 | Tsunagi loop queue entries per worker |
| `kMaxWorkers` | 16 | Cap on workers |
| `kMaxPending` | 2 x 640 KB | Pending bytes allowed while a request runs |
| `kMaxStreamPending` | 16 MB | Pending bytes allowed for streams and file sockets |
| `kStreamPiece` | 1 MB | Most bytes given to an exchange at once |
| `kStreamPause` / `kStreamResume` | 2 MB / 512 KB | Reading pauses above, resumes below |
| `kStreamHighWater` / `kStreamLeast` | 1 MB / 32 KB | Bytes of a file that wait for its client before the next piece, most and least |
| `kHeldByFiles` | 8 MB | What the files of a worker share of that |
| `kMaxDiscard` | 256 MB | A refused body is read to the bin up to this |
| `kSlowRequest` | 1 s | Blocking request above it is logged and counted slow |
| `kSocketPath` / `kFileSocketPath` | `/api/socket`, `/api/socket/file` | WebSocket endpoints |
| `kSocketVersion` | "13" | Only WebSocket version accepted |
| `kSocketSweep` | 2 s | Check for games whose sockets must close |
| `kIdleSweep` | 5 s | Idle timer period |
| `kRequestTime` | 30 s | A started request must be whole by then |
| `kIdleTime` | 5 min | Keep-alive idle limit (above Caddy's 2 minutes) |
| `kDrainTime` | 2 min | Max time to read a refused body |
| `kUnheardTime` | 30 s | A request that gets no answer holds its connection this long |
| `kUploadQuiet` | 60 s | An upload silent this long, while the server reads, is dropped |
| `kReadQuiet` | 120 s | A client that takes none of the bytes that wait for it this long is dropped |
| `kCloseTime` | 30 s | A connection that ends closes when its client takes none of its last bytes this long |
| `kHeldHigh` / `kHeldLow` | 32 MB / 16 MB | Bytes that wait for all clients of a worker: above the first the ones that hold the most go, down to the second |
| `kHeldLook` | 4 MB | Bytes sent between two looks of `make_room` |
| `watch_line` | 60 s, 15 s, 4; 120 s | TCP keep-alive (idle, interval, count) and `TCP_USER_TIMEOUT` |

## Things that bite

- Everything in `Request` is a `string_view` into the input bytes. `run_blocking` copies bytes into a `shared_ptr<string>` for this reason; copy the same way if you add a new asynchronous path.
- Pool work must come back through `worker.loop.post`, never touch `worker.connections` from the pool. After any send/respond, re-check `worker.connections.contains(id)`; the connection may be gone, and `make_room` may have dropped others too, so never send inside a loop over `worker.connections`: gather the ids first. A new pool job captures a `Returning` (`returning_to(worker)`, or `Returning(context.jobs)` in an exchange).
- `connection.busy` keeps answer order. Forget to clear it and the connection hangs; clear it too early and pipelined answers mix.
- Routes are not locked: add them before `run()`. `set_gate` must not block. An `Inline` handler that waits freezes every connection of that worker.
- A `Stream` route has no `handler`. Only `serve` may reach it (through `open_stream`).
- `Router::handle` catches `std::exception` only. `Busy` and `DatabaseError::passes()` give 503 (retryable), `AnswerLost` gives 504: the write may be done; other errors give 500 and a stderr line.
- `error_response` does not escape: never put user text in a code. `response_head` only turns control characters of the headers into spaces, it doesn't check what they say.
- Only listed `kLargeRequestPaths` accept big bodies, and only on POST. A new big-body route needs an entry there (prefix match) or it gets 431.
- Chunked bodies (`Transfer-Encoding`) are not supported: 501.
- The `X-Ansekai-Client` / `X-Ansekai-Frontend` trust rule: never trust the client address header unless `from_frontend` says so.
- WebSocket frames from clients must be masked; fragmented control frames and big control frames are refused.
- A half-open upload that is refused is read to the bin (up to 256 MB) so proxies do not break; this costs bandwidth, bounded by `kDrainTime`.
- `status_text` returns "Unknown" for statuses not in its list (for example 403, 429).
- Counters for alerts count only blocking requests (inline requests only feed `metrics::request`).

## How to change it

1. **Add a normal route.** In the module that owns the feature (for example `src/<module>/routes.cpp`), call `server.router().add("POST", "/api/...", handler, RouteMode::Blocking)`. Use `Blocking` if it touches the database or hashes; use `Inline` only for memory-only work. Return `error_response(status, "code")` for errors. No change in `src/http` is needed.
2. **Allow a bigger body.** Add the path prefix to `kLargeRequestPaths` in `request.hpp` and increase the array size (the `14` in `std::array<..., 14>`). The limit is `kMaxLargeRequestSize` (check `kMaxPending` in `server.cpp` grows with it). Your handler should still check its own smaller limit.
3. **Add a streaming route (big upload or download).** Write a class that derives from `Exchange` (override `write` if you take a body, `finish`, and `read` if the answer has a `length`), then register with `router.add_stream(method, path, open)` as `storage/routes.cpp` does. `open` runs on the pool; return a `Response` to refuse. Use the `StreamContext` to do slow work on `blocking` and return to the loop with `loop.post`; the job captures `Returning(context.jobs)` and stands in the group `game:<id>` when it is of a game.
4. **Add a status code text.** Add a `case` in `status_text` in `response.cpp`.
5. **Change a limit or a timeout.** Edit the constants at the top of `server.cpp` (timeouts, stream pacing) or `ServerOptions` defaults in `server.hpp`. Pool size and queue come from `ServerOptions`, filled by `main.cpp` from config.
6. **Change what WebSockets do.** Do not edit `server.cpp`; fill the `Sockets` functions in `main.cpp` (`server.set_sockets({...})`). Edit `serve_socket` only to change the framing rules.
