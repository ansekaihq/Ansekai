# backend-tls: module index

## What it is

Ansekai is the game backend (main server, node servers, panel, games). Tsunagi is its io_uring network engine: it moves raw bytes on sockets. TLS is the encryption used by HTTPS.

`backend-tls` is a tiny wrapper around OpenSSL (two classes, about 150 lines). It does encryption and decryption only. It never touches a socket. You give it encrypted bytes and get plain bytes, or the other way round. The caller does the real network work. This fits Tsunagi because OpenSSL never blocks.

## Where it sits

```
HTTP server (backend/src/http/server.cpp)   -- the only caller
        |  Context at start-up, one Session per TLS connection
        v
backend/src/tls/tls.cpp  (Context, Session)
        |
        v
OpenSSL (memory BIOs, no file descriptors)
```

- Who calls it: only `backend/src/http/server.cpp` (the header `backend/include/ansekai/http/server.hpp` holds the `tls_` member). The WebTransport server has its own certificate code (found by grep).
- What it calls: OpenSSL only.

## Files

| File | What it holds | Part |
|---|---|---|
| `backend/include/ansekai/tls/tls.hpp` | declarations of `Context` and `Session` | [part 1, header](part-1.md#backendincludeansekaitlstlshpp--declarations-of-context-and-session) |
| `backend/src/tls/tls.cpp` | OpenSSL code, `kChunkSize`, `kGroups` | [part 1, source](part-1.md#backendsrctlstlscpp--the-openssl-implementation) |
| constants and limits | table of settings | [part 1, settings](part-1.md#settings-constants-and-limits) |
| pitfalls and recipes | what bites, how to change | [part 1, pitfalls](part-1.md#things-that-bite) |

Deeper design: [ARCHITECTURE.md](../../../backend/src/tls/ARCHITECTURE.md).

## Key concepts

- `Context`: certificate, key and settings shared by all connections. Built once from two PEM file paths. Throws if they are bad.
- `Session`: TLS state of one connection. Methods: `feed`, `write`, `close`, `output`.
- Memory BIO: an OpenSSL byte buffer. Each `Session` has an input one and an output one.
- Always send `output()` after `feed`, `write` and `close`, or the handshake stalls.
- `kGroups`: key-exchange list, hybrid post-quantum first (X25519MLKEM768), classical last.
- Minimum protocol is TLS 1.2.

## Reading order for a newcomer

1. [part 1 intro](part-1.md#what-this-part-is) and the flow section.
2. The header section, then the source section.
3. "Things that bite".
4. Then the caller in `backend/src/http/server.cpp` (search `tls->feed`).
