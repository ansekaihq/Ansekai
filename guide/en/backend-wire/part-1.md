# backend-wire — part 1: the room binary format (wire.hpp, wire.cpp)

## What this part is

Ansekai is a game backend. Players join a **room** (a live match that has shared state). A **plugin** is a Luau script that runs on the server for a room. Rooms and game clients exchange messages. Messages can be JSON text, but JSON is big. So there is also a small **binary format**, called the **wire** format. This part is the code that writes and reads that binary format.

The format is self-describing: every value starts with one byte, the **tag**, which says what kind of value follows (nothing, a bool, an integer, a float, text, a list, a map, or a 3D vector). Whole numbers are stored as **varints** (small numbers use few bytes). A vector (x, y, z) costs 12 bytes of payload plus the tag, much smaller than `{"x":1.5,"y":2,"z":3}` in JSON.

Two classes do the work. `Writer` builds bytes. `Reader` takes bytes apart, and it never trusts them: the bytes come from a game client, so every read is bounds-checked and returns `false` when the bytes are broken. A free function `to_json` turns bytes into a JSON value. The code lives in namespace `ansekai::wire`. It has no state and no threads; each Writer or Reader is used by one caller at a time (unclear: whether any caller shares one across threads; callers seen create them locally).

## How it works from start to finish

Sending (server to client):

```
Lua value / JSON value
        |
   Writer::json / number / string / vector / list / map ...
        |
   std::string of bytes  (Writer::take)
        |
   sent to the client (room code, replica code)
```

Receiving (client to server):

```
bytes from client
   |
Reader(bytes)  -- byte() reads the "kind" (call, ...)
   |-- varint(id), text(type)       (header fields, no tag)
   |-- json(data)                   (a tagged value -> nlohmann::json)
   '-- any false = broken packet, caller drops it
```

Callers (checked by grep):
- `backend/src/rooms/rooms.cpp`: `event_bytes` writes an event (kind byte, name, JSON data); the call handlers read `kCall` packets (`Reader`: byte, varint id, text type, json data) and write `kReply` packets; `read_move` reads a move with `varint` and `f64`.
- `backend/src/rooms/sync.cpp`: builds sync packets with `Writer` (`varint`, `f32`, `raw`, `take`).
- `backend/src/plugins/replica.cpp`: the replicated room state. It writes Lua values with `nil/boolean/number/string/vector/list/map/text`, reads them back with `Reader`, uses `kMaxDepth` as its limit, and calls `to_json` for state changes. The kind bytes (`kCall` 0x81, `kReply` 0x91, `kEvent` 0x92) are not defined here: they live in `backend/include/ansekai/plugins/replica.hpp`, namespace `ansekai::plugins::replica`.
- Tests: `backend/tests/rooms_test.cpp` (round trips, broken input) and `backend/tests/fuzz/wire_fuzz.cpp` (fuzzer: random bytes through `skip` and `json`, and JSON written then read back).

A tiny example. Writing the JSON `{"hp": 10}`:

```
07        Tag::Map
01        one entry
02 68 70  key "hp": length 2, then 'h' and 'p'
03 14     Tag::Int, zigzag(10) = 20 = 0x14
```
So the bytes are `07 01 02 'h' 'p' 03 14`. Note the key has no tag, only a varint length and its bytes.

## Files

### `backend/include/ansekai/wire/wire.hpp` — the public interface

The header declares the tag enum, the depth limit, the `Writer` and `Reader` classes, `to_json` and `utf8`. It includes `nlohmann/json.hpp` (needed because the signatures use `nlohmann::json`), `<cstdint>`, `<string>` and `<string_view>`. The comment at the top says the idea: smaller than JSON, a vector is twelve bytes, a value starts with its tag, whole numbers are varints, text and lists start with their length.

#### `enum class Tag : uint8_t`
The one-byte kind of a value. Values:
- `Nil = 0`: no payload (null).
- `False = 1`, `True = 2`: no payload.
- `Int = 3`: zigzag varint (signed integer).
- `Float = 4`: 8 bytes, little endian (a double).
- `Text = 5`: varint length, then UTF-8 bytes.
- `List = 6`: varint count, then that many tagged values.
- `Map = 7`: varint count, then for each entry a key (varint length and bytes, NO tag) and a tagged value.
- `Vector = 8`: three 4-byte floats, little endian (x, y, z).
Used by Writer (to put the tag byte) and Reader (to switch on it). `replica.cpp` also uses `Tag` directly when it reads values into Lua. A tag byte outside 0..8 is "broken" to the reader.

