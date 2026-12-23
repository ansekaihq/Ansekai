# backend-tls — part 1: the TLS wrapper (tls.hpp, tls.cpp)

## What this part is

Ansekai is the game backend (main and node servers, panel, games). Tsunagi is its io_uring network engine, which reads and writes raw bytes on sockets. TLS is the encryption layer used by HTTPS. This module is a very small wrapper around OpenSSL that gives the HTTP server (the "https" port) TLS without OpenSSL ever touching a socket.

The wrapper has two classes. `Context` holds the certificate, the private key and the settings that every connection shares. `Session` is the TLS state of one single connection. A `Session` only turns bytes into bytes: you give it encrypted bytes from the network and get plain bytes, or you give it plain bytes and get encrypted bytes to send. The network code (the caller) does the real sending and receiving.

It uses OpenSSL "memory BIOs". A BIO is an OpenSSL byte buffer. Each `Session` has one input buffer (network bytes go in) and one output buffer (bytes to send come out). This is why the module fits an io_uring design: OpenSSL never blocks and never owns a file descriptor.

## How it works from start to finish

Callers: only `backend/src/http/server.cpp` (and the header `backend/include/ansekai/http/server.hpp`, which includes `ansekai/tls/tls.hpp` and stores a `std::unique_ptr<tls::Context>` named `tls_`). The WebTransport server has its own certificate code and does not use this module (found by grep).

```
start-up:  Server builds  Context(cert_file, key_file)   (only if tls_certificate is not empty; throws if bad)
accept:    new TLS connection -> Session(context)         (server/accept mode)
read:      network bytes --> session.feed(cipher, plain)  --> plain text appended to connection.pending
           then send_raw( session.output() )              (handshake replies)
write:     session.write(plain) --> send_raw( session.output() )
close:     session.close() --> send_raw( session.output() )  (close_notify alert)
destroy:   ~Session, later ~Context
```

In `server.cpp`: in the `Server` constructor the `Context` is made only when `options_.tls_certificate` is not empty (an empty value keeps the TLS port closed), with `std::make_unique<ansekai::tls::Context>(options_.tls_certificate, options_.tls_key)`; in the accept lambda a `Session` is made when a connection arrives on the TLS port (on the plain port `connection.tls` stays empty); in the read path `feed` is called, then `output()` is sent (the handshake produces bytes even when no plain text comes out); `write` is used for the response head and body, and `close` before shutting down.

## Files

### `backend/include/ansekai/tls/tls.hpp` — declarations of Context and Session

The header forward-declares the OpenSSL types (`ssl_ctx_st`, `ssl_st`, `bio_st`) so users of this header do not need OpenSSL headers (project include policy: headers include only what they need). It includes only `<string>` and `<string_view>`. Everything is in namespace `ansekai::tls`.

#### `class Context`
Certificate plus settings shared by all connections. Not copyable (copy constructor and copy assignment are deleted) because it owns a raw `SSL_CTX`. Holds one private member `context_` (an `ssl_ctx_st *`).

#### `Context::Context(const std::string &certificate, const std::string &private_key)`
Declared here, defined in the .cpp. Takes the file paths (not the contents) of a PEM certificate chain and a PEM private key. Throws `std::runtime_error` on failure.

#### `Context::~Context()`
Frees the OpenSSL context.

#### `ssl_ctx_st *Context::native() const`
Gives the raw OpenSSL context so `Session` can build an SSL object from it.

#### `class Session`
TLS state of one connection. Not copyable. Members: `ssl_` (the SSL object), `in_` and `out_` (the two memory BIOs). The comment says the SSL object owns both BIOs, so they are never freed by hand.

#### `explicit Session::Session(const Context &context)`
Makes a session from a shared context. The context must outlive every session made from it (OpenSSL reference-counts the context internally, but the project keeps the `Context` alive in the server for the whole run).

#### `Session::~Session()`
Frees the SSL object, which also frees both BIOs.

#### `bool Session::feed(std::string_view cipher, std::string &plain)`
Take bytes from the network and append the decrypted text to `plain`. Returns `false` when the peer broke the rules (TLS error). Returns `true` otherwise, including "need more bytes" and "peer closed cleanly".

#### `bool Session::write(std::string_view plain)`
Take plain text to send; the encrypted result waits in `output()`.

#### `void Session::close()`
Tell the peer this side is done; the close alert waits in `output()`.

#### `std::string Session::output()`
Returns all bytes that must go to the network now and empties the buffer.

