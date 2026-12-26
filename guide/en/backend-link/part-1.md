# backend-link — part 1: the Self protocol over TCP and UDP (cipher, key exchange, sessions, server)

## What this part is

Ansekai is a game backend. A game client (Godot, Unity, native, web) talks to it. The "link" is the fast channel a client uses after it has logged in. It is called the **Self protocol** here. It runs over raw **TCP** and **UDP** (not HTTP, not WebSocket). **Tsunagi** is the io_uring network engine that Ansekai is built on. It moves the bytes. Everything above the bytes (packets, encryption, sessions, ordering, retries) lives in this module.

This module is four small pieces:

- `cipher` encrypts and decrypts one packet (AEAD: encryption plus an authentication tag, so any change is detected).
- `kem` makes the session key stronger. It does a post-quantum style key encapsulation (KEM) and mixes the result with the key that came over TLS.
- `sessions` is the table of live sessions. A **session** is one logged-in client: an id, a key, a cipher, counters, the last network address.
- `server` is the thing that listens on the TCP and UDP ports, reads packets, decrypts them, runs the client's message on a thread pool, and sends the answer back.

A **session is not created here**. It is created by an HTTPS route (`link_session` in `src/players/routes.cpp`) over TLS. That route calls `SessionTable::create`, optionally `encapsulate` and `derive_key`, and returns the session id and key to the client. After that the client sends sealed packets to the TCP/UDP port and this module serves them.

Some words used below:
- **main / node**: Ansekai runs as a main server and optional node servers. This module runs in the process that serves players. (unclear: how main and node differ for the link port; this part only shows `config.link_address`, `tcp_port`, `udp_port` being passed in from `main.cpp`.)
- **room**: a match-like group of players. Sessions of a room have a game id starting with `rooms::kSocketPrefix`; `main.cpp` routes their messages to `rooms::link_message`. Other sessions go to `players::link_call`.
- **channel**: `realtime::Channel`, a handle from the realtime hub. Anyone on any thread can push text/bytes to a client through it.
- **push**: a message the server starts itself (id 0, no answer expected).

## How it works from start to finish

```
Client                      HTTPS (players/routes.cpp)                 link::Server (this module)
  |  POST publicKey (opt.)  ------------------------------>
  |                         encapsulate() -> ciphertext, secret
  |                         SessionTable::create() -> id, random key
  |                         derive_key(secret, key) -> final key
  |  <-- sessionId, key(hex), ciphertext, tcpPort, udpPort
  |
  |  packet = [ver 1][session id 16][counter 8][sealed(kind 1, msg id 4, JSON)]
  |  --------- UDP datagram, or TCP with a 4 byte length in front ------>
  |                                              take_packet: find session, open(), accept_counter()
  |                                              take_route: remember address, prove it (or probe it)
  |                                              take_message: dedupe / order / run
  |                                              run_message -> ThreadPool lane (game|address) -> Handler
  |                                              finish_message -> send_message(kResponse) -> seal() -> send
  |  <------------- packet with the answer (same format, direction byte differs)
```

Step by step:

1. `Server::run` creates a `tsunagi::Loop`, a TCP `Listener` and a `UdpSocket`, both on `options_.address` (ports from options), and two timers. It blocks in `loop.run()`. The whole server is one thread (the loop thread).
2. A UDP datagram arrives (or TCP bytes). TCP bytes are collected in `Connection::pending`; `take_stream_bytes` cuts them into frames (4 byte size, then the packet). Both end in `take_packet`.
3. `take_packet` checks the version byte and the minimum size, looks the session up by its 16 byte id in `SessionTable::find`, builds the nonce from the counter, and calls `open()`. If the tag is wrong or the counter was already used (`accept_counter`), the packet is dropped silently with no answer.
4. `take_route` records where the packet came from and checks that the address is real (see "Address proof" below).
5. `take_message` handles the request message: resend a stored answer, ignore a message that is already running, or run it now or later depending on order rules.
6. `run_message` sends the work to `state.blocking` (a `core::ThreadPool`) in the lane of the client's address, inside the group of the game. The user `Handler` runs there. Its answer is posted back to the loop thread with `loop.post`, where `finish_message` seals and sends it and stores it for resends.
7. Pushes: `open_channel` creates a hub channel for the game. When someone pushes, the callback posts to the loop thread and `send_message(kPush, 0, text)` sends it.
8. Timers: every 10 s `SessionTable::expire` drops sessions quiet for 5 min or without a first packet for 30 s, and the messages that wait in a session whose client said nothing for 10 s. Every 10 s a sweep closes TCP connections that never sent a valid packet within 30 s, whose session went on to another connection 30 s ago, or that have been silent for 5 min.