#### `inline constexpr int kMaxDepth = 32`
How deep lists/maps may nest. `Reader::json` and `Reader::skip` fail when depth goes above it. Why: a hostile client could send thousands of nested lists and blow the stack. `replica.cpp` uses the same constant to limit Lua table depth, and the fuzzer uses it to skip inputs that are too deep.

#### `class Writer`
Builds a byte string in the private member `out_`. Two groups of methods: low-level (no tag) and tagged (a full value).

Low-level, no tag:
- `void byte(uint8_t)`: append one byte.
- `void varint(uint64_t)`: append an unsigned varint.
- `void f32(float)`, `void f64(double)`: append a float/double, little endian.
- `void text(std::string_view)`: append a varint length and the bytes. No tag. Used for map keys and for header fields like an event name.

Tagged values:
- `void nil()`, `void boolean(bool)`, `void number(double)`, `void integer(int64_t)`, `void string(std::string_view)`, `void vector(float, float, float)`, `void list(std::size_t count)`, `void map(std::size_t count)`, `void json(const nlohmann::json&)`.
- `list` and `map` write only the tag and the count. The caller must then write exactly that many values (for a map: key via `text`, then value). Nothing checks this: if you write a wrong count, the reader will fail or misread.

`void raw(std::string_view)`: append bytes that were already written, for example a value kept in the state of a room. Nothing is checked; the caller must give a complete valid value.

`const std::string &bytes() const`: look at the bytes so far (a reference, valid until the next write or `take`). `replica.cpp` uses it to check the size against `kMaxValueSize`.

`std::string take()`: move the bytes out. The Writer is left empty (moved-from) afterwards.

#### `class Reader`
Reads from a `std::string_view` (it does not copy, so the bytes must stay alive as long as the Reader). Keeps `offset_`, the position of the next unread byte. Constructor `explicit Reader(std::string_view)`.

Every read method returns `bool`: `true` on success, `false` if there are not enough bytes or the data is invalid. After a `false`, the offset may have moved (partly read), so callers just drop the whole packet.
- `bool byte(uint8_t&)`, `bool varint(uint64_t&)`, `bool f32(float&)`, `bool f64(double&)`, `bool text(std::string&)`: counterparts of the Writer low-level methods.
- `bool json(nlohmann::json&, int depth = 0)`: read one tagged value as JSON. A vector becomes `{"x","y","z"}`. `depth` is for the recursion; callers leave the default.
- `bool skip(std::string_view &bytes, int depth = 0)`: step over one tagged value and give back its exact bytes in `bytes`. Meant to cut a value out without decoding it. (unclear: it has no caller in `backend/src` or `backend/include` outside this module; only the fuzzer `wire_fuzz.cpp` calls it.)
- `bool done() const`: true when every byte was read. Callers use it to reject packets with trailing junk The tests `rooms_test.cpp` and `wire_fuzz.cpp` use it; no `.done()` call was found in `backend/src`, so production code does not reject trailing bytes through it.
- `std::size_t offset() const`: bytes consumed so far.

#### `nlohmann::json to_json(std::string_view bytes)`
Declared here, defined in the .cpp. A value in bytes as JSON; returns `null` if broken.

### `backend/src/wire/wire.cpp` — the implementation

Contains the helpers (zigzag, UTF-8 check), all the Writer and Reader methods, and `to_json`. It adds `using` lines for `Reader`, `Tag`, `Writer`.

#### `constexpr double kMaxWhole = 9007199254740992.0`
2^53. Above this a double can no longer hold every whole number exactly, so `Writer::number` does not turn bigger numbers into integers.

#### `constexpr std::size_t kMaxCount = 1 << 20`
At most 1,048,576 items in one list or map. A bigger count is called a broken packet. Why: the count comes from the client, and without a limit a tiny packet could ask for a huge loop.

#### `uint64_t zigzag(int64_t)` (anonymous namespace)
Maps signed to unsigned so small negatives stay small: 0->0, -1->1, 1->2, -2->3. Formula: shift left by one, XOR with the sign spread (`value >> 63`). Without it, -1 would take 10 bytes as a varint.

#### `int64_t unzigzag(uint64_t)`
The reverse: `(value >> 1) ^ -(value & 1)`.

#### `bool ansekai::wire::utf8(std::string_view)` (public)
Strict UTF-8 check. Why: nlohmann throws an exception when it writes JSON with bad UTF-8, so bad text must never get into a json value. It works out the length from the first byte (1 to 4; other starts such as a stray 0x80 byte or 0xF8+ give size 0 = false), checks there are enough bytes, checks every following byte looks like `10xxxxxx`, and then checks the code point: no overlong forms (smaller than the minimum for its length), nothing above U+10FFFF, no surrogates (U+D800 to U+DFFF). Returns true for an empty string. Called by `Reader::json` for Text values and map keys, and by `greeting_name` of the mail module for a name.

