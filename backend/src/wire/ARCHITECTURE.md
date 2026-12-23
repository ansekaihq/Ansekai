# ARCHITECTURE: wire

Detailed per-function notes: [part-1.md](../../../guide/en/backend-wire/part-1.md). Index: [README.md](../../../guide/en/backend-wire/README.md).

## Purpose

Ansekai is a game backend. A **room** is a live match with shared state; a **plugin** is a Luau script running for a room. The **wire** format is the compact binary format rooms use with game clients, instead of JSON. This module (`backend/include/ansekai/wire/wire.hpp`, `backend/src/wire/wire.cpp`, namespace `ansekai::wire`) only encodes and decodes it.

## Parts and how they talk

```
 Writer  (build bytes)           Reader  (take bytes apart, bounds-checked)
   |  low level: byte varint f32 f64 text     |  byte varint f32 f64 text
   |  tagged: nil boolean number integer      |  json  (bytes -> nlohmann::json)
   |    string vector list map json           |  skip  (find the end of a value)
   |  raw (append ready bytes)                |  done offset
   '-- take / bytes                           '-- helpers: unzigzag utf8
 helpers: zigzag
 free function: to_json(bytes) = Reader::json or null
```

`Writer::json` calls `number`, `integer`, `string`, `list`, `map`, `text` recursively. `Reader::json` and `Reader::skip` call `varint`, `f32`, `f64`, `text` and themselves.

Wire layout, shown on `{"hp": 10}`:

```
07  Map       01  one entry
02 68 70      key "hp" (length, bytes, no tag)
03 14         Int, zigzag(10) = 20
```

## Main data flows

```
Send:    Lua/JSON value -> Writer::json / number / vector ... -> Writer::take -> string -> client
Receive: client bytes -> Reader(bytes) -> byte (kind) -> varint (id) -> text (type) -> json (data)
                                        any false  => caller drops the packet
Replica: state value bytes kept in room state -> Writer::raw into a packet (no re-encode)
         state change bytes -> to_json -> JSON for the room code
```

Callers: `backend/src/rooms/rooms.cpp`, `backend/src/rooms/sync.cpp`, `backend/src/plugins/replica.cpp`; the mail module uses only `utf8`. The packet kind bytes (`kCall`, `kReply`, `kEvent`) are not here; they are in `backend/include/ansekai/plugins/replica.hpp`.

## State and where it lives

None. `Writer` owns a `std::string` (`out_`). `Reader` holds a `std::string_view` and an offset, so the buffer must outlive it. Nothing is stored in a database or file. Constants: `kMaxDepth` (header), `kMaxWhole`, `kMaxCount` (cpp).

## Threads and locks

No locks, no threads, no globals. A `Writer` or `Reader` is meant for one caller at a time; callers seen create them locally (unclear: whether any caller shares one across threads).

## How it fails and recovers

- Reads return `false` on short input, a bad tag, a varint longer than 10 bytes, a count over `kMaxCount`, nesting over `kMaxDepth`, or invalid UTF-8 (`json` only). After `false` the value and offset are partial; the caller drops the packet.
- `to_json` returns `null` on failure. A real Nil also gives `null`, so use `Reader::json` if you must tell them apart.
- There is nothing to recover: no state. A bad packet affects only itself.
- The writer cannot fail, except by out of memory. It does not check that a `list`/`map` count matches the items written.

## Security boundaries

Input bytes come from game clients and are untrusted. The Reader checks:
- every read against the remaining size (`text` compares the length to the bytes left, so no huge allocation);
- depth (32) and item count (1,048,576);
- strict UTF-8 in `json` (no overlong forms, no surrogates, nothing above U+10FFFF), because nlohmann throws on bad UTF-8;
- NaN and infinity become null in JSON, for floats and for vector parts.

It does not check: total packet size (callers, e.g. `replica.cpp` with `kMaxValueSize`), trailing bytes (use `done()`), non-canonical varints, overflow bits in the 10th varint byte, or UTF-8 in `skip`.

## Performance limits

Linear in input size. A packet of 1,000,000 nils (about 1 MB) is accepted by design. `Reader::text` copies into a `std::string`; `skip` also copies text into a temporary. `Writer::json` has no depth limit, so deep JSON writes fine but the Reader refuses it past depth 32. Unsigned JSON integers go through double (lose precision above 2^53).

## How it is tested

- `backend/tests/rooms_test.cpp`: `values_round_trip` and related checks (round trip, vectors with NaN, bad UTF-8, huge counts, bad lengths, size smaller than JSON).
- `backend/tests/fuzz/wire_fuzz.cpp`: `LLVMFuzzerTestOneInput`, random bytes through `skip` and `json`, and JSON written then read back.

## How to add / change

1. **New value type**: add a `Tag` value in `wire.hpp`; add a `Writer` method; add a `case` in `Reader::json` and in `Reader::skip` (right byte size); update `replica.cpp` and every client SDK (unclear: exact SDK file list); add tests and check the fuzzer.
2. **Change a limit**: edit `kMaxDepth` (header) or `kMaxCount` (cpp). `replica.cpp` and the fuzzer also use `kMaxDepth`; deeper clients start failing.
3. **Change JSON mapping on write**: edit the `switch` in `Writer::json` and keep `Reader::json` and the round-trip fuzz test in agreement.
4. **New packet**: do not touch this module; build with `Writer`, parse with `Reader`, treat every `false` as drop.

Changing a tag number or layout breaks every client SDK.
