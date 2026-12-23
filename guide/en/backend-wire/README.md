# backend-wire: module index

## What this module is

Ansekai is a game backend. Players join a **room**, which is a live match with shared state. A **plugin** is a Luau script that runs on the server for a room. Rooms and game clients send each other messages. Messages can be JSON text, but JSON is big. So Ansekai also has a small **binary format**, called the **wire** format. This module is the code that writes and reads it.

It is small: one header and one source file, in the namespace `ansekai::wire`. It has no state, no threads, no database, no network and no files. It only turns values into bytes and bytes into values.

Every value starts with one byte, the **tag**, that says its kind: nothing, a bool, an integer, a float, text, a list, a map or a 3D vector. Whole numbers are stored as **varints**, so small numbers take few bytes. A vector is 12 bytes of payload plus the tag.

## Where it sits

```
 game client  <--- bytes --->  rooms.cpp / sync.cpp / replica.cpp  ---- uses ---> wire (Writer, Reader, to_json)
```

Who calls it (checked by grep):
- `backend/src/rooms/rooms.cpp`: writes events and replies, reads calls and moves.
- `backend/src/rooms/sync.cpp`: writes sync packets.
- `backend/src/plugins/replica.cpp`: writes and reads the replicated room state, uses `kMaxDepth` and `to_json`.

What it calls: only the standard library and `nlohmann::json`. It calls nothing else in Ansekai.

Tests: `backend/tests/rooms_test.cpp` (round trips and broken input) and `backend/tests/fuzz/wire_fuzz.cpp` (a fuzzer).

## File map

| File | What it holds | Where to read |
|---|---|---|
| `backend/include/ansekai/wire/wire.hpp` | `Tag`, `kMaxDepth`, `Writer`, `Reader`, `to_json` and `utf8` declarations | [part-1.md](part-1.md#backendincludeansekaiwirewirehpp--the-public-interface) |
| `backend/src/wire/wire.cpp` | limits `kMaxWhole`, `kMaxCount`; helpers `zigzag`, `unzigzag`; all `Writer` and `Reader` methods; `to_json`, `utf8` | [part-1.md](part-1.md#backendsrcwirewirecpp--the-implementation) |

Useful anchors inside [part-1.md](part-1.md): [what this part is](part-1.md#what-this-part-is), [how it works](part-1.md#how-it-works-from-start-to-finish), [limits table](part-1.md#settings-constants-and-limits), [things that bite](part-1.md#things-that-bite), [how to change it](part-1.md#how-to-change-it).

The deeper design notes are in [ARCHITECTURE.md](../../../backend/src/wire/ARCHITECTURE.md).

## Key concepts

- **Tag**: the first byte of a value. 0 to 8.
- **Varint**: a whole number in 7-bit groups; small numbers use one byte. Up to 10 bytes.
- **Zigzag**: a trick so small negative numbers also stay small (-1 becomes 1, 1 becomes 2).
- **Map key**: has no tag, only a varint length and bytes.
- **Depth limit** (`kMaxDepth` = 32) and **count limit** (`kMaxCount` = 1,048,576): protect the server from hostile clients.
- **Reader never trusts bytes**: every read returns `false` when bytes are short or invalid; the caller drops the packet.
- **`skip` versus `json`**: `skip` does not check UTF-8, `json` does.

## Reading order for a newcomer

1. "What this part is" and "How it works" in [part-1.md](part-1.md).
2. The `Tag` enum, then `Writer`, then `Reader` in the header section.
3. The implementation section: `Writer::number`, `Reader::json`, `Reader::skip`.
4. "Things that bite".
5. [ARCHITECTURE.md](../../../backend/src/wire/ARCHITECTURE.md) for failure, security and test details.
6. Then read the tests in `backend/tests/rooms_test.cpp`.