#### `Writer::byte`
`push_back` one char.

#### `Writer::varint`
Classic LEB128: while the value is 0x80 or more, write the low 7 bits with the high bit set, shift 7; then write the last byte. Up to 10 bytes for a 64-bit value. Example: 300 -> `AC 02`.

#### `Writer::f32` / `Writer::f64`
`std::bit_cast` the float to an integer and write the bytes lowest first (little endian), the same on every machine. NaN and infinity are written as they are; the reader turns them to null in JSON (see below).

#### `Writer::text`
Varint of `value.size()`, then the bytes appended. It does not check UTF-8.

#### `Writer::nil`, `Writer::boolean`
Write the tag byte alone (`Nil`, or `True`/`False`).

#### `Writer::number(double)`
Lua numbers are doubles, so this picks the smallest form. If the value is finite, has no fraction (`trunc(value) == value`), its size is at most 2^53, and it is not negative zero, it calls `integer`. Otherwise it writes `Tag::Float` and `f64`. NaN and infinity therefore go as Float. Negative zero is kept as a Float so its sign is not lost. Example: `3.0` -> `03 06`; `3.5` -> `04` + 8 bytes.

#### `Writer::integer(int64_t)`
Tag `Int`, then the varint of the zigzag value.

#### `Writer::string`
Tag `Text`, then `text(value)`.

#### `Writer::vector`
Tag `Vector`, then three `f32`.

#### `Writer::list`, `Writer::map`
Tag, then a varint count. See the warning above about writing exactly `count` items.

#### `Writer::json(const nlohmann::json&)`
Recursive. Mapping: boolean -> `boolean`; signed integer -> `integer`; unsigned integer -> `number` of its double value (so values above 2^53 lose precision and become floats); float -> `number` (so `2.0` becomes an Int); string -> `string`; array -> `list` + each item; object -> `map` + for each key `text(key)` then the value; everything else (null, binary, discarded) -> `nil`. There is no depth limit on the write side: a very deep JSON will write fine but the Reader will refuse it past `kMaxDepth` (the fuzzer checks `depth_of` against `kMaxDepth` for this reason). Object order follows nlohmann's `items()`, which is sorted by key for the default json type.

#### `Writer::raw`
Append the bytes unchanged.

#### `Reader::byte`
If `offset_` is past the end return false; else read one byte and advance.

#### `Reader::varint`
Reads up to 10 groups (shift 0,7,...,63). Each group adds the low 7 bits at its shift. Stops with true when the high bit is clear. If 10 bytes all have the high bit set, returns false (too long). Note: the 10th byte can carry bits that overflow 64 bits; they are silently lost (the code does not reject them). Not-canonical encodings (extra zero groups) are accepted.

#### `Reader::f32` / `Reader::f64`
Check that 4 (or 8) bytes remain (`data_.size() - offset_`), assemble little endian, `bit_cast` to float/double. Any bit pattern is accepted, including NaN.

#### `Reader::text(std::string&)`
Reads the varint length. Fails if reading it fails or the length is larger than the bytes left (this check avoids a huge allocation and overflow). Then copies the bytes into `value` (`assign`) and advances. It does not check UTF-8 (so `Reader::skip` can use it freely); `json` checks it afterwards.

#### `Reader::json(nlohmann::json&, int depth)`
Fails if `depth > kMaxDepth` or no byte is left. Reads the tag and switches:
- `Nil` -> null; `False`/`True` -> bool.
- `Int` -> varint then `unzigzag` -> signed integer.
- `Float` -> f64; if not finite, the value becomes null (JSON cannot hold NaN/infinity, and room code must never see them).
- `Text` -> text, and `utf8` must pass, else false.
- `List` -> count (must be <= `kMaxCount`), an empty array, then that many values read with `depth + 1`.
- `Map` -> same with count, then for each entry a key (`text` and `utf8`) and a value. A repeated key overwrites the earlier one (`value[key] = ...`). Because JSON objects are sorted, the output order does not follow the wire order.
- `Vector` -> three f32 -> object `{"x","y","z"}`, with each non-finite part as null.
- A tag value that is not in the enum falls out of the switch and returns false.
Edge: the list loop reads one item at a time, so a packet saying "1,000,000 items" but holding few bytes fails quickly when bytes run out. A packet with many tiny items (1,000,000 nils = 1 MB) is accepted by design. On false, `value` may be half-filled; callers must not use it.