Packet format (all numbers big endian):
- Packet: version (1 byte, must be 1), session id (16), counter (8), sealed message (ciphertext plus 16 byte tag).
- The first 25 bytes (version, id, counter) are the "header". They are sent in clear but are **authenticated** (used as AEAD associated data), so changing them breaks the tag.
- Message (after decrypt): kind (1), message id (4), JSON text.
- Kinds: 1 request, 2 response, 3 push, 4 probe, 5 probe back.
- TCP adds a 4 byte packet size in front.
- Nonce (12 bytes): first byte is the direction (0 client to server, 1 server to client), then zero bytes, then the 8 byte counter. Both directions share one key, so the direction byte keeps nonces apart.

Address proof (UDP): anyone can write any source address in a UDP packet. If the server answered freely, an attacker could make it flood someone else (reflection). So an address that has not proven itself may only receive 3 times the bytes it sent (like QUIC). To prove itself it must send back a random 8 byte probe that the server sent to it. A TCP connection proves its address by the handshake. The address that asked for the session over TLS is already marked proven by the HTTPS route.

## Files

### `include/ansekai/link/cipher.hpp` — the cipher names and the seal/open API

Header only declarations. Everything is in namespace `ansekai::link`. Includes `<cstdint>`, `<optional>`, `<string>`, `<string_view>`.

#### `enum class Cipher`
The six supported ciphers: `ChaCha20Poly1305`, `Aes256Gcm`, `Aes128Gcm`, `Aes256GcmSiv`, `Aes128GcmSiv`, `Aria256Gcm`. The comment says the two GCM-SIV ones tolerate a repeated nonce, so they cost more. The **order matters**: `cipher.cpp` uses the enum value as an array index (`native`). Do not reorder or insert in the middle without changing that code. Used by `Session::cipher`, `cipher_from`, `seal`, `open`, and `network/peers.cpp` (always `ChaCha20Poly1305`).

#### `kKeySize`, `kNonceSize`, `kTagSize`
Constants 32, 12, 16 (bytes). Key size is used by `SessionTable::create` and `derive_key`. Nonce size is used by `nonce_of` in `server.cpp`. Tag size is the length of the authentication tag at the end of every sealed message.

#### `cipher_from(name)`
Turns a setting text into a `Cipher`. Declared here, defined in `cipher.cpp`. Called by `players/routes.cpp` `link_session` with `access.encryption`. Unknown text gives the default (ChaCha20-Poly1305).

#### `seal(cipher, key, nonce, header, plain)`
Encrypts `plain`, authenticates `header`, and returns ciphertext with the tag appended. The nonce must never repeat with the same key. Throws `std::runtime_error` on failure.

#### `open(cipher, key, nonce, header, sealed)`
Checks the tag and decrypts. Returns `std::nullopt` if the bytes or the header were changed (or the input is too short).

### `include/ansekai/link/kem.hpp` — key encapsulation API

#### `struct Encapsulation`
Two strings. `ciphertext` goes to the client (only its private key can open it). `secret` stays on the server and is the shared secret.

#### `encapsulate(algorithm, public_key)`
Makes a secret for the holder of a public key. Returns empty when the key is not valid for the algorithm. Caller: `link_session` in `players/routes.cpp`.

