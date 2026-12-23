# ARCHITECTURE: tls module

Files: `backend/include/ansekai/tls/tls.hpp`, `backend/src/tls/tls.cpp`. Details per function: [guide part 1](../../../guide/en/backend-tls/part-1.md). Index: [guide README](../../../guide/en/backend-tls/README.md).

Words: Ansekai = the game backend. Tsunagi = the io_uring network engine. TLS = encryption of HTTPS. BIO = OpenSSL byte buffer.

## Parts

- `Context`: owns one `SSL_CTX` (server method, min TLS 1.2, `kGroups`, certificate chain and key from PEM files). Not copyable.
- `Session`: owns one `SSL` object plus two memory BIOs (`in_`, `out_`). The SSL object owns the BIOs. Server mode via `SSL_set_accept_state`. Not copyable.

They talk by `Context::native()`, used only in the `Session` constructor.

## Data flows

```
read:   socket bytes -> Session::feed -> BIO_write(in_) -> SSL_read loop -> plain appended to caller's buffer
                                              \-> handshake bytes land in out_
        then caller: send_raw(Session::output())

write:  plain -> Session::write -> SSL_write -> out_ -> Session::output() -> send_raw

close:  Session::close -> SSL_shutdown (close_notify into out_) -> output() -> send_raw -> socket closed
```

The caller is `backend/src/http/server.cpp`: the `Server` constructor builds `Context` into `tls_` only if `options_.tls_certificate` is not empty; the accept path builds a `Session` per connection on the TLS port.

## State

- Memory only. No database, no files kept. Certificate and key files are read once, in the `Context` constructor.
- Per connection: SSL object and two growing BIOs. The output one is made new after an answer above `kKeptOutput` (64 KB), and `SSL_MODE_RELEASE_BUFFERS` frees the record buffers of a connection that waits.

## Threads and locks

No locks. The class is not thread-safe. One connection is used from one worker thread. `Context` is read-only after construction (OpenSSL reference-counts it). The OpenSSL error queue is per thread, so every method clears it after calls that can fail.

## Failure and recovery

- Bad cert path, format, encrypted key, key mismatch: `Context` frees `SSL_CTX` and throws `std::runtime_error`, so start-up fails loudly.
- OpenSSL without hybrid groups: logs one line to `std::cerr`, keeps its own list, no throw.
- `feed` returns false on a TLS error: the caller sends `output()` (alert) and drops the connection.
- `write` returns false on a short or failed write: the caller drops the connection.
- Nothing to recover: a broken connection is simply dropped.

## Security boundaries

- Trusts: the certificate and key files given by the operator.
- Checks: key matches certificate (`SSL_CTX_check_private_key`), TLS 1.2 or newer, all record parsing by OpenSSL.
- Does not do: client certificates, ALPN, SNI callback, session ticket setup (only defaults; unclear whether HTTP/2 is used here).
- Post-quantum: hybrid ML-KEM groups are preferred; classical groups stay for old clients.

## Performance limits

- 16 KiB (`kChunkSize`) stack chunk for reads and for draining output.
- The input and output buffers are not bounded here. The caller limits what it reads and what it keeps pending.
- `feed` can decrypt many records in one call.

## Tests

No test file references this module (found by grep for `tls::` and `tls/tls`). It is covered only indirectly through the HTTPS paths (unclear which end-to-end tests do).

## How to add or change

1. Key-exchange list: edit `kGroups`; keep classical groups last.
2. Require TLS 1.3: change the argument of `SSL_CTX_set_min_proto_version` in the `Context` constructor.
3. New shared setting (ALPN, ciphers): add the `SSL_CTX_set_*` call in the `Context` constructor; if it can fail, free the context before throwing.
4. New per-connection method: declare in `tls.hpp` (forward-declare OpenSSL types, do not include OpenSSL), implement in `tls.cpp`, clear the error queue after calls that can fail.
5. New server using TLS: one `Context` at start-up, one `Session` per connection, loop `feed -> output -> send`.