#### `Reader::skip(std::string_view &bytes, int depth)`
Like `json` but builds nothing. It remembers `start`, walks one value (same depth limit, same `kMaxCount`) and then sets `bytes` to the slice from `start` to the new offset, even when the result is false (so on failure `bytes` holds the partial slice; do not use it). Sizes: Nil/False/True no payload; Int one varint; Float needs 8 bytes; Text uses `text` (allocates a copy into a temporary string, slightly wasteful); Vector needs 12; List: count then `skip` each; Map: count then `text` (key) and `skip` for each. Unknown tag -> false. Important difference from `json`: `skip` does NOT check UTF-8. So a value that `skip` accepts may be refused later by `json`.

#### `ansekai::wire::to_json(std::string_view)`
Makes a Reader, calls `json`; on success returns the value, else JSON null. It does not check `done()`, so trailing bytes after the first value are ignored. Because a real `Nil` also gives null, you cannot tell "broken" from "nil" with this function alone. Used by `replica.cpp` for state changes, and by tests.

## Settings, constants and limits

| Name | Value | Meaning |
|---|---|---|
| `kMaxDepth` | 32 | Max nesting of lists/maps when reading (also used by replica for Lua tables) |
| `kMaxCount` | 1 << 20 (1,048,576) | Max items in one list or map |
| `kMaxWhole` | 2^53 = 9007199254740992.0 | Biggest magnitude `number` writes as an Int |
| `Tag::Nil` .. `Tag::Vector` | 0 .. 8 | Value kinds on the wire |
| Varint length | at most 10 bytes | Longer is rejected |
| Vector payload | 12 bytes | 3 x float32 little endian |
| Float payload | 8 bytes | float64 little endian |

There is no limit on total packet size here; callers (for example `replica.cpp` with `kMaxValueSize`) check sizes.

## Things that bite

- Never feed `Writer::list`/`map` a count that differs from the items you write. Nothing catches it on the write side.
- `Reader::skip` does not check UTF-8, `Reader::json` does. A stored value from `skip` can still fail in `to_json` later.
- `to_json` returns null for both a real Nil and broken bytes. If you must tell them apart, use `Reader::json` and check its bool.
- `to_json` and `Reader::json` do not require the input to end. Use `Reader::done()` if trailing junk should be an error.
- NaN/infinity survive on the wire for plain floats, but become null in JSON. Vectors with NaN become `{"x":null,...}`.
- Whole doubles become Ints, so `2.0` read back is the integer `2`, and a double above 2^53 stays a Float. Negative zero stays a Float.
- unsigned JSON integers go through double: values above 2^53 are rounded.
- Wire map keys are sorted on the way out of JSON and de-duplicated on the way in; do not rely on key order.
- `Reader` holds a view, not a copy: keep the buffer alive.
- `Writer::take()` empties the writer; calling `bytes()` after it gives an empty string.
- The depth limit is checked at read time only. Writing deeper JSON than 32 levels makes a packet no server will read.
- Changing a tag number or the layout breaks every client SDK that speaks this format (the SDKs are outside this module; (unclear: exact list of SDK files)).

## How to change it

1. **Add a new value type (for example a quaternion).** In `wire.hpp` add `Quaternion = 9` to `Tag` with a comment. Add a `Writer` method (write the tag, then the floats). In `wire.cpp` add a `case` in `Reader::json` (choose its JSON shape, make non-finite parts null), and a `case` in `Reader::skip` with the right byte size, or the skipper will say "broken". Update `replica.cpp` (`push_value` reads tags itself and the Lua-to-bytes code) and every client SDK. Add tests in `backend/tests/rooms_test.cpp` and check the fuzzer in `backend/tests/fuzz/wire_fuzz.cpp` still matches.
2. **Change a limit.** Edit `kMaxCount` in `wire.cpp` or `kMaxDepth` in `wire.hpp`. Remember `replica.cpp` and the fuzzer use `kMaxDepth` too, and clients that nest deeper will start failing.
3. **Write a new kind of JSON mapping on the Writer side.** Edit the `switch` in `Writer::json`; keep the reader's `json` and the round-trip fuzz test (`wire_fuzz.cpp`) in agreement.
4. **Add a new packet using the format.** You do not touch this module: build it with a `Writer` (kind byte constant from `plugins/replica.hpp` (`ansekai::plugins::replica`), header fields with `varint`/`text`, payload with `json`), and parse with a `Reader`, treating every `false` as "drop the packet", as `rooms.cpp` does for `kCall`.