### `backend/src/tls/tls.cpp` — the OpenSSL implementation

Includes OpenSSL's `bio.h`, `err.h`, `ssl.h`, plus `<array>`, `<iostream>`, `<stdexcept>`. It uses `using` aliases `Context` and `Session` for the namespaced classes (file-level style of the project).

#### `constexpr std::size_t kChunkSize = 16 * 1024`
Size (16 KiB) of the temporary stack buffer used when reading plain text out of OpenSSL and when draining the output BIO. 16 KiB is also the biggest TLS record, so one read fits one record.

#### `constexpr std::size_t kKeptOutput = 64 * 1024`
Bytes the output buffer of a session may keep for the next answer, see `Session::output`.

#### `constexpr const char *kGroups`
The list of key-exchange groups, in order of preference: `X25519MLKEM768:SecP256r1MLKEM768:SecP384r1MLKEM1024:X25519:secp256r1:secp384r1`. The first three are hybrid post-quantum groups (classical curve plus ML-KEM). The code comment explains why: a client that knows them gets a key that a quantum computer cannot open later ("harvest now, decrypt later"). The last three are classical fallbacks so older clients still connect.

#### `Context::Context(certificate, private_key)`
What it does, in order:
1. `SSL_CTX_new(TLS_server_method())` makes a server-side context. In the member-init list. If it is null, throws `std::runtime_error("tls context failed")`.
2. `SSL_CTX_set_min_proto_version(TLS1_2_VERSION)`: TLS 1.0 and 1.1 are refused. TLS 1.2 and 1.3 are allowed. Then `SSL_CTX_set_mode(SSL_MODE_RELEASE_BUFFERS)`: a connection that waits holds no buffers of records.
3. `SSL_CTX_set1_groups_list(kGroups)`. If this fails (an OpenSSL that does not know the hybrid names, i.e. older than the version with ML-KEM), it clears the error queue and prints one line to `std::cerr` saying the OpenSSL default list stays. It does not throw. Reason: the log says so instead of silently using a classical-only key.
4. Loads the certificate chain file, the private key file (PEM), and checks that key and certificate match (`SSL_CTX_check_private_key`). If any step fails it frees the context and throws `std::runtime_error("tls certificate or key can't be used")`. The free is needed because a throwing constructor never runs the destructor.

Side effects: reads two files, may write to stderr. Edge cases: wrong path, wrong format, an encrypted key (no password callback is set, so it fails), a key that does not match the certificate. The OpenSSL error queue is not cleared on the throw path (unclear whether that matters; callers just let the exception end start-up).

#### `Context::~Context()`
`SSL_CTX_free`. Safe because OpenSSL counts references.

#### `Context::native() const`
Returns `context_`.

#### `Session::Session(const Context &context)`
Creates the SSL object from the context and two empty memory BIOs, then `SSL_set_bio(ssl_, in_, out_)` hands both BIOs to the SSL object (it now owns them), then `SSL_set_accept_state` marks this side as the TLS server, so the handshake starts when the client's hello arrives.
Edge case: the return values of `SSL_new` and `BIO_new` are not checked. On out-of-memory these would be null and later calls would crash (the code does not handle it).

#### `Session::~Session()`
`SSL_free(ssl_)`. Frees both BIOs too.

#### `bool Session::feed(cipher, plain)`
1. `BIO_write(in_, ...)` puts the network bytes in the input buffer (the result is not checked).
2. Loops `SSL_read` into a 16 KiB stack chunk. While it returns positive, appends to `plain` and loops again (one call can hold several records).
3. When it returns 0 or less, reads `SSL_get_error`, clears the error queue, and returns `true` only for `SSL_ERROR_WANT_READ` (need more bytes, normal), `SSL_ERROR_WANT_WRITE` (the handshake wants to send; the bytes are in `output()`) or `SSL_ERROR_ZERO_RETURN` (the peer sent close_notify). Everything else returns `false`: bad handshake, bad record, protocol error, and so on.
Handshake note: during the handshake `SSL_read` returns no plain text but fills the output buffer, so the caller must always call `output()` after `feed` even if `plain` did not grow. `server.cpp` does exactly that. Caller on `false`: the server first sends whatever `output()` holds (for example a TLS alert), then drops the connection with the reason "TLS failed" (see the read path around `connection.tls->feed`). The caller also limits the bytes that pile up in `connection.pending` (`kMaxPending` / `kMaxStreamPending`).
Side effect: the input buffer grows by the size of `cipher` (unbounded by this class; the caller limits what it reads per call).

