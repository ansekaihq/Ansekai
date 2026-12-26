# backend-link: module index

## What this module is

Ansekai is a game backend. A game client (Godot, Unity, native C++, web) logs in over HTTPS and then needs a fast channel to talk to the server while the game runs. This module is that channel. In the docs it is called the **link**, and the protocol on it is called the **Self protocol**.

The Self protocol runs on raw **TCP** and raw **UDP**. It is not HTTP and not WebSocket. **Tsunagi** is the io_uring network engine under Ansekai. It only moves bytes. Everything above the bytes lives here: packet format, encryption, replay protection, sessions, message order, retries, address proof.

The module has four small pieces:

- `cipher`: seal (encrypt and add a tag) and open (check the tag and decrypt) one packet.
- `kem`: key encapsulation (a post-quantum style way to share a secret) plus a function that mixes that secret with the TLS key.
- `sessions`: the table of live sessions (one session is one logged-in client).
- `server`: the TCP and UDP listener that reads packets, runs the client's message, and sends the answer.

## Where it sits in the system

```
 game client ---HTTPS/TLS---> players/routes.cpp (link_session)
      |                         |  calls cipher_from, SessionTable::create,
      |                         |  encapsulate, derive_key
      |                         v
      |                   link::SessionTable  <--- players/stopped.cpp, rooms/rooms.cpp (remove_game)
      |                         ^
      +--sealed packets--> link::Server (TCP + UDP) --Handler--> main.cpp lambda
                                                                  |-- rooms::link_message  (room sessions)
                                                                  '-- players::link_call   (all others)
```

Who calls it:
- `src/main.cpp` owns the `SessionTable`, builds the `Server`, runs it on its own `std::jthread`, and supplies the `Handler`.
- `src/players/routes.cpp` creates sessions over TLS.
- `src/players/stopped.cpp` and `src/rooms/rooms.cpp` remove sessions of a game.
- `src/network/peers.cpp` uses `seal` and `open` with ChaCha20-Poly1305 for its own packets.
- `src/rooms/routes.cpp` also gets the table.

What it calls: OpenSSL (EVP ciphers, EVP KEM, HKDF), `tsunagi` (loop, listener, UDP socket), `core::ThreadPool`, `realtime::hub()` for push channels, `auth::random_token` for probes, `http::peer_address` for the peer IP.

## File to content to link

| File | What it holds | Where |
|---|---|---|
| `include/ansekai/link/cipher.hpp` | `Cipher` enum, size constants, `cipher_from`, `seal`, `open` declarations | [part-1](part-1.md#includeansekailinkcipherhpp--the-cipher-names-and-the-sealopen-api) |
| `include/ansekai/link/kem.hpp` | `Encapsulation`, `encapsulate`, `derive_key` declarations | [part-1](part-1.md#includeansekailinkkemhpp--key-encapsulation-api) |
| `include/ansekai/link/server.hpp` | `Handler`, `ServerOptions`, `Server`, packet layout comment | [part-1](part-1.md#includeansekailinkserverhpp--the-link-server-class) |
| `include/ansekai/link/sessions.hpp` | `Transport`, `Session`, `SessionTable` | [part-1](part-1.md#includeansekailinksessionshpp--session-sessiontable) |
| `src/link/cipher.cpp` | OpenSSL AEAD code | [part-1](part-1.md#srclinkciphercpp--openssl-aead-implementation) |
| `src/link/kem.cpp` | KEM encapsulation and HKDF | [part-1](part-1.md#srclinkkemcpp--encapsulation-and-hkdf) |
| `src/link/sessions.cpp` | session table, replay window, limits | [part-1](part-1.md#srclinksessionscpp--session-table-and-replay-window) |
| `src/link/server.cpp` | TCP/UDP server, ordering, address proof | [part-1](part-1.md#srclinkservercpp--the-tcpudp-server) |
| all constants | one table of values and limits | [part-1](part-1.md#settings-constants-and-limits) |
| gotchas and recipes | traps and how-to-change | [things that bite](part-1.md#things-that-bite), [how to change it](part-1.md#how-to-change-it) |

The deeper design (parts, flows, locks, failures, tests) is in [ARCHITECTURE.md](../../../backend/src/link/ARCHITECTURE.md).

## Key concepts

- **Session**: one logged-in client. It has a 16 byte id, a 32 byte key, a cipher, counters, and the last address it spoke from. It is created over HTTPS, never by this module's own network code.
- **AEAD**: encryption plus a tag. Any change to the bytes or the header is detected.
- **Counter and nonce**: each packet has a counter. The nonce is built from the direction byte and the counter, so it never repeats for one key.
- **Replay window**: a 64 counter sliding window (`Session::accept_counter`). A repeated counter is dropped.
- **KEM**: key encapsulation. The client sends a public key, the server makes a secret only the client can open. `derive_key` mixes it with the TLS key, so breaking one of them is not enough.
- **Message kinds**: 1 request, 2 response, 3 push, 4 probe, 5 probe back.
- **Ordered session**: messages run in the order of their ids; early ones wait (at most 256 of them and 64 KB, the next 32 in a module over UDP). In a room nothing waits for long for a move or an input that got lost.
- **Stored answers**: the last 64 answers (128 KB) are kept so a resent request only repeats the answer.
- **Shares**: a game, with the sessions of its rooms (`counts_for`), has a tenth of the session table and half of the pool's threads, an address 512 sessions and 256 TCP connections.
- **Address proof**: an unproven UDP address may only receive 3 times what it sent, so the server cannot be used to flood someone else. A probe proves it.
- **Push**: a message the server starts (id 0, no answer). Comes through a `realtime::Channel`.
- **Handler**: the function (from `main.cpp`) that runs a message on the thread pool.

## Reading order for a newcomer

1. The "What this part is" and "How it works from start to finish" sections of [part-1](part-1.md#what-this-part-is).
2. `Session` and `SessionTable` (sessions.hpp, then sessions.cpp).
3. `cipher` (short), then `kem`.
4. `server.cpp` from `take_packet` down to `take_message`, then `run_message` and `finish_message`.
5. The [things that bite](part-1.md#things-that-bite) section.
6. [ARCHITECTURE.md](../../../backend/src/link/ARCHITECTURE.md) for the whole picture.

Turkish version: [../../tr/backend-link/README.md](../../tr/backend-link/README.md).