#### `derive_key(secret, tls_key)`
Joins the KEM secret with the key that came over TLS (the session's random key). Breaking only one of the two later does not open the session.

### `include/ansekai/link/server.hpp` — the link server class

Includes `core/thread_pool.hpp`, `link/sessions.hpp`, `realtime/hub.hpp`.

#### `using Handler`
`std::function<std::string(game_id, transport, ip, channel, message)>`. It receives a client's message and returns the answer. It runs **on the thread pool**, not on the loop thread, so it may block. `transport` is the text "tcp" or "udp". `main.cpp` supplies one lambda that sends room sessions (game id starts with `rooms::kSocketPrefix`) to `rooms::link_message` and all others to `players::link_call`.

#### `struct Handlers`
What the server needs from the rest of the backend: `run`, the `Handler` above; `quick(game_id, message)`, on the thread of the server, takes a message nobody waits for or gives nothing when it has to run like the others; `turn(game_id, message)`; `refusal(game_id, message)`, the answer of one that finds no room.

#### `struct ServerOptions`
`address` (default "127.0.0.1"), `tcp_port` (4001), `udp_port` (4002), `address_limit` (256, TCP connections one address has at once). In `main.cpp` they come from `config.link_address`, `config.tcp_port`, `config.udp_port`, `config.address_limit`. The same TCP and UDP port numbers are sent to the client in the session answer.

#### `class Server`
Documents the protocol in a comment (packet layout above). A UDP client resends a message until its answer comes; a repeated message only repeats the stored answer. The server can start a push; a lost push is found by the client through a revision number (that revision logic is not in this module).
- Constructor `Server(options, sessions, handlers)`.
- `run()`: serve on the current thread, does not return normally.
- Private members: `options_`, `sessions_` (reference, must outlive the server), `handlers_`, `blocking_` (a `core::ThreadPool`).

### `include/ansekai/link/sessions.hpp` — Session, SessionTable

Includes `link/cipher.hpp`, `realtime/hub.hpp`, `tsunagi/net/address.hpp`.

#### `enum class Transport { Tcp, Udp }`
Which way the last packet came.

#### `enum class Turn { Passes, Follows, Ordered }`
How a message of an ordered session stands in line: it waits for nothing, for the ones before it that are here, or for every one that was sent before it.

#### `struct Session`
One client. Everything except the table lookup happens on the link server's loop thread, so fields have no locks. Fields:
- `id` (16 raw bytes), `key` (32 raw bytes), `cipher`, `game_id`, `counts_for` (the game whose share of the table and the threads it takes; a session of a room has the room and its player as its `game_id` and counts for the game of the room), `address` (whose place in the table it has).
- `ordered` (default true): messages run in the order of their ids ("reliable" delivery in the HTTPS route).
- `send_counter`: last counter the server used. Each sent packet increments it first.
- `highest`, `seen`: replay window state for client counters (see `accept_counter`).
- `next_id` (starts at 1): the first message of an ordered session that didn't come.
- `once`: a session of a room. Its moves, inputs and pongs are sent once, so one that gets lost never comes. A session of a module sends everything until its answer comes.
- `ahead`: the messages that came behind one that is missing, as rows: the first id, the last id and since when the one before them is missing.
- `missed`: ranges of ids nobody waits for any more. One that comes after all still runs, once.
- `newest_input`: the last input that ran, an older one that comes later doesn't run.
- `looked_after`: the server looks at what waits by itself when the gap before it had its time.
- `waiting`: map of messages whose turn didn't come, each with its `Turn`.
- `responses`: map of answers kept in case the client asks again.
- `waiting_bytes`, `response_bytes`: what the two maps hold. `held` points at the sum of all sessions, shared through the table.
- `running`: ids of messages currently on the thread pool.
- `via`, `connection`, `peer`, `ip`: where the last good packet came from. A client may change networks without a new session.
- `proven_ips`, `probe`, `probed`, `unproven_in`, `unproven_out`: the address proof state described above.
- `channel`: the hub channel pushes come through; created on the first message.
- `last_seen`: set when a packet passes. Starts at construction time. `heard`: a packet passed at all.

#### `Session::accept_counter(counter)`
Returns true and remembers the counter, false if it was used before or is too old. See `sessions.cpp`.

#### `Session::is_new`, `came`, `wait`, `turn`, `take`, `keep_answer`, `drop_waiting`, `give_up_waiting`, `~Session`
The messages that came before their turn and the answers that may be asked for again, each with a limit in number and bytes. The destructor gives what the session kept back to the shared sum. See `sessions.cpp`.

#### `class SessionTable`
Thread safe table of all sessions (one mutex). Public: `create`, `find`, `remove_game`, `expire`. Private: `forget`, `mutex_`, `sessions_` (id to shared_ptr), `of_game_` (count per game), `of_address_` (count per address), `held_` (bytes that all sessions keep).

Used by: `main.cpp` (owns it), `Server`, `players/routes.cpp`, `players/stopped.cpp` (`watch_sessions`), `rooms/rooms.cpp` (`watch_sessions`), `rooms/routes.cpp` (`add_routes`).

### `src/link/cipher.cpp` — OpenSSL AEAD implementation

Uses OpenSSL's EVP interface (`<openssl/evp.h>`).

#### `ContextPointer` (anonymous namespace)
A `unique_ptr` to `EVP_CIPHER_CTX` that frees itself.

#### `name_of(cipher)` (anonymous)
Maps the enum to the OpenSSL names: "AES-256-GCM", "AES-128-GCM", "AES-256-GCM-SIV", "AES-128-GCM-SIV", "ARIA-256-GCM"; anything else (ChaCha) gives "ChaCha20-Poly1305".

#### `native(cipher)` (anonymous)
Returns the `EVP_CIPHER*`. On the first call, a static array fetches all six ciphers with `EVP_CIPHER_fetch` (fetching is slow, so it is done once). If **any** cipher is missing, it throws `std::runtime_error("cipher is not available")`, so the static is not initialised and every later call will try (and throw) again. The index is `static_cast<size_t>(cipher)`, so it depends on the enum order.

#### `key_for(cipher, key)` (anonymous)
Session keys are 32 bytes; a 16 byte cipher (AES-128) uses the first 16. It does `key.substr(0, key_length)`; `substr(0, n)` never throws; a key shorter than the cipher needs would give a shorter view, which OpenSSL would then over-read. (unclear: no code checks the key length; callers always pass 32 bytes.) It also calls `native`, so it can throw if a cipher is missing.

#### `bytes(...)` (two overloads, anonymous)
Cast a `string_view` or `string` to `unsigned char*` for OpenSSL.

#### `cipher_from(name)`
Matches "aes_256_gcm", "aes_128_gcm", "aes_256_gcm_siv", "aes_128_gcm_siv", "aria_256_gcm"; everything else, including "chacha20_poly1305" or an empty string, becomes ChaCha20-Poly1305.

#### `seal(...)`
Allocates the output (`plain.size() + 16`), runs init with key and nonce, feeds the header as AAD (output pointer null), encrypts the text, finalises, and writes the 16 byte tag at the end with `EVP_CTRL_AEAD_GET_TAG`. Any failed step throws `std::runtime_error("seal failed")`. Side effects: none beyond memory. The nonce is not checked for length (must be 12 bytes).

#### `open(...)`
Rejects input shorter than 16 bytes. Copies the tag out of the end, sets it, feeds the header, decrypts, then `EVP_DecryptFinal_ex` verifies. Any failure returns `nullopt` (it never throws on a bad tag; but `native()` can throw if a cipher is missing). Note: the decrypt update reads `sealed` for `text_size` bytes, so the tag part is not decrypted as text.

Example: `seal(ChaCha, key, nonce, header, "hi")` returns 18 bytes. `open` of the same returns "hi". If a byte of `header` changes, `open` returns `nullopt`.

### `src/link/kem.cpp` — encapsulation and HKDF

Uses OpenSSL's provider API (`EVP_PKEY` and `EVP_KDF`). Includes `link/cipher.hpp` only for `kKeySize`.

#### `kKeyLabel`
"ansekai link key". It is the HKDF "info" string, so keys made here can't be confused with other uses.

#### `bytes(...)` (anonymous)
Cast `string_view` to `unsigned char*`.

#### `encapsulate(algorithm, public_key)`
Steps: load the raw public key for the named algorithm with `EVP_PKEY_new_raw_public_key_ex`; if that fails return `nullopt`. Make an `EVP_PKEY_CTX`, `EVP_PKEY_encapsulate_init`, ask for the output sizes (first call with null buffers), allocate two strings of those sizes, call again to fill them. Any failure returns `nullopt`. The algorithm name comes from `algorithm_of(access.key_exchange)` in `players/routes.cpp` (the actual names, e.g. which ML-KEM, are decided there; not in this module). No logging; a bad key and an unsupported algorithm look the same to the caller.

#### `derive_key(secret, tls_key)`
HKDF with SHA256. Input key material = the KEM `secret`, salt = `tls_key` (the random session key), info = `kKeyLabel`. Output 32 bytes. Throws `std::runtime_error("key derivation failed")` if the KDF fails. Caller: `link_session`, which then overwrites `session->key`. The client does the same HKDF on its side (see `SDKs/native`; not checked here). Note the code takes `const_cast` of the views because OpenSSL params need non-const pointers; it does not write to them.

### `src/link/sessions.cpp` — session table and replay window

#### Constants
`kIdSize` 16, `kMaxSessions` 200000, `kMaxSessionsOfGame` = 20000 (a tenth; a few games can't fill the table), `kMaxSessionsOfAddress` 512, `kWindow` 64, `kIdleLimit` 5 minutes, `kFirstPacket` 30 s, `kMaxWaiting` 256, `kMaxWaitingBytes` 64 KB, `kMaxRows` 64, `kMaxMissed` 256, `kMaxAhead` 32, `kEntry` 96, `kMayCome` 350 ms, `kMaxResponses` 64, `kMaxFresh` 320, `kFreshAnswer` 12 s, `kMaxResponseBytes` 128 KB, `kMaxHeld` 256 MB (all sessions together), `kWaitForTurn` 10 s.

#### `random_bytes(size)` (anonymous)
`RAND_bytes` into a string; throws `std::runtime_error("random failed")` on failure.

#### `Session::accept_counter(counter)`
A 64 bit sliding window like IPsec/DTLS. `highest` is the biggest counter seen. Bit `n` of `seen` says "counter `highest - n` came". Bit 0 is `highest` itself.
- New biggest counter: shift `seen` left by the distance (or reset to 0 if the distance is 64 or more), set bit 0, store `highest`. Returns true.
- Counter 0 is never accepted (the server starts at 1, and `highest` starts at 0).
- Older counter: rejected if distance is 64 or more or its bit is already set; otherwise set the bit and accept.
Example: after counters 1, 2, 5 are accepted, 3 and 4 are still accepted once; 2 again is rejected; counter 5 minus 64 is too old.
Important: this is called **after** the tag check in `take_packet`, so an attacker can't burn counters with fake packets.

#### `Session::~Session()`
Lowers the shared sum by `waiting_bytes` and `response_bytes`.

#### `Session::is_new(id)`
Did this message not come before: an id from `next_id` on that is in no row of `ahead`, or one in `missed`.

#### `Session::came(id, now)`
Notes that a message came. It takes the id out of the ranges of `missed`, moves `next_id`, or puts the id in a row of `ahead`; a gap that closes joins two rows, and a row that starts inside a known gap keeps the time of that gap. More than 64 rows in a session of a room, or over TCP, skip the oldest gap, so gaps made on purpose take no memory.

#### `Session::wait(id, text, turn)`
Keeps a message until its turn. False when 256 messages or 64 KB of them wait in the session, or 256 MB in all sessions together; each counts 96 bytes besides its text. When only the memory of all sessions is full, one message of each session waits all the same: without it a lost one would never be given up. In a module over UDP only the next 32 ids find room: there all of them wait for a lost one, and places taken by later ones would slow it down. The missing one that all others wait for always finds room, without it none of them would go. The same id twice is kept once.

#### `Session::turn(now)`
The id of the message whose turn it is, or nothing. A gap that is 350 ms old in a session of a room is skipped: a client sends a call again after 250 ms, so what didn't come until then was sent once. Over TCP nothing comes out of order, a gap there is skipped at once. A gap of a module over UDP is never skipped. An `Ordered` message waits while one before it is missing, the others only for the ones before them that are here.

#### `Session::take(id)`
Takes a message out of `waiting` and gives its text.

#### `Session::skip()` (private)
Puts the oldest gap in `missed` as one range, 256 of them at most, and moves `next_id` behind the first row of `ahead`.

#### `Session::drop_waiting()`
Lets go of everything in `waiting`. In a module over UDP all of it is new again and keeps its order. In a room, and over TCP, the calls go in `missed` and run when they come again, late; an input never comes again.

#### `Session::keep_answer(id, answer)`
Stores an answer for a client that asks again, then erases the ones with the smallest ids while there are more than 64 answers, or 320 younger than 12 s, more than 128 KB, or all sessions together hold more than 256 MB. The answer it just took always stays, however big and also when its id is the smallest, as it may be in a session without an order.

#### `Session::give_up_waiting(now)`
Calls `drop_waiting` when nothing of the session runs and its client said nothing for 10 s. Called by `SessionTable::expire`.

#### `SessionTable::create(game_id, cipher, ordered, ip, counts_for = {})`
Builds a `Session` with a random 16 byte id and a random 32 byte key; `address` is `limits::source_of(ip)`. Locks the mutex. If the table has 200000 sessions, the game 20000 or the address 512, returns `nullptr`; else counts it in `of_game_` and `of_address_`. The game it counts is `counts_for`, or the `game_id` when that is empty: a session of a room, whose `game_id` is the key of its socket, counts for the game of the room. The HTTPS route turns `nullptr` into a "busy" response. Caller: `link_session`, with the address of its request and the game of its access. The route must set the address-proof fields before the id leaves in the answer.

#### `SessionTable::find(id)`
Locks, looks up by raw id (copies the view into a string), returns the `shared_ptr` or null. Called for every packet by `take_packet`.

#### `SessionTable::remove_game(game_id)`
Erases every session of that game and gives its places back with `forget`, those of the game and those of the addresses. The header says the clients must open a new session and are refused there. Callers: `players::stop_clients` in `players/stopped.cpp` (a game is stopped) and the cleanup in `rooms/rooms.cpp` (keys of room sockets that are due). It does not close TCP connections or channels; the sessions just stop being found, so the next packets are dropped.

#### `SessionTable::expire()`
Calls `give_up_waiting` on every session, then removes those whose `last_seen` is older than 5 minutes, or older than 30 s when no packet of the session ever came (`heard`), and lowers the counts with `forget`. Called by the 10 s timer in `Server::run`. Note `last_seen` is only updated for packets that pass the tag and counter checks.

#### `SessionTable::forget(session)`
Lowers the count of the session's game (`counts_for`) and of its address and erases an entry at 0. The lock is already held.

### `src/link/server.cpp` — the TCP/UDP server

#### Constants (top of the file)
See the table below. Anonymous namespace holds all helpers.

#### `struct Connection`
One TCP client: the `Stream`, `ip`, `pending` (bytes not yet a full frame), `opened`, `heard` (last time a valid session packet arrived; zero before the first), `session` (a weak pointer to the session that sent it) and `place` (its place among the connections of the address).

#### `struct State`
Everything the loop thread uses: `loop`, `socket` (UDP), `sessions`, `handler`, `blocking` (thread pool), `connections` (id to Connection), `next_connection`. Only the loop thread touches `connections`.

#### `struct Route`
Where a packet came from: `via`, `connection` id, `peer` address, `ip` text.

#### `put_number(out, value, size)`
Appends `size` bytes big endian. Used for counters (8), message ids (4) and frame sizes (4).

#### `read_number(data)`
Reads big endian bytes into a `uint64_t`. Used for counters, ids, frame sizes. No length check; callers pass 4 or 8 bytes.

#### `nonce_of(direction, counter)`
Builds a 12 byte nonce: zero bytes, with byte 0 set to the direction, then the 8 counter bytes at the end. Client to server uses `kFromClient` (0), server to client `kFromServer` (1).

#### `send_bytes(state, session, packet)`
Sends a finished packet on the session's last route.
- UDP: if the address is not proven, only allowed while `unproven_out + size <= unproven_in * 3`; otherwise the packet is silently dropped (like a lost packet; the client's resend asks again). Allocates a buffer from the loop and `socket.send_to`s it to `session.peer`. If no buffer is available the packet is dropped.
- TCP: finds the connection; if it is gone, drops. If allocation fails or `stream.writable()` is false (the peer doesn't read), the connection is erased (closed). Otherwise it writes a 4 byte size plus the packet.

#### `send_message(state, session, kind, id, text)`
Builds the header (version, id, incremented `send_counter`), the message (kind, id, text), the server-direction nonce, seals it and calls `send_bytes`. May throw from `seal` (not caught here). Used for responses, pushes, probes.

#### `run_message` (forward declaration)
Needed because `run_waiting` and `run_message` call each other (through `finish_message`).

#### `look_later(state)`
`state.later` has each session of a room once in which something waits for a missing message, by the time when it goes on without it (`Session::goes_on`). One timer runs for the next of them and calls `run_waiting`: the client may say nothing until then.

#### `run_waiting(state, session)`
For ordered sessions: while nothing is running it takes the message whose `turn` it is and gives it to `run_message`, which holds up the ones behind it. An input that is older than the newest one that ran gets its empty answer and doesn't run: it would bring back a key the player let go of. When the pool has no room the message keeps its place, and the next packet of the client tries again. When a call of a room waits for a missing message, the session goes in `state.later`.

#### `finish_message(state, session, id, answer)`
Runs on the loop thread when the handler is done. Erases the id from `running`. Sends the response. Stores the answer with `keep_answer`, but not the empty one of an input: many of them would take the places of the calls. Then calls `run_waiting` for an ordered session.

#### `open_channel(state, session)`
Gets a hub channel for the session's game from `realtime::hub().channel(game_id, callback)`. The callback can run on any thread: it posts to the loop thread, which locks the weak pointer and sends a `kPush` with id 0. If the session was freed meanwhile, nothing happens. Text and binary pushes both go as the same kind; the callback ignores the bool; the client tells them apart by the first byte (per the comment). Hold: it captures `&state`, so the loop and state must outlive the channel (they live inside `Server::run`).

#### `run_message(state, session, id, text)`
Marks the id as running, opens the channel if the session has none, and submits a job to `state.blocking`: the lane is `<counts_for>|<address>` (the address through `limits::source_of`), the group is `counts_for`, so the players of a room share the part of its game. The job calls `Handlers::run` and posts the answer back to the loop; a `Handler` that throws is logged and gives an empty answer, so the session goes on with its next message. If `submit` is refused (queue, lane or group full), the id is removed from `running` and it returns false: the caller keeps the message or refuses it. Side effect: handler work happens on the pool threads, may touch the database, etc.

#### `take_message(state, session, message)`
Only handles request kind (1), at least 5 bytes. Probe-back messages are handled earlier in `take_route`. Order of checks:
1. If an answer for this id is stored, send it again and return.
2. If it is running, ignore.
3. Unordered session: run now.
4. Ordered: `Handlers::turn` says how it stands in line. One that came before is no new message, a move or an input gets its empty answer again. One that passes everything (a move, an ack, a pong of a room) goes to `Handlers::quick` at once, also while a call runs. All others go in `waiting`, and `run_waiting` runs what has its turn. One that finds no place in `waiting` is dropped over UDP, where a call comes again, and answered with the busy of `Handlers::refusal` over TCP.
Example: ordered session, ids 1, 3, 2 arrive. 1 runs, 3 waits; 2 waits until 1 finishes; then 2 runs, then 3.

#### `plain_ip(ip)`
Strips "::ffff:" so a v4 client on a dual stack socket looks the same as over HTTP.

#### `take_route(state, session, route, packet, message)`
Updates the session's `via`, `connection`, `peer`, `ip` from this packet (so a client can move networks), and decides whether the address is proven. Details:
- `moved` is true if transport, connection, ip or port changed.
- A TCP packet proves the address at once (local lambda `prove` adds it to `proven_ips`, keeps at most 4 by dropping the oldest, clears the probe).
- A proven address returns early.
- If it moved, the unproven counters and any probe are reset.
- `unproven_in` grows by the packet size.
- If a probe is outstanding and this message is kind 5 with the same body, the address is proven.
- Otherwise, if there is no probe or 250 ms passed since the last, a new random 8 byte probe (`auth::random_token`) is sent as kind 4. The probe itself goes out through `send_bytes`, so it is subject to the 3x share.
Note: the new route is stored **before** it is proven, so replies go to the new address (limited to 3x). An attacker who replays an old packet is stopped earlier by the counter window.

#### `take_packet(state, packet, route)`
The gate. Returns true only for a valid packet of a known session. Checks size (header 25 + tag 16), version 1, session found, `open` succeeds, and `accept_counter`. Then sets `last_seen` and `heard`, calls `take_route`, notes the session on its TCP connection, and calls `take_message`. Gives no answer on any failure so a port scanner learns nothing. Note `take_message` runs for every kind but ignores non-requests; kind 5 only matters in `take_route`.

#### `take_stream_bytes(state, id)`
Cuts frames from `pending` of the TCP connection. For each full frame: if the size is over 16 KiB, close the connection. Wait if the frame is not complete. Call `take_packet` with `Transport::Tcp`. A handler or write failure can close the connection during that call, so it checks `connections.contains(id)` after. If the packet was valid, `heard` is updated. At the end, consumed bytes are erased from `pending`. A TCP connection can carry packets of any session id; the last route for each session becomes this connection.

#### `Server::Server(...)`
Stores the options, table reference and handler, and builds the thread pool: 8 threads and a `PoolLimits`: queue 1024 (`kBlockingQueue`), 64 waiting jobs for one lane (one address of a game), 256 for one group (one game) and 4 threads for the running jobs of one group. `submit(lane, job)` returns false when the queue, the lane or the group is full.

#### `Server::run()`
Described in the flow. Specific points:
- `tsunagi::Loop` options: 1024 entries, 1024 buffers of 2048 bytes. The buffer size is also a practical limit for UDP packets.
- TCP accept callback: on error prints to `std::cerr` and continues. Otherwise it takes a place for the peer's IP (`http::peer_address(fd)`) from a local `core::Places` of `address_limit` and half of `descriptors_for_connections()`, and lets the socket close without one; then it makes a `Connection` with the place and sets `on_recv`. Empty read or error erases the connection. If `pending` is over 4 + 2*16 KiB, the connection is closed. Otherwise `take_stream_bytes`.
- UDP receive: the socket goes on after an error, the log tells one in ten seconds; truncated datagrams are ignored; others go to `take_packet`.
- Timers: `expire` every 10 s, `sweep` every 10 s. The sweep erases a connection that never produced a valid packet within 30 s, or has had none for 5 min. When the session it carried is gone or lives on another connection now, 30 s without a packet are enough.
- The loop owns everything; `run` blocks until the loop ends. `main.cpp` runs it in a `std::jthread` and prints "link server failed" if it throws. If `listen` or `bind` fails, the exception ends the thread and the link is down while the rest of the backend continues.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kKeySize` | 32 | Session key bytes |
| `kNonceSize` | 12 | AEAD nonce bytes |
| `kTagSize` | 16 | AEAD tag bytes |
| `kKeyLabel` (kem.cpp) | "ansekai link key" | HKDF info string |
| `kIdSize` | 16 | Session id bytes (in both sessions.cpp and server.cpp) |
| `kMaxSessions` | 200000 | Total sessions in the table |
| `kMaxSessionsOfGame` | 20000 | Per game limit (a tenth) |
| `kMaxSessionsOfAddress` | 512 | Per address limit, an IPv6 /64 is one address |
| `kWindow` | 64 | Replay window of client counters |
| `kIdleLimit` | 5 min | A session without a good packet is removed |
| `kEntries` | 1024 | io_uring entries |
| `kBufferCount` / `kBufferSize` | 1024 / 2048 | Loop receive buffers |
| `kBlockingThreads` | 8 | Pool threads for handlers |
| `kBlockingQueue` | 1024 | Pool queue size; 64 of it for one address of a game, 256 for one game |
| Threads of one game | 4 | Half of `kBlockingThreads` |
| `ServerOptions.address_limit` | 256 | TCP connections of one address at once |
| `kVersion` | 1 | Packet version byte |
| `kHeaderSize` | 25 | Version + id + counter |
| `kMessageHeaderSize` | 5 | Kind + message id |
| `kFrameHeaderSize` | 4 | TCP size prefix |
| `kMaxFrame` | 16384 | Biggest TCP packet |
| `kRequest/kResponse/kPush/kProbe/kProbeBack` | 1/2/3/4/5 | Message kinds |
| `kProbeSize` | 8 | Bytes of a probe |
| `kUnprovenShare` | 3 | An unproven UDP address gets 3x what it sent |
| `kProbeAgain` | 250 ms | Minimum gap between probes |
| `kProvenKept` | 4 | Proven addresses kept per session |
| `kFromClient/kFromServer` | 0/1 | Nonce direction byte |
| `kMaxWaiting` / `kMaxWaitingBytes` | 256 / 64 KB | Messages that wait for their turn per session |
| `kMaxAhead` | 32 | How far ahead a message of a module over UDP may be |
| `kEntry` | 96 B | What a message that waits counts besides its text |
| `kMaxRows` / `kMaxMissed` | 64 / 256 | Gaps, and ranges of skipped ids, a session keeps in mind |
| `kMayCome` | 350 ms | How long a call of a room over UDP waits for one before it that is missing |
| `kWaitForTurn` | 10 s | What waits goes when its client says nothing for this long |
| `kMaxFresh` / `kFreshAnswer` | 320 / 12 s | Answers kept while they are new: a client may still ask for each |
| `kMaxResponses` / `kMaxResponseBytes` | 64 / 128 KB | Answers kept for resends per session |
| `kMaxHeld` | 256 MB | Both, for all sessions together |
| `kExpirePeriod` | 10 s | How often sessions are expired |
| `kSweepEvery` | 10 s | How often TCP connections are checked |
| `kFirstPacket` | 30 s | A TCP connection must send a valid packet within this (server.cpp), and a session its first one (sessions.cpp) |
| `kQuiet` | 5 min | Silent TCP connection is closed |
| `ServerOptions` defaults | 127.0.0.1, 4001, 4002 | Real values come from `core::Config` in `main.cpp` |

Cipher setting strings: `aes_256_gcm`, `aes_128_gcm`, `aes_256_gcm_siv`, `aes_128_gcm_siv`, `aria_256_gcm`; anything else is ChaCha20-Poly1305.

## Things that bite

- **Enum order is an array index.** `native()` indexes by the `Cipher` value and fetches in that order. Add new ciphers at the end and extend the array size (6) and `name_of`.
- **One missing cipher breaks all.** If OpenSSL lacks ARIA (or a GCM-SIV), `native()` throws for every cipher, not just that one.
- **Nonce must never repeat per key and direction.** It is the counter, so `send_counter` must only grow. `send_message` increments it before use. Do not send from another thread; everything in `Session` is loop thread only.
- **Loop thread only.** `Session` fields (except via the table) and `State::connections` have no locks. Handlers run on the pool and must not touch them; they come back with `loop.post`. The push callback is the only cross-thread entry and it posts.
- **Counter check after the tag.** Keep `open` before `accept_counter`, or an attacker without the key can exhaust the window.
- **Key change order.** In `link_session` the key is replaced by `derive_key` after `create`. This is safe only because the id has not left yet. Do not publish the session earlier.
- **No answer on failure.** Do not add error replies in `take_packet`; they help port scanners and reflection.
- **UDP amplification guard.** Anything that sends to an unproven UDP address (even probes) is limited to 3x. If you add a new sender, use `send_bytes`.
- **Dropped means "client retries".** Over UDP a full waiting list and unproven shares drop silently. Clients resend; the stored answer in `responses` makes this safe. Only 64 answers, 320 of the last 12 seconds, and 128 KB are kept, so a very old retry may run again if it is not in `running` (for an unordered session). Handlers should be safe to see an old id twice. Over TCP nobody sends again, there a full waiting list answers `busy`. (unclear: the exact client-side retry window.)
- **What waits for a lost message.** Everything a module gets is sent until its answer comes, so nothing passes a message that is missing. Moves, inputs and pongs of a room are sent once: moves and pongs pass everything, inputs wait only for the messages before them that are here, and a call waits 350 ms for a missing one, over TCP not at all. A call that comes later than that still runs, once, but behind the ones that didn't wait for it. In JSON an input looks like a call and waits like one.
- **`run_message` after refusal.** In a session without an order the id is not stored in anything, so the client's resend runs it fresh, over TCP it ends with the timeout of the client. In an ordered one it keeps its place in `waiting` and the next packet of the client tries again. There is no timer for it on purpose: a crowd that waits for the threads would keep the thread of all links busy, and a call that runs after its client gave up does harm.
- **The loop thread runs `Handlers::quick`.** One thread serves every link, so it may only do what is as short as putting a note in the inbox of a room, and it never touches the database.
- **`remove_game` does not close anything.** It only forgets sessions.
- **Handler exceptions.** The pool job catches a `std::exception` of `state.handler`, prints "a message over tcp/udp failed" and posts an empty answer, so `finish_message` always runs and the session goes on. The client gets an empty answer for that message, and a resend gets the same stored one.
- **Reference lifetimes.** `Server` keeps a reference to `SessionTable`; `main.cpp` declares the table before the server. Keep that order.
- **`std::cerr` messages** for accept and recv failures and failed handlers are the only logging.
- **IPv4-mapped addresses.** `plain_ip` is applied to the route only; the HTTPS route does its own `::ffff:` strip. Both must stay the same, or `proven_ips` would not match.

## How to change it

1. **Add a new cipher.** In `cipher.hpp` add the enum value at the **end**. In `cipher.cpp` add its OpenSSL name to `name_of`, enlarge both `6`s in `native`, and add a string in `cipher_from`. Then add the setting value where `access.encryption` is validated (in the players module; not in this part). Clients must support it too.
2. **Add a new message kind.** In `server.cpp` add a `constexpr uint8_t k...` next to the kinds. Handle it in `take_message` (requests), or in `take_route` if it is about the address. Keep the kind in the first byte of the sealed message. Update the protocol comment in `server.hpp` and `SDKs/native/PROTOCOL.md` (named in project notes; not checked here).
3. **Change a limit** (sessions, queue, window, timeouts). Edit the constants at the top of `sessions.cpp` or `server.cpp` (see the table). Window is capped at 64 by the `uint64_t seen` bitmap; a bigger window needs a different type.
4. **Add a new key exchange algorithm.** `encapsulate` takes the algorithm name from the caller, so no change here if OpenSSL supports it. Change `algorithm_of` and the validation of `access.key_exchange` in `src/players/routes.cpp`, and the client SDKs.
5. **Change the handler routing.** Edit the `Handlers` in `src/main.cpp` (where `ansekai::link::Server link(...)` is made): `run` on the pool, `quick` on the loop thread, `turn` and `refusal`. Their signatures are in `server.hpp`.