#### `bool Session::write(std::string_view plain)`
Empty input returns `true` at once (`SSL_write` of zero bytes is not allowed). Otherwise `SSL_write` the whole text, clear the error queue, and return `true` only if every byte was accepted. Because the output is a memory buffer that grows, a partial write is not expected; if it happens it counts as failure. Caller (server.cpp, the helper that sends bytes for a connection) drops the connection with "TLS couldn't write" on `false`; otherwise it sends `output()`. Writing before the handshake is finished is an edge case: OpenSSL then returns an error and the result is `false` (unclear: whether the server can reach this state; it only writes responses after reading a request).

#### `void Session::close()`
Calls `SSL_shutdown` (queues the close_notify alert) and clears errors. It does not wait for the peer's reply, so it is a one-way "I am done". The caller then sends `output()` and closes the socket.

#### `std::string Session::output()`
Loops `BIO_read` from the output buffer in 16 KiB pieces until nothing is left (size <= 0) and returns everything as one string. Returns an empty string when there is nothing to send. Calling it twice in a row is safe: the second call is empty. The memory of a BIO only grows, so after more than `kKeptOutput` (64 KB) the session gets a new empty output BIO (`SSL_set0_wbio` frees the old one): a socket that stays open for hours doesn't keep the size of its biggest answer.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kChunkSize` | 16 * 1024 | Stack buffer size for reading plain text and draining output |
| `kKeptOutput` | 64 * 1024 | After a bigger answer the output buffer is made new |
| `SSL_MODE_RELEASE_BUFFERS` | on | A waiting connection holds no record buffers |
| `kGroups` | `X25519MLKEM768:SecP256r1MLKEM768:SecP384r1MLKEM1024:X25519:secp256r1:secp384r1` | Allowed key-exchange groups, hybrid post-quantum first |
| min protocol | `TLS1_2_VERSION` | Oldest TLS version accepted (max is OpenSSL's default, so TLS 1.3 works) |
| Context arguments | file paths | `options_.tls_certificate` and `options_.tls_key` from the HTTP server options |

## Things that bite

- `Context` takes file paths, not PEM text. The constructor throws if they are bad, so create it early and let start-up fail loudly.
- `feed` returning `true` does not mean "plain text arrived". During the handshake it returns `true` with empty `plain`. Always send `output()` after `feed`, `write` and `close`, or the handshake stalls and the client hangs.
- `feed` returns `false` for any TLS error; the caller must drop the connection. A `true` with `SSL_ERROR_ZERO_RETURN` means the peer closed politely; the class does not tell you which `true` it was (unclear how server.cpp tells apart a clean peer close from "need more"; it relies on the socket closing).
- The OpenSSL error queue is thread-local. The code clears it after every call so errors from one connection do not leak into the next call on the same thread. Keep doing that in new methods.
- A `Session` is not thread-safe. Use one connection from one worker thread (the server keeps a connection on its worker).
- Groups: on an OpenSSL without ML-KEM the constructor only logs and keeps the default list. Check the log on a new machine if you want post-quantum key exchange. Memory notes say all 443 traffic uses X25519MLKEM768 on the supported build.
- The `Context` must stay alive while sessions exist. The server keeps it in `tls_`.
- No ALPN, no SNI callback, no client-certificate check, no session tickets setup: only defaults (unclear whether HTTP/2 is served over this path; none is configured here).
- Buffers are not bounded by this module. Limits belong to the caller.

## How to change it

1. Change the key-exchange list: edit `kGroups` in `backend/src/tls/tls.cpp`. Keep the classical groups at the end for old clients, and keep the log line for unknown names.
2. Raise the minimum TLS version to 1.3: change the argument of `SSL_CTX_set_min_proto_version` in the `Context` constructor.
3. Add a new setting for all connections (for example ALPN or cipher list): add the `SSL_CTX_set_*` call inside the `Context` constructor before the certificate loading (or after, but before the `throw`-free path ends), and if it can fail, free the context before throwing, like the certificate branch does.
4. Add a per-connection feature (for example reading the negotiated protocol): add a method to `Session` in `tls.hpp`, implement it in `tls.cpp` using `ssl_`, clear the error queue after any OpenSSL call that can fail, and forward-declare any new OpenSSL type in the header instead of including OpenSSL.
5. Use TLS for a new server: build one `Context` at start-up, make one `Session` per accepted connection, and follow the `feed -> output -> send` loop shown in `backend/src/http/server.cpp`.
